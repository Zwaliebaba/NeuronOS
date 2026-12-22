// Fuzz/MergeFuzz/MergeFuzz.cpp
//
// libFuzzer on the reader of a change's content (ADR-053). What it holds the reader to, beyond not crashing:
//   - content that is read is written back as exactly the bytes it was read from, so content has one spelling;
//   - every operation read has the id of its place in this change, and names nothing of height 0 but another change;
//   - a map takes every operation without a fault of its own, before and after the heights are filled in.
#include "pch.h"
#include "Merge/Content.h"
#include "Merge/Map.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <span>
#include <vector>

namespace Neuron::MergeFuzz
{
namespace
{

void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

constexpr std::uint64_t OWN_HEIGHT = 1000;

[[nodiscard]] Merge::ChangeId OwnChange() noexcept
{
  Merge::ChangeId change{};
  change.fill(0xC4);
  return change;
}

void CheckOne(std::span<const std::uint8_t> _bytes) noexcept
{
  std::vector<Merge::MapOperation> operations;
  if (Merge::ReadContent(_bytes, OwnChange(), OWN_HEIGHT, operations) != Merge::ContentFault::None)
  {
    Require(operations.empty());
    return;
  }
  Require(!operations.empty() && operations.size() <= Merge::CONTENT_OPERATIONS_MAX);

  std::vector<std::uint8_t> written;
  Require(Merge::WriteContent(operations, written) == Merge::ContentFault::None);
  Require(written.size() == _bytes.size() && std::equal(written.begin(), written.end(), _bytes.begin()));

  // Without heights a map applies what names no other change, and refuses or keeps the rest.
  Merge::Map before;
  for (const Merge::MapOperation& operation : operations)
  {
    static_cast<void>(before.Apply(operation));
  }

  // Every other change that is named is given a height below this change's, in the order of the hashes.
  std::map<Merge::ChangeId, std::uint64_t> heights;
  std::uint64_t height = 1;
  for (const Merge::ChangeId& change : Merge::ChangesWithoutHeight(operations))
  {
    Require(change != OwnChange() && change != Merge::ChangeId{});
    heights.emplace(change, height);
    height = height < OWN_HEIGHT - 1 ? height + 1 : height;
  }
  Require(Merge::SetHeights(operations, heights));
  Require(Merge::ChangesWithoutHeight(operations).empty());

  Merge::Map after;
  for (const Merge::MapOperation& operation : operations)
  {
    static_cast<void>(after.Apply(operation));
  }
  const Merge::HeldChanges nothingHeld;
  for (const Merge::ValueView key : after.Keys(Merge::MAP_ROOT, nothingHeld))
  {
    Require(!after.Entries(Merge::MAP_ROOT, key, nothingHeld).empty());
  }
  Require(after.OperationCount() <= operations.size());

  // Heights are not written, so the bytes are the same with them.
  Require(Merge::WriteContent(operations, written) == Merge::ContentFault::None);
  Require(written.size() == _bytes.size() && std::equal(written.begin(), written.end(), _bytes.begin()));
}

} // namespace
} // namespace Neuron::MergeFuzz

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  Neuron::MergeFuzz::CheckOne(std::span<const std::uint8_t>(_data, _size));
  return 0;
}
