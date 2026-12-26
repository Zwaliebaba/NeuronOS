// BrokerCore/CallReceiving.cpp
#include "pch.h"
#include "BrokerCore/CallReceiving.h"
#include "BrokerCore/AuditLog.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Encoding/Credentials.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"

#include <algorithm>
#include <limits>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

/// What the runtime's answer has beside the values: the handles, and the record's own fields.
constexpr std::uint32_t SERVED_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::PEER_CALL_BYTES_MAX);

/// The record that is sent beside every answer that has nothing to show.
[[nodiscard]] std::vector<std::uint8_t> NoCredentials() noexcept
{
  return Encoding::WriteCredentials({}).value_or(std::vector<std::uint8_t>{});
}

} // namespace

CallReceiving::CallReceiving(ServingParts& _parts) noexcept
  : m_parts(_parts),
    m_journal(_parts)
{
}

void CallReceiving::Refuse(const OnAnswer& _onAnswer, const Refused& _refused) noexcept
{
  auto answer =
    Encoding::WriteAnswerRecord({.outcome = _refused.outcome, .detail = _refused.detail, .isWorkOwed = false, .handles = {}, .values = {}});
  _onAnswer({.answer = std::move(answer).value_or(std::vector<std::uint8_t>{}), .credentials = NoCredentials()});
}

std::expected<Encoding::CallRecord, CallReceiving::Refused> CallReceiving::Authenticate(const Crypto::Hash256& _from,
                                                                                        const Encoding::PeerCall& _arrived) noexcept
{
  const auto refuse = [](std::uint32_t _detail) { return std::unexpected(Refused{.detail = _detail}); };
  LocalIdentity& identity = m_parts.identity;
  const std::uint32_t notAuthentic = DetailOf(PCode::Detail::CapabilityInvalid);
  if (!identity.log.IsAccepted(_from))
  {
    return refuse(DetailOf(Refusal::Revoked));
  }

  // The credentials first: the certificate of the key that signed may be among them. Each is signed by itself, and the
  // book checks that before it reads one.
  if (!_arrived.credentials.empty())
  {
    const auto credentials = Encoding::ReadCredentials(_arrived.credentials);
    if (!credentials)
    {
      return refuse(DetailOf(PCode::Detail::BadValue));
    }
    static_cast<void>(TakeCredentials(m_parts, *credentials));
  }

  const auto signatures = Encoding::ReadSignatureRecord(_arrived.signatures);
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, _arrived.call);
  const Crypto::Hash256 subject = _arrived.place ? Encoding::LinkOf(_from, *_arrived.place, Encoding::LinkKind::Call, name) : name;
  if (!signatures || signatures->groups.size() != 1 || signatures->subject != subject)
  {
    return refuse(notAuthentic);
  }
  const Encoding::GroupSignature& signature = signatures->groups.front();
  const Encoding::KeyGroup* keys = identity.log.FindWorkingKeys(signature.keyGroup);
  if (keys == nullptr)
  {
    return refuse(DetailOf(Encoding::ServiceDetail::TooFarBehind));
  }
  const std::vector<Crypto::Hash256> certificates = identity.log.CertificatesOf(_from, *keys);
  if (certificates.empty())
  {
    return refuse(notAuthentic);
  }
  switch (CheckGroup(*keys, subject, signature))
  {
  case SignatureVerdict::Holds:
    break;
  case SignatureVerdict::Fails:
    return refuse(notAuthentic);
  case SignatureVerdict::Unsupported:
    return std::unexpected(Refused{.outcome = PCode::Outcome::UnsupportedVersion});
  }

  // From here on the bytes are those that the device signed.
  auto call = Encoding::ReadCallRecord(_arrived.call);
  if (!call)
  {
    return std::unexpected(call.error() == Encoding::EncodingFault::UnsupportedVersion
                             ? Refused{.outcome = PCode::Outcome::UnsupportedVersion}
                             : Refused{.detail = DetailOf(PCode::Detail::BadValue)});
  }
  const Encoding::MachineRoute& route = call->route;
  if (route.signer.device != _from || std::ranges::find(certificates, route.signer.certificate) == certificates.end() ||
      route.place != _arrived.place || route.receiver != identity.Self())
  {
    return refuse(notAuthentic);
  }
  if (const auto signer = identity.authority.CheckSigner(route.signer); !signer)
  {
    return refuse(DetailOf(signer.error()));
  }
  if (!identity.clock.TakeSignedTime(route.signedAtNanoseconds))
  {
    static_cast<void>(
      m_parts.port.WriteLine("The broker refused a call: the clock of the device that signed it is far ahead.").has_value());
    return refuse(DetailOf(PCode::Detail::BadValue));
  }
  return std::move(*call);
}

void CallReceiving::Receive(const Crypto::Hash256& _from, Encoding::PeerCall&& _arrived, OnAnswer&& _onAnswer) noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  auto call = Authenticate(_from, _arrived);
  if (!call)
  {
    Refuse(_onAnswer, call.error());
    return;
  }
  auto received = std::make_shared<Received>();
  received->call = std::move(*call);
  received->onAnswer = std::move(_onAnswer);
  const std::uint64_t timeLeft = received->call.route.timeLeftNanoseconds;
  received->deadlineNanoseconds = timeLeft < Ipc::NO_DEADLINE - now ? now + timeLeft : Ipc::NO_DEADLINE - 1;

  Begin(received);
}

void CallReceiving::Begin(const std::shared_ptr<Received>& _received) noexcept
{
  // The journal of a task notes what is asked of it by itself.
  const Encoding::MachineRoute& route = _received->call.route;
  const Encoding::Principal caller = m_parts.identity.authority.CallerOf(route.capability.delegation, route.signer.device);
  BeginUse(m_parts, caller,
           [this, received = _received, caller](bool _isBegun)
           {
             if (_isBegun)
             {
               CheckAndServe(received, caller);
             }
             else
             {
               Refuse(received->onAnswer, {.detail = DetailOf(Encoding::ServiceDetail::TrailNotKept)});
             }
           });
}

void CallReceiving::CheckAndServe(const std::shared_ptr<Received>& _received, const Encoding::Principal& _caller) noexcept
{
  m_parts.checks.Run(
    [this, received = _received, _caller](bool _isLast)
    {
      if (_caller.kind != Encoding::PrincipalKind::Agent)
      {
        // The delegation may have come in since. An agent's use is begun as one before it is served.
        const Encoding::MachineRoute& route = received->call.route;
        if (m_parts.identity.authority.CallerOf(route.capability.delegation, route.signer.device).kind == Encoding::PrincipalKind::Agent)
        {
          Begin(received);
          return CheckStep::Done;
        }
      }
      const auto note = [&](std::uint32_t _detail)
      {
        const Encoding::CallRecord& call = received->call;
        NoteUse(m_parts, _caller,
                {.agent = {},
                 .kind = Encoding::AuditUseKind::CallServed,
                 .object = call.route.capability.object,
                 .interfaceHash = call.interfaceHash,
                 .operation = call.operation,
                 .detail = _detail});
      };
      const Encoding::CreateObject* callee = m_parts.identity.creations.Find(received->call.route.capability.object);
      if (callee == nullptr && !_isLast && !m_parts.identity.creations.IsAbsent(received->call.route.capability.object))
      {
        return CheckStep::NeedsCreations; // what it is decides who serves it
      }
      if (callee != nullptr && IsTaskObject(*callee))
      {
        // A call to a task's object cites no delegation, and is refused if it does.
        note(DetailOf(PCode::Detail::BadValue));
        if (IsTaskCallAccepted(received->call))
        {
          ServeTask(received);
        }
        else
        {
          Refuse(received->onAnswer, {.detail = DetailOf(Encoding::ServiceDetail::ViewNotFresh)});
        }
        return CheckStep::Done;
      }
      const auto judged = Judge(*received);
      if (judged)
      {
        note(0);
        Serve(received);
        return CheckStep::Done;
      }
      if (judged.error() == Refusal::CreationMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      note(DetailOf(judged.error()));
      Refuse(received->onAnswer, {.detail = DetailOf(judged.error())});
      return CheckStep::Done;
    });
}

std::expected<void, Refusal> CallReceiving::Judge(Received& _received) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::MachineRoute& route = _received.call.route;
  const Crypto::Hash256& object = route.capability.object;

  // Who calls: whoever holds the token or is the agent, and where there is none the device itself.
  Encoding::Principal caller{.kind = Encoding::PrincipalKind::Device, .name = route.signer.device};
  if (route.capability.delegation)
  {
    const auto holder = identity.authority.HolderOf(*route.capability.delegation);
    if (!holder)
    {
      return std::unexpected(Refusal::NotHeld);
    }
    caller = *holder;
  }
  auto granted = identity.authority.FindGrant(caller, route.signer.device, route.capability);
  if (!granted)
  {
    return std::unexpected(granted.error());
  }
  if ((granted->rights & Encoding::RIGHT_INVOKE) == 0)
  {
    return std::unexpected(Refusal::Invalid);
  }
  if (const auto hosting = identity.authority.FindHosting(object, identity.Self()); !hosting)
  {
    return std::unexpected(hosting.error());
  }

  const Encoding::Principal callee{.kind = Encoding::PrincipalKind::ActiveObject, .name = object};
  auto passed = identity.authority.FindPassedGrants(callee, identity.Self(), route.passedHandles, object);
  if (!passed)
  {
    return std::unexpected(passed.error());
  }

  _received.serve.callerDevice = route.signer.device;
  _received.serve.caller = caller;
  _received.serve.capability = *granted;
  _received.serve.passedHandles = std::move(*passed);
  return {};
}

bool CallReceiving::IsTaskCallAccepted(const Encoding::CallRecord& _call) const noexcept
{
  if (_call.operation != Encoding::EFFECT_OPERATION && _call.operation != Encoding::EXPORT_OPERATION)
  {
    return true; // what is yours alone to ask is judged by the journal
  }
  const LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& from = _call.route.signer.device;
  return from == identity.Self() ? identity.IsViewFresh() : identity.IsCallerAccepted(from, Rules::CallKind::Privileged);
}

void CallReceiving::ServeTask(const std::shared_ptr<Received>& _received) noexcept
{
  const auto fingerprint = Encoding::FingerprintOf(_received->call);
  if (!fingerprint)
  {
    Refuse(_received->onAnswer, {.detail = DetailOf(PCode::Detail::BadValue)});
    return;
  }
  const std::uint32_t answerBytesMax = _received->call.route.answerBytesMax;
  m_journal.Take(std::move(_received->call), *fingerprint, _received->deadlineNanoseconds,
                 [onAnswer = std::move(_received->onAnswer), answerBytesMax](Encoding::AnswerRecord&& _answer)
                 {
                   const PCode::Outcome outcome = _answer.outcome;
                   auto record = Encoding::WriteAnswerRecord(_answer);
                   if (!record || record->size() > answerBytesMax)
                   {
                     // What was done stays done, and the caller asks again for what it said.
                     const bool hasNoEffect = PCode::EffectOf(outcome) == PCode::Effect::None;
                     Refuse(onAnswer, {.outcome = hasNoEffect ? outcome : PCode::Outcome::NeedsChecking,
                                       .detail = DetailOf(PCode::Detail::ResultTooLarge)});
                     return;
                   }
                   onAnswer({.answer = std::move(*record), .credentials = NoCredentials()});
                 });
}

void CallReceiving::Serve(const std::shared_ptr<Received>& _received) noexcept
{
  Encoding::CallRecord& call = _received->call;
  Encoding::ServeCall& serve = _received->serve;
  const auto fingerprint = Encoding::FingerprintOf(call);
  if (!fingerprint)
  {
    Refuse(_received->onAnswer, {.detail = DetailOf(PCode::Detail::BadValue)});
    return;
  }
  serve.interfaceHash = call.interfaceHash;
  serve.operation = call.operation;
  serve.purpose = call.purpose;
  serve.evidence = call.evidence;
  serve.fingerprint = *fingerprint;
  // Which device the intent was first sent to is the caller's to say, beneath its signature (ADR-116).
  const auto* const retry = std::get_if<Encoding::Retry>(&call.purpose);
  const auto* const lookUp = std::get_if<Encoding::LookUp>(&call.purpose);
  const Crypto::Hash256& self = m_parts.identity.Self();
  serve.isBoundHere = (retry == nullptr || retry->boundTo == self) && (lookUp == nullptr || lookUp->boundTo == self);
  serve.values = std::move(call.values);
  // The runtime judges the end of the intent by this device's time, which is the broker's to say (ADR-115).
  serve.timeNanoseconds = m_parts.identity.clock.NowNanoseconds();
  auto record = Encoding::WriteBrokerToRuntime(std::move(serve));
  if (!record)
  {
    Refuse(_received->onAnswer, {.detail = DetailOf(PCode::Detail::TooLarge)});
    return;
  }
  m_parts.runtime.Call(std::move(*record), std::min(call.route.answerBytesMax, SERVED_ANSWER_BYTES_MAX), _received->deadlineNanoseconds,
                       [this, _received](CallResult&& _result)
                       {
                         if (const auto* end = std::get_if<Ipc::CallEnd>(&_result))
                         {
                           const bool hasNotRun = *end == Ipc::CallEnd::NotStarted || *end == Ipc::CallEnd::NotSent;
                           Refuse(_received->onAnswer, {.outcome = hasNotRun ? PCode::Outcome::Busy : PCode::Outcome::TimedOut});
                           return;
                         }
                         auto answer = Encoding::ReadBrokerToRuntimeAnswer(std::get<std::vector<std::uint8_t>>(_result));
                         if (!answer || !Encoding::AnswersRequest(*answer, Encoding::BrokerToRuntime{Encoding::ServeCall{}}))
                         {
                           Refuse(_received->onAnswer,
                                  {.outcome = PCode::Outcome::NeedsChecking, .detail = DetailOf(PCode::Detail::Faulted)});
                           return;
                         }
                         Finish(_received, std::move(*answer));
                       });
}

void CallReceiving::Finish(const std::shared_ptr<Received>& _received, Encoding::BrokerToRuntimeAnswer&& _answer) noexcept
{
  if (PCode::EffectOf(_answer.outcome) != PCode::Effect::Done || !_answer.results)
  {
    Refuse(_received->onAnswer, {.outcome = _answer.outcome, .detail = _answer.detail});
    return;
  }
  auto served = std::make_shared<Encoding::BrokerToRuntimeAnswer>(std::move(_answer));
  // What can't be handed back can't be undone either, unless the call only read.
  const PCode::Outcome withheld =
    std::holds_alternative<Encoding::ReadPurpose>(_received->call.purpose) ? PCode::Outcome::Rejected : PCode::Outcome::NeedsChecking;
  m_parts.checks.Run(
    [this, _received, served, withheld](bool _isLast)
    {
      const LocalIdentity& identity = m_parts.identity;
      const Encoding::MachineRoute& route = _received->call.route;
      Encoding::CallServed& result = std::get<Encoding::CallServed>(*served->results);
      const auto handed =
        identity.authority.FindPassedGrants(_received->serve.caller, route.signer.device, result.handles, route.capability.object);
      if (!handed)
      {
        if (handed.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        Refuse(_received->onAnswer, {.outcome = withheld, .detail = DetailOf(handed.error())});
        return CheckStep::Done;
      }
      std::vector<Encoding::Delegation> delegations;
      for (const Encoding::GrantedCapability& granted : *handed)
      {
        if (granted.capability.delegation)
        {
          delegations.push_back(*granted.capability.delegation);
        }
      }

      Encoding::PeerCallAnswer answer{.answer = {}, .credentials = NoCredentials()};
      if (!delegations.empty())
      {
        const auto collected = identity.credentials.Collect(identity.signer->Name().certificate, delegations);
        auto written =
          collected ? Encoding::WriteCredentials(*collected)
                    : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::TooLarge));
        if (!written)
        {
          Refuse(_received->onAnswer, {.outcome = withheld, .detail = DetailOf(PCode::Detail::ResultTooLarge)});
          return CheckStep::Done;
        }
        answer.credentials = std::move(*written);
      }
      auto record = Encoding::WriteAnswerRecord({.outcome = served->outcome,
                                                 .detail = served->detail,
                                                 .isWorkOwed = result.isWorkOwed,
                                                 .handles = std::move(result.handles),
                                                 .values = std::move(result.values)});
      if (!record || record->size() > route.answerBytesMax)
      {
        Refuse(_received->onAnswer, {.outcome = withheld, .detail = DetailOf(PCode::Detail::ResultTooLarge)});
        return CheckStep::Done;
      }
      answer.answer = std::move(*record);
      _received->onAnswer(std::move(answer));
      return CheckStep::Done;
    });
}

} // namespace Neuron::BrokerCore
