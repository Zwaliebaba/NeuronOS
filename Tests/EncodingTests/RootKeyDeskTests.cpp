// Tests/EncodingTests/RootKeyDeskTests.cpp
//
// What the person asks of their root keys on security keys, how it goes, and what a device keeps of the credentials
// (ADR-146): each has the bytes that Build/EncodingSamples.py writes, and what contradicts itself is refused.
#include "pch.h"
#include "Encoding/RootKeyDesk.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::RootKeyProgress;
using Encoding::RootKeyStage;
using Encoding::RootKeyTrouble;
using Bytes = std::vector<std::uint8_t>;

constexpr std::uint64_t NUMBER = 0x77;

[[nodiscard]] Crypto::Hash256 NameOfOne()
{
  return *Encoding::NameOf(RootOne());
}

[[nodiscard]] Encoding::KeptCredential Credential(std::uint8_t _fill)
{
  return {.id = Bytes(16, _fill), .publicKey = Bytes(97, static_cast<std::uint8_t>(_fill + 1))};
}

void RequireRefused(const RootKeyProgress& _progress)
{
  const auto written = Encoding::WriteRootKeyResult(_progress);
  Assert::IsTrue(!written && written.error() == EncodingFault::Contradiction);
}

} // namespace

TEST_CLASS(RootKeyDeskTests)
{
public:
  TEST_METHOD(EachRequestHasItsSamplesBytes)
  {
    const auto require = [](std::string_view _hex, const Encoding::RootKeyRequest& _value)
    { RequireSample(_hex, _value, Encoding::WriteRootKeyRequest, Encoding::ReadRootKeyRequest); };
    require(SAMPLE_ASK_MAKE_ROOT_KEY, Encoding::AskMakeRootKey{.number = NUMBER, .isUnsureAllowed = true});
    require(SAMPLE_ASK_SIGN_WITH_ROOT_KEY,
            Encoding::AskSignWithRootKey{
              .number = NUMBER, .rootKey = NameOfOne(), .kind = Encoding::RootKeySigns::BackupPermit, .record = {0x58, 0x59}});
    require(SAMPLE_ASK_GO_ON_WITH_ROOT_KEY, Encoding::AskGoOnWithRootKey{.number = NUMBER});
    require(SAMPLE_ASK_GIVE_UP_ROOT_KEY, Encoding::AskGiveUpRootKey{.number = NUMBER});
    require(SAMPLE_ASK_ROOT_KEY_PROGRESS, Encoding::AskRootKeyProgress{.number = NUMBER});
    require(SAMPLE_ASK_ROOT_KEYS_HERE, Encoding::AskRootKeysHere{});
  }

  TEST_METHOD(EachResultHasItsSamplesBytes)
  {
    const auto require = [](std::string_view _hex, const Encoding::RootKeyResult& _value)
    { RequireSample(_hex, _value, Encoding::WriteRootKeyResult, Encoding::ReadRootKeyResult); };
    require(SAMPLE_ROOT_KEY_TOUCH,
            RootKeyProgress{.number = NUMBER, .stage = RootKeyStage::Touch, .rootKey = NameOfOne(), .step = 1, .stepCount = 7});
    require(SAMPLE_ROOT_KEY_SWAP, RootKeyProgress{.number = NUMBER, .stage = RootKeyStage::SwapKeys, .step = 2, .stepCount = 7});
    require(SAMPLE_ROOT_KEY_MADE, RootKeyProgress{.number = NUMBER, .stage = RootKeyStage::Done, .made = RootOne()});
    require(SAMPLE_ROOT_KEY_SIGNED, RootKeyProgress{.number = NUMBER, .stage = RootKeyStage::Done, .signatures = {0x5A, 0x5B}});
    require(SAMPLE_ROOT_KEY_NOT_MADE,
            RootKeyProgress{.number = NUMBER, .stage = RootKeyStage::Failed, .trouble = RootKeyTrouble::KeyFull, .mayLeaveEntry = true});
    require(SAMPLE_ROOT_KEYS_ARE_HERE, Encoding::RootKeysHere{.rootKeys = {Name(0x31), Name(0x32)}});
  }

  TEST_METHOD(TheBookHasItsSamplesBytes)
  {
    const Encoding::RootKeyBook two{
      .keys = {{.signing = Credential(0x41), .recovery = Credential(0x43), .unlocking = Credential(0x45)}, {.signing = Credential(0x47)}}};
    RequireSample(SAMPLE_BOOK_OF_TWO_ROOT_KEYS, two, Encoding::WriteRootKeyBook, Encoding::ReadRootKeyBook);
    RequireSample(SAMPLE_BOOK_OF_NO_ROOT_KEY, Encoding::RootKeyBook{}, Encoding::WriteRootKeyBook, Encoding::ReadRootKeyBook);

    // No credential is without an ID or with half a key.
    Assert::IsFalse(Encoding::WriteRootKeyBook({.keys = {{.signing = {.id = {}, .publicKey = Bytes(97, 1)}}}}).has_value());
    Assert::IsFalse(Encoding::WriteRootKeyBook({.keys = {{.signing = {.id = {1}, .publicKey = Bytes(96, 1)}}}}).has_value());
    // A full book of the largest credentials has room.
    const Encoding::KeptCredential large{.id = Bytes(255, 1), .publicKey = Bytes(97, 2)};
    Encoding::RootKeyBook full{.keys = std::vector<Encoding::KeptRootKey>(Encoding::ROOT_KEY_BOOK_KEYS_MAX,
                                                                          {.signing = large, .recovery = large, .unlocking = large})};
    Assert::IsTrue(Encoding::WriteRootKeyBook(full).has_value());
    full.keys.push_back(full.keys.front());
    Assert::IsFalse(Encoding::WriteRootKeyBook(full).has_value());
  }

  TEST_METHOD(ProgressThatContradictsItselfIsRefused)
  {
    RequireRefused({.number = 0});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Touch});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Touch, .step = 3, .stepCount = 2});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::SwapKeys, .rootKey = NameOfOne(), .step = 1, .stepCount = 7});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Failed});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Nothing, .trouble = RootKeyTrouble::Refused});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Nothing, .mayLeaveEntry = true});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::SwapKeys, .step = 1, .stepCount = 7, .mayLeaveEntry = true});
    RequireRefused(
      {.number = NUMBER, .stage = RootKeyStage::Touch, .rootKey = NameOfOne(), .step = 1, .stepCount = 7, .mayLeaveEntry = true});
    Assert::IsTrue(Encoding::WriteRootKeyResult(
                     RootKeyProgress{.number = NUMBER, .stage = RootKeyStage::Touch, .step = 2, .stepCount = 7, .mayLeaveEntry = true})
                     .has_value());
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Done});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Done, .made = RootOne(), .signatures = {1}});
    RequireRefused({.number = NUMBER, .stage = RootKeyStage::Failed, .trouble = RootKeyTrouble::Refused, .signatures = {1}});
  }
};

} // namespace Neuron::EncodingTests
