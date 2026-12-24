// Encoding/SigningChain.cpp
#include "pch.h"
#include "Encoding/SigningChain.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <array>
#include <limits>

namespace Neuron::Encoding
{

Crypto::Hash256 LinkOf(const Crypto::Hash256& _device, const ChainPlace& _place, LinkKind _kind, const Crypto::Hash256& _item) noexcept
{
  // Device, number, the link before, kind, name: each of a fixed size, so no two of them read as one another.
  std::array<std::uint8_t, (3 * Crypto::HASH256_BYTES) + sizeof(std::uint64_t) + 1> bytes{};
  auto next = std::ranges::copy(_device, bytes.begin()).out;
  CoreLibrary::StoreLe64(bytes.data() + Crypto::HASH256_BYTES, _place.number);
  next = std::ranges::copy(_place.previous, next + sizeof(std::uint64_t)).out;
  *next++ = static_cast<std::uint8_t>(_kind);
  std::ranges::copy(_item, next);
  return Crypto::HashOf(Crypto::HashKind::ChainLink, bytes);
}

std::expected<ItemLink, EncodingFault> FollowChain(const Crypto::Hash256& _device, const ItemLink& _start,
                                                   std::span<const LinkedItem> _items) noexcept
{
  const bool isBeforeTheFirst = _start.number == 0;
  if (isBeforeTheFirst != (_start.hash == Crypto::Hash256{}) || _items.size() > std::numeric_limits<std::uint64_t>::max() - _start.number)
  {
    return std::unexpected(EncodingFault::BadLink);
  }
  ItemLink last = _start;
  for (const LinkedItem& item : _items)
  {
    const std::uint64_t number = last.number + 1;
    last = {.number = number, .hash = LinkOf(_device, {.number = number, .previous = last.hash}, item.kind, item.name)};
  }
  return last;
}

void SortNames(std::vector<Crypto::Hash256>& _names) noexcept
{
  // Equal names are the same bytes, so the order std::sort leaves them in can't be seen (AGENTS.md R21).
  std::ranges::sort(_names);
  const auto repeated = std::ranges::unique(_names);
  _names.erase(repeated.begin(), repeated.end());
}

} // namespace Neuron::Encoding
