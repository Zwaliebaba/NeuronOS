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
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/StoreSync.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <deque>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How the object store ends. Besides these it ends with Encoding::STATUS_STORE_DAMAGED and Encoding::STATUS_STORE_UNREAD,
/// which the launcher knows: the same comes back at every start, until somebody has put the store right.
inline constexpr std::uint32_t EXIT_STOPPED = 0;      // when it was asked, with everything durable
inline constexpr std::uint32_t EXIT_NOT_STARTED = 1;  // it was not started as a service is
inline constexpr std::uint32_t EXIT_STORE_FAILED = 2; // the platform's byte store did, and may do better next time

class ObjectStore final : public Platform::Program
{
public:
  /// The port outlives this.
  explicit ObjectStore(Platform::Port& _port, std::uint64_t _heldBytesMax = HELD_BYTES_MAX) noexcept;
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

  /// A call that is being answered. It is answered at once, unless its answer carries stored items that have to be read.
  struct OpenCall
  {
    Ipc::ChannelLink* link = nullptr;
    Ipc::IncomingCallId call{};
    std::uint64_t deadlineNanoseconds = 0;
    std::variant<Encoding::BrokerToStore, Encoding::RuntimeToStore> request;
    ItemReading reading;
  };

  void TakeLauncherCalls() noexcept;
  void TakeServiceCalls() noexcept;
  void OnServiceCall(Ipc::ChannelLink& _link, const Ipc::CallArrived& _arrived) noexcept;
  /// False while something the answer carries has not been read.
  [[nodiscard]] bool Answer(OpenCall& _open) noexcept;
  /// Reads for the calls that wait for it and answers them, one after another: so what is read and not yet given is one
  /// answer's at most.
  void AdvanceReading() noexcept;
  static void Refuse(Ipc::ChannelLink& _link, Ipc::IncomingCallId _call) noexcept;
  static void GiveAnswer(HeldAnswer& _held) noexcept;
  void GiveAnswers() noexcept;
  [[nodiscard]] Platform::NextTurn EndTurn() noexcept;
  [[nodiscard]] Platform::NextTurn EndForFailure(const StorageFailure& _failure) noexcept;
  void Say(std::initializer_list<std::string_view> _parts) noexcept;

  Platform::Port& m_port;
  ObjectStorage m_storage;
  StoreSync m_sync;
  std::unique_ptr<Ipc::ChannelLink> m_launcher;
  std::unique_ptr<Ipc::ChannelLink> m_broker;
  std::unique_ptr<Ipc::ChannelLink> m_runtime;
  std::deque<OpenCall> m_openCalls; // the first of them is being read for
  std::deque<HeldAnswer> m_answers; // their receipts never go down
  std::optional<Ipc::IncomingCallId> m_stopCall;
};

} // namespace Neuron::ObjectStoreCore
