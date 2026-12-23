// ObjectStoreCore/ItemReading.cpp
#include "pch.h"
#include "ObjectStoreCore/ItemReading.h"

#include <algorithm>
#include <cstddef>
#include <variant>

namespace Neuron::ObjectStoreCore
{
namespace
{

constexpr auto PIECE_BYTES = static_cast<std::uint32_t>(Encoding::ITEM_PIECE_BYTES_MAX);

} // namespace

const std::vector<std::uint8_t>* ItemReading::Find(Encoding::ItemKind _kind, const Crypto::Hash256& _name, const HeldItem& _item) noexcept
{
  return FindPart(_kind, _name, _item, 0, _item.itemBytes);
}

const std::vector<std::uint8_t>* ItemReading::FindPart(Encoding::ItemKind _kind, const Crypto::Hash256& _name, const HeldItem& _item,
                                                       std::uint32_t _offsetBytes, std::uint32_t _sizeBytes) noexcept
{
  const PartKey key{_kind, _name, _offsetBytes, _sizeBytes};
  const auto [found, isNew] = m_parts.try_emplace(key);
  Part& part = found->second;
  if (isNew)
  {
    part.item = _item;
    part.bytes.resize(_sizeBytes);
    const std::uint32_t firstPiece = _offsetBytes / PIECE_BYTES;
    const std::uint32_t lastPiece = (_offsetBytes + _sizeBytes - 1) / PIECE_BYTES;
    for (std::uint32_t piece = firstPiece; piece <= lastPiece; ++piece)
    {
      const std::uint64_t record = _item.firstRecord + piece;
      m_lacking[record].push_back(key);
      m_unasked.insert(record);
      ++part.lackingRecordCount;
    }
  }
  return part.lackingRecordCount == 0 ? &part.bytes : nullptr;
}

bool ItemReading::IsLacking() const noexcept
{
  return !m_lacking.empty();
}

std::optional<std::uint64_t> ItemReading::NextRecord() const noexcept
{
  return m_unasked.empty() ? std::nullopt : std::optional(*m_unasked.begin());
}

void ItemReading::NoteAsked() noexcept
{
  if (!m_unasked.empty())
  {
    m_unasked.erase(m_unasked.begin());
  }
}

std::expected<void, StoreFault> ItemReading::Take(std::uint64_t _record, std::span<const std::uint8_t> _bytes) noexcept
{
  const auto lacking = m_lacking.find(_record);
  if (lacking == m_lacking.end())
  {
    return {};
  }
  const auto record = Encoding::ReadStoreRecord(_bytes);
  const auto* piece = record ? std::get_if<Encoding::ItemPiece>(&*record) : nullptr;
  if (piece == nullptr)
  {
    return std::unexpected(StoreFault::Unreadable);
  }
  for (const PartKey& key : lacking->second)
  {
    Part& part = m_parts[key];
    const auto& [kind, name, partOffset, partSize] = key;
    if (piece->kind != kind || piece->itemBytes != part.item.itemBytes ||
        piece->offsetBytes != (_record - part.item.firstRecord) * PIECE_BYTES)
    {
      return std::unexpected(StoreFault::Unreadable);
    }
    // Both are offsets in the item.
    const std::size_t from = std::max(partOffset, piece->offsetBytes);
    const std::size_t to = std::min<std::size_t>(std::size_t{partOffset} + partSize, piece->offsetBytes + piece->bytes.size());
    if (from < to)
    {
      std::ranges::copy(std::span(piece->bytes).subspan(from - piece->offsetBytes, to - from),
                        part.bytes.begin() + static_cast<std::ptrdiff_t>(from - partOffset));
    }
    --part.lackingRecordCount;
  }
  m_lacking.erase(lacking);
  m_unasked.erase(_record);
  return {};
}

} // namespace Neuron::ObjectStoreCore
