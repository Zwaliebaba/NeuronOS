// BrokerCore/StoreQuestions.h
//
// What the object store asks of the broker, and what another device asks of the store (ADR-050, ADR-111). Everything that
// sync brings about your identity is judged here before the store keeps it, and everything it sends passes the egress
// check here.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "BrokerCore/SyncScopeFinder.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/PeerMessages.h"
#include "Ipc/CallEvent.h"

#include <cstdint>
#include <functional>
#include <set>

namespace Neuron::BrokerCore
{

class StoreQuestions
{
public:
  using OnAnswer = std::function<void(Encoding::PeerSyncAnswer&&)>;

  /// The parts outlive this.
  explicit StoreQuestions(ServingParts& _parts) noexcept;

  void Serve(Ipc::IncomingCallId _call, const Encoding::TakeKeyEvents& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::TakeCredentials& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::TakeChain& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, Encoding::CarrySync&& _question, std::uint64_t _deadlineNanoseconds) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::ReadSyncScope& _question) noexcept;

  /// Hands another device's message to the store, and its answer to the continuation. `_isLocked` says that the device
  /// came as a locked one (ADR-144): the store answers it as it answers the device, and is told to keep nothing of
  /// what it states.
  void Receive(const Crypto::Hash256& _from, bool _isLocked, Encoding::PeerSync&& _arrived, OnAnswer&& _onAnswer) noexcept;

private:
  void Say(Ipc::IncomingCallId _call, Encoding::StoreToBrokerAnswer&& _answer) noexcept;
  void Reject(Ipc::IncomingCallId _call, std::uint32_t _detail) noexcept;
  void Carry(Ipc::IncomingCallId _call, Encoding::CarrySync& _question, std::uint64_t _deadlineNanoseconds) noexcept;

  void HandToStore(const Crypto::Hash256& _from, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                   const OnAnswer& _onAnswer) noexcept;

  ServingParts& m_parts;
  SyncScopeFinder m_scopes;
  /// The devices to which a message of the round that is under way went over a session they have as a locked device
  /// (ADR-144). What such a round read makes nothing fresh here. At most one entry for each device of the log.
  std::set<Crypto::Hash256> m_carriedLocked;
};

} // namespace Neuron::BrokerCore
