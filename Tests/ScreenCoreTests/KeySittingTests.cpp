// Tests/ScreenCoreTests/KeySittingTests.cpp
//
// One sitting with the fallback key in the screen's process (ADR-158): the key that was typed is held against what the
// identity committed to, the next key is made once and typed back, and one signature is made, after which the key is gone.
#include "pch.h"
#include "Crypto/HashBasedSigningKey.h"
#include "Crypto/HashKind.h"
#include "Encoding/FallbackKeyText.h"
#include "Encoding/Keys.h"
#include "Encoding/RecoveryNumbers.h"
#include "Platform/Port.h"
#include "ScreenCore/KeySitting.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ScreenCoreTests
{
namespace
{

using Encoding::FALLBACK_KEY_BYTES;
using Encoding::FALLBACK_LINE_BYTES;
using Encoding::FALLBACK_LINE_COUNT;
using ScreenCore::KeySitting;
using ScreenCore::ShownSitting;
using ScreenCore::SittingKey;
using ScreenCore::SittingSaid;
using ScreenCore::SittingStage;

using Key = std::array<std::uint8_t, FALLBACK_KEY_BYTES>;
using Lines = std::array<std::string, FALLBACK_LINE_COUNT>;

/// Bytes of a fixture, which are nobody's key.
[[nodiscard]] Key KeyOf(std::uint8_t _seed)
{
  Key key{};
  for (std::size_t at = 0; at != key.size(); ++at)
  {
    key[at] = static_cast<std::uint8_t>(std::size_t{_seed} * 29U + at * 67U + 5U);
  }
  return key;
}

[[nodiscard]] Lines LinesOf(const Key& _key)
{
  Lines lines;
  for (std::size_t line = 0; line != FALLBACK_LINE_COUNT; ++line)
  {
    std::array<char, Encoding::FALLBACK_LINE_TEXT_BYTES> text{};
    Encoding::WriteFallbackKeyLine(std::span(_key).subspan(line * FALLBACK_LINE_BYTES).first<FALLBACK_LINE_BYTES>(), line, text);
    lines[line].assign(text.begin(), text.end());
  }
  return lines;
}

/// What an identity commits to for this key. It takes as long as a signature.
[[nodiscard]] Crypto::Hash256 CommitmentTo(const Key& _key)
{
  const Crypto::HashBasedSigningKey key(_key);
  Encoding::KeyGroup group;
  group.keys.push_back(
    {.algorithm = static_cast<std::uint32_t>(key.Algorithm()), .bytes = {key.PublicKey().bytes.begin(), key.PublicKey().bytes.end()}});
  const auto name = Encoding::NameOf(group);
  Assert::IsTrue(name.has_value());
  return name ? *name : Crypto::Hash256{};
}

void Type(KeySitting& _sitting, std::string_view _text)
{
  for (const char sign : _text)
  {
    _sitting.OnText(static_cast<char32_t>(sign));
  }
}

void Type(KeySitting& _sitting, const Lines& _lines)
{
  for (const std::string& line : _lines)
  {
    Type(_sitting, line);
  }
}

[[nodiscard]] std::string ShownLine(const ShownSitting& _shown, std::size_t _line)
{
  return {_shown.lines[_line].data(), _shown.lineBytes[_line]};
}

struct Desk
{
  SimulatedPlatform::SeededChoices choices{41};
  SimulatedPlatform::Simulation simulation{choices};
  Platform::Port* port = nullptr;

  Desk()
  {
    simulation.AddProgram("Screen", {});
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    const auto machine = simulation.AddMachine(addresses);
    port = &simulation.PortOf(simulation.Launch(machine, "Screen", ""));
  }
};

} // namespace

TEST_CLASS(KeySittingTests)
{
public:
  TEST_METHOD(ASittingOpensTheKeyMakesTheNextOneOnceAndSignsOnce)
  {
    Desk desk;
    KeySitting sitting(*desk.port);
    const Key key = KeyOf(1);
    const Crypto::Hash256 commitment = CommitmentTo(key);
    Assert::IsFalse(sitting.IsUp());

    Crypto::Hash256 other{};
    other.fill(0x12);
    const std::array commitments{other, commitment};
    sitting.Open(commitments);
    Assert::IsTrue(sitting.IsUp());
    Assert::IsTrue(sitting.Shown().stage == SittingStage::TypingKey);
    const Lines lines = LinesOf(key);
    Type(sitting, lines[0].substr(0, 6));
    // The line that is typed is seen as it stands on paper, and one that was taken is not seen again.
    Assert::AreEqual(lines[0].substr(0, 6), ShownLine(sitting.Shown(), 0));
    Type(sitting, lines[0].substr(6));
    Assert::AreEqual(std::size_t{1}, sitting.Shown().linesTaken);
    Assert::AreEqual(std::string(), ShownLine(sitting.Shown(), 0));
    for (std::size_t line = 1; line != FALLBACK_LINE_COUNT; ++line)
    {
      Type(sitting, lines[line]);
    }
    Assert::IsTrue(sitting.HasWork() && sitting.Shown().isWorking);
    Assert::IsFalse(sitting.NextEvent().has_value());
    sitting.Work();
    auto event = sitting.NextEvent();
    const auto* opened = event ? std::get_if<ScreenCore::SittingOpened>(&*event) : nullptr;
    Assert::IsNotNull(opened);
    Assert::IsTrue(Encoding::NameOf(opened->group) == commitment);
    Assert::IsTrue(sitting.Shown().stage == SittingStage::Holding);
    // While the key is only held there is no page, and the window is the runtime's.
    Assert::IsFalse(sitting.IsUp());
    Assert::IsTrue(sitting.HoldsAnything());

    // The next key: shown, said to be written down, typed back.
    sitting.MakeNext();
    ShownSitting shown = sitting.Shown();
    Assert::IsTrue(shown.stage == SittingStage::WritingNext);
    Lines next;
    for (std::size_t line = 0; line != FALLBACK_LINE_COUNT; ++line)
    {
      next[line] = ShownLine(shown, line);
      Assert::AreEqual(Encoding::FALLBACK_LINE_TEXT_BYTES, next[line].size());
    }
    Assert::IsTrue(next != lines);
    Type(sitting, next[0]); // typing does nothing while it is shown
    Assert::IsTrue(sitting.Shown().stage == SittingStage::WritingNext);
    sitting.OnKey(SittingKey::Enter);
    shown = sitting.Shown();
    Assert::IsTrue(shown.stage == SittingStage::TypingNext);
    for (std::size_t line = 0; line != FALLBACK_LINE_COUNT; ++line)
    {
      Assert::AreEqual(std::string(), ShownLine(shown, line));
    }
    Assert::IsFalse(sitting.NextEvent().has_value());
    // A good line that is not the one that was shown is not taken.
    Type(sitting, LinesOf(KeyOf(2))[0]);
    Assert::IsTrue(sitting.Shown().said == SittingSaid::NotAsShown);
    Assert::AreEqual(std::size_t{0}, sitting.Shown().linesTaken);
    // Escape shows the same key again.
    sitting.OnKey(SittingKey::Escape);
    shown = sitting.Shown();
    Assert::IsTrue(shown.stage == SittingStage::WritingNext);
    Assert::AreEqual(next[3], ShownLine(shown, 3));
    sitting.OnKey(SittingKey::Enter);
    Type(sitting, next);
    Assert::IsTrue(sitting.HasWork());
    sitting.Work();
    event = sitting.NextEvent();
    const auto* made = event ? std::get_if<ScreenCore::SittingNextMade>(&*event) : nullptr;
    Assert::IsNotNull(made);
    const Crypto::Hash256 nextCommitment = made->commitment;
    Assert::IsTrue(nextCommitment != commitment);
    Assert::IsTrue(sitting.Shown().stage == SittingStage::Holding);
    // Asked again, it is the same key, and nothing is shown or typed.
    sitting.MakeNext();
    event = sitting.NextEvent();
    made = event ? std::get_if<ScreenCore::SittingNextMade>(&*event) : nullptr;
    Assert::IsNotNull(made);
    Assert::IsTrue(made->commitment == nextCommitment);
    Assert::IsTrue(sitting.Shown().stage == SittingStage::Holding);

    // One signature.
    Crypto::Hash256 name{};
    name.fill(0x61);
    sitting.Sign(name);
    Assert::IsTrue(sitting.HasWork());
    sitting.Work();
    event = sitting.NextEvent();
    const auto* signedBy = event ? std::get_if<ScreenCore::SittingSigned>(&*event) : nullptr;
    Assert::IsNotNull(signedBy);
    const std::vector<std::uint8_t> record = signedBy->record;
    const auto read = Encoding::ReadSignatureRecord(record);
    Assert::IsTrue(read.has_value());
    Assert::IsTrue(read->subject == name);
    Assert::AreEqual(std::size_t{1}, read->groups.size());
    Assert::IsTrue(read->groups[0].keyGroup == commitment);
    Assert::AreEqual(std::size_t{1}, read->groups[0].signatures.size());
    {
      const Crypto::HashBasedSigningKey same(key);
      std::vector<std::uint8_t> signature(same.SignatureBytes());
      Assert::IsTrue(same.Sign(name, signature));
      Assert::IsTrue(read->groups[0].signatures[0].bytes == signature);
    }
    // The same again needs no key. Anything else is not signed: the key is gone.
    sitting.Sign(name);
    Assert::IsFalse(sitting.HasWork());
    event = sitting.NextEvent();
    signedBy = event ? std::get_if<ScreenCore::SittingSigned>(&*event) : nullptr;
    Assert::IsNotNull(signedBy);
    Assert::IsTrue(signedBy->record == record);
    name.fill(0x62);
    sitting.Sign(name);
    Assert::IsFalse(sitting.HasWork());
    event = sitting.NextEvent();
    signedBy = event ? std::get_if<ScreenCore::SittingSigned>(&*event) : nullptr;
    Assert::IsNotNull(signedBy);
    Assert::IsTrue(signedBy->record.empty());

    // The key is typed again for another switch in the same sitting, and the next key is still the one on paper.
    sitting.Open(commitments);
    Type(sitting, lines);
    sitting.Work();
    event = sitting.NextEvent();
    Assert::IsTrue(event && std::holds_alternative<ScreenCore::SittingOpened>(*event));
    sitting.MakeNext();
    event = sitting.NextEvent();
    made = event ? std::get_if<ScreenCore::SittingNextMade>(&*event) : nullptr;
    Assert::IsNotNull(made);
    Assert::IsTrue(made->commitment == nextCommitment);

    sitting.Forget();
    Assert::IsFalse(sitting.IsUp());
    Assert::IsFalse(sitting.HoldsAnything());
    Assert::IsFalse(sitting.NextEvent().has_value());
  }

  TEST_METHOD(AKeyThatTheIdentityDidNotCommitToOpensNothing)
  {
    Desk desk;
    KeySitting sitting(*desk.port);
    Crypto::Hash256 commitment{};
    commitment.fill(0x11);
    sitting.Open({&commitment, 1});
    Type(sitting, LinesOf(KeyOf(3)));
    Assert::IsTrue(sitting.HasWork());
    sitting.Work();
    Assert::IsFalse(sitting.NextEvent().has_value());
    const ShownSitting shown = sitting.Shown();
    Assert::IsTrue(shown.stage == SittingStage::TypingKey);
    Assert::IsTrue(shown.said == SittingSaid::NotThisKey);
    Assert::AreEqual(std::size_t{0}, shown.linesTaken);
    // Without a key nothing is signed and no next key is made.
    Crypto::Hash256 name{};
    name.fill(0x61);
    sitting.Sign(name);
    Assert::IsFalse(sitting.HasWork());
    auto event = sitting.NextEvent();
    const auto* signedBy = event ? std::get_if<ScreenCore::SittingSigned>(&*event) : nullptr;
    Assert::IsNotNull(signedBy);
    Assert::IsTrue(signedBy->record.empty());
    sitting.MakeNext();
    event = sitting.NextEvent();
    Assert::IsTrue(event && std::holds_alternative<ScreenCore::SittingGivenUp>(*event));
    Assert::IsFalse(sitting.HoldsAnything());
  }

  TEST_METHOD(ALineThatIsWrongIsSaidWithWhatIsWrongAndCanBeTypedAgain)
  {
    Desk desk;
    KeySitting sitting(*desk.port);
    const Crypto::Hash256 none{};
    sitting.Open({&none, 1});
    const Lines lines = LinesOf(KeyOf(4));
    // One wrong sign.
    std::string wrong = lines[0];
    wrong[2] = wrong[2] == '7' ? '8' : '7';
    Type(sitting, wrong);
    Assert::IsTrue(sitting.Shown().said == SittingSaid::Slip);
    Assert::AreEqual(std::size_t{0}, sitting.Shown().linesTaken);
    Assert::AreEqual(wrong, ShownLine(sitting.Shown(), 0));
    for (std::size_t back = 0; back != 10; ++back)
    {
      sitting.OnKey(SittingKey::Back);
    }
    Assert::IsTrue(sitting.Shown().said == SittingSaid::Nothing);
    Assert::AreEqual(wrong.substr(0, 2), ShownLine(sitting.Shown(), 0));
    Type(sitting, lines[0].substr(2));
    Assert::AreEqual(std::size_t{1}, sitting.Shown().linesTaken);
    // The line of another place.
    Type(sitting, lines[5]);
    Assert::IsTrue(sitting.Shown().said == SittingSaid::OtherLine);
    Assert::AreEqual(std::size_t{5}, sitting.Shown().otherLine);
    Assert::AreEqual(std::size_t{1}, sitting.Shown().linesTaken);
    for (std::size_t back = 0; back != 12; ++back)
    {
      sitting.OnKey(SittingKey::Back);
    }
    // Back on an empty line takes the line before away, to be typed anew.
    sitting.OnKey(SittingKey::Back);
    Assert::AreEqual(std::size_t{0}, sitting.Shown().linesTaken);
    // A recovery number is told by its name once all of it is there.
    Crypto::Hash256 identity{};
    identity.fill(0x33);
    Type(sitting, Encoding::WriteNumberText(Encoding::IdentityNumberOf(identity)));
    Assert::IsTrue(sitting.Shown().said == SittingSaid::RecoveryNumber);
    Assert::AreEqual(std::size_t{0}, sitting.Shown().linesTaken);
    Assert::IsFalse(sitting.HasWork());
    // Giving up says so, once, and leaves nothing.
    sitting.OnKey(SittingKey::Escape);
    const auto event = sitting.NextEvent();
    Assert::IsTrue(event && std::holds_alternative<ScreenCore::SittingGivenUp>(*event));
    Assert::IsFalse(sitting.IsUp());
    Type(sitting, lines[0]);
    Assert::IsTrue(sitting.Shown().stage == SittingStage::None);
  }
};

} // namespace Neuron::ScreenCoreTests
