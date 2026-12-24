// Tests/EncodingTests/EveryServiceCallTests.cpp
//
// What holds of every call between the services and of every answer, tried on every sample: one that is cut short, runs
// on, or has another version is refused, and whatever is accepted is written back as the bytes it was read from. And
// what holds of an answer, whichever call it is to.
#include "pch.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using PCode::Outcome;
using Bytes = std::vector<std::uint8_t>;

/// A call or an answer read and written back, or why it was refused.
using RoundTrip = std::expected<Bytes, EncodingFault> (*)(std::span<const std::uint8_t>);

template <auto Read, auto Write> [[nodiscard]] std::expected<Bytes, EncodingFault> ReadAndWrite(std::span<const std::uint8_t> _bytes)
{
  const auto record = Read(_bytes);
  if (!record)
  {
    return std::unexpected(record.error());
  }
  return Write(*record);
}

struct Direction
{
  std::span<const std::string_view> samples;
  RoundTrip roundTrip;
};

const std::array EVERY_DIRECTION{
  Direction{RUNTIME_TO_INSTANCE_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToInstance, Encoding::WriteRuntimeToInstance>},
  Direction{RUNTIME_TO_INSTANCE_ANSWER_SAMPLES,
            ReadAndWrite<Encoding::ReadRuntimeToInstanceAnswer, Encoding::WriteRuntimeToInstanceAnswer>},
  Direction{INSTANCE_TO_RUNTIME_SAMPLES, ReadAndWrite<Encoding::ReadInstanceToRuntime, Encoding::WriteInstanceToRuntime>},
  Direction{INSTANCE_TO_RUNTIME_ANSWER_SAMPLES,
            ReadAndWrite<Encoding::ReadInstanceToRuntimeAnswer, Encoding::WriteInstanceToRuntimeAnswer>},
  Direction{RUNTIME_TO_BROKER_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToBroker, Encoding::WriteRuntimeToBroker>},
  Direction{RUNTIME_TO_BROKER_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToBrokerAnswer, Encoding::WriteRuntimeToBrokerAnswer>},
  Direction{BROKER_TO_RUNTIME_SAMPLES, ReadAndWrite<Encoding::ReadBrokerToRuntime, Encoding::WriteBrokerToRuntime>},
  Direction{BROKER_TO_RUNTIME_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadBrokerToRuntimeAnswer, Encoding::WriteBrokerToRuntimeAnswer>},
  Direction{RUNTIME_TO_STORE_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToStore, Encoding::WriteRuntimeToStore>},
  Direction{RUNTIME_TO_STORE_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToStoreAnswer, Encoding::WriteRuntimeToStoreAnswer>},
  Direction{STORE_TO_RUNTIME_SAMPLES, ReadAndWrite<Encoding::ReadStoreToRuntime, Encoding::WriteStoreToRuntime>},
  Direction{STORE_TO_RUNTIME_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadStoreToRuntimeAnswer, Encoding::WriteStoreToRuntimeAnswer>},
  Direction{RUNTIME_TO_PLACEMENT_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToPlacement, Encoding::WriteRuntimeToPlacement>},
  Direction{RUNTIME_TO_PLACEMENT_ANSWER_SAMPLES,
            ReadAndWrite<Encoding::ReadRuntimeToPlacementAnswer, Encoding::WriteRuntimeToPlacementAnswer>},
  Direction{BROKER_TO_STORE_SAMPLES, ReadAndWrite<Encoding::ReadBrokerToStore, Encoding::WriteBrokerToStore>},
  Direction{BROKER_TO_STORE_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadBrokerToStoreAnswer, Encoding::WriteBrokerToStoreAnswer>},
  Direction{STORE_TO_BROKER_SAMPLES, ReadAndWrite<Encoding::ReadStoreToBroker, Encoding::WriteStoreToBroker>},
  Direction{STORE_TO_BROKER_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadStoreToBrokerAnswer, Encoding::WriteStoreToBrokerAnswer>},
  Direction{BROKER_TO_GATE_SAMPLES, ReadAndWrite<Encoding::ReadBrokerToGate, Encoding::WriteBrokerToGate>},
  Direction{BROKER_TO_GATE_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadBrokerToGateAnswer, Encoding::WriteBrokerToGateAnswer>},
  Direction{GATE_TO_BROKER_SAMPLES, ReadAndWrite<Encoding::ReadGateToBroker, Encoding::WriteGateToBroker>},
  Direction{GATE_TO_BROKER_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadGateToBrokerAnswer, Encoding::WriteGateToBrokerAnswer>},
  Direction{RUNTIME_TO_SCREEN_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToScreen, Encoding::WriteRuntimeToScreen>},
  Direction{RUNTIME_TO_SCREEN_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadRuntimeToScreenAnswer, Encoding::WriteRuntimeToScreenAnswer>},
  Direction{SCREEN_TO_RUNTIME_SAMPLES, ReadAndWrite<Encoding::ReadScreenToRuntime, Encoding::WriteScreenToRuntime>},
  Direction{SCREEN_TO_RUNTIME_ANSWER_SAMPLES, ReadAndWrite<Encoding::ReadScreenToRuntimeAnswer, Encoding::WriteScreenToRuntimeAnswer>},
};

/// Tries something on every sample there is.
template <class Fn> void ForEverySample(const Fn& _check)
{
  for (const Direction& direction : EVERY_DIRECTION)
  {
    for (const std::string_view hex : direction.samples)
    {
      _check(BytesOf(hex), direction.roundTrip);
    }
  }
}

/// Whether an enumeration has a name for a number, read from how the compiler writes the function's own signature: a
/// number without a name is written as a cast. So a detail that is added later is held to the rule without a list here.
template <auto Value> [[nodiscard]] constexpr bool IsNamed() noexcept
{
#ifdef _MSC_VER
  return std::string_view{__FUNCSIG__}.contains("Detail::");
#else
  return std::string_view{__PRETTY_FUNCTION__}.contains("Detail::");
#endif
}

/// How many of so many numbers, from the first on, an enumeration names.
template <class Numbers, std::uint32_t First, std::uint32_t Count> [[nodiscard]] constexpr std::size_t NamedAmong() noexcept
{
  return []<std::uint32_t... Offset>(std::integer_sequence<std::uint32_t, Offset...>)
  {
    const std::array<bool, Count> named{IsNamed<static_cast<Numbers>(First + Offset)>()...};
    return static_cast<std::size_t>(std::ranges::count(named, true));
  }(std::make_integer_sequence<std::uint32_t, Count>{});
}

} // namespace

TEST_CLASS(EveryServiceCallTests)
{
public:
  TEST_METHOD(ACallCutShortIsRefusedAtEveryPlace)
  {
    ForEverySample(
      [](const Bytes& _bytes, RoundTrip _roundTrip)
      {
        for (std::size_t length = 0; length < _bytes.size(); ++length)
        {
          // A copy, so that AddressSanitizer sees a read past the end.
          const Bytes cut(_bytes.begin(), _bytes.begin() + static_cast<std::ptrdiff_t>(length));
          RequireFault(EncodingFault::Truncated, _roundTrip(cut));
        }
      });
  }

  TEST_METHOD(ACallThatRunsOnIsRefused)
  {
    ForEverySample(
      [](Bytes _bytes, RoundTrip _roundTrip)
      {
        _bytes.push_back(0);
        RequireFault(EncodingFault::TrailingBytes, _roundTrip(_bytes));
      });
  }

  TEST_METHOD(AnotherVersionIsUnsupportedWhateverFollows)
  {
    ForEverySample(
      [](Bytes _bytes, RoundTrip _roundTrip)
      {
        _bytes[0] = 2;
        RequireFault(EncodingFault::UnsupportedVersion, _roundTrip(_bytes));
        RequireFault(EncodingFault::UnsupportedVersion, _roundTrip(Bytes{0, 0}));
      });
  }

  TEST_METHOD(WhatIsAcceptedHasOneSpelling)
  {
    ForEverySample(
      [](const Bytes& _bytes, RoundTrip _roundTrip)
      {
        for (std::size_t index = 0; index < _bytes.size(); ++index)
        {
          for (const std::uint8_t flipped : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}})
          {
            Bytes changed = _bytes;
            changed[index] = static_cast<std::uint8_t>(changed[index] ^ flipped);
            const auto written = _roundTrip(changed);
            Assert::IsTrue(!written || *written == changed, L"a changed call was accepted and written back differently");
          }
        }
      });
  }

  TEST_METHOD(ACallOutsideTheListIsRefused)
  {
    ForEverySample(
      [](const Bytes& _bytes, RoundTrip _roundTrip)
      {
        // The version, and then a number: which call it is, or an answer's outcome.
        for (const std::uint8_t number : {std::uint8_t{0}, std::uint8_t{0xFF}})
        {
          Bytes changed = _bytes;
          changed[2] = number;
          RequireFault(EncodingFault::UnknownNumber, _roundTrip(changed));
        }
      });
  }

  TEST_METHOD(MoreThanARecordHoldsIsNotRead)
  {
    const Bytes tooMany(Encoding::SERVICE_RECORD_BYTES_MAX + 1, 0);
    for (const Direction& direction : EVERY_DIRECTION)
    {
      RequireFault(EncodingFault::TooLarge, direction.roundTrip(tooMany));
    }
  }

  TEST_METHOD(AnAnswerWhoseEffectIsDoneHasResults)
  {
    for (std::uint32_t number = PCode::OUTCOME_FIRST; number <= PCode::OUTCOME_LAST; ++number)
    {
      const auto outcome = static_cast<Outcome>(number);
      const auto answer = NotDone<Encoding::RuntimeToStoreAnswer>(outcome, 0);
      const bool isAllowed = PCode::EffectOf(outcome) != PCode::Effect::Done;
      Assert::AreEqual(isAllowed, Encoding::WriteRuntimeToStoreAnswer(answer).has_value());
    }
  }

  TEST_METHOD(AnOutcomeOutsideTheListIsNotCutDownToOne)
  {
    for (const std::uint32_t number : {0u, PCode::OUTCOME_LAST + 1u, 0x100u + PCode::OUTCOME_FIRST})
    {
      const auto answer = NotDone<Encoding::RuntimeToStoreAnswer>(static_cast<Outcome>(number), 0);
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToStoreAnswer(answer));
    }
  }

  TEST_METHOD(AnAnswerIsToTheCallThatWasMade)
  {
    const Encoding::RuntimeToStore request = Encoding::ReadObject{.object = Name(0x68)};
    Encoding::RuntimeToStoreAnswer answer = Done<Encoding::RuntimeToStoreAnswer>(Encoding::ObjectRead{});
    Assert::IsTrue(Encoding::AnswersRequest(answer, request));
    answer.results = Encoding::ChunkKept{};
    Assert::IsFalse(Encoding::AnswersRequest(answer, request));
    answer.results.reset();
    Assert::IsTrue(Encoding::AnswersRequest(answer, request));
  }

  // From 256 up a number is an interface's own, and an app or a machine that is not yours can say it (ADR-009, ADR-111).
  TEST_METHOD(EveryServiceDetailIsInTheServicesBlock)
  {
    using Encoding::SERVICE_DETAIL_FIRST;
    using Encoding::ServiceDetail;
    using PCode::DETAIL_FIRST_OF_AN_INTERFACE;
    constexpr std::uint32_t IN_BLOCK = DETAIL_FIRST_OF_AN_INTERFACE - SERVICE_DETAIL_FIRST;
    static_assert(IsNamed<ServiceDetail::NotHere>() && !IsNamed<static_cast<ServiceDetail>(1)>(), "names can be told from numbers");
    static_assert(NamedAmong<ServiceDetail, SERVICE_DETAIL_FIRST, IN_BLOCK>() > 40, "and the block holds what there is");

    Assert::AreEqual<std::size_t>(1, NamedAmong<ServiceDetail, 0, SERVICE_DETAIL_FIRST>(), L"None alone is below it");
    Assert::AreEqual<std::size_t>(0, NamedAmong<ServiceDetail, DETAIL_FIRST_OF_AN_INTERFACE, 512>(), L"and nothing is above it");
    Assert::AreEqual<std::size_t>(0, NamedAmong<PCode::Detail, SERVICE_DETAIL_FIRST, IN_BLOCK>(), L"what an app is told is not in it");
  }
};

} // namespace Neuron::EncodingTests
