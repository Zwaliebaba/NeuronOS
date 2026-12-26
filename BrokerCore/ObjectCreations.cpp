// BrokerCore/ObjectCreations.cpp
#include "pch.h"
#include "BrokerCore/ObjectCreations.h"

#include "BrokerCore/EffectsJournal.h"
#include "Crypto/HashKind.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/SigningChain.h"

#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{

ObjectCreations::ObjectCreations(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void ObjectCreations::Reject(const Creating& _creating, std::uint32_t _detail) noexcept
{
  Answer(m_parts.runtime, _creating.call,
         Encoding::RuntimeToBrokerAnswer{.outcome = PCode::Outcome::Rejected, .detail = _detail, .results = {}});
}

std::optional<std::expected<void, std::uint32_t>> ObjectCreations::Judge(const Encoding::CreateObject& _creation, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& self = identity.Self();
  const auto refuse = [](std::uint32_t _detail) { return std::expected<void, std::uint32_t>(std::unexpected(_detail)); };

  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return refuse(DetailOf(signer.error()));
  }
  // A node works for you on what is hosted there, and starts nothing of its own.
  const Encoding::AddDevice* device = identity.log.FindDevice(self);
  if (device == nullptr || device->role == Encoding::DeviceRole::Node)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  // What an agent is, it is for its task, and a log is the broker's own (ADR-090, ADR-091).
  const bool isStrayAgent = _creation.objectType == Encoding::AGENT_OBJECT_TYPE && !_creation.owningTask;
  if (isStrayAgent || _creation.objectType == Encoding::AUDIT_LOG_OBJECT_TYPE)
  {
    return refuse(DetailOf(PCode::Detail::BadValue));
  }
  if (_creation.binding)
  {
    // What NeuronCore itself reads, such as a task or the workspace, is never an app's to write.
    const bool isActiveKind = _creation.objectType == Encoding::COUNTER_OBJECT_TYPE || _creation.objectType == Encoding::VALUE_OBJECT_TYPE;
    if (!isActiveKind || !_creation.owningTask)
    {
      return refuse(DetailOf(PCode::Detail::BadValue));
    }
    const Encoding::CreateObject* const app = identity.creations.Find(_creation.binding->app);
    if (app == nullptr)
    {
      return _isLast ? std::optional(refuse(DetailOf(Encoding::ServiceDetail::NotHere))) : std::nullopt;
    }
    if (app->objectType != Encoding::APP_OBJECT_TYPE)
    {
      return refuse(DetailOf(PCode::Detail::BadValue));
    }
  }
  if (const Crypto::Hash256* decider = DeciderOf(_creation); decider != nullptr && *decider != self)
  {
    return refuse(DetailOf(Encoding::ServiceDetail::NotDecidedHere));
  }
  if (_creation.objectType == Encoding::TASK_OBJECT_TYPE)
  {
    // What a task's effects were is one order of writes, so one device decides it.
    const bool isTask = std::holds_alternative<Encoding::DecidedByOneDevice>(_creation.mode) && !_creation.owningTask;
    return isTask ? std::expected<void, std::uint32_t>{} : refuse(DetailOf(PCode::Detail::BadValue));
  }
  if (_creation.owningTask)
  {
    const Encoding::CreateObject* task = identity.creations.Find(*_creation.owningTask);
    if (task == nullptr)
    {
      return _isLast ? std::optional(refuse(DetailOf(Encoding::ServiceDetail::NotHere))) : std::nullopt;
    }
    if (!std::holds_alternative<Encoding::DecidedByOneDevice>(task->mode) || (_creation.binding && !IsTaskObject(*task)))
    {
      return refuse(DetailOf(PCode::Detail::BadValue));
    }
  }
  return std::expected<void, std::uint32_t>{};
}

void ObjectCreations::Serve(Ipc::IncomingCallId _call, Encoding::CommitCreation&& _asked, std::uint64_t _deadlineNanoseconds) noexcept
{
  auto creating = std::make_shared<Creating>(
    Creating{.call = _call, .asked = std::move(_asked), .deadlineNanoseconds = _deadlineNanoseconds, .change = {}, .link = {}});
  m_parts.checks.Run(
    [this, creating](bool _isLast)
    {
      const auto judged = Judge(creating->asked.creation, _isLast);
      if (!judged)
      {
        return CheckStep::NeedsCreations;
      }
      if (!*judged)
      {
        Reject(*creating, judged->error());
        return CheckStep::Done;
      }
      m_parts.committer.Commit([this, creating](const Encoding::ChainPlace& _place) { return Build(*creating, _place); },
                               [this, creating](CommitEnd&& _end) { Finish(*creating, std::move(_end)); });
      return CheckStep::Done;
    });
}

std::optional<CommitPlan> ObjectCreations::Build(Creating& _creating, const Encoding::ChainPlace& _place) noexcept
{
  if (_creating.deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
  {
    m_parts.runtime.Refuse(_creating.call); // it must not be started any more (Ipc/CallEvent.h)
    return std::nullopt;
  }
  // It may have waited behind other commits, and a suspension may have come in meanwhile.
  if (const auto judged = Judge(_creating.asked.creation, true); !judged || !*judged)
  {
    Reject(_creating, judged ? judged->error() : DetailOf(Refusal::CreationMissing));
    return std::nullopt;
  }
  const LocalIdentity& identity = m_parts.identity;
  auto change = Encoding::WriteChange({.signer = identity.signer->Name(),
                                       .place = _place,
                                       .position = identity.log.PositionOf(identity.Self()),
                                       .delegation = {},
                                       .intent = {},
                                       .body = _creating.asked.creation});
  if (!change)
  {
    Reject(_creating, DetailOf(PCode::Detail::BadValue));
    return std::nullopt;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, *change);
  _creating.link = {.number = _place.number, .hash = name};
  _creating.change = *change;

  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Change, .name = name}};
  plan.entries.emplace_back(Encoding::CommitChange{.change = std::move(*change), .manifest = {}, .inheritedHead = {}});
  plan.entries.emplace_back(
    Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(identity.Self(), _place, Encoding::LinkKind::Change, name))});
  for (Encoding::KeptValue& value : _creating.asked.kept)
  {
    plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Runtime, .value = std::move(value)});
  }
  return plan;
}

void ObjectCreations::Finish(const Creating& _creating, CommitEnd&& _end) noexcept
{
  Encoding::ObjectCreated created{.change = {}, .refusal = std::move(_end.refusal)};
  if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
  {
    created.change = _creating.link;
    static_cast<void>(m_parts.identity.creations.Add(_creating.link.hash, _creating.change));
  }
  Answer(m_parts.runtime, _creating.call,
         Encoding::RuntimeToBrokerAnswer{.outcome = _end.outcome, .detail = _end.detail, .results = std::move(created)});
}

} // namespace Neuron::BrokerCore
