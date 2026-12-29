// ObjectStoreCore/VersionAging.h
//
// What a home device's store notes of versions whose content may go after a time (ADR-130): the day of its own count on
// which it took a version as its object's head, and that a version was current here for the period or longer, so that
// it stays for good.
//
// Only an object whose creation says that each version is the whole value has such notes. A storage node and a cache
// device note nothing, by the key event that added them, and a store that does not know its device or lacks that event
// gives nothing up. While HistoryRule::isDroppingOn is off a home device notes its heads' days and what others say
// stood long, asks the broker nothing, and gives nothing up.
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
#include "Encoding/KeyEvent.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ContentKeeping.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How long after one look at the versions the next one is taken, whatever was stored in between: a look goes through
/// every object and reads each of its writes once. Days are what is counted, so nothing is lost by it. Measured in
/// ADR-130: 2.4 ms for one object of 10,000 versions and 43 ms for 10,000 objects, on Linux with g++ and -O2.
inline constexpr std::uint64_t AGING_LOOK_NANOSECONDS = 60'000'000'000;

/// For how many objects the broker is asked after one look. Each answer reads every write of its object, so this bounds
/// what a look costs the broker. The objects take turns (AGENTS.md R16).
inline constexpr std::size_t AGING_ASKS_MAX = 16;
/// An object with a count is asked about again after as many days without a verdict of the broker.
inline constexpr std::uint64_t AGING_ASK_AGAIN_DAYS = 7;
/// Of how many versions of one object one device's word that they stood long is kept: the latest in the object's order.
/// So one device keeps no more than that many versions of an object on every other device (ADR-130).
inline constexpr std::size_t AGING_WORDS_MAX = 16;
/// How many words of one device wait here for their version's change to be stored. Beyond it the one that waited
/// longest is forgotten.
inline constexpr std::size_t AGING_WORDS_WAITING_MAX = 256;
/// After how many days of the store's count the device that decides an object is asked again about the versions of it
/// that it did not let go. Those it was not asked about yet are asked about at once.
inline constexpr std::uint64_t AGING_DECIDER_AGAIN_DAYS = 7;
/// The latest day that a store's first kept count may show for what was written before it to be noted as written on
/// that day: the first one. With any later day a write could be noted later than it was made.
inline constexpr std::uint64_t AGING_FIRST_KEPT_DAY_MAX = 0;

/// A question for the device that decides an object.
struct DeciderQuestion
{
  Crypto::Hash256 device{};
  Sync::AskStood request;
};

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
  /// The store took these changes from its own device's broker just now. A write among them that this device signed
  /// and that is its object's only head is noted as the value from today. So the device that writes a version knows
  /// the day it became the value and the day the next one did, however soon that one came, and that is what it
  /// answers other devices by.
  void NoteWritten(const std::vector<Crypto::Hash256>& _changes) noexcept;
  /// The broker named this version as the object's value. What was given up of it and above it is asked for again.
  void NoteValue(const Crypto::Hash256& _object, const Crypto::Hash256& _value) noexcept;
  /// A device said, in an answer of its own, that these versions were their object's value on it for the period.
  /// The caller has checked that it is a home device of yours that is neither suspended nor removed. A word is noted
  /// once the version's change is here, for an object that says yes; of one device's words for an object the
  /// AGING_WORDS_MAX latest stand, and no word ever puts out another device's.
  void TakeWords(const Crypto::Hash256& _device, const std::vector<Crypto::Hash256>& _versions) noexcept;

  /// The next question for a device that decides objects here, if one is due: whether versions of one of them stood
  /// long there (ADR-130). Only a store that is not the decider's asks. Whoever takes it brings the answer, if one
  /// comes; without one the same is asked after a later look.
  [[nodiscard]] std::optional<DeciderQuestion> NextDeciderQuestion(const Crypto::Hash256& _device) noexcept;
  /// That device's answer. The caller has checked that it is the device the question went to, a home device of yours
  /// that is neither suspended nor removed. It is taken only from the device that the object's creation names as its
  /// decider and with one answer for each version asked about. What it says did not stand long is noted, and may go
  /// here once its own count has run. Everything else stays.
  void TakeDeciderAnswer(const DeciderQuestion& _question, const Sync::StoodAnswered& _answered) noexcept;

private:
  /// What this store's device is by the key event that added it, once the store knows its device and has that event.
  [[nodiscard]] std::optional<Encoding::DeviceRole> Role() noexcept;
  /// Whether this store is known to be no home device's.
  [[nodiscard]] bool IsOfAnotherRole() noexcept;
  /// Notes the heads that have no day yet and the versions that stood long, as far as one record holds. False if
  /// there is more to note or the store had no room.
  [[nodiscard]] bool NoteHeads() noexcept;

  /// Notes the words that wait and whose versions are here. False if there is more to note or the store had no room.
  [[nodiscard]] bool NoteWords() noexcept;
  /// Every version a word waits for, of any device.
  [[nodiscard]] std::set<Crypto::Hash256> WordsWaiting() const;
  /// Rule 7, in this one place: for each write of an object, in their order, whether it stays for good. It was the
  /// value here for the period by this store's own count, or a device's word that it was so there stands or waits, or
  /// how long it stood is not worked out yet. One pass over the writes.
  [[nodiscard]] std::vector<bool> StayingForGood(const HeldObject& _object, const std::set<Crypto::Hash256>& _wordsWaiting) const;
  /// Whether the content of the write at `_place` of this object may go at all: it is no head, its content is here,
  /// nothing keeps it for good, and one record has room for the chunks it names.
  [[nodiscard]] bool MayGrowOld(const HeldObject& _object, std::size_t _place, const std::vector<bool>& _staying) const noexcept;
  /// The device that decides an object, where one does and this store is not its own, or does not know whose it is.
  [[nodiscard]] std::optional<Crypto::Hash256> DeciderToAsk(const HeldObject& _object) const noexcept;
  /// Whether the object's decider said that this version did not stand long there. On the decider's own store that is
  /// what it noted for itself (NoteOwnWord). With no decider, never.
  [[nodiscard]] bool HasDeciderLetGo(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept;
  /// The versions to ask the object's decider about next, in the object's order, at most Sync::ASKED_VERSIONS_MAX:
  /// those that may go and that it did not let go, from behind the last one it answered for. Once it was asked about
  /// all, they wait AGING_DECIDER_AGAIN_DAYS.
  [[nodiscard]] std::vector<Crypto::Hash256> VersionsForDecider(const Crypto::Hash256& _name, const HeldObject& _object) const;
  /// On the device that decides an object: notes for itself of which versions it knows that they did not stand long,
  /// by the same function it answers other devices with. So the decider keeps what it would not let another device
  /// drop. False if there is more to note or the store had no room.
  [[nodiscard]] bool NoteOwnWord() noexcept;
  /// Picks the objects whose deciders are asked next.
  void PickDeciderQuestions() noexcept;
  /// Whether an object is one whose versions may be counted now: one head, which is a version and whole here.
  [[nodiscard]] bool IsSettled(const Crypto::Hash256& _name, const HeldObject& _object) const noexcept;
  /// The oldest version of the object that may go, if it has one.
  [[nodiscard]] std::optional<Crypto::Hash256> OldestThatMayGo(const HeldObject& _object) const noexcept;
  /// Stops the counts of objects that have a second head or a head that is not whole. False if there is more.
  [[nodiscard]] bool StopCounts() noexcept;
  /// Picks the objects to ask the broker about next.
  void PickQuestions() noexcept;
  [[nodiscard]] bool Write(Encoding::VersionNotesEntry _entry) noexcept;
  /// Notes the day of the versions this device wrote before the store kept a count of days, once it keeps one.
  void NoteWrittenWaiting() noexcept;
  /// Notes today as the day on which this device wrote these versions. Tried once, and never on a later day.
  void NoteDayWritten(const std::deque<Crypto::Hash256>& _written) noexcept;
  /// Whether the write at `_place` whose count has run may go now, by everything but the broker's word.
  [[nodiscard]] bool IsDue(const HeldObject& _object, std::size_t _place, const std::vector<bool>& _staying,
                           std::uint64_t _today) const noexcept;
  /// Adds the notes that give up as many of these versions, oldest first, as one record has room for, and the chunks
  /// that go with them. Nothing if nothing may go now.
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
  std::optional<std::pair<Crypto::Hash256, Encoding::DeviceRole>> m_role; // of the device it was last found for
  std::deque<Crypto::Hash256> m_toAsk;                                    // objects
  Crypto::Hash256 m_askedLast{};                                          // the object whose turn was last
  std::optional<Asked> m_asked;
  std::set<Crypto::Hash256> m_askedAgain; // since the last look, objects whose answer came too late once: at most AGING_ASKS_MAX
  /// The day the broker last gave a verdict on an object, in this life. At most one for each object the store holds.
  std::map<Crypto::Hash256, std::uint64_t> m_answeredDay;
  /// By device, the versions it said stood long whose change is not here yet, in the order they came. At most
  /// AGING_WORDS_WAITING_MAX for a device, and as many devices as the caller lets speak.
  std::map<Crypto::Hash256, std::deque<Crypto::Hash256>> m_wordsWaiting;

  /// How far an object's decider was asked, in this life.
  struct DeciderAsked
  {
    Crypto::Hash256 through{};  // the last version of the object's order that it answered for
    std::uint64_t beganDay = 0; // the day it was first asked in this pass over the object's versions
  };
  /// At most one for each object the store holds.
  std::map<Crypto::Hash256, DeciderAsked> m_deciderAsked;
  /// Versions this device wrote before the store kept a count of days, at most Encoding::VERSION_NOTES_MAX.
  std::deque<Crypto::Hash256> m_writtenWaiting;
  std::deque<Crypto::Hash256> m_deciderToAsk; // objects, at most AGING_ASKS_MAX
  Crypto::Hash256 m_deciderPickedLast{};      // the object whose turn was last
};

} // namespace Neuron::ObjectStoreCore
