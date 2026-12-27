// ObjectStoreCore/ObjectStore.h
//
// The object store as a process (Design/Platform.md, "What NeuronCore is on a machine"; ADR-055). It has a channel to
// the launcher, to the identity broker and to the runtime, and the installation's storage, and nothing else.
//
// It answers a call only once everything the answer rests on is durable. If its byte store fails, or holds what it
// can't read, it ends without answering. What is durable is what there is, and the launcher starts the installation's
// services again, unless the store is one that no start can help.
#pragma once

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Ipc/ChannelLink.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/NodeKeeper.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/StoreSync.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <deque>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How long before a caller waits no longer it is told that an item can't be had (Design/Failure.md): so it hears that, and
/// not that nothing was said.
inline constexpr std::uint64_t FETCH_ANSWER_NANOSECONDS = 100'000'000;

/// How the object store ends. Besides these it ends with Encoding::STATUS_STORE_DAMAGED and Encoding::STATUS_STORE_UNREAD,
/// which the launcher knows: the same comes back at every start, until somebody has put the store right.
inline constexpr std::uint32_t EXIT_STOPPED = 0;      // when it was asked, with everything durable
inline constexpr std::uint32_t EXIT_NOT_STARTED = 1;  // it was not started as a service is
inline constexpr std::uint32_t EXIT_STORE_FAILED = 2; // the platform's byte store did, and may do better next time

class ObjectStore final : public Platform::Program
{
public:
  /// The port outlives this.
  explicit ObjectStore(Platform::Port& _port, std::uint64_t _heldBytesMax = HELD_BYTES_MAX, const RewriteRule& _rule = {},
                       const HistoryRule& _history = {}, const DayCountRule& _days = {}) noexcept;
  ~ObjectStore() override;

  ObjectStore(const ObjectStore&) = delete;
  ObjectStore& operator=(const ObjectStore&) = delete;
  ObjectStore(ObjectStore&&) = delete;
  ObjectStore& operator=(ObjectStore&&) = delete;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  /// An answer that is made, and waits for what it rests on to be durable.
  struct HeldAnswer
  {
    Ipc::ChannelLink* link = nullptr;
    Ipc::IncomingCallId call{};
    std::uint64_t receipt = 0;
    std::vector<std::uint8_t> record;
    /// For a caller that left no room for the record: how it went, and no more.
    std::vector<std::uint8_t> shortRecord;
  };

  /// A call that is being answered. It is answered at once, unless its answer carries stored items that have to be read, or
  /// an item that another device may have.
  struct OpenCall
  {
    Ipc::ChannelLink* link = nullptr;
    Ipc::IncomingCallId call{};
    std::uint64_t deadlineNanoseconds = 0;
    std::variant<Encoding::BrokerToStore, Encoding::RuntimeToStore> request;
    ItemReading reading;
    bool isFetching = false; // it was asked of the other devices
    bool isWaitedFor = true; // false once it is answered without what is not here
  };

  void TakeLauncherCalls() noexcept;
  void TakeServiceCalls() noexcept;
  /// What a call that is not answered yet waits for.
  enum class Waits : std::uint8_t
  {
    ForNothing, // it is answered
    ForReading, // for something the answer carries to be read from the byte store
    ForFetching // for an item to come from another device
  };

  void OnServiceCall(Ipc::ChannelLink& _link, const Ipc::CallArrived& _arrived) noexcept;
  [[nodiscard]] Waits Answer(OpenCall& _open) noexcept;
  /// Puts a call where it is gone on with, unless it is answered.
  void AnswerOrWait(OpenCall _open) noexcept;
  /// Answers the calls whose item has come, or can't.
  void AdvanceFetching() noexcept;
  /// Reads for the calls that wait for it and answers them, one after another: so what is read and not yet given is one
  /// answer's at most.
  void AdvanceReading() noexcept;
  /// Reads back an item that a pinned task needs, one in a turn and only while no call waits to be read for.
  void ReadBack() noexcept;
  /// Goes on with writing the store anew (ADR-114), and says how it went when it is over.
  void AdvanceRewrite() noexcept;
  /// Answers the calls that waited while nothing was taken.
  void AnswerHeldCalls() noexcept;
  /// Hands a call to the store of a storage node, which answers it in its own time (ADR-082).
  void ServeNode(Ipc::ChannelLink& _link, Ipc::IncomingCallId _call, const Encoding::ServeNode& _request) noexcept;
  void GiveNodeAnswers() noexcept;
  static void Refuse(Ipc::ChannelLink& _link, Ipc::IncomingCallId _call) noexcept;
  static void GiveAnswer(HeldAnswer& _held) noexcept;
  void GiveAnswers() noexcept;
  [[nodiscard]] Platform::NextTurn EndTurn() noexcept;
  [[nodiscard]] Platform::NextTurn EndForFailure(const StorageFailure& _failure) noexcept;
  void Say(std::initializer_list<std::string_view> _parts) noexcept;

  Platform::Port& m_port;
  ObjectStorage m_storage;
  StoreSync m_sync;
  /// A storage node's store, which has a byte store of its own once a broker asks for it.
  NodeKeeper m_node;
  std::map<std::uint64_t, std::pair<Ipc::ChannelLink*, Ipc::IncomingCallId>> m_nodeCalls; // by the number each was handed over with
  std::uint64_t m_nodeCallCount = 0;
  std::unique_ptr<Ipc::ChannelLink> m_launcher;
  std::unique_ptr<Ipc::ChannelLink> m_broker;
  std::unique_ptr<Ipc::ChannelLink> m_runtime;
  std::deque<OpenCall> m_openCalls; // the first of them is being read for
  /// Calls that came while nothing is taken, in their order (ADR-114). They are no more than a service may have here.
  std::deque<OpenCall> m_heldCalls;
  std::vector<OpenCall> m_fetchingCalls;
  bool m_isFetchToAsk = false; // a call came to wait for a fetch after sync had its part of the turn
  /// What is being read back, while no call is read for.
  std::optional<std::pair<ContentKeeping::StoredItem, ItemReading>> m_readingBack;
  std::deque<HeldAnswer> m_answers; // their receipts never go down
  std::optional<Ipc::IncomingCallId> m_stopCall;
  std::uint64_t m_rewriteCount = 0; // of the store, when the readings under way were begun
  bool m_isRewriteToGoOn = false;
};

} // namespace Neuron::ObjectStoreCore
