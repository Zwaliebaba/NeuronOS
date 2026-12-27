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
//
// A version that was replaced begins to grow old on the day the broker first says that every version from it up to the
// head is admitted (`Encoding::JudgeVersions`). The store can't know that itself. It asks once for an object, for its
// oldest version that may go: a yes for that stretch is a yes for every version above it. A no, a second head or a
// head that is not whole stops the count, which begins anew with the next yes. An answer is thrown away if the store
// wrote anything since it asked. Another turn of the identity than the one noted starts every count again.
//
// The content of a version goes when its count has run for the period and the broker says yes once more, in the turn
// in which the answer is taken: the store's receipt is compared and the entry written with nothing awaited between.
// Then the head has to be whole here, durable and read back from the byte store in this life; nothing of the object
// was used lately and no chunk of the version was stored again in this life; the version did not stand for the period;
// and the store is not being written anew. A chunk goes only if no manifest of a version that is kept names it, in any
// object. The entry names the versions and the chunks.
//
// A version given up that the broker names as its object's value, or that lies above the value, is without content
// from then on and asked of the other devices again, as one taken without content is.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ContentKeeping.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How long after one look at the versions the next one is taken, whatever was stored in between: a look goes through
/// every object. Days are what is counted, so nothing is lost by it. Not measured.
inline constexpr std::uint64_t AGING_LOOK_NANOSECONDS = 60'000'000'000;

/// For how many objects the broker is asked after one look. Each answer reads every write of its object, so this bounds
/// what a look costs the broker. The objects take turns (AGENTS.md R16).
inline constexpr std::size_t AGING_ASKS_MAX = 16;
/// An object with a count is asked about again after as many days without a verdict of the broker.
inline constexpr std::uint64_t AGING_ASK_AGAIN_DAYS = 7;

class VersionAging
{
public:
  /// The storage and the keeping outlive this.
  VersionAging(ObjectStorage& _storage, ContentKeeping& _keeping, const HistoryRule& _rule) noexcept;

  /// Takes a look if one is due.
  void Advance(std::uint64_t _nowNanoseconds) noexcept;
  /// When the next look is due, or Ipc::NO_DEADLINE while nothing was stored since the last one.
  [[nodiscard]] std::uint64_t NextLookNanoseconds() const noexcept;

  /// The next question for this device's broker, if one is due and none is out. Whoever takes it brings the answer.
  [[nodiscard]] std::optional<Encoding::JudgeVersions> NextQuestion() noexcept;
  /// The broker's answer to the question that is out, or nothing where none came.
  void TakeAnswer(const Encoding::VersionsJudged* _judged, std::uint64_t _nowNanoseconds) noexcept;
  /// The broker named this version as the object's value. What was given up of it and above it is asked for again.
  void NoteValue(const Crypto::Hash256& _object, const Crypto::Hash256& _value) noexcept;

private:
  /// Notes the heads that have no day yet and the versions that stood long, as far as one record holds. False if
  /// there is more to note or the store had no room.
  [[nodiscard]] bool NoteHeads() noexcept;
  /// The earliest day on which a later version of the object was noted as its head, if one was.
  [[nodiscard]] std::optional<std::uint64_t> ReplacedOnDay(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept;

  /// Whether the content of a version of this object may go at all: it is no head, its content is here, and nothing
  /// keeps it for good.
  [[nodiscard]] bool MayGrowOld(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept;
  /// Whether an object is one whose versions may be counted now: one head, which is a version and whole here.
  [[nodiscard]] bool IsSettled(const Crypto::Hash256& _name, const HeldObject& _object) const noexcept;
  /// The oldest version of the object that may go, if it has one.
  [[nodiscard]] std::optional<Crypto::Hash256> OldestThatMayGo(const HeldObject& _object) const noexcept;
  /// Stops the counts of objects that have a second head or a head that is not whole. False if there is more.
  [[nodiscard]] bool StopCounts() noexcept;
  /// Picks the objects to ask the broker about next.
  void PickQuestions() noexcept;
  [[nodiscard]] bool Write(Encoding::VersionNotesEntry _entry) noexcept;
  /// Whether a version whose count has run may go now, by everything but the broker's word.
  [[nodiscard]] bool IsDue(const HeldObject& _object, const Crypto::Hash256& _version, std::uint64_t _today) const noexcept;
  /// Adds the notes that give these versions up and the chunks that go with them. Nothing if nothing may go now.
  void GiveUp(const Crypto::Hash256& _name, const HeldObject& _object, const std::vector<Crypto::Hash256>& _due,
              std::uint64_t _nowNanoseconds, Encoding::VersionNotesEntry& _entry) noexcept;

  struct Asked
  {
    Encoding::JudgeVersions question;
    std::uint64_t receipt = 0; // the store's when it asked
  };

  ObjectStorage& m_storage;
  ContentKeeping& m_keeping;
  HistoryRule m_rule;
  std::optional<std::uint64_t> m_lookedReceipt;
  std::uint64_t m_lookedNanoseconds = 0;
  bool m_isMoreToNote = false;
  std::deque<Crypto::Hash256> m_toAsk; // objects
  Crypto::Hash256 m_askedLast{};       // the object whose turn was last
  std::optional<Asked> m_asked;
  /// The day the broker last gave a verdict on an object, in this life. At most one for each object the store holds.
  std::map<Crypto::Hash256, std::uint64_t> m_answeredDay;
};

} // namespace Neuron::ObjectStoreCore
