// Fuzz/RuntimeRecordsFuzz/RuntimeRecordsFuzz.cpp
//
// The fuzz target of the readers of what the runtime's service has the object store keep (AGENTS.md §3; ADR-060):
// an activation's record, a kept intent's, and the answer kept with a served intent. They are read back after a crash,
// from a store that another process writes and a disk that may have changed them. The first byte of an input says which
// reader the rest is for: 0 a record, 1 an answer.
//
// What a reader accepts must be written back as the bytes it was read from, and what it refuses must have a reason.
// Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Encoding/EncodingFault.h"
#include "RuntimeServiceCore/RuntimeRecords.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace Neuron::RuntimeRecordsFuzz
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

constexpr std::array<Check, 2> CHECKS{CheckRecord<RuntimeServiceCore::ReadRuntimeRecord, RuntimeServiceCore::WriteRuntimeRecord>,
                                      CheckRecord<RuntimeServiceCore::ReadStoredAnswer, RuntimeServiceCore::WriteStoredAnswer>};

} // namespace
} // namespace Neuron::RuntimeRecordsFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  const std::span<const std::uint8_t> bytes(_data, _size);
  if (!bytes.empty() && bytes[0] < Neuron::RuntimeRecordsFuzz::CHECKS.size())
  {
    Neuron::RuntimeRecordsFuzz::CHECKS[bytes[0]](bytes.subspan(1));
  }
  return 0;
}
