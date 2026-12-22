// BrokerCore/CallSending.h
//
// A call that the runtime sends to an active object (ADR-050; Design/Failure.md, "Intents and safe retries"). The broker
// checks what the caller holds and what may leave, signs the call, and for the first send of an intent makes its number
// durable before a byte of it leaves.
#pragma once

#include "BrokerCore/CallReceiving.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"
#include "Session/SessionEvent.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

class CallSending
{
public:
  /// Both outlive this.
  CallSending(ServingParts& _parts, CallReceiving& _receiving) noexcept;

  void Serve(Ipc::IncomingCallId _call, Encoding::SendCall&& _sending, std::uint64_t _deadlineNanoseconds) noexcept;

private:
  struct Sending
  {
    Ipc::IncomingCallId call;
    Encoding::SendCall asked;
    std::uint64_t deadlineNanoseconds = 0;
    Encoding::PeerCall signedCall;
  };

  /// Whether the call may be made and may leave, or the detail that says why not. None when a creation is missing.
  [[nodiscard]] std::optional<std::expected<void, std::uint32_t>> Judge(const Encoding::SendCall& _asked, bool _isLast) noexcept;
  void Dispatch(const std::shared_ptr<Sending>& _sending) noexcept;
  /// Checks once more, and makes the signed call. False when it was answered instead.
  [[nodiscard]] bool Sign(Sending& _sending, const std::optional<Encoding::ChainPlace>& _place) noexcept;
  void CommitAndSend(const std::shared_ptr<Sending>& _sending) noexcept;
  void Send(const std::shared_ptr<Sending>& _sending) noexcept;
  void Finish(const std::shared_ptr<Sending>& _sending, const Encoding::PeerCallAnswer& _answer) noexcept;

  void Say(const Sending& _sending, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept;
  void End(const Sending& _sending, PCode::Outcome _outcome, std::uint32_t _detail = 0) noexcept;

  ServingParts& m_parts;
  CallReceiving& m_receiving;
};

} // namespace Neuron::BrokerCore
