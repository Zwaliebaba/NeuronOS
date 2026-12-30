// BrokerCore/CallSending.h
//
// A call that the runtime sends to an active object (ADR-050; Design/Failure.md, "Intents and safe retries"). The broker
// checks what the caller holds and what may leave, signs the call, and for the first send of an intent makes its number
// durable before a byte of it leaves.
//
// A call to the object of a task asks for something to leave your devices. It goes to the device that decides the task,
// whose effects journal serves it (BrokerCore/EffectsJournal.h). Data that an export decision lets leave is sent from
// here, after that device was asked: this is the second of the two places that hand anything to BrokerCore/Outside.h.
#pragma once

#include "BrokerCore/CallReceiving.h"
#include "BrokerCore/Outside.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/Effect.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"
#include "Session/SessionEvent.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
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
    /// Of an order that only sends data: the order. What goes to the device that decides the task is the question
    /// whether it may leave, and the data leaves from here.
    std::optional<Encoding::EffectOrder> data;
  };

  /// Whether the call may be made and may leave, or the detail that says why not. None when a creation is missing.
  [[nodiscard]] std::optional<std::expected<void, std::uint32_t>> Judge(const Encoding::SendCall& _asked, bool _isLast) noexcept;
  /// The same for a call to the object of a task, which asks for something to leave your devices (ADR-088).
  [[nodiscard]] std::optional<std::expected<void, std::uint32_t>> JudgeTaskCall(const Encoding::SendCall& _asked,
                                                                                const Encoding::CreateObject& _task, bool _isLast) noexcept;
  /// Whether everything the call names is of the task of the instance that makes it.
  [[nodiscard]] std::optional<std::expected<void, std::uint32_t>> JudgeLabel(const Encoding::SendCall& _asked, bool _isLast) noexcept;
  /// Of an order that only sends data, keeps the order here and makes the call the question whether it may leave.
  void TurnIntoQuestion(Sending& _sending) noexcept;
  /// Names the delegation an agent works by now in a call that names none, or says why there is none that counts.
  [[nodiscard]] std::expected<void, Refusal> NameDelegation(Encoding::SendCall& _asked) const noexcept;
  void CheckAndDispatch(const std::shared_ptr<Sending>& _sending) noexcept;
  void Dispatch(const std::shared_ptr<Sending>& _sending) noexcept;
  /// Sends the data of an order, once the device that decides its task has said that it may leave.
  void SendData(const std::shared_ptr<Sending>& _sending, std::span<const std::uint8_t> _permit) noexcept;
  /// Whether it may still go, noted as an agent's use where it is one, and then the only place where data leaves.
  void HandToOutside(const std::shared_ptr<Sending>& _sending, const Encoding::ExportPermit& _permit) noexcept;
  /// Why the data of an order may not leave after all, by what is known now.
  struct Withheld
  {
    PCode::Outcome outcome = PCode::Outcome::Rejected;
    std::uint32_t detail = 0;
  };
  [[nodiscard]] std::optional<Withheld> WhyWithheld(const Sending& _sending, const Encoding::ExportPermit& _permit) noexcept;
  /// What the machine answered, held against the evidence that the call asked for (ADR-092). Nothing of a result that
  /// falls short of it reaches the runtime.
  void TakeResult(const std::shared_ptr<Sending>& _sending, OutsideAnswer&& _answer) noexcept;
  /// Has the runtime run the component again, and says the result if it is the same.
  void CheckResult(const std::shared_ptr<Sending>& _sending, OutsideAnswer&& _answer) noexcept;
  void SayResult(const Sending& _sending, OutsideAnswer&& _answer) noexcept;
  /// Checks once more, and makes the signed call. False when it was answered instead.
  [[nodiscard]] bool Sign(Sending& _sending, const std::optional<Encoding::ChainPlace>& _place) noexcept;
  void CommitAndSend(const std::shared_ptr<Sending>& _sending) noexcept;
  void Send(const std::shared_ptr<Sending>& _sending) noexcept;
  void Finish(const std::shared_ptr<Sending>& _sending, const Encoding::PeerCallAnswer& _answer) noexcept;

  void Say(const Sending& _sending, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept;
  void End(const Sending& _sending, PCode::Outcome _outcome, std::uint32_t _detail = 0) noexcept;
  /// Ends a call that could not be handed to its receiver: unreachable, with detail 86 where that device is here locked.
  void EndNotSent(const Sending& _sending) noexcept;

  ServingParts& m_parts;
  CallReceiving& m_receiving;
};

} // namespace Neuron::BrokerCore
