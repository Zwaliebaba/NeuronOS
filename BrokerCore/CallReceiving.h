// BrokerCore/CallReceiving.h
//
// A call that arrived from one of your devices, this one included (ADR-050; Design/Components.md, "What a call carries").
// Its signature is checked before the call is read, everything it claims is checked before the runtime sees it, and what
// comes back is checked before it leaves. A call to the object of a task is served here, by the task's effects journal.
#pragma once

#include "BrokerCore/EffectsJournal.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RuntimeBrokerCalls.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>

namespace Neuron::BrokerCore
{

class CallReceiving
{
public:
  using OnAnswer = std::function<void(Encoding::PeerCallAnswer&&)>;

  /// The parts outlive this.
  explicit CallReceiving(ServingParts& _parts) noexcept;

  /// `_from` is the device the session names, or this one. The answer comes in one call of the continuation, and not at
  /// all where the caller's deadline has passed before it could.
  void Receive(const Crypto::Hash256& _from, Encoding::PeerCall&& _arrived, OnAnswer&& _onAnswer) noexcept;

private:
  struct Refused
  {
    PCode::Outcome outcome = PCode::Outcome::Rejected;
    std::uint32_t detail = 0;
  };
  struct Received
  {
    Encoding::CallRecord call;
    Encoding::ServeCall serve;
    std::uint64_t deadlineNanoseconds = 0;
    OnAnswer onAnswer;
  };

  [[nodiscard]] std::expected<Encoding::CallRecord, Refused> Authenticate(const Crypto::Hash256& _from,
                                                                          const Encoding::PeerCall& _arrived) noexcept;
  /// Has the audit log begin the use where an agent calls, and then goes on.
  void Begin(const std::shared_ptr<Received>& _received) noexcept;
  void CheckAndServe(const std::shared_ptr<Received>& _received, const Encoding::Principal& _caller) noexcept;
  [[nodiscard]] std::expected<void, Refusal> Judge(Received& _received) const noexcept;
  void Serve(const std::shared_ptr<Received>& _received) noexcept;
  /// Whether a call to the object of a task may be served as far as who calls goes. One that asks for something to leave
  /// your devices is privileged: a device that has heard too little of the others lately takes none, and says so before
  /// it says anything about the intent (Design/Identity.md, "When a suspension bites").
  [[nodiscard]] bool IsTaskCallAccepted(const Encoding::CallRecord& _call) const noexcept;
  /// A call to the object of a task, which no runtime serves: it goes to the task's effects journal (ADR-088).
  void ServeTask(const std::shared_ptr<Received>& _received) noexcept;
  void Finish(const std::shared_ptr<Received>& _received, Encoding::BrokerToRuntimeAnswer&& _answer) noexcept;
  static void Refuse(const OnAnswer& _onAnswer, const Refused& _refused) noexcept;

  ServingParts& m_parts;
  EffectsJournal m_journal;
};

} // namespace Neuron::BrokerCore
