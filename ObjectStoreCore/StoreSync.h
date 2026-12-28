// ObjectStoreCore/StoreSync.h
//
// Sync between this device's object store and those of the owner's other devices (Design/Objects.md, "Sync"; ADR-062,
// ADR-063). It has four parts:
//
//   - It answers what another store asks (ObjectStoreCore/SyncAnswers.h).
//   - It runs rounds in which this store takes what it lacks (ObjectStoreCore/SyncRound.h), with each device that a
//     key event here has added. Whether that device still counts is the identity broker's to say, which carries every
//     message and refuses one to a device that does not.
//   - It fetches single items that somebody wants and this store lacks (ObjectStoreCore/ItemFetching.h).
//   - It keeps what each device last stated that it holds, and tells the runtime from that how much of an object a
//     device still lacks (Encoding/RuntimeStoreCalls.h, ReadSyncState).
//
// Nothing here is kept through a restart. A store that starts again reads the other stores' lists from their
// beginning, and counts every device as holding nothing until it has heard from it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/SigningChain.h"
#include "Ipc/CallEvent.h"
#include "Ipc/Connection.h"
#include "ObjectStoreCore/ContentKeeping.h"
#include "ObjectStoreCore/ItemFetching.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/SyncAnswers.h"
#include "ObjectStoreCore/SyncRound.h"
#include "ObjectStoreCore/VersionAging.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How many devices this store syncs with (AGENTS.md R16). The session carries as many connections.
inline constexpr std::size_t SYNC_PEERS_MAX = 64;
inline constexpr std::size_t SYNC_ROUNDS_AT_ONCE_MAX = 4;
/// How many calls that tell the runtime of a change are out at once.
inline constexpr std::size_t SYNC_NOTICES_AT_ONCE_MAX = 16;
/// How many places of one device's last statement are kept (AGENTS.md R16). Chains beyond that count as not held
/// there, which is the side a count may err on.
inline constexpr std::size_t SYNC_STATED_PLACES_KEPT_MAX = 4096;

/// None of these times was measured. They are what a round is worth while nothing is known to have changed, how long
/// one question may take, and how soon a device that did not answer is tried again.
inline constexpr std::uint64_t SYNC_IDLE_NANOSECONDS = 60'000'000'000;
inline constexpr std::uint64_t SYNC_CALL_NANOSECONDS = 30'000'000'000;
/// How often one question is put to a device that was sent it and did not answer in time, before the round ends.
inline constexpr std::uint32_t SYNC_ASKS_MAX = 3;
/// A device that is away for long is asked every two minutes and no oftener, so that devices that never run cost next
/// to nothing (ADR-140). The rest ends when the device states something to this store, which it does when it is back.
/// After a short break the wait is no longer than the break was.
inline constexpr std::uint64_t SYNC_RETRY_FIRST_NANOSECONDS = 1'000'000'000;
inline constexpr std::uint64_t SYNC_RETRY_LAST_NANOSECONDS = 120'000'000'000;
inline constexpr std::uint64_t SYNC_REFUSED_NANOSECONDS = 60'000'000'000;
/// After a round that another store's statement asked for and that brought nothing, the next such round waits this
/// long, and twice as long after each further one, up to SYNC_IDLE_NANOSECONDS. Two stores that each hold what the
/// other will never take would otherwise ask each other without end.
inline constexpr std::uint64_t SYNC_FRUITLESS_FIRST_NANOSECONDS = 250'000'000;

class StoreSync
{
public:
  /// The storage outlives this.
  explicit StoreSync(ObjectStorage& _storage, const HistoryRule& _history = {}) noexcept;
  ~StoreSync();

  StoreSync(const StoreSync&) = delete;
  StoreSync& operator=(const StoreSync&) = delete;
  StoreSync(StoreSync&&) = delete;
  StoreSync& operator=(StoreSync&&) = delete;

  // ── Asked of this store ──

  /// What another device's store asked, as the identity broker handed it over. While `_reading` lacks something, this is no
  /// answer and nothing was done (ObjectStoreCore/StoreAnswers.h).
  [[nodiscard]] Encoding::BrokerToStoreAnswer Serve(const Encoding::ServeSync& _request, ItemReading& _reading,
                                                    std::uint64_t _nowNanoseconds) noexcept;

  [[nodiscard]] Encoding::RuntimeToStoreAnswer ReadState(const Encoding::ReadSyncState& _request) const noexcept;

  // ── Single items ──

  /// Fetches an item that is not here from whichever device has it. True while it may still come: once it is here, or
  /// this is false, the call that waits for it is answered. `_isFirst` when a call asks for the first time.
  [[nodiscard]] bool Fetch(const Encoding::ReadItem& _wanted, bool _isFirst) noexcept;

  /// Which device this one is, if the broker said it. A cache device's store may lack chunks from then on (ADR-117).
  void NoteSelf(const std::optional<Crypto::Hash256>& _self) noexcept;
  [[nodiscard]] ContentKeeping& Keeping() noexcept;
  /// What notes how versions grow old and gives their content up (ADR-130).
  [[nodiscard]] VersionAging& Aging() noexcept;

  /// This device has committed something of its own, which the others are to hear of.
  void NoteOwnCommit(std::uint64_t _nowNanoseconds) noexcept;

  // ── Asking ──

  /// What became of a call this made to the identity broker, or to the runtime.
  void OnBrokerEvent(const Ipc::CallEvent& _event, std::uint64_t _nowNanoseconds) noexcept;
  void OnRuntimeEvent(const Ipc::CallEvent& _event) noexcept;

  /// Does whatever can be done now: begins rounds that are due, asks what a round wants asked once what it states is
  /// durable, and tells the runtime of objects that changed.
  void Advance(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker, Ipc::Connection& _runtime) noexcept;

  /// When Advance has something to do without anything having happened: the time the next round is due.
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  enum class RoundEnd : std::uint8_t
  {
    Finished,
    NotReached, // nothing came back in time, or nothing was sent
    Refused     // the broker or the other store would not, or the other store broke the rules, or there is no room here
  };

  struct Peer
  {
    PeerCursors cursors;
    /// For each device's chain, the places this peer stated last, with what it holds up to each. Its last statement,
    /// whole: never two of them put together. What it covers is worked out when it is asked for, since a place may
    /// be one this store comes to hold only later.
    std::map<Crypto::Hash256, std::vector<Sync::StatedPlace>> stated;
    /// For each chain among those, the numbers inside which the peer vouches for no content (ADR-130).
    std::map<Crypto::Hash256, std::vector<Sync::NumberSpan>> withoutContent;
    /// What this device and the peer shared when it stated that, by the broker's word. The statement counts those
    /// objects and no others, so it is read by them.
    SharedObjects shared;
    std::unique_ptr<SyncRound> round;
    bool isRoundAsked = false; // the round was begun because of what the peer stated
    /// The cursors as they stood before the first answer of this round that came from the peer while it was locked
    /// (ADR-144). They are put back when the round ends: how far a list was read and what of it was set aside is
    /// never remembered from such an answer, or the device itself would be read from behind what a thief left out.
    std::optional<PeerCursors> cursorsBelieved;
    /// A question the round wants asked, which waits for what it states to be durable, or for room in the channel.
    std::optional<RoundAsk> ask;
    std::uint64_t askReceipt = 0;
    std::optional<Ipc::OutgoingCallId> call;
    /// The question for single items that is out, which goes beside those of a round.
    std::optional<Ipc::OutgoingCallId> fetchCall;
    /// The question to it as the decider of an object that is out (ADR-130), and its call.
    std::optional<DeciderQuestion> deciderQuestion;
    std::optional<Ipc::OutgoingCallId> deciderCall;
    Encoding::DeviceRole role = Encoding::DeviceRole::Node;
    bool isSuspended = false; // by a key event that is here, lifted since or not
    bool isRemoved = false;   // by a key event that is here, while its last round ends
    bool isCallToPeer = false;
    /// The question that is out for the peer, as it was written, to be put again if no answer comes: every question
    /// may be asked twice.
    std::vector<std::uint8_t> asked;
    std::uint32_t askCount = 0;
    bool isAskedAgain = false;
    std::uint64_t nextRoundNanoseconds = 0;
    std::uint64_t lastEndNanoseconds = 0;
    std::uint32_t notReachedCount = 0;
    std::uint32_t fruitlessCount = 0;
    bool wantsRoundNow = false;   // something of this device's own came while a round ran
    bool wantsRoundAsked = false; // the peer stated something new while a round ran
  };

  struct Notice
  {
    std::set<Crypto::Hash256>* waiting = nullptr; // the list it is from
    Crypto::Hash256 name{};
  };

  void FindPeers() noexcept;
  void FindSelf() noexcept;
  /// What other home devices have shown that they hold whole. A cache device's word is none for a chunk, and a suspended one
  /// may be in other hands.
  [[nodiscard]] ContentKeeping::ShownNumbers ShownByHomes() const noexcept;
  void TakeStatement(Peer& _peer, const Sync::CompareChains& _stated, const SharedObjects& _shared, std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] bool MayHoldMore(const Sync::CompareChains& _stated, const SharedObjects& _shared) const noexcept;
  [[nodiscard]] std::uint64_t CoveredNumber(const Peer& _peer, const Crypto::Hash256& _device) const noexcept;
  [[nodiscard]] bool IsCovered(const Peer& _peer, const Crypto::Hash256& _change) const noexcept;
  static void AskRoundOf(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void RunRound(const Crypto::Hash256& _device, Peer& _peer, std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  /// False if the question could not be put yet.
  [[nodiscard]] bool Ask(const Crypto::Hash256& _device, Peer& _peer, std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  /// Puts a question for single items to every device that has none out and may have some of them.
  /// Versions that a device said stood long on it, from an answer of its own: noted if it may say so (ADR-130).
  void TakeWords(const Crypto::Hash256& _device, const std::vector<Crypto::Hash256>& _versions) noexcept;
  /// Has the aging look, and puts its next question to the broker (Encoding::JudgeVersions).
  void AskOfVersions(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  void AskForItems(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  /// Asks the devices that decide objects here whether old versions of them stood long there, one question at a time
  /// for a device.
  void AskDeciders(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  void TakeDeciderAnswer(const Crypto::Hash256& _device, Peer& _peer, std::span<const std::uint8_t> _record) noexcept;
  void TakeItemsAnswer(const Crypto::Hash256& _device, std::span<const std::uint8_t> _record) noexcept;
  [[nodiscard]] std::vector<Crypto::Hash256> PeerNames() const noexcept;
  void OnNoAnswer(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void TakeAnswer(Peer& _peer, std::span<const std::uint8_t> _record, std::uint64_t _nowNanoseconds) noexcept;
  void EndRound(Peer& _peer, RoundEnd _end, std::uint64_t _nowNanoseconds) noexcept;
  void TakeChangedObjects(Peer& _peer) noexcept;
  void GiveNotices(std::uint64_t _nowNanoseconds, Ipc::Connection& _runtime) noexcept;
  [[nodiscard]] std::size_t RoundCount() const noexcept;

  ObjectStorage& m_storage;
  HistoryRule m_history;
  RecordPlaces m_places;
  std::map<Crypto::Hash256, Peer> m_peers;
  ItemFetching m_fetching;
  ContentKeeping m_keeping;
  VersionAging m_aging;
  std::optional<Ipc::OutgoingCallId> m_agingCall; // the question about versions that is out to the broker
  std::optional<Crypto::Hash256> m_self;
  bool m_isSelfFound = false;
  std::uint64_t m_keyEventDropCount = 0;
  /// The key events held that are not suspensions. One that is new here can make a spent event count again.
  std::set<Crypto::Hash256> m_weightyEvents;
  std::size_t m_keyEventsSeen = 0;
  bool m_isBrokerGone = false;

  // What the runtime is to be told, once it is durable.
  std::set<Crypto::Hash256> m_changedObjects;
  std::set<Crypto::Hash256> m_changedStates;
  std::set<Crypto::Hash256> m_changedTasks;
  std::uint64_t m_noticeReceipt = 0;
  std::map<Ipc::OutgoingCallId, Notice> m_noticesOut;
};

} // namespace Neuron::ObjectStoreCore
