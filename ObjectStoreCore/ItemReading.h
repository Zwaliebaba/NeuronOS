// ObjectStoreCore/ItemReading.h
//
// The bytes of stored items that one answer is made from (ADR-080). The index says where an item is, and a disk has to be
// waited for. So an answer is made in passes: each asks here for the bytes it needs, and what has not been read yet is
// noted. Once that has come the answer is made again, from the index as it is then. An item never changes, so what was
// read stays right, and a pass gets at least as far as the one before it.
//
// Only the parts that were asked for are kept, however large the records are that they are in.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <tuple>
#include <vector>

namespace Neuron::ObjectStoreCore
{

class ItemReading
{
public:
  /// The bytes of an item that is held, or null while they have not been read. Then they are to be read.
  [[nodiscard]] const std::vector<std::uint8_t>* Find(Encoding::ItemKind _kind, const Crypto::Hash256& _name,
                                                      const HeldItem& _item) noexcept;

  /// The same for a part of it, which lies within the item and is not empty.
  [[nodiscard]] const std::vector<std::uint8_t>* FindPart(Encoding::ItemKind _kind, const Crypto::Hash256& _name, const HeldItem& _item,
                                                          std::uint32_t _offsetBytes, std::uint32_t _sizeBytes) noexcept;

  /// Whether anything that was asked for has not been read. An answer that was made meanwhile is none.
  [[nodiscard]] bool IsLacking() const noexcept;

  // ── For whoever reads ──

  /// The next record to be read, or none. It is the same until NoteAsked says that it is on its way.
  [[nodiscard]] std::optional<std::uint64_t> NextRecord() const noexcept;
  void NoteAsked() noexcept;

  /// Takes what is wanted from a record. One that is not lacking is passed over. Unreadable if it is not the piece the
  /// index said it is.
  [[nodiscard]] std::expected<void, StoreFault> Take(std::uint64_t _record, std::span<const std::uint8_t> _bytes) noexcept;

private:
  /// Which item, from where, and how much of it.
  using PartKey = std::tuple<Encoding::ItemKind, Crypto::Hash256, std::uint32_t, std::uint32_t>;

  struct Part
  {
    HeldItem item;
    std::vector<std::uint8_t> bytes; // as large as the part from the first
    std::uint32_t lackingRecordCount = 0;
  };

  std::map<PartKey, Part> m_parts;
  /// The records that have not come, each with the parts it has something of.
  std::map<std::uint64_t, std::vector<PartKey>> m_lacking;
  std::set<std::uint64_t> m_unasked;
};

} // namespace Neuron::ObjectStoreCore
