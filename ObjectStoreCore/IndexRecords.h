// ObjectStoreCore/IndexRecords.h
//
// What an index holds beside its items, written as commits that another index takes to hold the same (ADR-114). A store
// that is written anew gets these and not the commits that were made: so nothing that was replaced, dropped or forgotten
// is written, since the index does not hold it.
//
// The order is one in which every commit fits with what stands before it, and in which each list comes out as it is:
// links first, so that a chain that forks keeps the branch it held first; then credentials and key events as they are
// listed, each with its signatures; then what is noted of versions, which says which of them come without their chunks
// (ADR-130); then every object's changes in the order they came; then the other signatures, and
// what the services keep.
//
// The items have to stand before these records, and so does the entry of a cache device's store. The index must not change
// between two calls.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <set>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// About how large a commit is made. One entry that is larger goes alone: it fitted in a record when it came.
inline constexpr std::size_t INDEX_COMMIT_BYTES = std::size_t{1} << 20u;

class IndexRecords
{
public:
  /// The index outlives this.
  explicit IndexRecords(const StoreIndex& _index) noexcept;

  /// The next record, or none after the last. A fault if the index holds what can't be written: a key event or a
  /// credential without its signatures, or an entry that no record has room for. Nothing follows a fault.
  [[nodiscard]] std::expected<std::optional<std::vector<std::uint8_t>>, StoreFault> Next() noexcept;

private:
  enum class Section : std::uint8_t
  {
    Links,
    Credentials,
    KeyEvents,
    VersionNotes,
    Objects,
    OtherChanges,
    Signatures,
    KeptSignatures,
    Intents,
    BrokerValues,
    RuntimeValues,
    Forgotten,
    DayCount,
    Done
  };

  /// Whether entries of this size go into the commit as well. The first always do.
  [[nodiscard]] bool Takes(std::size_t _entryCount, std::size_t _bytes) const noexcept;
  template <class Entry> void Add(Entry _entry, std::size_t _bytes) noexcept;

  // Each fills the commit from where it stopped, and says whether its section is done.
  [[nodiscard]] bool FillLinks() noexcept;
  [[nodiscard]] std::expected<bool, StoreFault> FillCredentials() noexcept;
  [[nodiscard]] std::expected<bool, StoreFault> FillKeyEvents() noexcept;
  [[nodiscard]] bool FillVersionNotes() noexcept;
  [[nodiscard]] bool FillObjects() noexcept;
  [[nodiscard]] bool FillOtherChanges() noexcept;
  [[nodiscard]] bool FillSignatures() noexcept;
  [[nodiscard]] bool FillKeptSignatures() noexcept;
  [[nodiscard]] bool FillIntents() noexcept;
  [[nodiscard]] bool FillValues(Encoding::KeepingService _service) noexcept;
  [[nodiscard]] bool FillForgotten() noexcept;
  [[nodiscard]] bool FillDayCount() noexcept;

  const StoreIndex& m_index;
  Section m_section = Section::Links;
  Encoding::StoreCommit m_commit;
  std::size_t m_commitBytes = 0;

  // Where the section that is being written stopped.
  std::optional<Crypto::Hash256> m_after; // the last name that is done, in a section that goes by names
  std::uint64_t m_linkNumber = 0;         // within the chain after m_after: the last number that is done
  std::size_t m_place = 0;                // in a list, or among an object's changes: 0 is its creation
  /// The links that key events here are signed by, whose signatures go with the events.
  std::set<Crypto::Hash256> m_eventLinks;
  bool m_isEventLinksMade = false;
};

} // namespace Neuron::ObjectStoreCore
