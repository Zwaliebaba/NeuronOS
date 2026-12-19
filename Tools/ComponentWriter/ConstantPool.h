// Tools/ComponentWriter/ConstantPool.h
//
// The constants section while a front builds it (Design/Components.md, "The component file"): 64-bit numbers that
// `constw` names by their place. Equal numbers asked for share one entry.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace Neuron::ComponentWriter
{

class ConstantPool
{
public:
  /// A pool of at most `_entryCountMax` entries.
  explicit ConstantPool(std::size_t _entryCountMax) noexcept;

  /// Adds an entry as it is, at the next place, whether or not the pool holds the number already. False, with
  /// nothing added, when the pool is full.
  [[nodiscard]] bool Add(std::uint64_t _value) noexcept;

  /// The place of a number: the first entry that holds it, or a new one. False, with nothing added, when the number
  /// is not there and the pool is full.
  [[nodiscard]] bool IndexOf(std::uint64_t _value, std::uint32_t& _outIndex) noexcept;

  /// The entries in order, as the constants section holds them.
  [[nodiscard]] std::span<const std::uint64_t> Entries() const noexcept;

private:
  std::size_t m_entryCountMax = 0;
  std::vector<std::uint64_t> m_entries;
  std::map<std::uint64_t, std::uint32_t> m_firstIndex; // ordered by the number, so nothing here goes by an address or a hash
};

} // namespace Neuron::ComponentWriter
