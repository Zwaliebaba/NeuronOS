// Fuzz/SyncFuzz/SyncFuzz.cpp
//
// The fuzz target of the two readers of what object stores say to each other (AGENTS.md §3; ADR-062). Both read bytes
// that another machine made: a question, which the store answers from what it holds, and an answer, which a round
// keeps things from. The first byte of an input says which reader the rest is for: 0 for a question, 1 for an answer,
// as Build/SyncSamples.py writes the seeds.
//
// What a reader accepts must be written back as the bytes it was read from, and what it refuses must have a reason.
// The links of a stretch that was read can be worked out, one for each item. Anything else stops the process, and
// libFuzzer keeps the input that did it.
#include "pch.h"
#include "Encoding/EncodingFault.h"
#include "Sync/SyncMessage.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <variant>

namespace Neuron::SyncFuzz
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

void CheckRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto request = Sync::ReadSyncRequest(_bytes);
  if (!request)
  {
    Require(request.error() != Encoding::EncodingFault::None);
    return;
  }
  const auto written = Sync::WriteSyncRequest(*request);
  Require(written.has_value() && std::ranges::equal(*written, _bytes));
}

void CheckAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  const auto answer = Sync::ReadSyncAnswer(_bytes);
  if (!answer)
  {
    Require(answer.error() != Encoding::EncodingFault::None);
    return;
  }
  const auto written = Sync::WriteSyncAnswer(*answer);
  Require(written.has_value() && std::ranges::equal(*written, _bytes));
  if (const auto* compared = std::get_if<Sync::ChainsCompared>(&*answer))
  {
    for (const Sync::Stretch& stretch : compared->stretches)
    {
      const auto links = Sync::LinksOf(stretch);
      if (!links)
      {
        std::abort(); // the reader let through a stretch whose numbers pass the last one there is
      }
      Require(links->size() == stretch.items.size());
      Require(links->back().number == stretch.start.number + stretch.items.size());
    }
  }
}

} // namespace
} // namespace Neuron::SyncFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  const std::span<const std::uint8_t> bytes(_data, _size);
  if (bytes.empty())
  {
    return 0;
  }
  if (bytes[0] == 0)
  {
    Neuron::SyncFuzz::CheckRequest(bytes.subspan(1));
  }
  else if (bytes[0] == 1)
  {
    Neuron::SyncFuzz::CheckAnswer(bytes.subspan(1));
  }
  return 0;
}
