// ObjectStoreCore/VersionAging.h
//
// What a home device's store notes of versions whose content may go after a time (ADR-130): the day of its own count on
// which it took a version as its object's head, and that a version was current here for the period or longer, so that
// it stays for good.
//
// Only an object whose creation says that each version is the whole value has such notes. A storage node and a cache
// device note nothing, and nothing is noted while HistoryRule::isDroppingOn is off.
//
// How long a version was current is counted from the day it was noted as the only head to the earliest day on which
// a later version of the object was. A head beside a second head is not noted: those days count for neither. The
// head an object has when this store first looks at it stays for good, since nobody saw here how long it stood before.
// Every missing day errs towards keeping.
#pragma once

#include "Crypto/Hash256.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include <cstdint>
#include <optional>

namespace Neuron::ObjectStoreCore
{

/// How long after one look at the versions the next one is taken, whatever was stored in between: a look goes through
/// every object. Days are what is counted, so nothing is lost by it. Not measured.
inline constexpr std::uint64_t AGING_LOOK_NANOSECONDS = 60'000'000'000;

class VersionAging
{
public:
  /// The storage outlives this.
  VersionAging(ObjectStorage& _storage, const HistoryRule& _rule) noexcept;

  /// Takes a look if one is due.
  void Advance(std::uint64_t _nowNanoseconds) noexcept;
  /// When the next look is due, or Ipc::NO_DEADLINE while nothing was stored since the last one.
  [[nodiscard]] std::uint64_t NextLookNanoseconds() const noexcept;

private:
  /// Notes the heads that have no day yet and the versions that stood long, as far as one record holds. False if
  /// there is more to note or the store had no room.
  [[nodiscard]] bool NoteHeads() noexcept;
  /// The earliest day on which a later version of the object was noted as its head, if one was.
  [[nodiscard]] std::optional<std::uint64_t> ReplacedOnDay(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept;

  ObjectStorage& m_storage;
  HistoryRule m_rule;
  std::optional<std::uint64_t> m_lookedReceipt;
  std::uint64_t m_lookedNanoseconds = 0;
  bool m_isMoreToNote = false;
};

} // namespace Neuron::ObjectStoreCore
