// BrokerCore/EffectsJournal.cpp
#include "pch.h"
#include "BrokerCore/EffectsJournal.h"
#include "BrokerCore/AuditLog.h"
#include "BrokerCore/RegionLimits.h"
#include "BrokerCore/Restoring.h"
#include "Crypto/HashKind.h"
#include "Encoding/Approval.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/Manifest.h"
#include "Encoding/SigningChain.h"
#include "Rules/Freshness.h"
#include "Rules/Intent.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::ServiceDetail;
using PCode::Outcome;

/// A kept value, or a page of an object's writes, and what a call's answer has around it.
constexpr std::uint32_t STORE_ANSWER_BYTES_MAX = (std::uint32_t{1} << 21u) + 4096;
constexpr std::uint32_t STATED_ANSWER_BYTES_MAX = 4096;
/// How often an intent's write is built again because the store holds other heads than this broker thought.
constexpr std::size_t TAKING_ATTEMPTS_MAX = 3;

/// What stays under the name of a decision that was ended. No record is this short.
[[nodiscard]] bool IsEndedMark(std::span<const std::uint8_t> _bytes) noexcept
{
  return _bytes.size() == 1;
}

[[nodiscard]] std::uint64_t Less(std::uint64_t _from, std::uint64_t _amount) noexcept
{
  return _from > _amount ? _from - _amount : 0;
}

[[nodiscard]] std::optional<Crypto::Hash256> NameIn(std::span<const std::uint8_t> _values) noexcept
{
  Crypto::Hash256 name{};
  if (_values.size() != name.size())
  {
    return std::nullopt;
  }
  std::ranges::copy(_values, name.begin());
  return name;
}

/// Whether something that lasts from one time to another may be brought to the device that decides now.
[[nodiscard]] std::optional<std::uint32_t> FaultOfLifetime(std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds,
                                                           std::uint64_t _nowNanoseconds) noexcept
{
  // What was made long ago and held back is not taken now: you may have thought better of it since.
  if (_issuedAtNanoseconds > _nowNanoseconds || _nowNanoseconds - _issuedAtNanoseconds > EFFECT_DECISION_AGE_NANOSECONDS_MAX ||
      _expiresAtNanoseconds - _issuedAtNanoseconds > EFFECT_DECISION_NANOSECONDS_MAX)
  {
    return DetailOf(PCode::Detail::BadValue);
  }
  if (_expiresAtNanoseconds <= _nowNanoseconds)
  {
    return DetailOf(PCode::Detail::CapabilityExpired);
  }
  return std::nullopt;
}

} // namespace

bool IsOrderCovered(const Encoding::ExportDecision& _decision, const Crypto::Hash256& _task, const Encoding::EffectOrder& _order,
                    std::uint64_t _nowNanoseconds) noexcept
{
  if (_decision.task != _task || _decision.destination != _order.destination || _decision.interfaceHash != _order.interfaceHash ||
      _decision.issuedAtNanoseconds > _nowNanoseconds || _decision.expiresAtNanoseconds <= _nowNanoseconds)
  {
    return false;
  }
  return std::ranges::all_of(_order.fields,
                             [&](const Encoding::OrderField& _field)
                             {
                               return std::ranges::binary_search(
                                 _decision.fields, Encoding::ExportedField{.operation = _order.operation, .field = _field.number});
                             });
}

EffectsJournal::EffectsJournal(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

EffectsJournal::TaskState& EffectsJournal::StateOf(const Crypto::Hash256& _task) noexcept
{
  if (m_tasks.size() >= JOURNAL_TASKS_MAX && !m_tasks.contains(_task))
  {
    // All of it is found again: the heads from the store's refusal, the intents from its writes. An heir counts its
    // waiting from now, which is the later. What is served now goes on with what it has read.
    std::erase_if(m_tasks, [this](const auto& _state) { return !m_lanes.contains(_state.first); });
  }
  return m_tasks[_task];
}

// ── Who may ask ──

std::optional<EffectsJournal::Judged> EffectsJournal::JudgeOrderCaller(const Asked& _asked, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const auto refuse = [](std::uint32_t _detail) { return std::optional(Judged(std::unexpected(Refused{.detail = _detail}))); };
  const Crypto::Hash256& from = _asked.call.route.signer.device;
  const Encoding::Principal& caller = _asked.order.caller;
  switch (caller.kind)
  {
  case Encoding::PrincipalKind::Device:
    return caller.name == from ? std::optional(Judged{}) : refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  case Encoding::PrincipalKind::ActiveObject:
  {
    // An instance asks for its own task and for no other, on a device that hosts it.
    const Encoding::CreateObject* creation = identity.creations.Find(caller.name);
    if (creation == nullptr)
    {
      return _isLast ? refuse(DetailOf(Refusal::CreationMissing)) : std::nullopt;
    }
    if (creation->owningTask != _asked.task)
    {
      return refuse(DetailOf(ServiceDetail::TaskMismatch));
    }
    if (const auto hosting = identity.authority.FindHosting(caller.name, from); !hosting)
    {
      return hosting.error() == Refusal::CreationMissing && !_isLast ? std::nullopt : refuse(DetailOf(hosting.error()));
    }
    return Judged{};
  }
  case Encoding::PrincipalKind::Agent:
    // Which agent it is, the device that sent this says, as it says which instance asks. That the agent is one of this
    // task and may work there, the delegation says, which this device or one before it signed.
    if (const auto works = identity.authority.CheckAgentOf(caller.name, _asked.task, from); !works)
    {
      return works.error() == Refusal::CreationMissing && !_isLast ? std::nullopt : refuse(DetailOf(works.error()));
    }
    return Judged{};
  }
  return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
}

std::optional<EffectsJournal::Judged> EffectsJournal::Judge(Asked& _asked, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const auto refuse = [](std::uint32_t _detail) { return std::optional(Judged(std::unexpected(Refused{.detail = _detail}))); };
  const auto refuseFor = [&refuse, _isLast](Refusal _refusal)
  { return _refusal == Refusal::CreationMissing && !_isLast ? std::nullopt : refuse(DetailOf(_refusal)); };
  const Encoding::CallRecord& call = _asked.call;
  const Encoding::MachineRoute& route = call.route;
  const Crypto::Hash256& self = identity.Self();
  const Crypto::Hash256& from = route.signer.device;

  // A device that came back from a backup only reads until the backup is judged: nothing of it leaves, and it decides
  // nothing (BrokerCore/Restoring.h).
  if (m_parts.restoring != nullptr && m_parts.restoring->IsReading())
  {
    return refuse(DetailOf(Encoding::ServiceDetail::EgressRefused));
  }
  if (call.interfaceHash != Encoding::EffectsInterface() || !route.passedHandles.empty() || route.capability.delegation)
  {
    return refuse(DetailOf(PCode::Detail::BadValue));
  }
  const Encoding::CreateObject* task = identity.creations.Find(_asked.task);
  if (task == nullptr)
  {
    return refuseFor(Refusal::CreationMissing);
  }
  const Crypto::Hash256* decider = DeciderOf(*task);
  if (!IsTaskObject(*task) || decider == nullptr || !identity.authority.MayDecide(*task, self))
  {
    return refuse(DetailOf(ServiceDetail::NotDecidedHere));
  }
  _asked.isHeir = *decider != self;
  // A node is cleared for what is placed on it and asks for nothing by itself.
  const Encoding::AddDevice* device = identity.log.FindDevice(from);
  if (device == nullptr || device->role == Encoding::DeviceRole::Node)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  const bool isOwn = from == self;
  const auto judgeSensitivity = [&]() -> std::optional<Judged>
  {
    // Nothing of a sensitive task leaves your devices, whatever was decided once.
    const auto sensitive = identity.authority.IsSensitive(_asked.task);
    if (!sensitive)
    {
      return refuseFor(sensitive.error());
    }
    return *sensitive ? refuse(DetailOf(ServiceDetail::EgressRefused)) : std::optional(Judged{});
  };

  switch (call.operation)
  {
  case Encoding::EFFECT_OPERATION:
  case Encoding::EXPORT_OPERATION:
  {
    auto order = Encoding::ReadEffectOrder(call.values);
    const bool isQuestion = call.operation == Encoding::EXPORT_OPERATION;
    // Data leaves from the device that holds it, which asks here first. Everything else is carried out here.
    if (!order || (order->kind == Encoding::EffectKind::SendData) != isQuestion)
    {
      return refuse(DetailOf(PCode::Detail::BadValue));
    }
    _asked.order = std::move(*order);
    if (const auto caller = JudgeOrderCaller(_asked, _isLast); !caller || !*caller)
    {
      return caller;
    }
    // An effect can't be undone, so a device that has heard too little of the others lately takes none (ADR-077).
    if (!(isOwn ? identity.IsViewFresh() : identity.IsCallerAccepted(from, Rules::CallKind::Privileged)))
    {
      return refuse(DetailOf(ServiceDetail::ViewNotFresh));
    }
    if (const auto sensitivity = judgeSensitivity(); !sensitivity || !*sensitivity)
    {
      return sensitivity;
    }
    if (isQuestion)
    {
      return Judged{};
    }
    if (const auto* first = std::get_if<Encoding::FirstSend>(&call.purpose))
    {
      _asked.intent = first->intent;
      _asked.endsAtNanoseconds = first->endsAtNanoseconds;
    }
    else if (const auto* retry = std::get_if<Encoding::Retry>(&call.purpose))
    {
      _asked.intent = retry->intent;
      _asked.endsAtNanoseconds = retry->endsAtNanoseconds;
      _asked.boundTo = retry->boundTo;
      _asked.isRetry = true;
    }
    else if (const auto* lookUp = std::get_if<Encoding::LookUp>(&call.purpose))
    {
      _asked.intent = lookUp->intent;
      _asked.endsAtNanoseconds = lookUp->endsAtNanoseconds;
      _asked.boundTo = lookUp->boundTo;
      _asked.isLookUp = true;
    }
    else
    {
      return refuse(DetailOf(PCode::Detail::BadValue)); // an effect is no read
    }
    return _asked.intent == Crypto::Hash256{} ? refuse(DetailOf(PCode::Detail::BadValue)) : std::optional(Judged{});
  }
  case Encoding::DECIDE_EXPORT_OPERATION:
  case Encoding::APPROVE_EFFECT_OPERATION:
  case Encoding::ACCEPT_GAP_OPERATION:
    // Yours to ask, where you sit: no other device brings a decision here. Each lets more happen than before, so it
    // takes a fresh view as giving an approval does.
    if (!isOwn)
    {
      return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
    }
    if (!identity.IsViewFresh())
    {
      return refuse(DetailOf(ServiceDetail::ViewNotFresh));
    }
    if (call.operation == Encoding::APPROVE_EFFECT_OPERATION)
    {
      // Whoever is approved is of this task, or is a device of yours.
      const auto approval = Encoding::ReadEffectApproval(call.values);
      if (!approval)
      {
        return refuse(DetailOf(PCode::Detail::BadValue));
      }
      if (approval->who.kind == Encoding::PrincipalKind::ActiveObject)
      {
        const Encoding::CreateObject* creation = identity.creations.Find(approval->who.name);
        if (creation == nullptr)
        {
          return refuseFor(Refusal::CreationMissing);
        }
        return creation->owningTask == _asked.task ? std::optional(Judged{}) : refuse(DetailOf(ServiceDetail::TaskMismatch));
      }
      if (approval->who.kind == Encoding::PrincipalKind::Agent)
      {
        // It need not be delegated to yet. Without that it asks for nothing.
        const Encoding::CreateObject* agent = identity.creations.Find(approval->who.name);
        if (agent == nullptr)
        {
          return refuseFor(Refusal::CreationMissing);
        }
        if (agent->objectType != Encoding::AGENT_OBJECT_TYPE || agent->owningTask != _asked.task)
        {
          return refuse(DetailOf(ServiceDetail::TaskMismatch));
        }
        return identity.credentials.IsAgentStopped(approval->who.name) ? refuse(DetailOf(ServiceDetail::AgentStopped))
                                                                       : std::optional(Judged{});
      }
      const Encoding::AddDevice* approved =
        approval->who.kind == Encoding::PrincipalKind::Device ? identity.log.FindDevice(approval->who.name) : nullptr;
      return approved != nullptr && approved->role != Encoding::DeviceRole::Node && identity.log.IsAccepted(approval->who.name)
               ? std::optional(Judged{})
               : refuse(DetailOf(ServiceDetail::DeviceUnknown));
    }
    return call.operation == Encoding::DECIDE_EXPORT_OPERATION ? judgeSensitivity() : std::optional(Judged{});
  case Encoding::END_DECISION_OPERATION:
    // Taking away needs no fresh view.
    return isOwn ? std::optional(Judged{}) : refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  case Encoding::TOTAL_OPERATION:
    return Judged{};
  default:
    break;
  }
  return refuse(DetailOf(PCode::Detail::BadValue));
}

// ── One at a time, for each task ──

void EffectsJournal::Take(Encoding::CallRecord&& _call, const Crypto::Hash256& _fingerprint, std::uint64_t _deadlineNanoseconds,
                          OnAnswer&& _onAnswer) noexcept
{
  auto asked = std::make_shared<Asked>();
  asked->call = std::move(_call);
  asked->task = asked->call.route.capability.object;
  asked->fingerprint = _fingerprint;
  asked->deadlineNanoseconds = _deadlineNanoseconds;
  asked->onAnswer = std::move(_onAnswer);
  const auto isEffect = [](const AskedPtr& _one) { return _one != nullptr && _one->call.operation == Encoding::EFFECT_OPERATION; };
  std::size_t count = m_waiting.size();
  auto effectCount = static_cast<std::size_t>(std::ranges::count_if(m_waiting, isEffect));
  for (const auto& [task, lane] : m_lanes)
  {
    count += (lane.now != nullptr ? 1U : 0U) + (lane.abroad != nullptr ? 1U : 0U);
    effectCount += (isEffect(lane.now) ? 1U : 0U) + (isEffect(lane.abroad) ? 1U : 0U);
  }
  if (count >= JOURNAL_ASKED_MAX || (isEffect(asked) && effectCount >= JOURNAL_EFFECTS_ASKED_MAX))
  {
    asked->onAnswer({.outcome = Outcome::Busy, .detail = 0, .isWorkOwed = false, .handles = {}, .values = {}});
    return;
  }
  m_waiting.push_back(std::move(asked));
  Pump();
}

bool EffectsJournal::MayStart(const Asked& _asked) const noexcept
{
  const auto lane = m_lanes.find(_asked.task);
  if (lane == m_lanes.end())
  {
    return true;
  }
  if (lane->second.now != nullptr)
  {
    return false;
  }
  // An effect counts in the totals, and accepting a gap writes what an heir keeps, as the one that is abroad will.
  return _asked.call.operation != Encoding::EFFECT_OPERATION && _asked.call.operation != Encoding::ACCEPT_GAP_OPERATION;
}

void EffectsJournal::GoAbroad(const AskedPtr& _asked) noexcept
{
  Lane& lane = m_lanes[_asked->task];
  if (lane.now == _asked)
  {
    lane.abroad = std::exchange(lane.now, nullptr);
    Pump();
  }
}

void EffectsJournal::Pump() noexcept
{
  const auto next = std::ranges::find_if(m_waiting, [this](const AskedPtr& _one) { return MayStart(*_one); });
  if (next == m_waiting.end())
  {
    return;
  }
  const AskedPtr asked = std::move(*next);
  m_waiting.erase(next);
  m_lanes[asked->task].now = asked;
  if (!BeginAsAgent(asked))
  {
    Check(asked);
  }
}

bool EffectsJournal::BeginAsAgent(const AskedPtr& _asked) noexcept
{
  const std::uint32_t operation = _asked->call.operation;
  if (_asked->agent || (operation != Encoding::EFFECT_OPERATION && operation != Encoding::EXPORT_OPERATION))
  {
    return false;
  }
  const auto order = Encoding::ReadEffectOrder(_asked->call.values);
  if (!order || order->caller.kind != Encoding::PrincipalKind::Agent ||
      !m_parts.identity.authority.MayAskAsAgent(order->caller.name, _asked->call.route.signer.device))
  {
    return false; // any device could say that an agent asks
  }
  // What an agent asks for is in the trail, whatever comes of it (ADR-091). It is noted when it is answered.
  BeginUse(m_parts, order->caller,
           [this, _asked, agent = order->caller](bool _isBegun)
           {
             if (!_isBegun)
             {
               Refuse(_asked, Outcome::Rejected, DetailOf(ServiceDetail::TrailNotKept));
               return;
             }
             _asked->agent = agent;
             Check(_asked);
           });
  return true;
}

void EffectsJournal::Check(const AskedPtr& _asked) noexcept
{
  m_parts.checks.Run(
    [this, asked = _asked](bool _isLast)
    {
      if (BeginAsAgent(asked))
      {
        return CheckStep::Done; // the delegation came in since, and an agent's use is begun as one
      }
      const auto judged = Judge(*asked, _isLast);
      if (!judged)
      {
        return CheckStep::NeedsCreations;
      }
      if (!*judged)
      {
        Refuse(asked, judged->error().outcome, judged->error().detail);
        return CheckStep::Done;
      }
      Begin(asked);
      return CheckStep::Done;
    });
}

void EffectsJournal::Begin(const AskedPtr& _asked) noexcept
{
  switch (_asked->call.operation)
  {
  case Encoding::EFFECT_OPERATION:
    ReadKept(Encoding::JournalEntryName(_asked->task, _asked->intent),
             [this, _asked](Kept&& _kept) { OnEntryRead(_asked, std::move(_kept)); });
    return;
  case Encoding::EXPORT_OPERATION:
    ServePermit(_asked);
    return;
  case Encoding::DECIDE_EXPORT_OPERATION:
  case Encoding::APPROVE_EFFECT_OPERATION:
    ServeDecision(_asked);
    return;
  case Encoding::END_DECISION_OPERATION:
    ServeEnding(_asked);
    return;
  case Encoding::TOTAL_OPERATION:
    ServeTotal(_asked);
    return;
  default:
    ServeGap(_asked);
    return;
  }
}

void EffectsJournal::Finish(const AskedPtr& _asked, Encoding::AnswerRecord&& _answer) noexcept
{
  if (!_asked->onAnswer)
  {
    return;
  }
  if (_asked->agent)
  {
    const bool isRefused = PCode::EffectOf(_answer.outcome) == PCode::Effect::None && _answer.outcome != Outcome::Done;
    NoteUse(m_parts, *_asked->agent,
            {.agent = {},
             .kind = Encoding::AuditUseKind::EffectAsked,
             .object = _asked->task,
             .interfaceHash = _asked->call.interfaceHash,
             .operation = _asked->call.operation,
             .detail = isRefused ? _answer.detail : 0});
  }
  const OnAnswer onAnswer = std::exchange(_asked->onAnswer, nullptr);
  if (const auto lane = m_lanes.find(_asked->task); lane != m_lanes.end())
  {
    AskedPtr& place = lane->second.now == _asked ? lane->second.now : lane->second.abroad;
    if (place == _asked)
    {
      place = nullptr;
    }
    if (lane->second.now == nullptr && lane->second.abroad == nullptr)
    {
      m_lanes.erase(lane);
    }
  }
  onAnswer(std::move(_answer));
  Pump();
}

void EffectsJournal::Refuse(const AskedPtr& _asked, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  Finish(_asked, {.outcome = _outcome, .detail = _detail, .isWorkOwed = false, .handles = {}, .values = {}});
}

// ── What the store keeps ──

void EffectsJournal::ReadKept(const Crypto::Hash256& _name, std::function<void(Kept&&)>&& _onRead) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{_name}});
  if (!record)
  {
    _onRead(std::unexpected(false));
    return;
  }
  m_parts.store.Call(std::move(*record), STORE_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                     [onRead = std::move(_onRead)](CallResult&& _result)
                     {
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                       auto* read = answer && answer->outcome == Outcome::Done && answer->results
                                      ? std::get_if<Encoding::KeptValueRead>(&*answer->results)
                                      : nullptr;
                       // A store that did not say is not a store that holds nothing: an intent would be sent twice.
                       onRead(read != nullptr ? Kept(std::move(read->bytes)) : Kept(std::unexpected(false)));
                     });
}

void EffectsJournal::CommitKept(const AskedPtr& _asked, std::vector<Encoding::KeptValue>&& _values, bool _isReserving,
                                std::function<void(bool)>&& _onDone) noexcept
{
  auto values = std::make_shared<std::vector<Encoding::KeptValue>>(std::move(_values));
  auto onDone = std::make_shared<std::function<void(bool)>>(std::move(_onDone));
  m_parts.committer.Commit(
    [this, _asked, values, _isReserving, onDone](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
    {
      if (_isReserving && !MayStillReserve(_asked))
      {
        return std::nullopt;
      }
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      for (Encoding::KeptValue& value : *values)
      {
        plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker, .value = std::move(value)});
      }
      return plan;
    },
    [onDone](CommitEnd&& _end) { (*onDone)(PCode::EffectOf(_end.outcome) == PCode::Effect::Done); });
}

bool EffectsJournal::MayStillReserve(const AskedPtr& _asked) noexcept
{
  // It waited behind other commits, and a suspension or a withdrawal may have come in meanwhile. The check and the
  // reservation are this one step: nothing is served between here and the commit that this builds.
  if (_asked->deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
  {
    Refuse(_asked, Outcome::NotCommitted, 0);
    return false;
  }
  if (const auto judged = Judge(*_asked, true); !judged || !*judged)
  {
    Refuse(_asked, Outcome::Rejected, judged ? judged->error().detail : DetailOf(Refusal::CreationMissing));
    return false;
  }
  if (_asked->call.operation == Encoding::EFFECT_OPERATION)
  {
    if (const auto fault = FaultOfRegion(*_asked))
    {
      Refuse(_asked, Outcome::Rejected, *fault);
      return false;
    }
  }
  if (_asked->isSpending)
  {
    if (const auto approved = CheckSpendingApproval(*_asked); !approved)
    {
      Refuse(_asked, approved.error().outcome, approved.error().detail);
      return false;
    }
  }
  return true;
}

// ── An effect ──

void EffectsJournal::OnEntryRead(const AskedPtr& _asked, Kept&& _kept) noexcept
{
  if (!_kept)
  {
    Refuse(_asked, Outcome::NotCommitted, 0);
    return;
  }
  const Crypto::Hash256& self = m_parts.identity.Self();
  if (!_kept->has_value())
  {
    // Nothing is known of the intent here. Only the device it was first sent to starts a marked retry, and only that
    // device can say more of it than that it is unknown.
    if ((_asked->isRetry || _asked->isLookUp) && _asked->boundTo != self)
    {
      Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
      return;
    }
    if (_asked->isHeir)
    {
      ReadTaken(_asked, [this, _asked] { CheckAsHeir(_asked); });
      return;
    }
    AnswerUnknownIntent(_asked);
    return;
  }
  auto entry = Encoding::ReadJournalEntry(**_kept);
  if (!entry)
  {
    Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::Faulted));
    return;
  }
  if (entry->fingerprint != _asked->fingerprint)
  {
    Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::RetryDiffers));
    return;
  }
  _asked->kept = *entry;
  _asked->entry = std::move(*entry);
  const Encoding::JournalEntry& kept = *_asked->kept;
  if (kept.step == Encoding::JournalStep::Ended)
  {
    const bool isNever = kept.outcome == Outcome::NotCommitted && kept.detail == DetailOf(PCode::Detail::NeverHappened);
    if (PCode::EffectOf(kept.outcome) == PCode::Effect::Unknown)
    {
      // Sent once, and not sent again. The destination may know by now what became of it.
      LookUpOutside(
        _asked,
        [this, _asked]
        {
          if (_asked->isLookUp)
          {
            Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
            return;
          }
          const Encoding::JournalEntry& entry = *_asked->kept;
          Finish(_asked, {.outcome = entry.outcome, .detail = entry.detail, .isWorkOwed = false, .handles = {}, .values = entry.receipt});
        });
      return;
    }
    if (PCode::EffectOf(kept.outcome) == PCode::Effect::Done || isNever || _asked->isLookUp)
    {
      Finish(_asked, {.outcome = kept.outcome, .detail = kept.detail, .isWorkOwed = false, .handles = {}, .values = kept.receipt});
      return;
    }
    // It ended with nothing done, so it may be tried again, and is checked again as if it were new.
    LoadDecision(_asked);
    return;
  }
  // It was being sent when this broker last ended, and nothing says what became of it.
  if (_asked->isLookUp)
  {
    LookUpOutside(_asked, [this, _asked] { Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown)); });
    return;
  }
  _asked->isResuming = true;
  const Outside* outside = m_parts.outside;
  if (m_parts.identity.clock.NowNanoseconds() > kept.endsAtNanoseconds || outside == nullptr || !outside->HonorsIntentKey(kept.destination))
  {
    LookUpOutside(_asked, [this, _asked]
                  { End(_asked, {.outcome = Outcome::NeedsChecking, .detail = 0, .spentMicrocents = 0, .receipt = {}, .evidence = {}}); });
    return;
  }
  // The destination does one intent once, so it is sent again, if what let it leave still does.
  LoadDecision(_asked);
}

void EffectsJournal::ReadTaken(const AskedPtr& _asked, std::function<void()>&& _onRead) noexcept
{
  auto record = Encoding::WriteBrokerToStore(
    Encoding::BrokerToStore{Encoding::ReadWrites{.object = _asked->task, .start = StateOf(_asked->task).readCount}});
  if (!record)
  {
    Refuse(_asked, Outcome::NotCommitted, 0);
    return;
  }
  m_parts.store.Call(std::move(*record), STORE_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                     [this, _asked, onRead = std::move(_onRead)](CallResult&& _result) mutable
                     {
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                       const auto* read = answer && answer->outcome == Outcome::Done && answer->results
                                            ? std::get_if<Encoding::WritesRead>(&*answer->results)
                                            : nullptr;
                       TaskState& state = StateOf(_asked->task);
                       if (read == nullptr || state.taken.size() + read->changes.size() > JOURNAL_TAKEN_MAX)
                       {
                         // What the device before this one took can't be read, so nothing is started.
                         Refuse(_asked, Outcome::NotCommitted, 0);
                         return;
                       }
                       for (const std::vector<std::uint8_t>& written : read->changes)
                       {
                         const auto change = Encoding::ReadChange(written);
                         if (change && change->intent)
                         {
                           state.taken.insert(*change->intent);
                         }
                       }
                       state.readCount += read->changes.size();
                       if (read->isLast || read->changes.empty())
                       {
                         onRead();
                       }
                       else
                       {
                         ReadTaken(_asked, std::move(onRead));
                       }
                     });
}

void EffectsJournal::CheckAsHeir(const AskedPtr& _asked) noexcept
{
  if (StateOf(_asked->task).taken.contains(_asked->intent))
  {
    // The device that decided before this one took it, and what it kept of it is not here. It is not sent again.
    Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
    return;
  }
  ReadKept(Encoding::JournalStartName(_asked->task),
           [this, _asked](Kept&& _kept)
           {
             if (!_kept)
             {
               Refuse(_asked, Outcome::NotCommitted, 0);
               return;
             }
             TaskState& state = StateOf(_asked->task);
             const std::uint64_t now = m_parts.identity.clock.NowNanoseconds();
             if (state.firstServedAtNanoseconds == 0)
             {
               state.firstServedAtNanoseconds = now;
             }
             Encoding::JournalStart start{.tookOverAtNanoseconds = state.firstServedAtNanoseconds, .isGapAccepted = false};
             if (_kept->has_value())
             {
               const auto read = Encoding::ReadJournalStart(**_kept);
               if (!read)
               {
                 Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::Faulted));
                 return;
               }
               start = *read;
             }
             _asked->start = start;
             // The device before this one may have taken the intent after the last of its writes that came here, and
             // may still be taking intents now if it has not heard that it was removed. An intent that ends later than
             // any it could take is none of those.
             if (!start.isGapAccepted && _asked->endsAtNanoseconds <= start.tookOverAtNanoseconds + JOURNAL_GAP_NANOSECONDS)
             {
               Refuse(_asked, Outcome::NeedsChecking, DetailOf(ServiceDetail::PredecessorUnknown));
               return;
             }
             AnswerUnknownIntent(_asked);
           });
}

void EffectsJournal::AnswerUnknownIntent(const AskedPtr& _asked) noexcept
{
  if (!_asked->isLookUp)
  {
    LoadDecision(_asked);
    return;
  }
  const std::uint64_t now = m_parts.identity.clock.NowNanoseconds();
  if (now <= _asked->endsAtNanoseconds || now - _asked->endsAtNanoseconds <= FRESHNESS_NANOSECONDS)
  {
    Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
    return;
  }
  // It was never taken and its end has passed by more than any clock is off. That it never happens is kept before it
  // is said (ADR-116), so that a clock that is put back opens it no more.
  const Encoding::EffectOrder& order = _asked->order;
  _asked->entry = {.task = _asked->task,
                   .intent = _asked->intent,
                   .fingerprint = _asked->fingerprint,
                   .caller = order.caller,
                   .kind = order.kind,
                   .destination = order.destination,
                   .decision = order.decision,
                   .approval = order.approval.value_or(Crypto::Hash256{}),
                   .reservedMicrocents = 0,
                   .endsAtNanoseconds = _asked->endsAtNanoseconds,
                   .dispatchedAtNanoseconds = 0,
                   .step = Encoding::JournalStep::Ended,
                   .outcome = Outcome::NotCommitted,
                   .detail = DetailOf(PCode::Detail::NeverHappened),
                   .spentMicrocents = 0,
                   .endedAtNanoseconds = now,
                   .receipt = {}};
  auto bytes = Encoding::WriteJournalEntry(_asked->entry);
  if (!bytes)
  {
    Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
    return;
  }
  std::vector<Encoding::KeptValue> values;
  values.push_back({.name = Encoding::JournalEntryName(_asked->task, _asked->intent), .bytes = std::move(*bytes)});
  CommitKept(_asked, std::move(values), false,
             [this, _asked](bool _isKept)
             {
               Refuse(_asked, _isKept ? Outcome::NotCommitted : Outcome::NeedsChecking,
                      DetailOf(_isKept ? PCode::Detail::NeverHappened : PCode::Detail::StillUnknown));
             });
}

void EffectsJournal::Stop(const AskedPtr& _asked, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  if (_asked->isResuming)
  {
    // It may have been sent before, so that it is not sent now does not say that nothing happened.
    End(_asked, {.outcome = Outcome::NeedsChecking, .detail = _detail, .spentMicrocents = 0, .receipt = {}, .evidence = {}});
    return;
  }
  Refuse(_asked, _outcome, _detail);
}

std::expected<Encoding::ExportDecision, std::uint32_t> EffectsJournal::CheckDecision(const Asked& _asked, const Kept& _kept) const noexcept
{
  const std::uint32_t needed = DetailOf(ServiceDetail::DecisionNeeded);
  if (!_kept->has_value() || IsEndedMark(**_kept) || Encoding::ExportDecisionName(**_kept) != _asked.order.decision)
  {
    return std::unexpected(needed);
  }
  auto decision = Encoding::ReadExportDecision(**_kept);
  // One that the device before this one made ended with that device, as an approval does (ADR-086).
  if (!decision || decision->decidedBy != m_parts.identity.Self() ||
      !IsOrderCovered(*decision, _asked.task, _asked.order, m_parts.identity.clock.NowNanoseconds()))
  {
    return std::unexpected(needed);
  }
  return std::move(*decision);
}

void EffectsJournal::LoadDecision(const AskedPtr& _asked) noexcept
{
  if (!_asked->isResuming)
  {
    // No record, so whether it may start is a question of time alone: not past its end, and not with an end further
    // off than this device accepts.
    const std::uint64_t nowSeconds = m_parts.identity.clock.NowNanoseconds() / NANOSECONDS_PER_SECOND;
    const Rules::IntentRequest request{
      .fingerprint = _asked->fingerprint, .endSeconds = _asked->endsAtNanoseconds / NANOSECONDS_PER_SECOND, .isMarkedRetry = false};
    const Rules::ReceiverTime time{
      .nowSeconds = nowSeconds, .longestEndSeconds = EFFECT_END_NANOSECONDS_MAX / NANOSECONDS_PER_SECOND, .forgottenThroughSeconds = 0};
    switch (Rules::JudgeRequest(request, {}, Rules::ReceiverRole::Bound, true, time))
    {
    case Rules::IntentDecision::Start:
      break;
    case Rules::IntentDecision::NeedsChecking:
      Refuse(_asked, Outcome::NeedsChecking, 0);
      return;
    default:
      Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
      return;
    }
  }
  ReadKept(_asked->order.decision,
           [this, _asked](Kept&& _kept)
           {
             if (!_kept)
             {
               Stop(_asked, Outcome::NotCommitted, 0);
               return;
             }
             const auto decision = CheckDecision(*_asked, _kept);
             if (!decision)
             {
               Stop(_asked, Outcome::Rejected, decision.error());
               return;
             }
             _asked->decidedRegions = decision->regions;
             if (const auto fault = FaultOfRegion(*_asked))
             {
               Stop(_asked, Outcome::Rejected, *fault);
               return;
             }
             LoadApproval(_asked);
           });
}

std::optional<std::uint32_t> EffectsJournal::FaultOfRegion(const Asked& _asked) const noexcept
{
  const Encoding::EffectOrder& order = _asked.order;
  const Outside* outside = m_parts.outside;
  const auto region = outside != nullptr ? outside->RegionOf(order.destination, order.interfaceHash, order.kind) : std::nullopt;
  if (!region)
  {
    return DetailOf(ServiceDetail::NoWayOut);
  }
  if (!std::ranges::binary_search(_asked.decidedRegions, *region))
  {
    return DetailOf(ServiceDetail::DecisionNeeded);
  }
  if (!Encoding::Allows(LimitOf(m_parts.identity, _asked.task), *region))
  {
    return DetailOf(ServiceDetail::RegionNotAllowed);
  }
  return std::nullopt;
}

EffectsJournal::Judged EffectsJournal::CheckSpendingApproval(const Asked& _asked) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const auto refuse = [](std::uint32_t _detail) { return Judged(std::unexpected(Refused{.detail = _detail})); };
  const Encoding::EffectOrder& order = _asked.order;
  if (!order.approval)
  {
    return refuse(DetailOf(ServiceDetail::EffectNotApproved));
  }
  const Crypto::Hash256& named = *order.approval;
  const Encoding::Approval* approval = identity.credentials.FindApproval(named);
  const auto* spending = approval != nullptr ? std::get_if<Encoding::AllowSpending>(&approval->body) : nullptr;
  if (spending == nullptr || approval->task != _asked.task || spending->who != order.caller ||
      spending->kind != static_cast<std::uint8_t>(order.kind) || spending->destination != order.destination ||
      spending->expiresAtNanoseconds <= identity.clock.NowNanoseconds())
  {
    return refuse(DetailOf(ServiceDetail::EffectNotApproved));
  }
  // The root key that gave it is in force, the device that signed it decides the task, and it was not withdrawn.
  if (const auto checked = identity.authority.CheckApproval(named); !checked)
  {
    return refuse(checked.error() == Refusal::Revoked ? DetailOf(Refusal::Revoked) : DetailOf(ServiceDetail::EffectNotApproved));
  }
  if (order.costMicrocentsMax > spending->costMicrocentsMax)
  {
    return refuse(DetailOf(ServiceDetail::AmountExceeded));
  }
  return {};
}

void EffectsJournal::LoadApproval(const AskedPtr& _asked) noexcept
{
  const Encoding::EffectOrder& order = _asked->order;
  const Crypto::Hash256 name = order.approval.value_or(Crypto::Hash256{});
  if (m_parts.identity.credentials.FindApproval(name) != nullptr)
  {
    // A root key's, with an amount. Whether you ended it here is kept under its name.
    ReadKept(name,
             [this, _asked, name](Kept&& _kept)
             {
               if (!_kept)
               {
                 Stop(_asked, Outcome::NotCommitted, 0);
                 return;
               }
               if (_kept->has_value())
               {
                 Stop(_asked, Outcome::Rejected, DetailOf(Refusal::Revoked));
                 return;
               }
               if (const auto approved = CheckSpendingApproval(*_asked); !approved)
               {
                 Stop(_asked, approved.error().outcome, approved.error().detail);
                 return;
               }
               const Encoding::Approval* approval = m_parts.identity.credentials.FindApproval(name);
               _asked->isSpending = true;
               _asked->approvedMicrocents = std::get<Encoding::AllowSpending>(approval->body).costMicrocentsMax;
               LoadTotals(_asked);
             });
    return;
  }
  ReadKept(name,
           [this, _asked, name](Kept&& _kept)
           {
             if (!_kept)
             {
               Stop(_asked, Outcome::NotCommitted, 0);
               return;
             }
             const Encoding::EffectOrder& asked = _asked->order;
             const std::uint64_t now = m_parts.identity.clock.NowNanoseconds();
             const bool isHeld = _kept->has_value() && !IsEndedMark(**_kept) && Encoding::EffectApprovalName(**_kept) == name;
             const auto approval =
               isHeld
                 ? Encoding::ReadEffectApproval(**_kept)
                 : std::expected<Encoding::EffectApproval, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
             // What you approve with a click spends nothing: an amount takes a root key's signature.
             if (!approval || approval->task != _asked->task || approval->decidedBy != m_parts.identity.Self() ||
                 approval->who != asked.caller || approval->kind != asked.kind || approval->destination != asked.destination ||
                 approval->issuedAtNanoseconds > now || approval->expiresAtNanoseconds <= now || asked.costMicrocentsMax != 0)
             {
               Stop(_asked, Outcome::Rejected, DetailOf(ServiceDetail::EffectNotApproved));
               return;
             }
             LoadTotals(_asked);
           });
}

void EffectsJournal::LoadTotals(const AskedPtr& _asked) noexcept
{
  LoadTotalsOfEntry(_asked,
                    [this, _asked](bool _isLoaded)
                    {
                      if (!_isLoaded)
                      {
                        Stop(_asked, Outcome::NotCommitted, 0);
                      }
                      else if (_asked->isResuming)
                      {
                        Dispatch(_asked);
                      }
                      else
                      {
                        Reserve(_asked);
                      }
                    });
}

void EffectsJournal::LoadTotalsOfEntry(const AskedPtr& _asked, std::function<void(bool)>&& _onLoaded) noexcept
{
  const auto take = [](const Kept& _kept, Encoding::SpendingTotal& _total)
  {
    if (!_kept)
    {
      return false;
    }
    if (_kept->has_value())
    {
      const auto total = Encoding::ReadSpendingTotal(**_kept);
      if (!total)
      {
        return false;
      }
      _total = *total;
    }
    return true;
  };
  const Crypto::Hash256 ofPrincipal = Encoding::SpendingTotalName(_asked->task, _asked->order.caller.name);
  // An intent that was sent was counted against its approval, also if that has ended since.
  if (const Encoding::Approval* approval = m_parts.identity.credentials.FindApproval(_asked->order.approval.value_or(Crypto::Hash256{}));
      approval != nullptr)
  {
    _asked->isSpending = std::holds_alternative<Encoding::AllowSpending>(approval->body);
  }
  ReadKept(ofPrincipal,
           [this, _asked, take, onLoaded = std::move(_onLoaded)](Kept&& _kept) mutable
           {
             const bool isTaken = take(_kept, _asked->principalTotal);
             if (!isTaken || !_asked->isSpending || !_asked->order.approval)
             {
               onLoaded(isTaken);
               return;
             }
             ReadKept(Encoding::SpendingTotalName(_asked->task, *_asked->order.approval),
                      [_asked, take, onLoaded = std::move(onLoaded)](Kept&& _ofApproval)
                      { onLoaded(take(_ofApproval, _asked->approvalTotal)); });
           });
}

std::vector<Encoding::KeptValue> EffectsJournal::KeptOf(const Asked& _asked, bool _hasTotals) const noexcept
{
  std::vector<Encoding::KeptValue> values;
  const auto add = [&values](const Crypto::Hash256& _name, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>&& _bytes)
  {
    if (_bytes)
    {
      values.push_back({.name = _name, .bytes = std::move(*_bytes)});
    }
    return _bytes.has_value();
  };
  bool isWhole = add(Encoding::JournalEntryName(_asked.task, _asked.intent), Encoding::WriteJournalEntry(_asked.entry));
  if (_hasTotals)
  {
    isWhole =
      add(Encoding::SpendingTotalName(_asked.task, _asked.order.caller.name), Encoding::WriteSpendingTotal(_asked.principalTotal)) &&
      isWhole;
    if (_asked.isSpending && _asked.order.approval)
    {
      const Crypto::Hash256& approval = *_asked.order.approval;
      isWhole = add(Encoding::SpendingTotalName(_asked.task, approval), Encoding::WriteSpendingTotal(_asked.approvalTotal)) && isWhole;
    }
  }
  if (_asked.start)
  {
    isWhole = add(Encoding::JournalStartName(_asked.task), Encoding::WriteJournalStart(*_asked.start)) && isWhole;
  }
  if (!isWhole)
  {
    values.clear(); // all of it or none: a total without its entry would be a lie
  }
  return values;
}

void EffectsJournal::Reserve(const AskedPtr& _asked) noexcept
{
  const Encoding::EffectOrder& order = _asked->order;
  const std::uint64_t cost = order.costMicrocentsMax;
  if (_asked->isSpending)
  {
    // What is reserved for intents whose outcome is not known counts as spent until it is known.
    const Encoding::SpendingTotal& total = _asked->approvalTotal;
    const std::uint64_t approved = _asked->approvedMicrocents;
    if (total.spentMicrocents > approved || total.reservedMicrocents > approved - total.spentMicrocents ||
        cost > approved - total.spentMicrocents - total.reservedMicrocents)
    {
      Refuse(_asked, Outcome::Rejected, DetailOf(ServiceDetail::AmountExceeded));
      return;
    }
    _asked->approvalTotal.reservedMicrocents += cost;
    _asked->approvalTotal.effectCount += 1;
  }
  // What a principal has taken in a task is counted and shown, and holds nothing back: only an approved amount does.
  _asked->principalTotal.reservedMicrocents += std::min(cost, UINT64_MAX - _asked->principalTotal.reservedMicrocents);
  _asked->principalTotal.effectCount += 1;
  _asked->entry = {.task = _asked->task,
                   .intent = _asked->intent,
                   .fingerprint = _asked->fingerprint,
                   .caller = order.caller,
                   .kind = order.kind,
                   .destination = order.destination,
                   .decision = order.decision,
                   .approval = order.approval.value_or(Crypto::Hash256{}),
                   .reservedMicrocents = cost,
                   .endsAtNanoseconds = _asked->endsAtNanoseconds,
                   .dispatchedAtNanoseconds = m_parts.identity.clock.NowNanoseconds(),
                   .step = Encoding::JournalStep::Dispatching,
                   .outcome = Outcome::Done,
                   .detail = 0,
                   .spentMicrocents = 0,
                   .endedAtNanoseconds = 0,
                   .receipt = {}};
  if (_asked->kept)
  {
    // Its write is there from the first time it was taken.
    std::vector<Encoding::KeptValue> values = KeptOf(*_asked, true);
    if (values.empty())
    {
      Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
      return;
    }
    CommitKept(_asked, std::move(values), true,
               [this, _asked](bool _isKept)
               {
                 if (_isKept)
                 {
                   NoteEntry(*_asked);
                   Dispatch(_asked);
                 }
                 else
                 {
                   Refuse(_asked, Outcome::NotCommitted, 0);
                 }
               });
    return;
  }
  TakeIntent(_asked);
}

EffectsJournal::OrderStep EffectsJournal::FollowOrder(Asked& _asked, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& task = _asked.task;
  const Encoding::CreateObject* creation = identity.creations.Find(task);
  _asked.inheritedHead.reset();
  if (creation == nullptr)
  {
    return _isLast ? OrderStep::Lost : OrderStep::NeedsWrites;
  }
  if (!identity.authority.IsInherited(*creation))
  {
    // Nobody else writes it, so its head is what this device wrote last. A store that holds another says which.
    const TaskState& state = StateOf(task);
    _asked.follows = state.heads.empty() ? std::vector<Crypto::Hash256>{task} : state.heads;
    return OrderStep::Follows;
  }
  // As a version of an object that an heir decides is written (BrokerCore/VersionCommits.h, ADR-077).
  const auto head = identity.authority.OrderHeadOf(task, *creation);
  if (!head)
  {
    return head.error() == Refusal::CreationMissing && !_isLast ? OrderStep::NeedsWrites : OrderStep::Lost;
  }
  HeldOrder* order = identity.orders.Find(task);
  if (order != nullptr && order->statedHead != *head)
  {
    order->statedHead = *head;
    auto record = Encoding::WriteBrokerToStore(Encoding::StateOrderHead{.object = task, .head = *head});
    m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), STATED_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                       [](CallResult&&) {});
  }
  _asked.follows = {*head};
  _asked.inheritedHead = *head;
  return OrderStep::Follows;
}

std::optional<CommitPlan> EffectsJournal::BuildTaken(const AskedPtr& _asked, const Encoding::ChainPlace& _place) noexcept
{
  if (!MayStillReserve(_asked))
  {
    return std::nullopt;
  }
  LocalIdentity& identity = m_parts.identity;
  identity.orders.BeginPass();
  if (FollowOrder(*_asked, true) != OrderStep::Follows)
  {
    Refuse(_asked, Outcome::NotCommitted, DetailOf(ServiceDetail::HeadsMoved));
    return std::nullopt;
  }
  // The write holds nothing: the change names the intent, and that is all another device is to learn of it.
  auto manifest = Encoding::WriteManifest({.object = _asked->task,
                                           .device = identity.Self(),
                                           .number = _place.number,
                                           .objectType = Encoding::TASK_OBJECT_TYPE,
                                           .contentVersion = Encoding::JOURNAL_CONTENT_VERSION,
                                           .chunks = {}});
  auto change =
    manifest ? Encoding::WriteChange({.signer = identity.signer->Name(),
                                      .place = _place,
                                      .position = identity.log.PositionOf(identity.Self()),
                                      .delegation = std::nullopt,
                                      .intent = _asked->intent,
                                      .body = Encoding::WriteObject{.object = _asked->task,
                                                                    .follows = _asked->follows,
                                                                    .manifest = Crypto::HashOf(Crypto::HashKind::Manifest, *manifest)}})
             : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  std::vector<Encoding::KeptValue> values = KeptOf(*_asked, true);
  if (!change || values.empty())
  {
    Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
    return std::nullopt;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, *change);
  _asked->taken = name;
  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Change, .name = name}};
  plan.entries.emplace_back(
    Encoding::CommitChange{.change = std::move(*change), .manifest = std::move(*manifest), .inheritedHead = _asked->inheritedHead});
  plan.entries.emplace_back(
    Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(identity.Self(), _place, Encoding::LinkKind::Change, name))});
  for (Encoding::KeptValue& value : values)
  {
    plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker, .value = std::move(value)});
  }
  return plan;
}

void EffectsJournal::TakeIntent(const AskedPtr& _asked) noexcept
{
  _asked->commitCount += 1;
  m_parts.checks.Run(
    [this, _asked](bool _isLast)
    {
      switch (FollowOrder(*_asked, _isLast))
      {
      case OrderStep::NeedsWrites:
        return CheckStep::NeedsCreations;
      case OrderStep::Lost:
        Refuse(_asked, Outcome::NotCommitted, DetailOf(ServiceDetail::HeadsMoved));
        return CheckStep::Done;
      case OrderStep::Follows:
        break;
      }
      m_parts.committer.Commit([this, _asked](const Encoding::ChainPlace& _place) { return BuildTaken(_asked, _place); },
                               [this, _asked](CommitEnd&& _end)
                               {
                                 TaskState& state = StateOf(_asked->task);
                                 const bool isInherited = _asked->inheritedHead.has_value();
                                 if (isInherited)
                                 {
                                   // Done or not, what is held here of the object's writes is short of the store's.
                                   m_parts.identity.orders.Outdate(_asked->task);
                                 }
                                 if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
                                 {
                                   state.heads = {_asked->taken};
                                   NoteEntry(*_asked);
                                   // Durable, with what it may spend. Only now does anything leave.
                                   Dispatch(_asked);
                                   return;
                                 }
                                 if (_end.detail == DetailOf(ServiceDetail::HeadsMoved) && _asked->commitCount < TAKING_ATTEMPTS_MAX)
                                 {
                                   if (!isInherited)
                                   {
                                     state.heads = std::move(_end.refusal.heads);
                                   }
                                   TakeIntent(_asked);
                                   return;
                                 }
                                 const bool isUnknown = PCode::EffectOf(_end.outcome) == PCode::Effect::Unknown;
                                 Refuse(_asked, isUnknown ? Outcome::NeedsChecking : Outcome::NotCommitted, _end.detail);
                               });
      return CheckStep::Done;
    });
}

void EffectsJournal::NoteEntry(const Asked& _asked) noexcept
{
  if (m_parts.audit != nullptr)
  {
    m_parts.audit->NoteEffect(_asked.entry, _asked.call.route.signer.device);
  }
}

void EffectsJournal::Dispatch(const AskedPtr& _asked) noexcept
{
  Outside* outside = m_parts.outside;
  if (outside == nullptr)
  {
    OnSent(
      _asked,
      {.outcome = Outcome::Rejected, .detail = DetailOf(ServiceDetail::NoWayOut), .spentMicrocents = 0, .receipt = {}, .evidence = {}});
    return;
  }
  const Encoding::EffectOrder& order = _asked->order;
  GoAbroad(_asked);
  // The one place where an effect leaves (BrokerCore/Outside.h).
  outside->Send({.destination = order.destination,
                 .intent = Encoding::OutsideIntent{.name = _asked->intent, .endsAtNanoseconds = _asked->endsAtNanoseconds},
                 .interfaceHash = order.interfaceHash,
                 .operation = order.operation,
                 .fields = order.fields,
                 .costMicrocentsMax = order.costMicrocentsMax,
                 .deadlineNanoseconds = _asked->deadlineNanoseconds},
                [this, _asked, isAnswered = std::make_shared<bool>(false)](OutsideAnswer&& _answer)
                {
                  if (!std::exchange(*isAnswered, true))
                  {
                    OnSent(_asked, std::move(_answer));
                  }
                });
}

void EffectsJournal::OnSent(const AskedPtr& _asked, OutsideAnswer&& _answer) noexcept
{
  if (_asked->isResuming && PCode::EffectOf(_answer.outcome) == PCode::Effect::None)
  {
    // It may have been carried out the first time, and that nothing came of sending it once more does not say otherwise.
    LookUpOutside(_asked, [this, _asked, detail = _answer.detail] { Stop(_asked, Outcome::NeedsChecking, detail); });
    return;
  }
  End(_asked, std::move(_answer));
}

// ── What became of one that was sent ──

void EffectsJournal::LookUpOutside(const AskedPtr& _asked, std::function<void()>&& _otherwise) noexcept
{
  Outside* outside = m_parts.outside;
  if (!_asked->kept)
  {
    _otherwise();
    return;
  }
  const Encoding::JournalEntry& kept = *_asked->kept;
  if (outside == nullptr || outside->LookUpOf(kept.destination) == Encoding::LookUpPromise::None)
  {
    _otherwise();
    return;
  }
  GoAbroad(_asked);
  // No field of any object goes along: the name of the intent, its end and the interface are all that leaves.
  outside->Find({.destination = kept.destination,
                 .intent = {.name = kept.intent, .endsAtNanoseconds = kept.endsAtNanoseconds},
                 .interfaceHash = _asked->order.interfaceHash,
                 .deadlineNanoseconds = _asked->deadlineNanoseconds},
                [this, _asked, otherwise = std::move(_otherwise), isAnswered = std::make_shared<bool>(false)](OutsideAnswer&& _found)
                {
                  if (std::exchange(*isAnswered, true))
                  {
                    return;
                  }
                  const bool isNever = _found.outcome == Outcome::NotCommitted && _found.detail == DetailOf(PCode::Detail::NeverHappened);
                  if (!_found.evidence || (_found.outcome != Outcome::Done && !isNever))
                  {
                    otherwise();
                    return;
                  }
                  LoadTotalsOfEntry(_asked,
                                    [this, _asked, found = std::move(_found)](bool _isLoaded) mutable
                                    {
                                      if (_isLoaded)
                                      {
                                        End(_asked, std::move(found));
                                      }
                                      else
                                      {
                                        Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
                                      }
                                    });
                });
}

void EffectsJournal::End(const AskedPtr& _asked, OutsideAnswer&& _answer) noexcept
{
  Encoding::JournalEntry& entry = _asked->entry;
  const PCode::Effect effect = PCode::EffectOf(_answer.outcome);
  const std::uint64_t reserved = entry.reservedMicrocents;
  if (_answer.receipt.size() > Encoding::RECEIPT_BYTES_MAX)
  {
    _answer.receipt.resize(Encoding::RECEIPT_BYTES_MAX);
  }
  entry.step = Encoding::JournalStep::Ended;
  entry.outcome = _answer.outcome;
  entry.detail = _answer.detail;
  entry.spentMicrocents = effect == PCode::Effect::Done ? std::min(_answer.spentMicrocents, reserved) : 0;
  entry.endedAtNanoseconds = m_parts.identity.clock.NowNanoseconds();
  entry.receipt = std::move(_answer.receipt);
  // While nothing says what became of it, what it may have spent stays reserved, for good if nobody finds out.
  const bool hasTotals = effect != PCode::Effect::Unknown;
  if (hasTotals)
  {
    for (Encoding::SpendingTotal* total : {&_asked->principalTotal, &_asked->approvalTotal})
    {
      total->reservedMicrocents = Less(total->reservedMicrocents, reserved);
      total->spentMicrocents += std::min(entry.spentMicrocents, UINT64_MAX - total->spentMicrocents);
    }
  }
  std::vector<Encoding::KeptValue> values = KeptOf(*_asked, hasTotals);
  Encoding::AnswerRecord answer{
    .outcome = entry.outcome, .detail = entry.detail, .isWorkOwed = false, .handles = {}, .values = entry.receipt};
  CommitKept(_asked, std::move(values), false,
             [this, _asked, answer = std::move(answer)](bool _isKept) mutable
             {
               if (_isKept)
               {
                 NoteEntry(*_asked);
                 Finish(_asked, std::move(answer));
               }
               else
               {
                 // It left, and what came back could not be kept: the entry still says that it is being sent.
                 Refuse(_asked, Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown));
               }
             });
}

// ── The rest of a task's interface ──

void EffectsJournal::ServePermit(const AskedPtr& _asked) noexcept
{
  ReadKept(_asked->order.decision,
           [this, _asked](Kept&& _kept)
           {
             if (!_kept)
             {
               Refuse(_asked, Outcome::NotCommitted, 0);
               return;
             }
             const auto decision = CheckDecision(*_asked, _kept);
             if (!decision)
             {
               Refuse(_asked, Outcome::Rejected, decision.error());
               return;
             }
             // Those that the decision and the task both allow. Where none is left, no permit is worth asking for.
             const Encoding::RegionLimit both =
               BothOf({.isLimited = true, .regions = decision->regions}, LimitOf(m_parts.identity, _asked->task));
             if (both.regions.empty())
             {
               Refuse(_asked, Outcome::Rejected, DetailOf(ServiceDetail::RegionNotAllowed));
               return;
             }
             const std::uint64_t now = m_parts.identity.clock.NowNanoseconds();
             auto permit = Encoding::WriteExportPermit(
               {.decision = _asked->order.decision,
                .goodUntilNanoseconds = std::min(decision->expiresAtNanoseconds, now + EXPORT_PERMIT_NANOSECONDS),
                .regions = both.regions});
             if (!permit)
             {
               Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
               return;
             }
             Finish(_asked, {.outcome = Outcome::Done, .detail = 0, .isWorkOwed = false, .handles = {}, .values = std::move(*permit)});
           });
}

void EffectsJournal::ServeDecision(const AskedPtr& _asked) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const std::vector<std::uint8_t>& values = _asked->call.values;
  const std::uint64_t now = identity.clock.NowNanoseconds();
  const Crypto::Hash256& self = identity.Self();
  const std::uint32_t badValue = DetailOf(PCode::Detail::BadValue);
  Crypto::Hash256 name{};
  std::optional<std::uint32_t> fault;
  if (_asked->call.operation == Encoding::DECIDE_EXPORT_OPERATION)
  {
    const auto decision = Encoding::ReadExportDecision(values);
    if (!decision || decision->task != _asked->task || decision->decidedBy != self)
    {
      fault = badValue;
    }
    else
    {
      fault = FaultOfLifetime(decision->issuedAtNanoseconds, decision->expiresAtNanoseconds, now);
      if (!fault && IsWider(LimitOf(identity, _asked->task), {.isLimited = true, .regions = decision->regions}))
      {
        fault = DetailOf(ServiceDetail::RegionNotAllowed); // you are told now, and not when something is held back
      }
    }
    name = Encoding::ExportDecisionName(values);
  }
  else
  {
    const auto approval = Encoding::ReadEffectApproval(values);
    if (!approval || approval->task != _asked->task || approval->decidedBy != self)
    {
      fault = badValue;
    }
    if (!fault && approval)
    {
      fault = FaultOfLifetime(approval->issuedAtNanoseconds, approval->expiresAtNanoseconds, now);
    }
    name = Encoding::EffectApprovalName(values);
  }
  if (fault)
  {
    Refuse(_asked, Outcome::Rejected, *fault);
    return;
  }
  ReadKept(name,
           [this, _asked, name](Kept&& _kept)
           {
             const auto done = [this, _asked, name]
             {
               Finish(_asked, {.outcome = Outcome::Done,
                               .detail = 0,
                               .isWorkOwed = false,
                               .handles = {},
                               .values = std::vector<std::uint8_t>(name.begin(), name.end())});
             };
             if (!_kept)
             {
               Refuse(_asked, Outcome::NotCommitted, 0);
               return;
             }
             if (_kept->has_value())
             {
               // The same bytes again change nothing, and what was ended stays ended.
               if (IsEndedMark(**_kept))
               {
                 Refuse(_asked, Outcome::Rejected, DetailOf(ServiceDetail::AlreadyEnded));
               }
               else
               {
                 done();
               }
               return;
             }
             std::vector<Encoding::KeptValue> values;
             values.push_back({.name = name, .bytes = _asked->call.values});
             CommitKept(_asked, std::move(values), false,
                        [this, _asked, done](bool _isKept)
                        {
                          if (_isKept)
                          {
                            done();
                          }
                          else
                          {
                            Refuse(_asked, Outcome::NotCommitted, 0);
                          }
                        });
           });
}

void EffectsJournal::ServeEnding(const AskedPtr& _asked) noexcept
{
  const auto name = NameIn(_asked->call.values);
  if (!name)
  {
    Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
    return;
  }
  // An approval to spend is a root key's, and every device of yours holds it. It is used here and nowhere else, so
  // the mark that this device keeps under its name ends it. Marking the task sensitive ends it everywhere.
  const Encoding::Approval* spending = m_parts.identity.credentials.FindApproval(*name);
  const bool isSpending =
    spending != nullptr && spending->task == _asked->task && std::holds_alternative<Encoding::AllowSpending>(spending->body);
  ReadKept(*name,
           [this, _asked, name = *name, isSpending](Kept&& _kept)
           {
             if (!_kept)
             {
               Refuse(_asked, Outcome::NotCommitted, 0);
               return;
             }
             const auto done = [this, _asked] { Refuse(_asked, Outcome::Done, 0); };
             // Only a decision or an approval of this task is ended here, and only one that is held: nobody is told
             // that something ended of which this device knows nothing.
             bool isOfTask = isSpending;
             if (_kept->has_value() && IsEndedMark(**_kept))
             {
               done(); // ended before, and ending again changes nothing
               return;
             }
             if (_kept->has_value())
             {
               if (Encoding::ExportDecisionName(**_kept) == name)
               {
                 const auto decision = Encoding::ReadExportDecision(**_kept);
                 isOfTask = decision && decision->task == _asked->task;
               }
               else if (Encoding::EffectApprovalName(**_kept) == name)
               {
                 const auto approval = Encoding::ReadEffectApproval(**_kept);
                 isOfTask = approval && approval->task == _asked->task;
               }
             }
             if (!isOfTask)
             {
               Refuse(_asked, Outcome::Rejected, DetailOf(ServiceDetail::NotHere));
               return;
             }
             std::vector<Encoding::KeptValue> values;
             values.push_back({.name = name, .bytes = {0}});
             CommitKept(_asked, std::move(values), false,
                        [this, _asked, done](bool _isKept)
                        {
                          if (_isKept)
                          {
                            done();
                          }
                          else
                          {
                            Refuse(_asked, Outcome::NotCommitted, 0);
                          }
                        });
           });
}

void EffectsJournal::ServeTotal(const AskedPtr& _asked) noexcept
{
  const auto name = NameIn(_asked->call.values);
  if (!name)
  {
    Refuse(_asked, Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
    return;
  }
  ReadKept(Encoding::SpendingTotalName(_asked->task, *name),
           [this, _asked](Kept&& _kept)
           {
             auto bytes =
               !_kept
                 ? std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated))
               : _kept->has_value() ? std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::move(**_kept))
                                    : Encoding::WriteSpendingTotal({});
             if (!bytes)
             {
               Refuse(_asked, Outcome::NotCommitted, 0);
               return;
             }
             Finish(_asked, {.outcome = Outcome::Done, .detail = 0, .isWorkOwed = false, .handles = {}, .values = std::move(*bytes)});
           });
}

void EffectsJournal::ServeGap(const AskedPtr& _asked) noexcept
{
  if (!_asked->isHeir)
  {
    Refuse(_asked, Outcome::Done, 0); // no device decided this task before this one
    return;
  }
  ReadKept(Encoding::JournalStartName(_asked->task),
           [this, _asked](Kept&& _kept)
           {
             if (!_kept)
             {
               Refuse(_asked, Outcome::NotCommitted, 0);
               return;
             }
             Encoding::JournalStart start{.tookOverAtNanoseconds = m_parts.identity.clock.NowNanoseconds(), .isGapAccepted = false};
             if (_kept->has_value())
             {
               if (const auto read = Encoding::ReadJournalStart(**_kept))
               {
                 start = *read;
               }
             }
             start.isGapAccepted = true;
             auto bytes = Encoding::WriteJournalStart(start);
             std::vector<Encoding::KeptValue> values;
             values.push_back(
               {.name = Encoding::JournalStartName(_asked->task), .bytes = std::move(bytes).value_or(std::vector<std::uint8_t>{})});
             CommitKept(_asked, std::move(values), false,
                        [this, _asked](bool _isKept) { Refuse(_asked, _isKept ? Outcome::Done : Outcome::NotCommitted, 0); });
           });
}

} // namespace Neuron::BrokerCore
