// Tests/EncodingTests/RecoveryNumbersTests.cpp
//
// What a person writes down for the day every device is lost (ADR-131): that each number is of what it says and of
// nothing else, that it reads back as it was written, and that a slip of the pen is caught.
#include "pch.h"
#include "Encoding/RecoveryNumbers.h"
#include "Crypto/HashKind.h"
#include "Encoding/BackupDesk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::IdentityNumber;
using Encoding::NodeNumber;

[[nodiscard]] Crypto::Hash256 Name(std::uint8_t _fill)
{
  Crypto::Hash256 name{};
  name.fill(_fill);
  return name;
}

constexpr std::string_view SIGNS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

} // namespace

TEST_CLASS(RecoveryNumbersTests)
{
public:
  TEST_METHOD(ANumberIsTheFrontOfAHashOfItsOwnKind)
  {
    const Crypto::Hash256 name = Name(0x61);
    const Crypto::Hash256 ofIdentity = Crypto::HashOf(Crypto::HashKind::IdentityNumber, name);
    const Crypto::Hash256 ofNode = Crypto::HashOf(Crypto::HashKind::NodeNumber, name);
    const IdentityNumber identity = Encoding::IdentityNumberOf(name);
    const NodeNumber node = Encoding::NodeNumberOf(name);
    Assert::IsTrue(std::equal(identity.bytes.begin(), identity.bytes.end(), ofIdentity.begin()));
    Assert::IsTrue(std::equal(node.bytes.begin(), node.bytes.end() - 1, ofNode.begin()));
    Assert::AreEqual(static_cast<int>(std::uint32_t{ofNode[Encoding::NODE_NUMBER_BYTES - 1]} & 0xFEU), static_cast<int>(node.bytes.back()));
    // One name under the two kinds gives two numbers that share no front.
    Assert::IsFalse(std::equal(node.bytes.begin(), node.bytes.end() - 1, identity.bytes.begin()));
    Assert::IsTrue(Encoding::IdentityNumberOf(Name(0x62)) != identity);
  }

  TEST_METHOD(TheProofIsOfTheNumberTheNodeAndTheMachineThatAsks)
  {
    const IdentityNumber number = Encoding::IdentityNumberOf(Name(1));
    const Crypto::Hash256 proof = Encoding::RecoveryProofOf(number, Name(2), Name(3));
    Assert::IsTrue(proof != Encoding::RecoveryProofOf(Encoding::IdentityNumberOf(Name(4)), Name(2), Name(3)));
    Assert::IsTrue(proof != Encoding::RecoveryProofOf(number, Name(3), Name(2)));
    Assert::IsTrue(proof != Encoding::RecoveryProofOf(number, Name(2), Name(4)));
    Assert::IsTrue(proof != Encoding::RecoveryProofOf(number, Name(4), Name(3)));
    // It is a hash of its own kind over the three, in that order.
    std::vector<std::uint8_t> bytes(number.bytes.begin(), number.bytes.end());
    bytes.insert(bytes.end(), 32, std::uint8_t{2});
    bytes.insert(bytes.end(), 32, std::uint8_t{3});
    Assert::IsTrue(proof == Crypto::HashOf(Crypto::HashKind::RecoveryProof, bytes));
  }

  TEST_METHOD(ANumberReadsBackAsItWasWritten)
  {
    for (std::uint8_t fill = 0; fill != 64; ++fill)
    {
      const IdentityNumber identity = Encoding::IdentityNumberOf(Name(fill));
      const NodeNumber node = Encoding::NodeNumberOf(Name(fill));
      const std::string identityText = Encoding::WriteNumberText(identity);
      const std::string nodeText = Encoding::WriteNumberText(node);
      // Five groups of five and four groups of five, with a space between.
      Assert::AreEqual(std::size_t{29}, identityText.size());
      Assert::AreEqual(std::size_t{23}, nodeText.size());
      Assert::AreEqual(std::ptrdiff_t{4}, std::ranges::count(identityText, ' '));
      Assert::IsTrue(Encoding::ReadIdentityNumberText(identityText) == identity);
      Assert::IsTrue(Encoding::ReadNodeNumberText(nodeText) == node);
      // One is not read as the other.
      Assert::IsFalse(Encoding::ReadIdentityNumberText(nodeText).has_value());
      Assert::IsFalse(Encoding::ReadNodeNumberText(identityText).has_value());
    }
    // All bits zero and all bits one.
    IdentityNumber ones;
    ones.bytes.fill(0xFF);
    Assert::IsTrue(Encoding::ReadIdentityNumberText(Encoding::WriteNumberText(ones)) == ones);
    Assert::IsTrue(Encoding::ReadIdentityNumberText(Encoding::WriteNumberText(IdentityNumber{})) == IdentityNumber{});
    Assert::AreEqual(std::string("00000 00000 00000 00000"), Encoding::WriteNumberText(NodeNumber{}));
  }

  TEST_METHOD(ItIsReadAsAPersonTypesIt)
  {
    const NodeNumber node = Encoding::NodeNumberOf(Name(7));
    std::string text = Encoding::WriteNumberText(node);
    // Small letters, dashes or nothing between the groups, and the letters that look like a digit.
    std::string typed;
    for (const char sign : text)
    {
      if (sign == ' ')
      {
        typed.push_back('-');
      }
      else if (sign == '0')
      {
        typed.push_back('o');
      }
      else if (sign == '1')
      {
        typed.push_back(typed.size() % 2 == 0 ? 'l' : 'I');
      }
      else
      {
        typed.push_back(sign >= 'A' && sign <= 'Z' ? static_cast<char>(sign - 'A' + 'a') : sign);
      }
    }
    Assert::IsTrue(Encoding::ReadNodeNumberText(typed) == node);
    std::erase(typed, '-');
    Assert::IsTrue(Encoding::ReadNodeNumberText(typed) == node);
    // Not a sign of it, too few, too many, and far too long.
    Assert::IsFalse(Encoding::ReadNodeNumberText(text + "0").has_value());
    Assert::IsFalse(Encoding::ReadNodeNumberText(std::string_view(text).substr(0, text.size() - 1)).has_value());
    Assert::IsFalse(Encoding::ReadNodeNumberText("").has_value());
    text[3] = 'U';
    Assert::IsFalse(Encoding::ReadNodeNumberText(text).has_value());
    text[3] = '!';
    Assert::IsFalse(Encoding::ReadNodeNumberText(text).has_value());
    Assert::IsFalse(Encoding::ReadNodeNumberText(std::string(Encoding::NUMBER_TEXT_BYTES_MAX + 1, ' ')).has_value());
  }

  TEST_METHOD(OneWrongSignAndTwoNeighborsThatChangedPlacesAreAlwaysCaught)
  {
    for (std::uint8_t fill = 0; fill != 8; ++fill)
    {
      std::string text = Encoding::WriteNumberText(Encoding::IdentityNumberOf(Name(fill)));
      std::erase(text, ' ');
      Assert::AreEqual(Encoding::IDENTITY_NUMBER_SIGNS, text.size());
      // Every sign, the last among them, changed to every other sign.
      for (std::size_t at = 0; at != text.size(); ++at)
      {
        for (const char sign : SIGNS)
        {
          std::string slipped = text;
          slipped[at] = sign;
          Assert::AreEqual(sign == text[at], Encoding::ReadIdentityNumberText(slipped).has_value());
        }
      }
      // Every two neighbors that differ, the other way round.
      for (std::size_t at = 0; at + 1 != text.size(); ++at)
      {
        std::string turned = text;
        std::swap(turned[at], turned[at + 1]);
        Assert::AreEqual(text[at] == text[at + 1], Encoding::ReadIdentityNumberText(turned).has_value());
      }
    }
  }

  TEST_METHOD(ANodeNumberOfMoreThanItsBitsIsNoRequest)
  {
    Encoding::AskBeginRecovery asked{.identity = Encoding::IdentityNumberOf(Name(1)),
                                     .backup = {.address = {.ipv6 = {}, .portNumber = 4100}, .number = Encoding::NodeNumberOf(Name(2))},
                                     .checkpoint = std::nullopt};
    const auto written = Encoding::WriteBackupRequest(asked);
    Assert::IsTrue(written.has_value());
    const auto read = Encoding::ReadBackupRequest(*written);
    Assert::IsTrue(read.has_value() && std::get<Encoding::AskBeginRecovery>(*read) == asked);
    asked.backup.number.bytes.back() |= 1U;
    Assert::IsFalse(Encoding::WriteBackupRequest(asked).has_value());
    std::vector<std::uint8_t> bytes = *written;
    bytes.back() |= 1U; // no checkpoint follows, so the number's last byte is the one before the flag for it
    bytes[bytes.size() - 2] |= 1U;
    Assert::IsFalse(Encoding::ReadBackupRequest(bytes).has_value());
  }
};

} // namespace Neuron::EncodingTests
