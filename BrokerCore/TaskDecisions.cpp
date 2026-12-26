// BrokerCore/TaskDecisions.cpp
#include "pch.h"
#include "BrokerCore/TaskDecisions.h"
#include "BrokerCore/AuditLog.h"
#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::RecordVerdict;
using Encoding::ServiceDetail;

/// The longest between two looks at what is to be renewed.
constexpr std::uint64_t LOOK_NANOSECONDS = 600 * NANOSECONDS_PER_SECOND;

/// So few that WriteCredentials always takes them.
constexpr std::size_t ITEMS_PER_COMMIT = Encoding::CREDENTIALS_MAX;

[[nodiscard]] std::optional<CommitPlan> PlanFor(std::vector<Encoding::Credential> _items) noexcept
{
  std::ranges::sort(_items, {}, [](const Encoding::Credential& _item) { return Encoding::NameOf(_item); });
  auto record = Encoding::WriteCredentials({.items = std::move(_items)});
  if (!record)
  {
    return std::nullopt;
  }
  CommitPlan plan;
  plan.entries.emplace_back(Encoding::CommitCredentials{std::move(*record)});
  return plan;
}

} // namespace

TaskDecisions::TaskDecisions(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void TaskDecisions::Serve(std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept
{
  const auto asked = std::make_shared<Asked>(Asked{.deadlineNanoseconds = _deadlineNanoseconds, .onAnswer = std::move(_onAnswer)});
  auto request = Encoding::ReadTaskRequest(_body);
  if (!request)
  {
    asked->onAnswer({.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue), .results = {}});
    return;
  }
  if (const auto* draft = std::get_if<Encoding::DraftApproval>(&*request))
  {
    Draft(asked, *draft);
  }
  else if (auto* given = std::get_if<Encoding::GiveApproval>(&*request))
  {
    Give(asked, std::move(*given));
  }
  else if (const auto* hosted = std::get_if<Encoding::HostObject>(&*request))
  {
    Host(asked, *hosted);
  }
  else if (const auto* stopped = std::get_if<Encoding::StopHosting>(&*request))
  {
    Stop(asked, *stopped);
  }
  else if (const auto* marked = std::get_if<Encoding::MarkSensitive>(&*request))
  {
    Mark(asked, *marked);
  }
  else if (const auto* tasks = std::get_if<Encoding::AskTasks>(&*request))
  {
    Tell(asked, *tasks);
  }
  else if (auto* delegated = std::get_if<Encoding::DelegateToAgent>(&*request))
  {
    Delegate(asked, std::move(*delegated));
  }
  else if (const auto* agent = std::get_if<Encoding::StopAgent>(&*request))
  {
    StopAgent(asked, *agent);
  }
  else if (std::holds_alternative<Encoding::WriteTrail>(*request))
  {
    WriteTrail(asked);
  }
  else if (const auto* key = std::get_if<Encoding::AskWhatRestsOn>(&*request))
  {
    TellWhatRestsOn(asked, *key);
  }
}

// ── What needs the device that decides the task ──

namespace
{

void Refuse(const TaskDecisions::OnAnswer& _onAnswer, std::uint32_t _detail) noexcept
{
  // What was still not found at the last attempt is not here.
  const std::uint32_t detail = _detail == 0 ? DetailOf(ServiceDetail::NotHere) : _detail;
  const bool isWaiting = detail == DetailOf(ServiceDetail::ApprovalNeeded);
  _onAnswer({.outcome = isWaiting ? PCode::Outcome::WaitingForApproval : PCode::Outcome::Rejected, .detail = detail, .results = {}});
}

/// What withdrawing would end an approval.
[[nodiscard]] std::vector<Encoding::WithdrawnMatter> MattersOf(const Encoding::Approval& _approval) noexcept
{
  const auto* hosting = std::get_if<Encoding::AllowHosting>(&_approval.body);
  if (hosting == nullptr)
  {
    return {Encoding::TaskIsSensitive{_approval.task}};
  }
  std::vector<Encoding::WithdrawnMatter> matters;
  matters.reserve(hosting->objects.size());
  for (const Crypto::Hash256& object : hosting->objects)
  {
    matters.emplace_back(Encoding::ObjectIsStopped{.object = object, .host = hosting->host});
  }
  return matters;
}

[[nodiscard]] std::unexpected<std::uint32_t> Because(Refusal _refusal) noexcept
{
  return std::unexpected(_refusal == Refusal::CreationMissing ? 0 : DetailOf(_refusal));
}

} // namespace

TaskDecisions::Judged<std::monostate> TaskDecisions::JudgeTask(const Crypto::Hash256& _task) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return Because(signer.error());
  }
  const Encoding::CreateObject* task = m_parts.identity.creations.Find(_task);
  if (task == nullptr)
  {
    return std::unexpected(CREATION_MISSING);
  }
  if (!std::holds_alternative<Encoding::DecidedByOneDevice>(task->mode))
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (!identity.authority.MayDecide(*task, identity.Self()))
  {
    return std::unexpected(DetailOf(ServiceDetail::NotDecidedHere));
  }
  return {};
}

TaskDecisions::Judged<Encoding::Approval> TaskDecisions::JudgeDraft(const Encoding::DraftApproval& _draft) const noexcept
{
  LocalIdentity& identity = m_parts.identity;
  if (const auto task = JudgeTask(_draft.task); !task)
  {
    return std::unexpected(task.error());
  }
  if (identity.log.Judged().isContested)
  {
    return std::unexpected(DetailOf(ServiceDetail::IdentityContested)); // no approval counts now, so none is worth a touch
  }
  Encoding::Approval approval{.task = _draft.task,
                              .approvedBy = _draft.rootKey,
                              .signer = identity.signer->Name(),
                              .position = identity.log.PositionOf(identity.Self()),
                              .issuedAtNanoseconds = identity.clock.NowNanoseconds(),
                              .after = {},
                              .body = _draft.body};
  if (const auto* hosting = std::get_if<Encoding::AllowHosting>(&_draft.body); hosting != nullptr)
  {
    if (hosting->expiresAtNanoseconds <= approval.issuedAtNanoseconds)
    {
      return std::unexpected(DetailOf(PCode::Detail::BadValue));
    }
    const Encoding::AddDevice* host = identity.log.FindDevice(hosting->host);
    if (host == nullptr || !identity.log.IsAccepted(hosting->host))
    {
      return std::unexpected(DetailOf(ServiceDetail::DeviceUnknown));
    }
    // Nobody is to touch a key for something that will be refused all the same.
    if (host->role != Encoding::DeviceRole::Node)
    {
      return std::unexpected(DetailOf(PCode::Detail::BadValue));
    }
    if (host->nodePlace != Encoding::NodePlace::OnPremises)
    {
      return std::unexpected(DetailOf(ServiceDetail::TaskSensitive));
    }
    bool isMissing = false;
    for (const Crypto::Hash256& object : hosting->objects)
    {
      const Encoding::CreateObject* creation = identity.creations.Find(object);
      isMissing = isMissing || creation == nullptr;
      if (creation != nullptr && creation->owningTask != _draft.task)
      {
        return std::unexpected(DetailOf(PCode::Detail::BadValue));
      }
    }
    if (isMissing)
    {
      return std::unexpected(CREATION_MISSING);
    }
  }
  if (const auto* spending = std::get_if<Encoding::AllowSpending>(&_draft.body); spending != nullptr)
  {
    if (spending->expiresAtNanoseconds <= approval.issuedAtNanoseconds)
    {
      return std::unexpected(DetailOf(PCode::Detail::BadValue));
    }
    // Whoever may spend is of this task or is a device of yours: nobody is to touch a key for anything else.
    if (spending->who.kind == Encoding::PrincipalKind::ActiveObject)
    {
      const Encoding::CreateObject* creation = identity.creations.Find(spending->who.name);
      if (creation == nullptr)
      {
        return std::unexpected(CREATION_MISSING);
      }
      if (creation->owningTask != _draft.task)
      {
        return std::unexpected(DetailOf(ServiceDetail::TaskMismatch));
      }
    }
    else if (spending->who.kind == Encoding::PrincipalKind::Agent)
    {
      if (const auto agent = JudgeAgent(spending->who.name, _draft.task); !agent)
      {
        return std::unexpected(agent.error());
      }
    }
    else if (spending->who.kind != Encoding::PrincipalKind::Device || !identity.log.IsAccepted(spending->who.name))
    {
      return std::unexpected(DetailOf(ServiceDetail::DeviceUnknown));
    }
  }
  auto after = identity.credentials.WhatIsKnownToEnd(MattersOf(approval));
  if (!after)
  {
    return std::unexpected(DetailOf(ServiceDetail::NoRoom));
  }
  approval.after = std::move(*after);
  if (const auto checked = identity.authority.CheckApproval(approval); !checked)
  {
    return Because(checked.error());
  }
  return approval;
}

void TaskDecisions::Draft(const std::shared_ptr<Asked>& _asked, const Encoding::DraftApproval& _draft) noexcept
{
  m_parts.checks.Run(
    [this, _asked, _draft](bool _isLast)
    {
      const auto drafted = JudgeDraft(_draft);
      if (!drafted && drafted.error() == CREATION_MISSING && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      auto bytes = drafted ? Encoding::WriteApproval(*drafted) : std::unexpected(Encoding::EncodingFault::Truncated);
      if (!drafted || !bytes)
      {
        Refuse(_asked->onAnswer, drafted ? DetailOf(PCode::Detail::BadValue) : drafted.error());
        return CheckStep::Done;
      }
      // Nothing is kept but that it was drafted: whoever signs these bytes brings them back.
      m_parts.prepared.Note(Encoding::RootKeySigns::Approval, drafted->approvedBy, *bytes);
      _asked->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::ApprovalDrafted{std::move(*bytes)}});
      return CheckStep::Done;
    });
}

TaskDecisions::Judged<TaskDecisions::Signed> TaskDecisions::JudgeGiven(const Encoding::GiveApproval& _given) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Approval, _given.approval);
  // Held means that it was given before, and that all of this was found to hold then.
  if (identity.credentials.FindApproval(name) != nullptr)
  {
    return identity.credentials.IsWithdrawn(name) ? Judged<Signed>(std::unexpected(DetailOf(ServiceDetail::AlreadyEnded)))
                                                  : Judged<Signed>(Signed{.name = name, .item = {}});
  }
  auto signatures = Encoding::ReadSignatureRecord(_given.signatures);
  if (!signatures || signatures->subject != name || signatures->groups.size() != 1)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  switch (identity.credentials.CheckRootSignature(name, signatures->groups.front()))
  {
  case RecordVerdict::Taken:
    break;
  case RecordVerdict::NotYet:
  case RecordVerdict::Spent:
    return std::unexpected(DetailOf(ServiceDetail::TooFarBehind)); // no root key that is known here
  default:
    return std::unexpected(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  // Signed by one of your root keys, and now it is read.
  const auto approval = Encoding::ReadApproval(_given.approval);
  if (!approval || approval->approvedBy != signatures->groups.front().keyGroup)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (approval->signer != identity.signer->Name())
  {
    // Drafted by another device, or under a certificate this one has renewed since: it takes a new draft.
    return std::unexpected(DetailOf(ServiceDetail::NotDecidedHere));
  }
  if (const auto task = JudgeTask(approval->task); !task)
  {
    return std::unexpected(task.error());
  }
  if (identity.log.Judged().isContested)
  {
    return std::unexpected(DetailOf(ServiceDetail::IdentityContested));
  }
  if (identity.credentials.IsEnded(*approval))
  {
    return std::unexpected(DetailOf(ServiceDetail::AlreadyEnded)); // you took it back before it got here
  }
  // What was signed long ago is not taken any more, or whoever kept it back could release a task with it today.
  if (const std::uint64_t now = identity.clock.NowNanoseconds();
      approval->issuedAtNanoseconds < now && now - approval->issuedAtNanoseconds > FRESHNESS_NANOSECONDS)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (const auto checked = identity.authority.CheckApproval(*approval); !checked)
  {
    return Because(checked.error());
  }
  if (!identity.IsViewFresh())
  {
    return std::unexpected(DetailOf(ServiceDetail::ViewNotFresh)); // its root key may have been removed since (ADR-077)
  }
  const auto own = Encoding::ReadSignatureRecord(identity.signer->Sign(name));
  if (!own || own->groups.size() != 1)
  {
    return std::unexpected(DetailOf(PCode::Detail::Faulted));
  }
  signatures->groups.push_back(own->groups.front());
  std::ranges::sort(signatures->groups, {}, &Encoding::GroupSignature::keyGroup);
  auto both = Encoding::WriteSignatureRecord(*signatures);
  if (!both)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  return Signed{
    .name = name,
    .item = Encoding::Credential{.kind = Encoding::CredentialKind::Approval, .item = _given.approval, .signatures = std::move(*both)}};
}

void TaskDecisions::Give(const std::shared_ptr<Asked>& _asked, Encoding::GiveApproval&& _given) noexcept
{
  Issue(
    _asked, [this, given = std::move(_given)] { return JudgeGiven(given); },
    [](const Crypto::Hash256& _name) -> Encoding::TaskAnswer { return Encoding::ApprovalGiven{_name}; });
}

TaskDecisions::Judged<TaskDecisions::Signed> TaskDecisions::JudgeHosted(const Encoding::HostObject& _hosted) const noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const std::uint64_t issued = _hosted.issuedAtNanoseconds;
  // The same question again gets the same answer, however long ago the first was, or that what it did has ended.
  for (const auto& [name, decision] : identity.credentials.HostingDecisions())
  {
    if (decision.object == _hosted.object && decision.host == _hosted.host && decision.issuedAtNanoseconds == issued &&
        decision.signer.device == identity.Self() && !decision.renewalOf)
    {
      const auto hosting = identity.authority.FindHosting(_hosted.object, _hosted.host);
      if (hosting)
      {
        return Signed{.name = name, .item = {}};
      }
      return std::unexpected(hosting.error() == Refusal::CreationMissing ? CREATION_MISSING : DetailOf(ServiceDetail::AlreadyEnded));
    }
  }
  // An old request that never got here is not carried out any more: you may have thought better of it since. And one
  // dated ahead would stand against a device that stops it today.
  const std::uint64_t now = identity.clock.NowNanoseconds();
  if ((issued > now && issued - now > REQUEST_AHEAD_NANOSECONDS_MAX) || (issued < now && now - issued > FRESHNESS_NANOSECONDS) ||
      _hosted.expiresAtNanoseconds - issued < HOSTING_NANOSECONDS_MIN || _hosted.expiresAtNanoseconds - issued > HOSTING_NANOSECONDS_MAX)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  const Encoding::CreateObject* object = identity.creations.Find(_hosted.object);
  if (object == nullptr)
  {
    return std::unexpected(CREATION_MISSING);
  }
  if (!object->owningTask)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (const auto task = JudgeTask(*object->owningTask); !task)
  {
    return std::unexpected(task.error());
  }
  const Encoding::WithdrawnMatter matter = Encoding::ObjectIsStopped{.object = _hosted.object, .host = _hosted.host};
  // A request is not held against the time of a stop: no clock of another device says which came first (ADR-086). One
  // that was carried out before the stop is found above and stays ended. One that never got here is as good as new.
  auto after = identity.credentials.WhatIsKnownToEnd({&matter, 1});
  if (!after)
  {
    return std::unexpected(DetailOf(ServiceDetail::NoRoom));
  }
  const Encoding::AddDevice* host = identity.log.FindDevice(_hosted.host);
  if (host == nullptr || !identity.log.IsAccepted(_hosted.host))
  {
    return std::unexpected(DetailOf(ServiceDetail::DeviceUnknown));
  }

  Encoding::HostingDecision decision{.object = _hosted.object,
                                     .host = _hosted.host,
                                     .task = *object->owningTask,
                                     .signer = identity.signer->Name(),
                                     .position = identity.log.PositionOf(identity.Self()),
                                     .issuedAtNanoseconds = issued,
                                     .expiresAtNanoseconds = _hosted.expiresAtNanoseconds,
                                     .after = std::move(*after),
                                     .approval = {},
                                     .renewalOf = {}};
  if (host->role == Encoding::DeviceRole::Node)
  {
    if (!identity.IsViewFresh())
    {
      return std::unexpected(DetailOf(ServiceDetail::ViewNotFresh));
    }
    const auto approval = identity.authority.FindHostingApproval(decision.task, decision.object, decision.host);
    if (!approval && approval.error() == Refusal::CreationMissing)
    {
      return std::unexpected(CREATION_MISSING);
    }
    if (!approval)
    {
      return std::unexpected(
        DetailOf(host->nodePlace == Encoding::NodePlace::OnPremises ? ServiceDetail::ApprovalNeeded : ServiceDetail::TaskSensitive));
    }
    decision.approval = *approval;
    // Not longer than was approved.
    if (const auto* allowed = std::get_if<Encoding::AllowHosting>(&identity.credentials.FindApproval(*approval)->body); allowed != nullptr)
    {
      decision.expiresAtNanoseconds = std::min(decision.expiresAtNanoseconds, allowed->expiresAtNanoseconds);
    }
  }
  if (decision.expiresAtNanoseconds <= decision.issuedAtNanoseconds)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (const auto checked = identity.authority.CheckHosting(decision); !checked)
  {
    return Because(checked.error());
  }
  Encoding::Credential item = Sign(decision);
  const Crypto::Hash256 name = Encoding::NameOf(item);
  return Signed{.name = name, .item = std::move(item)};
}

void TaskDecisions::Host(const std::shared_ptr<Asked>& _asked, const Encoding::HostObject& _hosted) noexcept
{
  Issue(
    _asked, [this, _hosted] { return JudgeHosted(_hosted); },
    [](const Crypto::Hash256& _name) -> Encoding::TaskAnswer { return Encoding::ObjectHosted{_name}; });
}

// ── Agents ──

TaskDecisions::Judged<std::monostate> TaskDecisions::JudgeAgent(const Crypto::Hash256& _agent, const Crypto::Hash256& _task) const noexcept
{
  const Encoding::CreateObject* creation = m_parts.identity.creations.Find(_agent);
  if (creation == nullptr)
  {
    return std::unexpected(CREATION_MISSING);
  }
  if (creation->objectType != Encoding::AGENT_OBJECT_TYPE)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (creation->owningTask != _task)
  {
    return std::unexpected(DetailOf(ServiceDetail::TaskMismatch));
  }
  if (m_parts.identity.credentials.IsAgentStopped(_agent))
  {
    return std::unexpected(DetailOf(ServiceDetail::AgentStopped));
  }
  return {};
}

TaskDecisions::Judged<std::monostate> TaskDecisions::JudgeScope(const Encoding::AgentScope& _scope,
                                                                const Crypto::Hash256& _task) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  for (const Crypto::Hash256& name : _scope.runsOn)
  {
    const Encoding::AddDevice* device = identity.log.FindDevice(name);
    if (device == nullptr || !identity.log.IsAccepted(name))
    {
      return std::unexpected(DetailOf(ServiceDetail::DeviceUnknown));
    }
    if (device->role == Encoding::DeviceRole::Node)
    {
      return std::unexpected(DetailOf(PCode::Detail::BadValue));
    }
  }
  // All of them are looked at before one is said to be missing, so that one round fetches for every one.
  const Encoding::AgentDelegation asIfGiven{.agent = {},
                                            .task = _task,
                                            .scope = _scope,
                                            .signer = {},
                                            .position = {},
                                            .issuedAtNanoseconds = 0,
                                            .expiresAtNanoseconds = 0,
                                            .after = {}};
  bool isMissing = false;
  for (const Encoding::AgentGrant& grant : _scope.grants)
  {
    const auto rights = identity.authority.AgentRightsOver(asIfGiven, grant.object);
    if (!rights)
    {
      isMissing = true;
    }
    else if (*rights != grant.rights)
    {
      const Encoding::CreateObject* object = m_parts.identity.creations.Find(grant.object);
      const bool isOfTask = object != nullptr && object->owningTask == _task;
      return std::unexpected(isOfTask ? DetailOf(PCode::Detail::BadValue) : DetailOf(ServiceDetail::TaskMismatch));
    }
  }
  return isMissing ? Judged<std::monostate>(std::unexpected(CREATION_MISSING)) : Judged<std::monostate>{};
}

TaskDecisions::Judged<TaskDecisions::Signed> TaskDecisions::JudgeDelegated(const Encoding::DelegateToAgent& _asked) const noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Encoding::CreateObject* created = identity.creations.Find(_asked.agent);
  if (created == nullptr)
  {
    return std::unexpected(CREATION_MISSING);
  }
  const Crypto::Hash256 task = created->owningTask.value_or(Crypto::Hash256{});
  if (const auto agent = JudgeAgent(_asked.agent, task); !agent)
  {
    return std::unexpected(agent.error());
  }
  if (task == Crypto::Hash256{})
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (const auto decided = JudgeTask(task); !decided)
  {
    return std::unexpected(decided.error());
  }
  // What an agent was given once is what it has for good, also with the device that decided before this one.
  for (const auto& [name, delegation] : identity.credentials.AgentDelegations())
  {
    if (delegation.agent != _asked.agent)
    {
      continue;
    }
    if (const auto wasGiven = identity.authority.WasGiven(delegation); !wasGiven)
    {
      if (wasGiven.error() == Refusal::CreationMissing)
      {
        return std::unexpected(CREATION_MISSING);
      }
      continue; // some device's own invention
    }
    if (delegation.scope != _asked.scope)
    {
      return std::unexpected(DetailOf(ServiceDetail::AgentHasOtherScope));
    }
    if (const auto inForce = identity.authority.CheckAgentDelegation(delegation); inForce)
    {
      return Signed{.name = name, .item = {}};
    }
    else if (inForce.error() == Refusal::CreationMissing)
    {
      return std::unexpected(CREATION_MISSING);
    }
  }
  const std::uint64_t now = identity.clock.NowNanoseconds();
  const std::uint64_t until = _asked.scope.untilNanoseconds;
  if (until <= now || until - now > AGENT_SCOPE_NANOSECONDS_MAX)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (const auto scope = JudgeScope(_asked.scope, task); !scope)
  {
    return std::unexpected(scope.error());
  }
  if (!identity.IsViewFresh())
  {
    return std::unexpected(DetailOf(ServiceDetail::ViewNotFresh));
  }
  const Encoding::WithdrawnMatter matter = Encoding::AgentIsStopped{_asked.agent};
  auto after = identity.credentials.WhatIsKnownToEnd({&matter, 1});
  if (!after)
  {
    return std::unexpected(DetailOf(ServiceDetail::NoRoom));
  }
  const Encoding::AgentDelegation delegation{.agent = _asked.agent,
                                             .task = task,
                                             .scope = _asked.scope,
                                             .signer = identity.signer->Name(),
                                             .position = identity.log.PositionOf(identity.Self()),
                                             .issuedAtNanoseconds = now,
                                             .expiresAtNanoseconds = std::min(now + AGENT_DELEGATION_NANOSECONDS_MAX, until),
                                             .after = std::move(*after)};
  if (const auto checked = identity.authority.CheckAgentDelegation(delegation); !checked)
  {
    return Because(checked.error());
  }
  Encoding::Credential item = Sign(delegation);
  const Crypto::Hash256 name = Encoding::NameOf(item);
  return Signed{.name = name, .item = std::move(item)};
}

void TaskDecisions::Delegate(const std::shared_ptr<Asked>& _asked, Encoding::DelegateToAgent&& _delegated) noexcept
{
  Issue(
    _asked, [this, delegated = std::move(_delegated)] { return JudgeDelegated(delegated); },
    [](const Crypto::Hash256& _name) -> Encoding::TaskAnswer { return Encoding::AgentDelegated{_name}; });
}

void TaskDecisions::StopAgent(const std::shared_ptr<Asked>& _asked, const Encoding::StopAgent& _stopped) noexcept
{
  Withdraw(_asked, Encoding::AgentIsStopped{_stopped.agent},
           [this]() -> Encoding::TaskAnswer
           {
             if (m_parts.audit != nullptr)
             {
               m_parts.audit->Flush([](bool) {}); // so that what it did up to here can be read elsewhere soon
             }
             return Encoding::AgentStopped{};
           });
}

void TaskDecisions::WriteTrail(const std::shared_ptr<Asked>& _asked) noexcept
{
  const auto answer = [_asked](bool _isWritten)
  {
    if (_isWritten)
    {
      _asked->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::TaskAnswer{Encoding::TrailWritten{}}});
      return;
    }
    _asked->onAnswer({.outcome = PCode::Outcome::NotCommitted, .detail = DetailOf(ServiceDetail::TrailNotKept), .results = {}});
  };
  if (m_parts.audit == nullptr)
  {
    answer(false);
    return;
  }
  m_parts.audit->Flush(answer);
}

Encoding::Credential TaskDecisions::Sign(const Encoding::AgentDelegation& _delegation) const noexcept
{
  // The scope came through a reader, and the rest is this device's own.
  Encoding::Credential item{.kind = Encoding::CredentialKind::AgentDelegation,
                            .item = Encoding::WriteAgentDelegation(_delegation).value_or(std::vector<std::uint8_t>{}),
                            .signatures = {}};
  item.signatures = m_parts.identity.signer->Sign(Encoding::NameOf(item));
  return item;
}

std::vector<Encoding::KnownAgent> TaskDecisions::KnownAgentsOf(std::span<const Crypto::Hash256> _tasks, bool& _outIsMissing) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const std::uint64_t now = identity.clock.NowNanoseconds();
  std::map<Crypto::Hash256, Encoding::KnownAgent> known;
  for (const auto& [name, delegation] : identity.credentials.AgentDelegations())
  {
    if (!std::ranges::binary_search(_tasks, delegation.task))
    {
      continue;
    }
    // One that never counted says nothing of what the agent may do.
    if (const auto wasGiven = identity.authority.WasGiven(delegation); !wasGiven)
    {
      _outIsMissing = _outIsMissing || wasGiven.error() == Refusal::CreationMissing;
      continue;
    }
    if (known.size() == Encoding::KNOWN_AGENTS_MAX && !known.contains(delegation.agent))
    {
      continue;
    }
    Encoding::KnownAgent& agent = known[delegation.agent];
    if (delegation.expiresAtNanoseconds > agent.expiresAtNanoseconds)
    {
      agent.agent = delegation.agent;
      agent.task = delegation.task;
      agent.expiresAtNanoseconds = delegation.expiresAtNanoseconds;
      agent.scope = delegation.scope;
    }
    const auto checked = identity.authority.CheckAgentDelegation(delegation);
    _outIsMissing = _outIsMissing || (!checked && checked.error() == Refusal::CreationMissing);
    if (checked)
    {
      agent.standing = Encoding::AgentStanding::Works;
    }
  }
  std::vector<Encoding::KnownAgent> agents;
  agents.reserve(known.size());
  for (auto& [name, agent] : known)
  {
    if (identity.credentials.IsAgentStopped(name))
    {
      agent.standing = Encoding::AgentStanding::Stopped;
    }
    else if (agent.standing != Encoding::AgentStanding::Works && agent.scope.untilNanoseconds <= now)
    {
      agent.standing = Encoding::AgentStanding::Ended;
    }
    agents.push_back(std::move(agent));
  }
  return agents;
}

// ── What is signed and kept ──

Encoding::Credential TaskDecisions::Sign(const Encoding::HostingDecision& _decision) const noexcept
{
  // It holds nothing that has no place in the record: two names, two times and a position of this device's own.
  Encoding::Credential item{.kind = Encoding::CredentialKind::HostingDecision,
                            .item = Encoding::WriteHostingDecision(_decision).value_or(std::vector<std::uint8_t>{}),
                            .signatures = {}};
  item.signatures = m_parts.identity.signer->Sign(Encoding::NameOf(item));
  return item;
}

void TaskDecisions::Issue(const std::shared_ptr<Asked>& _asked, std::function<Judged<Signed>()>&& _judge,
                          std::function<Encoding::TaskAnswer(const Crypto::Hash256&)>&& _answer) noexcept
{
  m_parts.checks.Run(
    [this, _asked, judge = std::move(_judge), answer = std::move(_answer)](bool _isLast)
    {
      const auto done = [_asked, answer](const Crypto::Hash256& _name)
      { _asked->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = answer(_name)}); };
      if (const auto judged = judge(); !judged && judged.error() == CREATION_MISSING && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      else if (!judged)
      {
        Refuse(_asked->onAnswer, judged.error());
        return CheckStep::Done;
      }
      // Also when it is held already: the commit that made it so may be the one under way, and this one waits for it.
      const auto made = std::make_shared<Signed>();
      m_parts.committer.Commit(
        [this, _asked, judge, made, done](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
        {
          auto again = judge();
          if (!again)
          {
            Refuse(_asked->onAnswer, again.error());
            return std::nullopt;
          }
          if (!again->item)
          {
            done(again->name);
            return std::nullopt;
          }
          if (_asked->deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
          {
            _asked->onAnswer({.outcome = PCode::Outcome::NotCommitted, .detail = 0, .results = {}});
            return std::nullopt;
          }
          if (!m_parts.identity.credentials.HasRoomFor(m_parts.identity.Self(), *again->item))
          {
            Refuse(_asked->onAnswer, DetailOf(ServiceDetail::NoRoom)); // kept, it would still not count here
            return std::nullopt;
          }
          *made = std::move(*again);
          auto plan = PlanFor({*made->item});
          if (!plan)
          {
            Refuse(_asked->onAnswer, DetailOf(PCode::Detail::BadValue));
            return std::nullopt;
          }
          m_issuing[made->name] = *made->item;
          return plan;
        },
        [this, _asked, made, done](CommitEnd&& _end)
        {
          m_issuing.erase(made->name);
          if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
          {
            _asked->onAnswer({.outcome = _end.outcome, .detail = _end.detail, .results = {}});
            return;
          }
          // It is in the book only now, so nothing leaves this device that a crash could make it forget.
          static_cast<void>(m_parts.identity.credentials.Take({.items = {*made->item}}));
          m_parts.view.Bump();
          if (m_parts.identity.credentials.IsWithdrawn(made->name))
          {
            Refuse(_asked->onAnswer, DetailOf(ServiceDetail::AlreadyEnded)); // you took it back while it was on its way
            return;
          }
          done(made->name);
        });
      return CheckStep::Done;
    });
}

// ── What changes nothing ──

void TaskDecisions::Tell(const std::shared_ptr<Asked>& _asked, const Encoding::AskTasks& _tasks) noexcept
{
  m_parts.checks.Run(
    [this, _asked, names = _tasks.tasks](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      Encoding::TasksKnown known;
      bool isMissing = false;
      for (const Crypto::Hash256& name : names)
      {
        const Encoding::CreateObject* task = identity.creations.Find(name);
        const auto sensitive = identity.authority.IsSensitive(name);
        isMissing = isMissing || task == nullptr || (!sensitive && sensitive.error() == Refusal::CreationMissing);
        if (task != nullptr && std::holds_alternative<Encoding::DecidedByOneDevice>(task->mode))
        {
          known.tasks.push_back(
            {.task = name, .isSensitive = sensitive.value_or(true), .isDecidedHere = identity.authority.MayDecide(*task, identity.Self())});
        }
      }
      for (const auto& [name, decision] : identity.credentials.HostingDecisions())
      {
        if (known.hostings.size() == Encoding::KNOWN_HOSTINGS_MAX || !std::ranges::binary_search(names, decision.task) ||
            identity.credentials.IsWithdrawn(name))
        {
          continue;
        }
        const auto checked = identity.authority.CheckHosting(decision);
        isMissing = isMissing || (!checked && checked.error() == Refusal::CreationMissing);
        if (checked)
        {
          known.hostings.push_back({.decision = name,
                                    .task = decision.task,
                                    .object = decision.object,
                                    .host = decision.host,
                                    .approval = decision.approval,
                                    .expiresAtNanoseconds = decision.expiresAtNanoseconds});
        }
      }
      known.agents = KnownAgentsOf(names, isMissing);
      if (isMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      _asked->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(known)});
      return CheckStep::Done;
    });
}

namespace
{

/// Until when it lets a node host. A task that is not sensitive has no end to that.
[[nodiscard]] std::uint64_t HostingEndOf(const Encoding::Approval& _approval) noexcept
{
  const auto* hosting = std::get_if<Encoding::AllowHosting>(&_approval.body);
  return hosting != nullptr ? hosting->expiresAtNanoseconds : std::numeric_limits<std::uint64_t>::max();
}

/// Whether what `_other` allows holds all that `_approval` does. Of money it holds only that some may be spent there: two
/// amounts are two approvals, and each has its own. One that ends sooner holds less, where `_isForAsLong`.
[[nodiscard]] bool IsAsMuch(const Encoding::Approval& _approval, const Encoding::Approval& _other, bool _isForAsLong) noexcept
{
  if (_approval.task != _other.task)
  {
    return false;
  }
  if (const auto* spending = std::get_if<Encoding::AllowSpending>(&_approval.body))
  {
    const auto* other = std::get_if<Encoding::AllowSpending>(&_other.body);
    return other != nullptr && other->who == spending->who && other->kind == spending->kind && other->destination == spending->destination;
  }
  if (std::holds_alternative<Encoding::MarkNotSensitive>(_other.body))
  {
    return true;
  }
  const auto* hosting = std::get_if<Encoding::AllowHosting>(&_approval.body);
  const auto* other = std::get_if<Encoding::AllowHosting>(&_other.body);
  return hosting != nullptr && other != nullptr && other->host == hosting->host &&
         (!_isForAsLong || other->expiresAtNanoseconds >= hosting->expiresAtNanoseconds) &&
         std::ranges::includes(other->objects, hosting->objects);
}

} // namespace

void TaskDecisions::TellWhatRestsOn(const std::shared_ptr<Asked>& _asked, const Encoding::AskWhatRestsOn& _key) noexcept
{
  m_parts.checks.Run(
    [this, _asked, key = _key.rootKey](bool _isLast)
    {
      const LocalIdentity& identity = m_parts.identity;
      const auto& rootKeys = identity.log.Judged().rootKeys;
      const auto isOfThem = [&](const Encoding::Approval& _approval)
      { return key ? _approval.approvedBy == *key : !std::ranges::contains(rootKeys, _approval.approvedBy); };
      bool isMissing = false;
      const auto isUnjudged = [&isMissing](const std::expected<void, Refusal>& _checked)
      {
        const bool is = !_checked && _checked.error() == Refusal::CreationMissing;
        isMissing = isMissing || is;
        return is;
      };
      const auto counts = [&isUnjudged](const std::expected<void, Refusal>& _checked)
      { return !isUnjudged(_checked) && _checked.has_value(); };

      std::multimap<Crypto::Hash256, const Encoding::Approval*> others; // that count, by their task
      for (const auto& [name, approval] : identity.credentials.Approvals())
      {
        if (!isOfThem(approval) && counts(identity.authority.CheckApproval(approval)))
        {
          others.emplace(approval.task, &approval);
        }
      }
      Encoding::WhatRestsOn resting;
      for (const auto& [name, approval] : identity.credentials.Approvals())
      {
        if (!isOfThem(approval))
        {
          continue;
        }
        if (const auto checked = identity.authority.CountsButForItsKey(approval); !counts(checked))
        {
          // Its task is not on this device yet. It may count, so it is counted and not named.
          resting.approvalCount += isUnjudged(checked) ? 1 : 0;
          continue;
        }
        const auto [first, last] = others.equal_range(approval.task);
        // Before the key goes, a shorter approval by the other one hides nothing. Afterwards one that you gave anew, for
        // as long as you chose, is your answer.
        const bool isGivenElsewhere =
          std::any_of(first, last, [&](const auto& _other) { return IsAsMuch(approval, *_other.second, key.has_value()); });
        // The amount that a key still approves ends with it, whatever the other key approved beside it.
        const bool isAmount = std::holds_alternative<Encoding::AllowSpending>(approval.body);
        if (isGivenElsewhere && (!isAmount || !key))
        {
          continue;
        }
        ++resting.approvalCount;
        if (resting.approvals.size() < Encoding::RESTING_APPROVALS_MAX)
        {
          resting.approvals.push_back({.approval = name, .task = approval.task, .body = approval.body});
        }
      }

      const auto approvalOf = [&identity](const Encoding::HostingDecision& _decision)
      { return _decision.approval ? identity.credentials.FindApproval(*_decision.approval) : nullptr; };
      // A decision is renewed until its approval ends, so the approvals are held against each other and not the decisions.
      std::map<std::pair<Crypto::Hash256, Crypto::Hash256>, std::uint64_t> hostedElsewhere; // the object and its host
      for (const auto& [name, decision] : identity.credentials.HostingDecisions())
      {
        const Encoding::Approval* const approval = approvalOf(decision);
        if (approval != nullptr && !isOfThem(*approval) && counts(identity.authority.CheckHosting(decision)))
        {
          std::uint64_t& until = hostedElsewhere[{decision.object, decision.host}];
          until = std::max(until, HostingEndOf(*approval));
        }
      }
      // A decision that was renewed in time is there twice, and is one thing that stops: the later one stands for both.
      std::map<std::pair<Crypto::Hash256, Crypto::Hash256>, std::pair<std::uint64_t, Crypto::Hash256>> stopping;
      std::set<std::pair<Crypto::Hash256, Crypto::Hash256>> unjudged; // counted and not named, as above
      for (const auto& [name, decision] : identity.credentials.HostingDecisions())
      {
        const Encoding::Approval* const approval = approvalOf(decision);
        if (approval == nullptr || !isOfThem(*approval))
        {
          continue;
        }
        const auto elsewhere = hostedElsewhere.find({decision.object, decision.host});
        const bool isHostedElsewhere = elsewhere != hostedElsewhere.end() && (!key || elsewhere->second >= HostingEndOf(*approval));
        if (isHostedElsewhere)
        {
          continue;
        }
        if (const auto checked = identity.authority.CountsButForItsKey(decision); !counts(checked))
        {
          if (isUnjudged(checked))
          {
            unjudged.emplace(decision.object, decision.host);
          }
          continue;
        }
        auto& latest = stopping[{decision.object, decision.host}];
        latest = std::max(latest, {decision.expiresAtNanoseconds, name});
      }
      std::erase_if(unjudged, [&stopping](const auto& _place) { return stopping.contains(_place); });
      resting.hostingCount = static_cast<std::uint32_t>(stopping.size() + unjudged.size());
      for (const auto& [place, latest] : stopping)
      {
        const Encoding::HostingDecision* const decision = identity.credentials.FindHostingDecision(latest.second);
        if (decision != nullptr && resting.hostings.size() < Encoding::RESTING_HOSTINGS_MAX)
        {
          resting.hostings.push_back({.decision = latest.second,
                                      .task = decision->task,
                                      .object = decision->object,
                                      .host = decision->host,
                                      .approval = decision->approval,
                                      .expiresAtNanoseconds = decision->expiresAtNanoseconds});
        }
      }
      std::ranges::sort(resting.hostings, {}, &Encoding::KnownHosting::decision);
      if (isMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      _asked->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(resting)});
      return CheckStep::Done;
    });
}

// ── What only takes away ──

std::map<Crypto::Hash256, Encoding::Approval> TaskDecisions::KnownApprovals() const noexcept
{
  auto known = m_parts.identity.credentials.Approvals();
  for (const auto& [name, item] : m_issuing)
  {
    if (auto approval = Encoding::ReadApproval(item.item); item.kind == Encoding::CredentialKind::Approval && approval)
    {
      known[name] = std::move(*approval);
    }
  }
  return known;
}

std::map<Crypto::Hash256, Encoding::HostingDecision> TaskDecisions::KnownDecisions() const noexcept
{
  auto known = m_parts.identity.credentials.HostingDecisions();
  for (const auto& [name, item] : m_issuing)
  {
    if (auto decision = Encoding::ReadHostingDecision(item.item); item.kind == Encoding::CredentialKind::HostingDecision && decision)
    {
      known[name] = std::move(*decision);
    }
  }
  return known;
}

void TaskDecisions::Stop(const std::shared_ptr<Asked>& _asked, const Encoding::StopHosting& _stopped) noexcept
{
  Withdraw(_asked, Encoding::ObjectIsStopped{.object = _stopped.object, .host = _stopped.host},
           [this, _stopped]() -> Encoding::TaskAnswer
           {
             const std::uint64_t now = m_parts.identity.clock.NowNanoseconds();
             const auto approvals = KnownApprovals();
             std::vector<Crypto::Hash256> objects;
             for (const auto& [name, decision] : KnownDecisions())
             {
               if (decision.host != _stopped.host || decision.expiresAtNanoseconds < now)
               {
                 continue;
               }
               const auto approval = decision.approval ? approvals.find(*decision.approval) : approvals.end();
               const auto* allowed = approval == approvals.end() ? nullptr : std::get_if<Encoding::AllowHosting>(&approval->second.body);
               if (decision.object == _stopped.object ||
                   (allowed != nullptr && std::ranges::binary_search(allowed->objects, _stopped.object)))
               {
                 objects.push_back(decision.object);
               }
             }
             std::ranges::sort(objects);
             objects.erase(std::ranges::unique(objects).begin(), objects.end());
             // One that is hosted there by another approval goes on, and is not said to have stopped.
             std::erase_if(objects, [this, &_stopped](const Crypto::Hash256& _object)
                           { return m_parts.identity.authority.FindHosting(_object, _stopped.host).has_value(); });
             objects.resize(std::min(objects.size(), Encoding::HOSTING_STOPPED_MAX));
             return Encoding::HostingStopped{std::move(objects)};
           });
}

void TaskDecisions::Mark(const std::shared_ptr<Asked>& _asked, const Encoding::MarkSensitive& _marked) noexcept
{
  Withdraw(_asked, Encoding::TaskIsSensitive{_marked.task}, []() -> Encoding::TaskAnswer { return Encoding::TaskMarkedSensitive{}; });
}

void TaskDecisions::Withdraw(const std::shared_ptr<Asked>& _asked, const Encoding::WithdrawnMatter& _matter,
                             std::function<Encoding::TaskAnswer()>&& _answer) noexcept
{
  m_parts.checks.Run(
    [this, _asked, _matter, answer = std::move(_answer)](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      if (!identity.credentials.MayWithdraw(identity.Self()))
      {
        Refuse(_asked->onAnswer, DetailOf(PCode::Detail::CapabilityInvalid));
        return CheckStep::Done;
      }
      // Each is kept for good, so none is made about what doesn't exist.
      const auto* stopped = std::get_if<Encoding::ObjectIsStopped>(&_matter);
      if (stopped != nullptr && identity.log.FindDevice(stopped->host) == nullptr)
      {
        Refuse(_asked->onAnswer, DetailOf(ServiceDetail::DeviceUnknown));
        return CheckStep::Done;
      }
      const Encoding::CreateObject* object = identity.creations.Find(KeyOf(_matter).first);
      const auto* agent = std::get_if<Encoding::AgentIsStopped>(&_matter);
      if (object == nullptr && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      // An agent that a delegation names may work somewhere, so it can be stopped by that alone.
      const auto namesIt = [agent](const auto& _held) { return _held.second.agent == agent->agent; };
      if (object == nullptr && (agent == nullptr || std::ranges::none_of(identity.credentials.AgentDelegations(), namesIt)))
      {
        Refuse(_asked->onAnswer, CREATION_MISSING);
        return CheckStep::Done;
      }
      if (agent != nullptr)
      {
        if (object != nullptr && object->objectType != Encoding::AGENT_OBJECT_TYPE)
        {
          Refuse(_asked->onAnswer, DetailOf(PCode::Detail::BadValue));
          return CheckStep::Done;
        }
        if (identity.credentials.IsAgentStopped(agent->agent))
        {
          AnswerWhenKept(_asked, answer()); // for good, so once is enough, whoever did it
          return CheckStep::Done;
        }
      }
      if (!End(_matter))
      {
        Refuse(_asked->onAnswer, DetailOf(ServiceDetail::NoRoom));
        return CheckStep::Done;
      }
      AnswerWhenKept(_asked, answer());
      return CheckStep::Done;
    });
}

bool TaskDecisions::End(const Encoding::WithdrawnMatter& _matter) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  // It stands for those this device made about the matter before, and ends whatever does not name it. It bears no date.
  Encoding::ApprovalWithdrawal withdrawal{.signer = identity.signer->Name(),
                                          .salt = {},
                                          .matter = _matter,
                                          .replaces = identity.credentials.WhatReplaces(identity.Self(), _matter)};
  // Random, so that nothing can name this withdrawal before it is made.
  if (!m_parts.port.FillRandom(withdrawal.salt))
  {
    return false;
  }
  Encoding::Credential item{.kind = Encoding::CredentialKind::Withdrawal,
                            .item = Encoding::WriteApprovalWithdrawal(withdrawal).value_or(std::vector<std::uint8_t>{}),
                            .signatures = {}};
  item.signatures = identity.signer->Sign(Encoding::NameOf(item));
  // From here on it is not acted on any more, although the store has yet to keep it: what takes away can't be too early.
  if (identity.credentials.Take({.items = {item}}).verdicts.front() != RecordVerdict::Taken)
  {
    return false;
  }
  m_unkept[KeyOf(_matter)] = std::move(item);
  m_parts.view.Bump();
  return true;
}

void TaskDecisions::AnswerWhenKept(const std::shared_ptr<Asked>& _asked, Encoding::TaskAnswer&& _answer) noexcept
{
  // Whatever is not durable yet is waited for, also when it was made for an earlier request that asked the same.
  KeepWithdrawals(
    [_asked, answer = std::move(_answer)](const CommitEnd& _end)
    {
      const bool isDone = PCode::EffectOf(_end.outcome) == PCode::Effect::Done;
      _asked->onAnswer({.outcome = _end.outcome, .detail = _end.detail, .results = isDone ? std::optional(answer) : std::nullopt});
    });
}

void TaskDecisions::KeepWithdrawals(std::function<void(const CommitEnd&)>&& _onKept) noexcept
{
  const auto keeping = std::make_shared<std::vector<Encoding::Credential>>();
  const auto onKept = std::make_shared<std::function<void(const CommitEnd&)>>(std::move(_onKept));
  m_parts.committer.Commit(
    [this, keeping, onKept](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
    {
      for (const auto& [matter, item] : m_unkept)
      {
        if (keeping->size() < ITEMS_PER_COMMIT)
        {
          keeping->push_back(item);
        }
      }
      auto plan = keeping->empty() ? std::nullopt : PlanFor(*keeping);
      if (!plan)
      {
        (*onKept)({});
      }
      return plan;
    },
    [this, keeping, onKept](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        (*onKept)(_end); // Turn tries again
        return;
      }
      // A later one about the same matter may have taken its place meanwhile, and that one is still to be kept.
      std::erase_if(m_unkept, [&keeping](const auto& _unkept) { return std::ranges::contains(*keeping, _unkept.second); });
      if (m_unkept.empty())
      {
        (*onKept)(_end);
        return;
      }
      KeepWithdrawals([onKept](const CommitEnd& _last) { (*onKept)(_last); });
    });
}

// ── Renewing ──

void TaskDecisions::Turn() noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (m_parts.view.Number() == m_viewLookedAt && now < m_nextLookNanoseconds)
  {
    return;
  }
  if (now >= m_nextLookNanoseconds && !m_unkept.empty())
  {
    KeepWithdrawals([](const CommitEnd&) {});
  }
  m_viewLookedAt = m_parts.view.Number();
  m_nextLookNanoseconds = now + NanosecondsToRenewal();
  Renew();
}

std::uint64_t TaskDecisions::NextWakeNanoseconds() const noexcept
{
  return m_nextLookNanoseconds;
}

std::uint64_t TaskDecisions::NanosecondsToRenewal() const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const std::uint64_t now = identity.clock.NowNanoseconds();
  std::uint64_t next = LOOK_NANOSECONDS;
  for (const auto& [name, decision] : identity.credentials.HostingDecisions())
  {
    const std::uint64_t half = decision.expiresAtNanoseconds - (decision.expiresAtNanoseconds - decision.issuedAtNanoseconds) / 2;
    if (decision.signer.device == identity.Self() && half > now)
    {
      next = std::min(next, half - now);
    }
  }
  for (const auto& [name, delegation] : identity.credentials.AgentDelegations())
  {
    const std::uint64_t half = delegation.expiresAtNanoseconds - (delegation.expiresAtNanoseconds - delegation.issuedAtNanoseconds) / 2;
    if (delegation.signer.device == identity.Self() && half > now)
    {
      next = std::min(next, half - now);
    }
  }
  return next;
}

void TaskDecisions::Renew() noexcept
{
  if (m_isRenewing)
  {
    return; // the view changes when it is done, and that brings the next look
  }
  m_isRenewing = true;
  m_parts.checks.Run(
    [this](bool _isLast)
    {
      bool isMissing = false;
      const bool isAnyDue = !FindDue(isMissing).empty() || !FindDueAgents(1, isMissing).empty();
      if (isMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      if (!isAnyDue)
      {
        m_isRenewing = false;
        return CheckStep::Done;
      }
      const auto renewed = std::make_shared<std::vector<Encoding::Credential>>();
      m_parts.committer.Commit(
        [this, renewed](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
        {
          // Found again: what was due may have been withdrawn while this waited its turn.
          bool isMissingNow = false;
          for (const Encoding::HostingDecision& decision : FindDue(isMissingNow))
          {
            Encoding::Credential item = Sign(decision);
            if (m_parts.identity.credentials.HasRoomFor(m_parts.identity.Self(), item))
            {
              renewed->push_back(std::move(item));
            }
          }
          for (const Encoding::AgentDelegation& delegation : FindDueAgents(ITEMS_PER_COMMIT - renewed->size(), isMissingNow))
          {
            Encoding::Credential item = Sign(delegation);
            if (m_parts.identity.credentials.HasRoomFor(m_parts.identity.Self(), item))
            {
              renewed->push_back(std::move(item));
            }
          }
          auto plan = renewed->empty() ? std::nullopt : PlanFor(*renewed);
          m_isRenewing = plan.has_value();
          return plan;
        },
        [this, renewed](CommitEnd&& _end)
        {
          m_isRenewing = false;
          if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
          {
            return; // the next look finds them due again
          }
          bool isTaken = false;
          for (const Encoding::Credential& item : *renewed)
          {
            isTaken = m_parts.identity.credentials.Take({.items = {item}}).verdicts.front() == RecordVerdict::Taken || isTaken;
          }
          // A new view brings a new look at once, which is for progress alone: without any it would go on for ever.
          if (isTaken)
          {
            m_parts.view.Bump();
          }
        });
      return CheckStep::Done;
    });
}

std::vector<Encoding::HostingDecision> TaskDecisions::FindDue(bool& _outIsMissing) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const std::uint64_t now = identity.clock.NowNanoseconds();
  const auto isDue = [now](const Encoding::HostingDecision& _decision)
  {
    const std::uint64_t lifetime = _decision.expiresAtNanoseconds - _decision.issuedAtNanoseconds;
    return _decision.expiresAtNanoseconds > now && _decision.expiresAtNanoseconds - now <= lifetime / 2;
  };
  std::vector<Encoding::HostingDecision> due;
  if (!identity.authority.CheckSigner(identity.signer->Name()))
  {
    return due;
  }
  const bool isFresh = identity.IsViewFresh();
  std::set<std::pair<Crypto::Hash256, Crypto::Hash256>> looked;
  for (const auto& [name, decision] : identity.credentials.HostingDecisions())
  {
    if (due.size() == ITEMS_PER_COMMIT)
    {
      break;
    }
    if (decision.signer.device != identity.Self() || !isDue(decision) || !looked.emplace(decision.object, decision.host).second)
    {
      continue;
    }
    // Only the one that lasts longest is renewed, and only if it is in force. A withdrawn one is not, and nothing here
    // puts it back.
    const auto longest = identity.authority.FindHosting(decision.object, decision.host);
    if (!longest)
    {
      _outIsMissing = _outIsMissing || longest.error() == Refusal::CreationMissing;
      continue;
    }
    const Encoding::HostingDecision* latest = identity.credentials.FindHostingDecision(*longest);
    if (latest->signer.device != identity.Self() || !isDue(*latest))
    {
      continue;
    }
    // An approval that ended soon may have cut it short. You never chose less than the least.
    const std::uint64_t lifetime = std::max(latest->expiresAtNanoseconds - latest->issuedAtNanoseconds, HOSTING_NANOSECONDS_MIN);
    Encoding::HostingDecision renewal = *latest;
    renewal.signer = identity.signer->Name();
    renewal.position = identity.log.PositionOf(identity.Self());
    renewal.issuedAtNanoseconds = now;
    renewal.expiresAtNanoseconds = now + lifetime;
    renewal.renewalOf = latest->renewalOf.value_or(*longest);
    if (latest->approval)
    {
      if (!isFresh)
      {
        continue; // the node may have been removed since. The next look may find a round has run
      }
      const auto approval = identity.authority.FindHostingApproval(latest->task, latest->object, latest->host);
      if (!approval)
      {
        _outIsMissing = _outIsMissing || approval.error() == Refusal::CreationMissing;
        continue;
      }
      renewal.approval = *approval;
      const auto* allowed = std::get_if<Encoding::AllowHosting>(&identity.credentials.FindApproval(*approval)->body);
      if (allowed != nullptr)
      {
        renewal.expiresAtNanoseconds = std::min(renewal.expiresAtNanoseconds, allowed->expiresAtNanoseconds);
      }
    }
    // Close to the approval's end a renewal gains too little to be worth a record.
    if (renewal.expiresAtNanoseconds >= latest->expiresAtNanoseconds + lifetime / 4 && identity.authority.CheckHosting(renewal))
    {
      due.push_back(std::move(renewal));
    }
  }
  return due;
}

std::vector<Encoding::AgentDelegation> TaskDecisions::FindDueAgents(std::size_t _max, bool& _outIsMissing) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const std::uint64_t now = identity.clock.NowNanoseconds();
  std::vector<Encoding::AgentDelegation> due;
  if (!identity.authority.CheckSigner(identity.signer->Name()) || !identity.IsViewFresh())
  {
    return due; // a stop may have been said that is not here yet. The next look may find a round has run
  }
  // The one that lasts longest of each agent, among all that were given, whichever device decided then.
  std::map<Crypto::Hash256, const Encoding::AgentDelegation*> latest;
  for (const auto& [name, delegation] : identity.credentials.AgentDelegations())
  {
    if (const auto wasGiven = identity.authority.WasGiven(delegation); !wasGiven)
    {
      _outIsMissing = _outIsMissing || wasGiven.error() == Refusal::CreationMissing;
      continue;
    }
    const Encoding::AgentDelegation*& held = latest[delegation.agent];
    if (held == nullptr || delegation.expiresAtNanoseconds > held->expiresAtNanoseconds)
    {
      held = &delegation;
    }
  }
  for (const auto& [agent, held] : latest)
  {
    if (due.size() >= _max)
    {
      break;
    }
    const std::uint64_t lifetime = held->expiresAtNanoseconds - held->issuedAtNanoseconds;
    const std::uint64_t until = held->scope.untilNanoseconds;
    if (held->signer.device != identity.Self() || until <= now || held->expiresAtNanoseconds >= until ||
        (held->expiresAtNanoseconds > now && held->expiresAtNanoseconds - now > lifetime / 2))
    {
      continue;
    }
    // One that would not count for another reason than its time is not renewed: whoever copied this device's key could
    // have signed it before the device was lifted, and it is for you to say again what the agent may do.
    const auto counts = identity.authority.CheckAgentDelegation(*held);
    if (!counts && counts.error() != Refusal::Expired)
    {
      _outIsMissing = _outIsMissing || counts.error() == Refusal::CreationMissing;
      continue;
    }
    const Encoding::WithdrawnMatter matter = Encoding::AgentIsStopped{agent};
    auto after = identity.credentials.WhatIsKnownToEnd({&matter, 1});
    if (!after)
    {
      continue;
    }
    Encoding::AgentDelegation renewal = *held;
    renewal.signer = identity.signer->Name();
    renewal.position = identity.log.PositionOf(identity.Self());
    renewal.issuedAtNanoseconds = now;
    renewal.expiresAtNanoseconds = std::min(now + AGENT_DELEGATION_NANOSECONDS_MAX, until);
    renewal.after = std::move(*after);
    const auto checked = identity.authority.CheckAgentDelegation(renewal);
    _outIsMissing = _outIsMissing || (!checked && checked.error() == Refusal::CreationMissing);
    if (checked && renewal.expiresAtNanoseconds > held->expiresAtNanoseconds)
    {
      due.push_back(std::move(renewal));
    }
  }
  return due;
}

} // namespace Neuron::BrokerCore
