// ObjectStoreCore/StoreSync.h
//
// Sync between this device's object store and those of the owner's other devices (Design/Objects.md, "Sync"; ADR-062,
// ADR-063). It has three parts:
//
//   - It answers what another store asks (ObjectStoreCore/SyncAnswers.h).
//   - It runs rounds in which this store takes what it lacks (ObjectStoreCore/SyncRound.h), with each device that a
//     key event here has added. Whether that device still counts is the identity broker's to say, which carries every
//     message and refuses one to a device that does not.
//   - It keeps what each device last stated that it holds, and tells the runtime from that how much of an object a
//     device still lacks (Encoding/RuntimeStoreCalls.h, ReadSyncState).
//
// Nothing here is kept through a restart. A store that starts again reads the other stores' lists from their
// beginning, and counts every device as holding nothing until it has heard from it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/SigningChain.h"
#include "Ipc/CallEvent.h"
#include "Ipc/Connection.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/SyncAnswers.h"
#include "ObjectStoreCore/SyncRound.h"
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
inline constexpr std::uint64_t SYNC_RETRY_FIRST_NANOSECONDS = 1'000'000'000;
inline constexpr std::uint64_t SYNC_RETRY_LAST_NANOSECONDS = 15'000'000'000;
inline constexpr std::uint64_t SYNC_REFUSED_NANOSECONDS = 60'000'000'000;
/// After a round that another store's statement asked for and that brought nothing, the next such round waits this
/// long, and twice as long after each further one, up to SYNC_IDLE_NANOSECONDS. Two stores that each hold what the
/// other will never take would otherwise ask each other without end.
inline constexpr std::uint64_t SYNC_FRUITLESS_FIRST_NANOSECONDS = 250'000'000;

class StoreSync
{
public:
  /// The storage outlives this.
  explicit StoreSync(ObjectStorage& _storage) noexcept;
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
    /// What this device and the peer shared when it stated that, by the broker's word. The statement counts those
    /// objects and no others, so it is read by them.
    SharedObjects shared;
    std::unique_ptr<SyncRound> round;
    bool isRoundAsked = false; // the round was begun because of what the peer stated
    /// A question the round wants asked, which waits for what it states to be durable, or for room in the channel.
    std::optional<RoundAsk> ask;
    std::uint64_t askReceipt = 0;
    std::optional<Ipc::OutgoingCallId> call;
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
    Crypto::Hash256 object{};
    bool isOfSyncState = false;
  };

  void FindPeers() noexcept;
  void TakeStatement(Peer& _peer, const Sync::CompareChains& _stated, const SharedObjects& _shared, std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] bool MayHoldMore(const Sync::CompareChains& _stated, const SharedObjects& _shared) const noexcept;
  [[nodiscard]] std::uint64_t CoveredNumber(const Peer& _peer, const Crypto::Hash256& _device) const noexcept;
  [[nodiscard]] bool IsCovered(const Peer& _peer, const Crypto::Hash256& _change) const noexcept;
  static void AskRoundOf(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void RunRound(const Crypto::Hash256& _device, Peer& _peer, std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  /// False if the question could not be put yet.
  [[nodiscard]] bool Ask(const Crypto::Hash256& _device, Peer& _peer, std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept;
  void OnNoAnswer(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void TakeAnswer(Peer& _peer, std::span<const std::uint8_t> _record, std::uint64_t _nowNanoseconds) noexcept;
  void EndRound(Peer& _peer, RoundEnd _end, std::uint64_t _nowNanoseconds) noexcept;
  void TakeChangedObjects(Peer& _peer) noexcept;
  void GiveNotices(std::uint64_t _nowNanoseconds, Ipc::Connection& _runtime) noexcept;
  [[nodiscard]] std::size_t RoundCount() const noexcept;

  ObjectStorage& m_storage;
  RecordPlaces m_places;
  std::map<Crypto::Hash256, Peer> m_peers;
  std::uint64_t m_keyEventDropCount = 0;
  /// The key events held that are not suspensions. One that is new here can make a spent event count again.
  std::set<Crypto::Hash256> m_weightyEvents;
  std::size_t m_keyEventsSeen = 0;
  bool m_isBrokerGone = false;

  // What the runtime is to be told, once it is durable.
  std::set<Crypto::Hash256> m_changedObjects;
  std::set<Crypto::Hash256> m_changedStates;
  std::uint64_t m_noticeReceipt = 0;
  std::map<Ipc::OutgoingCallId, Notice> m_noticesOut;
};

} // namespace Neuron::ObjectStoreCore
