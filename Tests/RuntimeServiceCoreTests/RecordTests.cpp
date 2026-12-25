// Tests/RuntimeServiceCoreTests/RecordTests.cpp
//
// The runtime's own stored records (RuntimeServiceCore/RuntimeRecords.h): what is written is read back, a record that
// was cut or changed is refused or reads as what its bytes say, and the bytes are the ones Build/RunFuzz.py gives
// Fuzz/RuntimeRecordsFuzz as seeds. A change to the layout fails here first, and is a new RUNTIME_RECORD_VERSION.
#include "pch.h"

#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Tests/RuntimeServiceCoreTests/World.h"

#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

using RuntimeServiceCore::ActivationRecord;
using RuntimeServiceCore::KeptIntentRecord;
using RuntimeServiceCore::RuntimeRecord;
using RuntimeServiceCore::StoredAnswer;

[[nodiscard]] StoredAnswer SampleAnswer() noexcept
{
  return {.outcome = PCode::Outcome::Done, .detail = 0, .isWorkOwed = true, .values = {1, 2, 3}};
}

[[nodiscard]] ActivationRecord SampleActivation() noexcept
{
  return {.intent = NameOf(10, 1),
          .fingerprint = NameOf(11, 1),
          .startChangeCount = 3,
          .startHeads = {NameOf(12, 1), NameOf(12, 2)},
          .sent = {{.callNumber = 0,
                    .fingerprint = NameOf(13, 1),
                    .receiver = CENTRAL,
                    .endsAtNanoseconds = 1'800'000'000'000'000'000,
                    .told = std::nullopt},
                   {.callNumber = 2,
                    .fingerprint = NameOf(13, 2),
                    .receiver = std::nullopt,
                    .endsAtNanoseconds = 0,
                    .told = RuntimeServiceCore::NothingHappened{.outcome = PCode::Outcome::Busy, .detail = 14}}},
          .answer = SampleAnswer(),
          .endsAtNanoseconds = 1'800'000'000'000'000'000};
}

[[nodiscard]] KeptIntentRecord SampleKept() noexcept
{
  return {
    .object = NameOf(2, 1),
    .intent = NameOf(10, 2),
    .token = 7,
    .attemptNanoseconds = 2'000'000'000,
    .capability = {.object = NameOf(2, 2), .delegation = Encoding::Delegation{.token = NameOf(9, 1), .hostingDecision = NameOf(9, 2)}},
    .interfaceHash = LEDGER_INTERFACE,
    .operation = 1,
    .values = {5, 0, 0, 0, 0, 0, 0, 0},
    .receiver = CENTRAL,
    .wasSent = true,
    .endsAtNanoseconds = 1'800'000'000'000'000'000,
    .state = RuntimeServiceCore::KeptState::Resolved,
    .outcome = PCode::Outcome::NeedsChecking,
    .detail = 14};
}

[[nodiscard]] std::string HexOf(std::span<const std::uint8_t> _bytes)
{
  std::string hex;
  for (const std::uint8_t byte : _bytes)
  {
    hex += "0123456789abcdef"[byte >> 4u];
    hex += "0123456789abcdef"[byte & 15u];
  }
  return hex;
}

// As Build/RunFuzz.py holds them, without the first byte that says which reader a seed is for.
constexpr std::string_view ACTIVATION_HEX =
  "0100010a010000000000000000000000000000000000000000000000000000000000010b0100000000000000000000000000"
  "00000000000000000000000000000000010300000000000000020000000c0100000000000000000000000000000000000000"
  "00000000000000000000010c0200000000000000000000000000000000000000000000000000000000000102000000000000"
  "00000000000d0100000000000000000000000000000000000000000000000000000000000101010200000000000000000000"
  "00000000000000000000000000000000000000010000b49376e2fa180002000000000000000d020000000000000000000000"
  "0000000000000000000000000000000000000100000000000000000001080e0000000101000000000103000000010203"
  "0000b49376e2fa18";
constexpr std::string_view KEPT_HEX = "01000202010000000000000000000000000000000000000000000000000000000000010a0200000000000000000000000000"
                                      "0000000000000000000000000000000001070000000000000000943577000000000202000000000000000000000000000000"
                                      "0000000000000000000000000000010109010000000000000000000000000000000000000000000000000000000000010109"
                                      "0200000000000000000000000000000000000000000000000000000000000103020000000000000000000000000000000000"
                                      "0000000000000000000000000101000000080000000500000000000000010102000000000000000000000000000000000000"
                                      "000000000000000000000001010000b49376e2fa18020e0e000000";
constexpr std::string_view ANSWER_HEX = "010001000000000103000000010203";

} // namespace

TEST_CLASS(RecordTests)
{
public:
  TEST_METHOD(WhatIsWrittenIsReadBack)
  {
    ActivationRecord justStarted = SampleActivation();
    justStarted.sent.clear();
    justStarted.answer.reset();
    KeptIntentRecord notSent = SampleKept();
    notSent.receiver.reset();
    notSent.wasSent = false;
    notSent.endsAtNanoseconds = 0;
    notSent.state = RuntimeServiceCore::KeptState::Pending;
    for (const RuntimeRecord& record :
         {RuntimeRecord{SampleActivation()}, RuntimeRecord{SampleKept()}, RuntimeRecord{justStarted}, RuntimeRecord{notSent}})
    {
      const auto written = RuntimeServiceCore::WriteRuntimeRecord(record);
      Assert::IsTrue(written.has_value(), L"a record is written");
      const auto read = RuntimeServiceCore::ReadRuntimeRecord(*written);
      Assert::IsTrue(read.has_value() && *read == record, L"and read back as it was");
    }
    const auto answer = RuntimeServiceCore::WriteStoredAnswer(SampleAnswer());
    Assert::IsTrue(answer.has_value(), L"an answer is written");
    const auto read = RuntimeServiceCore::ReadStoredAnswer(*answer);
    Assert::IsTrue(read.has_value() && *read == SampleAnswer(), L"and read back as it was");
  }

  TEST_METHOD(TheBytesAreTheSeedsOfTheFuzzTarget)
  {
    Assert::IsTrue(HexOf(RuntimeServiceCore::WriteRuntimeRecord(SampleActivation()).value_or(std::vector<std::uint8_t>{})) ==
                     ACTIVATION_HEX,
                   L"an activation's record has the bytes it always had");
    Assert::IsTrue(HexOf(RuntimeServiceCore::WriteRuntimeRecord(SampleKept()).value_or(std::vector<std::uint8_t>{})) == KEPT_HEX,
                   L"a kept intent's record has the bytes it always had");
    Assert::IsTrue(HexOf(RuntimeServiceCore::WriteStoredAnswer(SampleAnswer()).value_or(std::vector<std::uint8_t>{})) == ANSWER_HEX,
                   L"a stored answer has the bytes it always had");
  }

  TEST_METHOD(ARecordThatWasCutIsRefused)
  {
    for (const RuntimeRecord& record : {RuntimeRecord{SampleActivation()}, RuntimeRecord{SampleKept()}})
    {
      const auto written = RuntimeServiceCore::WriteRuntimeRecord(record);
      Assert::IsTrue(written.has_value(), L"a record is written");
      for (std::size_t size = 0; size < written->size(); ++size)
      {
        Assert::IsFalse(RuntimeServiceCore::ReadRuntimeRecord(std::span(*written).first(size)).has_value(), L"a cut record is refused");
      }
      std::vector<std::uint8_t> longer = *written;
      longer.push_back(0);
      Assert::IsFalse(RuntimeServiceCore::ReadRuntimeRecord(longer).has_value(), L"and so is one with a byte too many");
    }
  }

  TEST_METHOD(AChangedByteIsRefusedOrReadAsWritten)
  {
    for (const RuntimeRecord& record : {RuntimeRecord{SampleActivation()}, RuntimeRecord{SampleKept()}})
    {
      const auto written = RuntimeServiceCore::WriteRuntimeRecord(record);
      Assert::IsTrue(written.has_value(), L"a record is written");
      for (std::size_t index = 0; index < written->size(); ++index)
      {
        for (const std::uint8_t flip : {std::uint8_t{1}, std::uint8_t{0x80}, std::uint8_t{0xff}})
        {
          std::vector<std::uint8_t> changed = *written;
          changed[index] ^= flip;
          const auto read = RuntimeServiceCore::ReadRuntimeRecord(changed);
          if (read)
          {
            // One reading for each record: what is accepted is written back as the same bytes.
            const auto again = RuntimeServiceCore::WriteRuntimeRecord(*read);
            Assert::IsTrue(again.has_value() && *again == changed, L"an accepted record has one way to be written");
          }
        }
      }
    }
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
