// BrokerCore/CallSending.cpp
#include "pch.h"
#include "BrokerCore/CallSending.h"
#include "BrokerCore/AuditLog.h"
#include "BrokerCore/Outside.h"
#include "BrokerCore/RegionLimits.h"
#include "BrokerCore/Restoring.h"
#include "Crypto/HashKind.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Credentials.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/SigningChain.h"
#include "PCode/ComponentShape.h"
#include "Rules/DecidedOrder.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

/// The runtime answers a check with yes or no.
constexpr std::uint32_t CHECK_ANSWER_BYTES_MAX = 4096;

/// Whether the order asks for a run that a result can come of, as far as its terms say. Whether the component is of the
/// shape in them shows only in an instance (ADR-142).
[[nodiscard]] bool AsksForARun(const Encoding::EffectOrder& _order) noexcept
{
  if (_order.interfaceHash != Encoding::RunInterface() || _order.fields.size() != Encoding::RUN_FIELD_COUNT)
  {
    return false;
  }
  const auto terms = Encoding::ReadRunTerms(_order.fields[Encoding::RUN_TERMS_FIELD].bytes);
  return terms && std::ranges::any_of(terms->shape.interfaces,
                                      [&terms](const PCode::InterfaceShape& _one)
                                      {
                                        return _one.role == PCode::InterfaceRole::Exported && _one.hash == terms->interfaceHash &&
                                               terms->operation < _one.operations.size();
                                      });
}

/// Whether any answer to an order that sends data can be the evidence that was asked for (ADR-092). No secure hardware is
/// accepted yet, and only what a component computed can be run again.
[[nodiscard]] bool CanBeMet(Encoding::EvidencePolicy _policy, const Encoding::EffectOrder& _order) noexcept
{
  switch (_policy)
  {
  case Encoding::EvidencePolicy::Signed:
    return true;
  case Encoding::EvidencePolicy::Yours:
    return AsksForARun(_order);
  case Encoding::EvidencePolicy::Attested:
    break;
  }
  return false;
}

} // namespace

CallSending::CallSending(ServingParts& _parts, CallReceiving& _receiving) noexcept
  : m_parts(_parts),
    m_receiving(_receiving)
{
}

void CallSending::Say(const Sending& _sending, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept
{
  Answer(m_parts.runtime, _sending.call, _answer);
}

void CallSending::End(const Sending& _sending, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  Say(_sending, {.outcome = _outcome, .detail = _detail, .results = {}});
}

void CallSending::EndNotSent(const Sending& _sending) noexcept
{
  const Crypto::Hash256& receiver = _sending.asked.receiver;
  if (m_parts.sessions.IsLockedThere(receiver))
  {
    // A call to a locked device is never sent (ADR-144): it has no key to answer a device's session with. The caller
    // is told that the device is locked, which is not the same as gone. Whoever came locked may be a copy of its
    // standing key, so the device itself is looked for: if it is there, the next call finds it.
    m_parts.sessions.LookFor(receiver);
    End(_sending, PCode::Outcome::Unreachable, DetailOf(Encoding::ServiceDetail::DeviceLocked));
    return;
  }
  // Away, and not tried again yet (ADR-140), or no room for one more request.
  End(_sending, m_parts.sessions.IsAway(receiver) ? PCode::Outcome::Unreachable : PCode::Outcome::Busy);
}

std::optional<std::expected<void, std::uint32_t>> CallSending::Judge(const Encoding::SendCall& _asked, bool _isLast) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const auto refuse = [](std::uint32_t _detail) { return std::expected<void, std::uint32_t>(std::unexpected(_detail)); };
  const auto refuseFor = [&refuse, _isLast](Refusal _refusal)
  { return _refusal == Refusal::CreationMissing && !_isLast ? std::nullopt : std::optional(refuse(DetailOf(_refusal))); };

  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return refuseFor(signer.error());
  }
  // What the callee is decides who serves the call: the object of a task is served by no runtime.
  const Encoding::CreateObject* created = m_parts.identity.creations.Find(_asked.capability.object);
  if (created == nullptr && !_isLast && !m_parts.identity.creations.IsAbsent(_asked.capability.object))
  {
    return std::nullopt;
  }
  if (created != nullptr && IsTaskObject(*created))
  {
    return JudgeTaskCall(_asked, *created, _isLast);
  }
  const auto granted = identity.authority.FindGrant(_asked.caller, identity.Self(), _asked.capability);
  if (!granted)
  {
    return refuseFor(granted.error());
  }
  if ((granted->rights & Encoding::RIGHT_INVOKE) == 0)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }

  // The egress check. The callee and everything handed to it have to be hosted on a receiver that is a node, and what is
  // handed over is of the callee's own task wherever it goes.
  if (identity.log.FindDevice(_asked.receiver) == nullptr)
  {
    return refuse(DetailOf(Encoding::ServiceDetail::DeviceUnknown));
  }
  std::vector<Crypto::Hash256> leaving{_asked.capability.object};
  const Encoding::Principal callee{.kind = Encoding::PrincipalKind::ActiveObject, .name = _asked.capability.object};
  for (const Encoding::RemoteCapability& handle : _asked.passedHandles)
  {
    leaving.push_back(handle.object);
  }
  if (const auto handed = identity.authority.FindPassedGrants(callee, _asked.receiver, _asked.passedHandles, callee.name); !handed)
  {
    return refuseFor(handed.error());
  }
  if (const auto mayLeave = CheckEgress(identity, _asked.receiver, leaving); !mayLeave)
  {
    return mayLeave.error() == Refusal::CreationMissing && !_isLast
             ? std::nullopt
             : std::optional(refuse(DetailOf(Encoding::ServiceDetail::EgressRefused)));
  }
  return JudgeLabel(_asked, _isLast);
}

std::optional<std::expected<void, std::uint32_t>> CallSending::JudgeLabel(const Encoding::SendCall& _asked, bool _isLast) noexcept
{
  // An instance is handed objects of one task only, and is as sensitive as that task (AGENTS.md R23). Which task that
  // is, the broker reads from the creation of the object the instance runs as, so no app and no runtime lowers it. Of
  // a program that runs as no object the runtime says the task, and that is not checked: ADR-088 states what a runtime
  // that was taken over could do with it. Every object the call names is held against the task.
  Creations& creations = m_parts.identity.creations;
  std::optional<Crypto::Hash256> label = _asked.task;
  std::vector<Crypto::Hash256> named{_asked.capability.object};
  if (_asked.caller.kind == Encoding::PrincipalKind::ActiveObject)
  {
    const Encoding::CreateObject* caller = creations.Find(_asked.caller.name);
    if (caller == nullptr)
    {
      return _isLast ? std::optional(std::expected<void, std::uint32_t>(std::unexpected(DetailOf(Refusal::CreationMissing))))
                     : std::nullopt;
    }
    if (label && caller->owningTask != label)
    {
      return std::expected<void, std::uint32_t>(std::unexpected(DetailOf(Encoding::ServiceDetail::TaskMismatch)));
    }
    label = caller->owningTask;
  }
  if (_asked.caller.kind == Encoding::PrincipalKind::Agent)
  {
    // Its grant was found by the delegation the call names, so that says which task the agent is of.
    const Encoding::AgentDelegation* delegation =
      _asked.capability.delegation ? m_parts.identity.credentials.FindAgentDelegation(_asked.capability.delegation->token) : nullptr;
    if (delegation == nullptr || (label && delegation->task != label))
    {
      return std::expected<void, std::uint32_t>(std::unexpected(DetailOf(Encoding::ServiceDetail::TaskMismatch)));
    }
    label = delegation->task;
  }
  if (!label)
  {
    return std::expected<void, std::uint32_t>{}; // the device's own call, or an object's that is in no task
  }
  for (const Encoding::RemoteCapability& handle : _asked.passedHandles)
  {
    named.push_back(handle.object);
  }
  bool isMissing = false;
  bool isUnknown = false;
  for (const Crypto::Hash256& object : named)
  {
    const Encoding::CreateObject* creation = creations.Find(object);
    if (creation == nullptr)
    {
      // An object of another device's that this one's store never had can't be held against anything here.
      (creations.IsAbsent(object) || _isLast ? isUnknown : isMissing) = true;
    }
    else if (creation->owningTask != label)
    {
      return std::expected<void, std::uint32_t>(std::unexpected(DetailOf(Encoding::ServiceDetail::TaskMismatch)));
    }
  }
  if (isMissing)
  {
    return std::nullopt;
  }
  if (isUnknown)
  {
    // Nothing of a sensitive task goes to an object of which this device can't say what task it is of. Of a task that
    // is not sensitive it may: what such an object does with it is that object's task's to answer for.
    const auto sensitive = m_parts.identity.authority.IsSensitive(*label);
    if (!sensitive && sensitive.error() == Refusal::CreationMissing && !_isLast)
    {
      return std::nullopt;
    }
    if (!sensitive || *sensitive)
    {
      return std::expected<void, std::uint32_t>(std::unexpected(DetailOf(Encoding::ServiceDetail::TaskMismatch)));
    }
  }
  return std::expected<void, std::uint32_t>{};
}

std::optional<std::expected<void, std::uint32_t>> CallSending::JudgeTaskCall(const Encoding::SendCall& _asked,
                                                                             const Encoding::CreateObject& _task, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const auto refuse = [](std::uint32_t _detail) { return std::optional(std::expected<void, std::uint32_t>(std::unexpected(_detail))); };
  const auto refuseFor = [&refuse, _isLast](Refusal _refusal)
  { return _refusal == Refusal::CreationMissing && !_isLast ? std::nullopt : refuse(DetailOf(_refusal)); };
  const Crypto::Hash256& task = _asked.capability.object;
  const Crypto::Hash256& self = identity.Self();
  const std::uint32_t badValue = DetailOf(PCode::Detail::BadValue);

  // A device that came back from a backup only reads until the backup is judged: nothing of it leaves, and it decides
  // nothing (BrokerCore/Restoring.h).
  if (m_parts.restoring != nullptr && m_parts.restoring->IsReading())
  {
    return refuse(DetailOf(Encoding::ServiceDetail::EgressRefused));
  }
  // What leaves is judged by the task it is of, and whoever asks is of that task, which is checked below.
  if (_asked.task && _asked.task != task)
  {
    return refuse(DetailOf(Encoding::ServiceDetail::TaskMismatch));
  }
  if (_asked.interfaceHash != Encoding::EffectsInterface() || !_asked.passedHandles.empty() || _asked.capability.delegation)
  {
    return refuse(badValue);
  }
  // Only the device that decides the task serves it, and while nobody decides it nothing leaves.
  const Crypto::Hash256* decider = DeciderOf(_task);
  bool isFrozen = false;
  if (decider == nullptr || Rules::DecidingDevice(identity.log.Judged(), *decider, isFrozen) != _asked.receiver || isFrozen)
  {
    return refuse(DetailOf(Encoding::ServiceDetail::NotDecidedHere));
  }
  const Encoding::Principal own{.kind = Encoding::PrincipalKind::Device, .name = self};
  if (_asked.operation != Encoding::EFFECT_OPERATION && _asked.operation != Encoding::EXPORT_OPERATION)
  {
    // Decisions are yours to make, at the device that decides, and no instance makes one. The broker can't tell your
    // click from a runtime that was taken over (ADR-089).
    const bool isRead = _asked.operation == Encoding::TOTAL_OPERATION;
    return _asked.caller == own && (isRead || _asked.receiver == self) ? std::optional(std::expected<void, std::uint32_t>{})
                                                                       : refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  const auto order = Encoding::ReadEffectOrder(_asked.values);
  if (!order)
  {
    return refuse(badValue);
  }
  // Data is read out and changes nothing where it goes. Everything else is a write, under an intent.
  const bool isData = order->kind == Encoding::EffectKind::SendData;
  if (isData != std::holds_alternative<Encoding::ReadPurpose>(_asked.purpose) ||
      (!isData && _asked.operation != Encoding::EFFECT_OPERATION))
  {
    return refuse(badValue);
  }
  if (order->caller != _asked.caller)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  if (_asked.caller.kind == Encoding::PrincipalKind::ActiveObject)
  {
    const Encoding::CreateObject* caller = identity.creations.Find(_asked.caller.name);
    if (caller == nullptr)
    {
      return refuseFor(Refusal::CreationMissing);
    }
    if (caller->owningTask != task)
    {
      return refuse(DetailOf(Encoding::ServiceDetail::TaskMismatch));
    }
    if (const auto hosting = identity.authority.FindHosting(_asked.caller.name, self); !hosting)
    {
      return refuseFor(hosting.error());
    }
  }
  else if (_asked.caller.kind == Encoding::PrincipalKind::Agent)
  {
    if (const auto works = identity.authority.CheckAgentOf(_asked.caller.name, task, self); !works)
    {
      return refuseFor(works.error());
    }
  }
  else if (_asked.caller != own)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  // Nothing of a sensitive task leaves. The device that decides checks it again, with what it knows.
  const auto sensitive = identity.authority.IsSensitive(task);
  if (!sensitive)
  {
    return refuseFor(sensitive.error());
  }
  return *sensitive ? refuse(DetailOf(Encoding::ServiceDetail::EgressRefused)) : std::optional(std::expected<void, std::uint32_t>{});
}

void CallSending::SendData(const std::shared_ptr<Sending>& _sending, std::span<const std::uint8_t> _permit) noexcept
{
  auto permit = Encoding::ReadExportPermit(_permit);
  if (!permit)
  {
    End(*_sending, PCode::Outcome::Rejected, DetailOf(Encoding::ServiceDetail::DecisionNeeded));
    return;
  }
  // Where an agent's data goes is in the trail before it leaves (ADR-091), and so the mark comes first.
  BeginUse(m_parts, _sending->asked.caller,
           [this, _sending, permit = std::move(*permit)](bool _isBegun)
           {
             if (_isBegun)
             {
               HandToOutside(_sending, permit);
             }
             else
             {
               End(*_sending, PCode::Outcome::Rejected, DetailOf(Encoding::ServiceDetail::TrailNotKept));
             }
           });
}

std::optional<CallSending::Withheld> CallSending::WhyWithheld(const Sending& _sending, const Encoding::ExportPermit& _permit) noexcept
{
  const auto refused = [](std::uint32_t _detail) { return Withheld{.outcome = PCode::Outcome::Rejected, .detail = _detail}; };
  if (!_sending.data || _permit.decision != _sending.data->decision ||
      _permit.goodUntilNanoseconds <= m_parts.identity.clock.NowNanoseconds())
  {
    return refused(DetailOf(Encoding::ServiceDetail::DecisionNeeded));
  }
  const Encoding::EffectOrder& order = *_sending.data;
  const Outside* outside = m_parts.outside;
  const auto region = outside != nullptr ? outside->RegionOf(order.destination, order.interfaceHash, order.kind) : std::nullopt;
  if (!region)
  {
    return refused(DetailOf(Encoding::ServiceDetail::NoWayOut));
  }
  if (!std::ranges::binary_search(_permit.regions, *region))
  {
    return refused(DetailOf(Encoding::ServiceDetail::DecisionNeeded));
  }
  // The device that decides held the decision against the task's limit. This one may have heard of a later limit.
  if (!Encoding::Allows(LimitOf(m_parts.identity, _sending.asked.capability.object), *region))
  {
    return refused(DetailOf(Encoding::ServiceDetail::RegionNotAllowed));
  }
  // A suspension may have come in while the other device was asked.
  if (const auto judged = Judge(_sending.asked, true); !judged || !*judged)
  {
    return refused(judged ? judged->error() : DetailOf(Refusal::CreationMissing));
  }
  // What no answer could meet is not sent, or the data would leave for nothing.
  if (!CanBeMet(_sending.asked.evidence, order))
  {
    return Withheld{.outcome = PCode::Outcome::NotTrusted, .detail = DetailOf(Encoding::ServiceDetail::EvidenceFails)};
  }
  return std::nullopt;
}

void CallSending::HandToOutside(const std::shared_ptr<Sending>& _sending, const Encoding::ExportPermit& _permit) noexcept
{
  const std::optional<Withheld> withheld = WhyWithheld(*_sending, _permit);
  Outside* outside = m_parts.outside;
  // Noted before any way out of here, since a use that has begun keeps the log's mark open until it is.
  const bool canSend = _sending->data.has_value() && outside != nullptr;
  const std::uint32_t refusal = withheld ? withheld->detail : DetailOf(Encoding::ServiceDetail::NoWayOut);
  NoteUse(m_parts, _sending->asked.caller,
          {.agent = {},
           .kind = Encoding::AuditUseKind::DataSent,
           .object = _sending->data ? _sending->data->destination : Crypto::Hash256{},
           .interfaceHash = {},
           .operation = 0,
           .detail = canSend && !withheld ? 0 : refusal});
  if (withheld)
  {
    End(*_sending, withheld->outcome, withheld->detail);
    return;
  }
  if (!canSend)
  {
    End(*_sending, PCode::Outcome::Rejected, refusal);
    return;
  }
  const Encoding::EffectOrder& order = *_sending->data;
  // The one place where data leaves (BrokerCore/Outside.h).
  outside->Send({.destination = order.destination,
                 .intent = std::nullopt,
                 .interfaceHash = order.interfaceHash,
                 .operation = order.operation,
                 .fields = order.fields,
                 .costMicrocentsMax = 0,
                 .deadlineNanoseconds = _sending->deadlineNanoseconds},
                [this, _sending, isAnswered = std::make_shared<bool>(false)](OutsideAnswer&& _answer)
                {
                  if (!std::exchange(*isAnswered, true))
                  {
                    TakeResult(_sending, std::move(_answer));
                  }
                });
}

void CallSending::TakeResult(const std::shared_ptr<Sending>& _sending, OutsideAnswer&& _answer) noexcept
{
  if (!_answer.evidence)
  {
    // The way there says so and not the machine. Nothing was changed anywhere, so whatever became of it, it may be
    // sent again.
    const bool isDone = PCode::EffectOf(_answer.outcome) == PCode::Effect::Done;
    End(*_sending,
        isDone                                             ? PCode::Outcome::NotTrusted
        : _answer.outcome == PCode::Outcome::NeedsChecking ? PCode::Outcome::TimedOut
                                                           : _answer.outcome,
        isDone ? DetailOf(Encoding::ServiceDetail::EvidenceFails) : _answer.detail);
    return;
  }
  // A machine that ran nothing and says so gives no result, and there is nothing to check.
  const bool isResult = _answer.evidence->component || PCode::EffectOf(_answer.outcome) == PCode::Effect::Done;
  if (isResult && _sending->asked.evidence == Encoding::EvidencePolicy::Yours)
  {
    CheckResult(_sending, std::move(_answer));
    return;
  }
  SayResult(*_sending, std::move(_answer));
}

void CallSending::CheckResult(const std::shared_ptr<Sending>& _sending, OutsideAnswer&& _answer) noexcept
{
  const auto refuse = [this, _sending](Encoding::ServiceDetail _detail) { End(*_sending, PCode::Outcome::NotTrusted, DetailOf(_detail)); };
  if (!_sending->data)
  {
    refuse(Encoding::ServiceDetail::EvidenceFails);
    return;
  }
  const std::vector<Encoding::OrderField>& fields = _sending->data->fields;
  const auto terms = fields.size() == Encoding::RUN_FIELD_COUNT
                       ? Encoding::ReadRunTerms(fields[Encoding::RUN_TERMS_FIELD].bytes)
                       : std::expected<Encoding::RunTerms, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  if (!terms || !_answer.evidence || !_answer.evidence->component)
  {
    refuse(Encoding::ServiceDetail::EvidenceFails);
    return;
  }
  auto record = Encoding::WriteBrokerToRuntime(Encoding::BrokerToRuntime{Encoding::CheckResult{
    .component = fields[Encoding::RUN_COMPONENT_FIELD].bytes,
    .shape = terms->shape,
    .interfaceHash = terms->interfaceHash,
    .operation = terms->operation,
    .values = fields[Encoding::RUN_VALUES_FIELD].bytes,
    .answers = _answer.evidence->answers,
    .outcome = _answer.outcome,
    .detail = _answer.detail,
    .result = _answer.receipt,
  }});
  if (!record)
  {
    refuse(Encoding::ServiceDetail::EvidenceFails);
    return;
  }
  auto held = std::make_shared<OutsideAnswer>(std::move(_answer));
  m_parts.runtime.Call(std::move(*record), CHECK_ANSWER_BYTES_MAX, _sending->deadlineNanoseconds,
                       [this, _sending, refuse, held](CallResult&& _result)
                       {
                         const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                         const auto answer = bytes != nullptr ? Encoding::ReadBrokerToRuntimeAnswer(*bytes)
                                                              : std::expected<Encoding::BrokerToRuntimeAnswer, Encoding::EncodingFault>(
                                                                  std::unexpected(Encoding::EncodingFault::Truncated));
                         const auto* checked = answer && answer->outcome == PCode::Outcome::Done && answer->results
                                                 ? std::get_if<Encoding::ResultChecked>(&*answer->results)
                                                 : nullptr;
                         // Whether the check failed or could not be made, the result goes nowhere (AGENTS.md R22).
                         if (checked == nullptr || !checked->isSame)
                         {
                           refuse(checked == nullptr ? Encoding::ServiceDetail::EvidenceFails : Encoding::ServiceDetail::ResultDiffers);
                           return;
                         }
                         SayResult(*_sending, std::move(*held));
                       });
}

void CallSending::SayResult(const Sending& _sending, OutsideAnswer&& _answer) noexcept
{
  if (PCode::EffectOf(_answer.outcome) != PCode::Effect::Done)
  {
    End(_sending, _answer.outcome == PCode::Outcome::NeedsChecking ? PCode::Outcome::TimedOut : _answer.outcome, _answer.detail);
    return;
  }
  // What the machine answered itself while the component ran is its word, whichever check the result passed.
  const bool isItsWord = _answer.evidence && !_answer.evidence->answers.empty();
  Say(_sending, {.outcome = _answer.outcome,
                 .detail = isItsWord ? DetailOf(PCode::Detail::RestsOnItsWord) : _answer.detail,
                 .results = Encoding::CallAnswered{.isWorkOwed = false, .handles = {}, .values = std::move(_answer.receipt)}});
}

void CallSending::Serve(Ipc::IncomingCallId _call, Encoding::SendCall&& _sending, std::uint64_t _deadlineNanoseconds) noexcept
{
  auto sending = std::make_shared<Sending>();
  sending->call = _call;
  sending->asked = std::move(_sending);
  sending->deadlineNanoseconds = _deadlineNanoseconds;
  const bool isFirstSend = std::holds_alternative<Encoding::FirstSend>(sending->asked.purpose);
  if (_deadlineNanoseconds == Ipc::NO_DEADLINE || (!isFirstSend && !sending->asked.kept.empty()))
  {
    End(*sending, PCode::Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
    return;
  }
  BeginUse(m_parts, sending->asked.caller,
           [this, sending](bool _isBegun)
           {
             if (_isBegun)
             {
               CheckAndDispatch(sending);
             }
             else
             {
               End(*sending, PCode::Outcome::Rejected, DetailOf(Encoding::ServiceDetail::TrailNotKept));
             }
           });
}

void CallSending::CheckAndDispatch(const std::shared_ptr<Sending>& _sending) noexcept
{
  m_parts.checks.Run(
    [this, sending = _sending](bool _isLast)
    {
      const auto named = NameDelegation(sending->asked);
      if (!named && named.error() == Refusal::CreationMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      const auto judged = named ? Judge(sending->asked, _isLast)
                                : std::optional(std::expected<void, std::uint32_t>(std::unexpected(DetailOf(named.error()))));
      if (!judged)
      {
        return CheckStep::NeedsCreations;
      }
      const Encoding::SendCall& asked = sending->asked;
      NoteUse(m_parts, asked.caller,
              {.agent = {},
               .kind = Encoding::AuditUseKind::CallSent,
               .object = asked.capability.object,
               .interfaceHash = asked.interfaceHash,
               .operation = asked.operation,
               .detail = *judged ? 0 : judged->error()});
      if (*judged)
      {
        TurnIntoQuestion(*sending);
        Dispatch(sending);
      }
      else
      {
        End(*sending, PCode::Outcome::Rejected, judged->error());
      }
      return CheckStep::Done;
    });
}

std::expected<void, Refusal> CallSending::NameDelegation(Encoding::SendCall& _asked) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  if (_asked.caller.kind != Encoding::PrincipalKind::Agent || _asked.capability.delegation)
  {
    return {};
  }
  const Encoding::CreateObject* callee = m_parts.identity.creations.Find(_asked.capability.object);
  if (callee == nullptr && !m_parts.identity.creations.IsAbsent(_asked.capability.object))
  {
    return std::unexpected(Refusal::CreationMissing);
  }
  if (callee != nullptr && IsTaskObject(*callee))
  {
    return {}; // the task's own operations take none
  }
  // A delegation is renewed while the agent runs, and the runtime isn't told which one counts now. Naming it gives the
  // agent nothing: what it says is judged next, as if the runtime had named it.
  const auto delegation = identity.authority.FindAgentDelegation(_asked.caller.name, identity.Self());
  if (!delegation)
  {
    return std::unexpected(delegation.error());
  }
  _asked.capability.delegation = Encoding::Delegation{.token = *delegation, .hostingDecision = {}};
  return {};
}

void CallSending::TurnIntoQuestion(Sending& _sending) noexcept
{
  Encoding::SendCall& asked = _sending.asked;
  const Encoding::CreateObject* callee = m_parts.identity.creations.Find(asked.capability.object);
  if (callee == nullptr || !IsTaskObject(*callee) || asked.operation != Encoding::EFFECT_OPERATION)
  {
    return;
  }
  auto order = Encoding::ReadEffectOrder(asked.values);
  if (!order || order->kind != Encoding::EffectKind::SendData)
  {
    return;
  }
  // The device that decides is asked whether these fields may leave, and is sent none of what they hold.
  Encoding::EffectOrder question = *order;
  for (Encoding::OrderField& field : question.fields)
  {
    field.bytes.clear();
  }
  if (auto values = Encoding::WriteEffectOrder(question))
  {
    asked.operation = Encoding::EXPORT_OPERATION;
    asked.values = std::move(*values);
    _sending.data = std::move(*order);
  }
}

void CallSending::Dispatch(const std::shared_ptr<Sending>& _sending) noexcept
{
  const bool isLocal = _sending->asked.receiver == m_parts.identity.Self();
  if (!isLocal && !m_parts.sessions.HasAddress())
  {
    End(*_sending, PCode::Outcome::Rejected, DetailOf(Encoding::ServiceDetail::DeviceUnknown));
    return;
  }
  if (!std::holds_alternative<Encoding::FirstSend>(_sending->asked.purpose))
  {
    if (Sign(*_sending, std::nullopt))
    {
      Send(_sending);
    }
    return;
  }
  if (isLocal)
  {
    CommitAndSend(_sending);
    return;
  }
  if (m_parts.sessions.IsLockedThere(_sending->asked.receiver))
  {
    EndNotSent(*_sending); // it is there, locked, and serves no call: nobody waits out the deadline to learn that
    return;
  }
  // Whether the receiver is there comes first, so that no number is spent on a call that can't leave.
  const bool isAsked = m_parts.sessions.Reach(_sending->asked.receiver, _sending->deadlineNanoseconds,
                                              [this, _sending](bool _isReached)
                                              {
                                                if (_isReached)
                                                {
                                                  CommitAndSend(_sending);
                                                }
                                                else if (m_parts.sessions.IsLockedThere(_sending->asked.receiver))
                                                {
                                                  EndNotSent(*_sending); // it came meanwhile, locked
                                                }
                                                else
                                                {
                                                  End(*_sending, PCode::Outcome::Unreachable);
                                                }
                                              });
  if (!isAsked)
  {
    // Away, and not tried again yet (ADR-140), or no room for one more request.
    EndNotSent(*_sending);
  }
}

bool CallSending::Sign(Sending& _sending, const std::optional<Encoding::ChainPlace>& _place) noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (_sending.deadlineNanoseconds <= now)
  {
    End(_sending, PCode::Outcome::Unreachable);
    return false;
  }
  // It may have waited for the other machine or behind other commits, and a suspension may have come in meanwhile.
  if (const auto judged = Judge(_sending.asked, true); !judged || !*judged)
  {
    End(_sending, PCode::Outcome::Rejected, judged ? judged->error() : DetailOf(Refusal::CreationMissing));
    return false;
  }

  LocalIdentity& identity = m_parts.identity;
  const Encoding::SendCall& asked = _sending.asked;
  auto call = Encoding::WriteCallRecord({.interfaceHash = asked.interfaceHash,
                                         .operation = asked.operation,
                                         .purpose = asked.purpose,
                                         .evidence = asked.evidence,
                                         .route = {.signer = identity.signer->Name(),
                                                   .place = _place,
                                                   .receiver = asked.receiver,
                                                   .signedAtNanoseconds = identity.clock.NowNanoseconds(),
                                                   .timeLeftNanoseconds = _sending.deadlineNanoseconds - now,
                                                   .answerBytesMax = static_cast<std::uint32_t>(Encoding::PEER_CALL_BYTES_MAX),
                                                   .capability = asked.capability,
                                                   .passedHandles = asked.passedHandles},
                                         .values = asked.values});
  if (!call || call->size() > Encoding::PEER_CALL_BYTES_MAX)
  {
    End(_sending, PCode::Outcome::Rejected, DetailOf(call ? PCode::Detail::TooLarge : PCode::Detail::BadValue));
    return false;
  }

  // Everything the receiver needs for its checks goes along, because it may hold none of it. A passed handle rests on the
  // receiver's own hosting decision too, which FindPassedGrant looks for there.
  std::vector<Encoding::Delegation> delegations;
  if (asked.capability.delegation)
  {
    delegations.push_back(*asked.capability.delegation);
  }
  for (const Encoding::RemoteCapability& handle : asked.passedHandles)
  {
    if (handle.delegation)
    {
      delegations.push_back(*handle.delegation);
    }
  }
  const auto collected = identity.credentials.Collect(identity.signer->Name().certificate, delegations);
  auto credentials =
    collected ? Encoding::WriteCredentials(*collected)
              : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::TooLarge));
  if (!credentials)
  {
    End(_sending, PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
    return false;
  }

  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, *call);
  const Crypto::Hash256 subject = _place ? Encoding::LinkOf(identity.Self(), *_place, Encoding::LinkKind::Call, name) : name;
  _sending.signedCall = {
    .place = _place, .call = std::move(*call), .signatures = identity.signer->Sign(subject), .credentials = std::move(*credentials)};
  return true;
}

void CallSending::CommitAndSend(const std::shared_ptr<Sending>& _sending) noexcept
{
  m_parts.committer.Commit(
    [this, _sending](const Encoding::ChainPlace& _place) -> std::optional<CommitPlan>
    {
      if (!Sign(*_sending, _place))
      {
        return std::nullopt;
      }
      const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, _sending->signedCall.call);
      CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Call, .name = name}};
      plan.entries.emplace_back(Encoding::CommitLink{
        .device = m_parts.identity.Self(),
        .entry = {.number = _place.number, .kind = Encoding::LinkKind::Call, .item = name, .previous = _place.previous}});
      plan.entries.emplace_back(Encoding::CommitSignatures{_sending->signedCall.signatures});
      for (Encoding::KeptValue& value : _sending->asked.kept)
      {
        plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Runtime, .value = std::move(value)});
      }
      return plan;
    },
    [this, _sending](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
      {
        Send(_sending);
      }
      else
      {
        End(*_sending, _end.outcome, _end.detail);
      }
    });
}

void CallSending::Send(const std::shared_ptr<Sending>& _sending) noexcept
{
  if (_sending->asked.receiver == m_parts.identity.Self())
  {
    m_receiving.Receive(m_parts.identity.Self(), std::move(_sending->signedCall),
                        [this, _sending](Encoding::PeerCallAnswer&& _answer) { Finish(_sending, _answer); });
    return;
  }
  auto request = Encoding::WritePeerRequest(std::move(_sending->signedCall));
  const bool isAsked =
    request && m_parts.sessions.Ask(_sending->asked.receiver, std::move(*request), _sending->deadlineNanoseconds,
                                    [this, _sending](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
                                    {
                                      if (_outcome != Session::RequestOutcome::Answered)
                                      {
                                        End(*_sending, _outcome == Session::RequestOutcome::Unreachable ? PCode::Outcome::Unreachable
                                                                                                        : PCode::Outcome::TimedOut);
                                        return;
                                      }
                                      auto answer = Encoding::ReadPeerAnswer(_bytes);
                                      Finish(_sending, answer && std::holds_alternative<Encoding::PeerCallAnswer>(*answer)
                                                         ? std::get<Encoding::PeerCallAnswer>(*answer)
                                                         : Encoding::PeerCallAnswer{});
                                    });
  if (!isAsked)
  {
    // A number that was given stays given. The runtime sends the intent again as a retry, or lets it go.
    EndNotSent(*_sending);
  }
}

void CallSending::Finish(const std::shared_ptr<Sending>& _sending, const Encoding::PeerCallAnswer& _answer) noexcept
{
  auto answer = Encoding::ReadAnswerRecord(_answer.answer);
  if (!answer)
  {
    // The receiver had the call, and nothing is known of what it did with it.
    End(*_sending, PCode::Outcome::NeedsChecking, DetailOf(PCode::Detail::Faulted));
    return;
  }
  if (PCode::EffectOf(answer->outcome) != PCode::Effect::Done)
  {
    End(*_sending, answer->outcome, answer->detail);
    return;
  }
  if (_sending->data)
  {
    SendData(_sending, answer->values);
    return;
  }
  if (!_answer.credentials.empty())
  {
    // Whatever does not hold is left out here, and the handle that needed it is refused below.
    if (const auto credentials = Encoding::ReadCredentials(_answer.credentials))
    {
      static_cast<void>(TakeCredentials(m_parts, *credentials));
    }
  }
  m_parts.checks.Run(
    [this, _sending, answer = std::move(*answer)](bool _isLast)
    {
      const Encoding::SendCall& asked = _sending->asked;
      auto handed =
        m_parts.identity.authority.FindPassedGrants(asked.caller, m_parts.identity.Self(), answer.handles, asked.capability.object);
      if (!handed)
      {
        if (handed.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        const bool isRead = std::holds_alternative<Encoding::ReadPurpose>(asked.purpose);
        End(*_sending, isRead ? PCode::Outcome::Rejected : PCode::Outcome::NeedsChecking, DetailOf(handed.error()));
        return CheckStep::Done;
      }
      Encoding::CallAnswered answered{.isWorkOwed = answer.isWorkOwed, .handles = std::move(*handed), .values = answer.values};
      Say(*_sending, {.outcome = answer.outcome, .detail = answer.detail, .results = std::move(answered)});
      return CheckStep::Done;
    });
}

} // namespace Neuron::BrokerCore
