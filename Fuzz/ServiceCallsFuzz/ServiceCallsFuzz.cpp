// Fuzz/ServiceCallsFuzz/ServiceCallsFuzz.cpp
//
// The fuzz target of every reader of a call between the services (AGENTS.md §3; ADR-111). An end reads what a process
// sent that may have been taken over, the network gate's and an instance's above all. The first byte of an input says
// which reader the rest is for: twice the direction's place in DIRECTIONS in Build/ServiceCallSamples.py, which makes
// the seeds, and one more for the answer.
//
// What a reader accepts must be written back as the bytes it was read from, and what it refuses must have a reason.
// Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/RuntimeStoreCalls.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace Neuron::ServiceCallsFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

template <auto Read, auto Write> void CheckRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto record = Read(_bytes);
  if (!record)
  {
    Require(record.error() != Encoding::EncodingFault::None);
    return;
  }
  const auto written = Write(*record);
  Require(written.has_value() && std::ranges::equal(*written, _bytes));
}

using Check = void (*)(std::span<const std::uint8_t>) noexcept;

constexpr std::array<Check, 26> CHECKS{CheckRecord<Encoding::ReadRuntimeToInstance, Encoding::WriteRuntimeToInstance>,
                                       CheckRecord<Encoding::ReadRuntimeToInstanceAnswer, Encoding::WriteRuntimeToInstanceAnswer>,
                                       CheckRecord<Encoding::ReadInstanceToRuntime, Encoding::WriteInstanceToRuntime>,
                                       CheckRecord<Encoding::ReadInstanceToRuntimeAnswer, Encoding::WriteInstanceToRuntimeAnswer>,
                                       CheckRecord<Encoding::ReadRuntimeToBroker, Encoding::WriteRuntimeToBroker>,
                                       CheckRecord<Encoding::ReadRuntimeToBrokerAnswer, Encoding::WriteRuntimeToBrokerAnswer>,
                                       CheckRecord<Encoding::ReadBrokerToRuntime, Encoding::WriteBrokerToRuntime>,
                                       CheckRecord<Encoding::ReadBrokerToRuntimeAnswer, Encoding::WriteBrokerToRuntimeAnswer>,
                                       CheckRecord<Encoding::ReadRuntimeToStore, Encoding::WriteRuntimeToStore>,
                                       CheckRecord<Encoding::ReadRuntimeToStoreAnswer, Encoding::WriteRuntimeToStoreAnswer>,
                                       CheckRecord<Encoding::ReadStoreToRuntime, Encoding::WriteStoreToRuntime>,
                                       CheckRecord<Encoding::ReadStoreToRuntimeAnswer, Encoding::WriteStoreToRuntimeAnswer>,
                                       CheckRecord<Encoding::ReadRuntimeToPlacement, Encoding::WriteRuntimeToPlacement>,
                                       CheckRecord<Encoding::ReadRuntimeToPlacementAnswer, Encoding::WriteRuntimeToPlacementAnswer>,
                                       CheckRecord<Encoding::ReadBrokerToStore, Encoding::WriteBrokerToStore>,
                                       CheckRecord<Encoding::ReadBrokerToStoreAnswer, Encoding::WriteBrokerToStoreAnswer>,
                                       CheckRecord<Encoding::ReadStoreToBroker, Encoding::WriteStoreToBroker>,
                                       CheckRecord<Encoding::ReadStoreToBrokerAnswer, Encoding::WriteStoreToBrokerAnswer>,
                                       CheckRecord<Encoding::ReadBrokerToGate, Encoding::WriteBrokerToGate>,
                                       CheckRecord<Encoding::ReadBrokerToGateAnswer, Encoding::WriteBrokerToGateAnswer>,
                                       CheckRecord<Encoding::ReadGateToBroker, Encoding::WriteGateToBroker>,
                                       CheckRecord<Encoding::ReadGateToBrokerAnswer, Encoding::WriteGateToBrokerAnswer>,
                                       CheckRecord<Encoding::ReadRuntimeToScreen, Encoding::WriteRuntimeToScreen>,
                                       CheckRecord<Encoding::ReadRuntimeToScreenAnswer, Encoding::WriteRuntimeToScreenAnswer>,
                                       CheckRecord<Encoding::ReadScreenToRuntime, Encoding::WriteScreenToRuntime>,
                                       CheckRecord<Encoding::ReadScreenToRuntimeAnswer, Encoding::WriteScreenToRuntimeAnswer>};

} // namespace
} // namespace Neuron::ServiceCallsFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  const std::span<const std::uint8_t> bytes(_data, _size);
  if (!bytes.empty() && bytes[0] < Neuron::ServiceCallsFuzz::CHECKS.size())
  {
    Neuron::ServiceCallsFuzz::CHECKS[bytes[0]](bytes.subspan(1));
  }
  return 0;
}
