// BrokerCore/AuditLog.cpp
#include "pch.h"
#include "BrokerCore/AuditLog.h"
#include "BrokerCore/EpochKeys.h"
#include "Crypto/ContentCipher.h"
#include "Crypto/HashKind.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/SigningChain.h"

#include <algorithm>
#include <expected>
#include <iterator>
#include <set>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint32_t KEPT_ANSWER_BYTES_MAX = 4096;
/// How often an epoch is looked for again because the last one ended before the batch was committed.
constexpr std::size_t KEY_ATTEMPTS_MAX = 3;

/// The task of an agent, or none where this device knows of no such agent.
[[nodiscard]] std::optional<Crypto::Hash256> TaskOf(LocalIdentity& _identity, const Crypto::Hash256& _agent) noexcept
{
  if (const Encoding::CreateObject* created = _identity.creations.Find(_agent); created != nullptr)
  {
    return created->objectType == Encoding::AGENT_OBJECT_TYPE ? created->owningTask : std::nullopt;
  }
  // Its creation is not here, or was not asked for yet, so a delegation says it: one that was given, and if there is
  // none, one of which that can't be said yet. Two that name different tasks can't both be right.
  std::set<Crypto::Hash256> given;
  std::set<Crypto::Hash256> maybe;
  for (const auto& [name, delegation] : _identity.credentials.AgentDelegations())
  {
    if (delegation.agent != _agent)
    {
      continue;
    }
    if (const auto wasGiven = _identity.authority.WasGiven(delegation); wasGiven)
    {
      given.insert(delegation.task);
    }
    else if (wasGiven.error() == Refusal::CreationMissing)
    {
      maybe.insert(delegation.task);
    }
  }
  const std::set<Crypto::Hash256>& tasks = given.empty() ? maybe : given;
  return tasks.size() == 1 ? std::optional(*tasks.begin()) : std::nullopt;
}

/// The object a use is written down with: the one that was asked for if the agent was given it, and else none.
[[nodiscard]] bool IsGiven(const LocalIdentity& _identity, const Crypto::Hash256& _agent, const Crypto::Hash256& _task,
                           const Crypto::Hash256& _object) noexcept
{
  if (_object == _task)
  {
    return true;
  }
  return std::ranges::any_of(_identity.credentials.AgentDelegations(),
                             [&](const auto& _held)
                             {
                               const Encoding::AgentDelegation& delegation = _held.second;
                               if (delegation.agent != _agent || delegation.task != _task ||
                                   !std::ranges::binary_search(delegation.scope.grants, _object, {}, &Encoding::AgentGrant::object))
                               {
                                 return false;
                               }
                               const auto wasGiven = _identity.authority.WasGiven(delegation);
                               return wasGiven || wasGiven.error() == Refusal::CreationMissing;
                             });
}

[[nodiscard]] bool IsCall(Encoding::AuditUseKind _kind) noexcept
{
  return _kind == Encoding::AuditUseKind::CallSent || _kind == Encoding::AuditUseKind::CallServed;
}

/// How many of an agent's rows have to be taken before a use of this kind gets no new one. An agent picks its calls, so
/// they leave room for what it read and wrote, and all of these for data that left.
[[nodiscard]] std::size_t RowsFor(const Encoding::AuditUseKey& _key) noexcept
{
  if (_key.kind == Encoding::AuditUseKind::DataSent)
  {
    return Encoding::AUDIT_USES_PER_AGENT_MAX;
  }
  if (!IsCall(_key.kind))
  {
    return AUDIT_ROWS_BUT_DATA_SENT;
  }
  return _key.operation != 0 ? AUDIT_ROWS_FOR_OPERATIONS : AUDIT_ROWS_FOR_CALLS;
}

} // namespace

AuditLog::AuditLog(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

bool AuditLog::HasLog() const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::AddDevice* self = identity.log.FindDevice(identity.Self());
  return self != nullptr && self->role != Encoding::DeviceRole::Node;
}

std::uint64_t AuditLog::Now() const noexcept
{
  return std::max<std::uint64_t>(m_parts.identity.clock.NowNanoseconds(), 1); // no record holds the time zero
}

bool AuditLog::IsMarked() const noexcept
{
  return m_mark.openSinceNanoseconds.has_value() && !m_isEnding;
}

bool AuditLog::IsEmpty() const noexcept
{
  return m_open.openedAtNanoseconds == 0;
}

void AuditLog::SetDue() noexcept
{
  m_dueNanoseconds = std::min(m_dueNanoseconds, m_parts.port.MonotonicNanoseconds() + Encoding::AUDIT_BATCH_NANOSECONDS);
}

AuditLog::Open& AuditLog::Opened() noexcept
{
  if (IsEmpty())
  {
    m_open.openedAtNanoseconds = Now();
    SetDue();
  }
  return m_open;
}

void AuditLog::Start(const Encoding::AuditMark& _kept) noexcept
{
  m_mark = _kept;
  if (m_mark.openSinceNanoseconds)
  {
    // It stopped with a batch open. That is said at once, and until it is written the old mark stands: a second power
    // cut before that makes the gap longer and doesn't hide it.
    const std::uint64_t now = std::max(Now(), *m_mark.openSinceNanoseconds);
    Opened().gap = Encoding::AuditGap{.sinceNanoseconds = *m_mark.openSinceNanoseconds, .untilNanoseconds = now};
    m_dueNanoseconds = 0;
  }
}

// ── The mark ──

std::optional<Encoding::CommitEntry> AuditLog::EntryOf(const Encoding::AuditMark& _mark) noexcept
{
  auto bytes = Encoding::WriteAuditMark(_mark);
  if (!bytes)
  {
    return std::nullopt;
  }
  return Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                   .value = {.name = Encoding::KEPT_AUDIT_MARK, .bytes = std::move(*bytes)}};
}

void AuditLog::Begin(OnTold&& _onBegun) noexcept
{
  if (!HasLog())
  {
    ++m_underWay;
    _onBegun(true);
    return;
  }
  if (m_parts.identity.isReadOnly)
  {
    _onBegun(false);
    return;
  }
  if (IsMarked())
  {
    ++m_underWay;
    _onBegun(true);
    return;
  }
  m_beginning.push_back(std::move(_onBegun));
  KeepMark();
}

void AuditLog::TellBeginning(bool _isKept) noexcept
{
  const std::vector<OnTold> told = std::exchange(m_beginning, {});
  if (_isKept)
  {
    // All of them before the first is told: what one does may close the batch.
    m_underWay += told.size();
  }
  for (const OnTold& each : told)
  {
    each(_isKept);
  }
}

void AuditLog::KeepMark() noexcept
{
  if (m_isMarking || m_isEnding)
  {
    return; // whoever waits is told when that has ended
  }
  m_isMarking = true;
  auto next = std::make_shared<Encoding::AuditMark>();
  m_parts.committer.Commit(
    [this, next](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
    {
      if (IsMarked())
      {
        m_isMarking = false; // a batch was written meanwhile, and left the mark
        SetDue();
        TellBeginning(true);
        return std::nullopt;
      }
      *next = m_mark;
      next->openSinceNanoseconds = Now();
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      if (auto entry = EntryOf(*next))
      {
        plan.entries.push_back(std::move(*entry));
      }
      return plan;
    },
    [this, next](CommitEnd&& _end)
    {
      m_isMarking = false;
      const bool isKept = PCode::EffectOf(_end.outcome) == PCode::Effect::Done;
      if (isKept)
      {
        m_mark = *next;
        SetDue();
      }
      TellBeginning(isKept);
    });
}

void AuditLog::EndMark() noexcept
{
  m_isMarking = true;
  auto next = std::make_shared<Encoding::AuditMark>();
  m_parts.committer.Commit(
    [this, next](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
    {
      m_isMarking = false;
      if (!IsMarked() || !IsEmpty() || m_underWay != 0 || m_writing)
      {
        SetDue(); // something came
        return std::nullopt;
      }
      *next = m_mark;
      next->openSinceNanoseconds.reset();
      auto entry = EntryOf(*next);
      if (!entry)
      {
        return std::nullopt;
      }
      m_isEnding = true;
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.push_back(std::move(*entry));
      return plan;
    },
    [this, next](CommitEnd&& _end)
    {
      m_isEnding = false;
      if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
      {
        m_mark = *next;
      }
      if (IsMarked())
      {
        TellBeginning(true);
      }
      else if (!m_beginning.empty() || !IsEmpty())
      {
        KeepMark();
      }
    });
}

// ── What is noted ──

bool AuditLog::AddTo(Open& _open, const Encoding::AuditUseKey& _key, std::uint64_t _nowNanoseconds) noexcept
{
  if (const auto row = _open.uses.find(_key); row != _open.uses.end())
  {
    row->second.count += 1;
    row->second.lastNanoseconds = std::max(row->second.lastNanoseconds, _nowNanoseconds);
    return true;
  }
  // All agents together are held to the same shares of a batch as each one is of its rows.
  const std::size_t rowsMax = RowsFor(_key);
  std::size_t& rows = _open.rowsOf[_key.agent];
  if (rows >= rowsMax || _open.uses.size() >= Encoding::AUDIT_USES_MAX / Encoding::AUDIT_USES_PER_AGENT_MAX * rowsMax)
  {
    return false;
  }
  rows += 1;
  _open.uses.emplace(_key, Count{.count = 1, .firstNanoseconds = _nowNanoseconds, .lastNanoseconds = _nowNanoseconds});
  return true;
}

void AuditLog::NoteUse(const AgentUse& _use) noexcept
{
  m_underWay -= std::min<std::size_t>(m_underWay, 1);
  if (!HasLog() || m_parts.identity.isReadOnly)
  {
    return;
  }
  const std::uint64_t now = Now();
  LocalIdentity& identity = m_parts.identity;
  const std::optional<Crypto::Hash256> task = TaskOf(identity, _use.agent);
  if (!task)
  {
    // Whoever said that this is an agent chose the name, so it is not written down.
    Opened().uncounted += 1;
    return;
  }
  const bool isGiven = IsGiven(identity, _use.agent, *task, _use.object);
  Encoding::AuditUseKey key{.agent = _use.agent,
                            .task = *task,
                            .kind = _use.kind,
                            .object = isGiven || _use.kind == Encoding::AuditUseKind::DataSent ? _use.object : Crypto::Hash256{},
                            .operation = 0,
                            .detail = _use.detail};
  if (isGiven && _use.interfaceHash && _use.operation <= AUDIT_OPERATION_MAX)
  {
    const Encoding::CreateObject* object = identity.creations.Find(_use.object);
    const bool isTask = object != nullptr && IsTaskObject(*object) && _use.interfaceHash == Encoding::EffectsInterface();
    const bool isOwn = object != nullptr && object->binding && object->binding->exportedInterface == *_use.interfaceHash;
    key.operation = isTask || isOwn ? _use.operation : 0;
  }

  Open& open = Opened();
  if (AddTo(open, key, now))
  {
    return;
  }
  if (IsCall(key.kind) && key.operation != 0)
  {
    key.operation = 0; // which object it called is still said, with all operations in one row
    if (AddTo(open, key, now))
    {
      return;
    }
  }
  if (open.others.contains(_use.agent) || open.others.size() < Encoding::AUDIT_OTHERS_MAX)
  {
    open.others[_use.agent] += 1;
  }
  else
  {
    open.uncounted += 1;
  }
}

void AuditLog::NoteEffect(const Encoding::JournalEntry& _entry, const Crypto::Hash256& _fromDevice) noexcept
{
  if (!HasLog() || m_parts.identity.isReadOnly)
  {
    return;
  }
  Open& open = Opened();
  if (!IsMarked())
  {
    // Nothing waits for it. An effect is a write of the task's object too, so one that has no row still shows.
    KeepMark();
  }
  if (open.effects.size() >= Encoding::AUDIT_EFFECTS_MAX)
  {
    open.uncounted += 1;
    return;
  }
  const bool isEnded = _entry.step == Encoding::JournalStep::Ended;
  open.effects.push_back({.task = _entry.task,
                          .intent = _entry.intent,
                          .caller = _entry.caller,
                          .fromDevice = _fromDevice,
                          .kind = _entry.kind,
                          .destination = _entry.destination,
                          .approval = _entry.approval,
                          .reservedMicrocents = _entry.reservedMicrocents,
                          .atNanoseconds = Now(),
                          .step = _entry.step,
                          .outcome = isEnded ? _entry.outcome : PCode::Outcome::Done,
                          .detail = isEnded ? _entry.detail : 0,
                          .spentMicrocents = isEnded ? std::min(_entry.spentMicrocents, _entry.reservedMicrocents) : 0});
}

// ── Writing it ──

void AuditLog::Flush(OnTold&& _onWritten) noexcept
{
  if (!HasLog() || (IsEmpty() && !m_writing))
  {
    _onWritten(true); // nothing was used here
    return;
  }
  if (m_parts.identity.isReadOnly)
  {
    _onWritten(false);
    return;
  }
  if (!IsEmpty())
  {
    m_open.waiting.push_back(std::move(_onWritten));
    m_dueNanoseconds = 0;
  }
  else
  {
    m_writing->waiting.push_back(std::move(_onWritten));
  }
  m_retryNanoseconds = 0; // somebody waits
}

std::uint64_t AuditLog::NextWakeNanoseconds() const noexcept
{
  if (m_parts.identity.isReadOnly || !HasLog() || (m_writing && m_writing->isUnderWay))
  {
    return UINT64_MAX;
  }
  if (m_writing)
  {
    return m_retryNanoseconds;
  }
  const bool isFull = m_open.uses.size() >= Encoding::AUDIT_USES_MAX || m_open.effects.size() >= Encoding::AUDIT_EFFECTS_MAX;
  return isFull ? std::min(m_dueNanoseconds, m_nextFullNanoseconds) : m_dueNanoseconds;
}

void AuditLog::Turn() noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (NextWakeNanoseconds() > now)
  {
    return;
  }
  if (m_writing)
  {
    Write();
    return;
  }
  if (!IsEmpty())
  {
    Close();
    Write();
    return;
  }
  m_dueNanoseconds = UINT64_MAX;
  if (!IsMarked())
  {
    return;
  }
  if (m_underWay != 0)
  {
    m_dueNanoseconds = now + Encoding::AUDIT_BATCH_NANOSECONDS; // one that takes long. Its row opens the next batch
  }
  else if (!m_isMarking)
  {
    EndMark(); // nothing came after the last batch
  }
}

void AuditLog::Close() noexcept
{
  Open open = std::exchange(m_open, Open{});
  m_dueNanoseconds = UINT64_MAX;
  m_nextFullNanoseconds = m_parts.port.MonotonicNanoseconds() + AUDIT_RETRY_NANOSECONDS;
  Encoding::AuditBatch batch{.number = m_mark.nextNumber,
                             .openedAtNanoseconds = open.openedAtNanoseconds,
                             .closedAtNanoseconds = std::max(open.openedAtNanoseconds, Now()),
                             .gap = open.gap,
                             .uses = {},
                             .effects = std::move(open.effects),
                             .others = {},
                             .uncounted = open.uncounted};
  batch.uses.reserve(open.uses.size());
  for (const auto& [key, count] : open.uses)
  {
    batch.uses.push_back(
      {.key = key, .count = count.count, .firstNanoseconds = count.firstNanoseconds, .lastNanoseconds = count.lastNanoseconds});
  }
  for (const auto& [agent, count] : open.others)
  {
    batch.others.push_back({.agent = agent, .count = count});
  }
  m_writing = std::make_unique<Writing>();
  m_writing->waiting = std::move(open.waiting);
  m_writing->content = {Encoding::CONTENT_FORM};
  // It can't be refused: every row was made to fit. Should it be, its version holds the form alone, which no reader takes
  // for a batch, so that it shows as one that is missing.
  const std::vector<std::uint8_t> bytes = Encoding::WriteAuditBatch(batch).value_or(std::vector<std::uint8_t>{});
  m_writing->content.insert(m_writing->content.end(), bytes.begin(), bytes.end());
}

void AuditLog::Write() noexcept
{
  m_writing->isUnderWay = true;
  m_writing->keyCount = 0;
  if (m_mark.log)
  {
    FindKey();
  }
  else
  {
    Create();
  }
}

void AuditLog::Fail() noexcept
{
  // Everything stays as it was, the mark too. A device that is suspended writes when that is lifted.
  m_writing->isUnderWay = false;
  m_retryNanoseconds = m_parts.port.MonotonicNanoseconds() + AUDIT_RETRY_NANOSECONDS;
  std::vector<OnTold> waiting = std::exchange(m_writing->waiting, {});
  std::ranges::move(std::exchange(m_open.waiting, {}), std::back_inserter(waiting));
  for (const OnTold& each : waiting)
  {
    each(false);
  }
}

std::optional<CommitPlan> AuditLog::BuildCreation(const Encoding::ChainPlace& _place) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  if (!identity.authority.CheckSigner(identity.signer->Name()))
  {
    return std::nullopt;
  }
  // The mode and the type, and nothing else: that this object's versions are a list, all of which have to stay, is told
  // by what its creation does not say (ADR-091).
  auto creation = Encoding::WriteChange(
    {.signer = identity.signer->Name(),
     .place = _place,
     .position = identity.log.PositionOf(identity.Self()),
     .delegation = {},
     .intent = {},
     .body = Encoding::CreateObject{
       .mode = Encoding::SingleWriter{identity.Self()}, .objectType = Encoding::AUDIT_LOG_OBJECT_TYPE, .owningTask = {}, .binding = {}}});
  if (!creation)
  {
    return std::nullopt;
  }
  Writing& writing = *m_writing;
  writing.created = Crypto::HashOf(Crypto::HashKind::Change, *creation);
  writing.creation = *creation;
  writing.mark = m_mark;
  writing.mark.log = writing.created;
  auto mark = EntryOf(writing.mark);
  if (!mark)
  {
    return std::nullopt;
  }
  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Change, .name = writing.created}};
  plan.entries.emplace_back(Encoding::CommitChange{.change = std::move(*creation), .manifest = {}, .inheritedHead = {}});
  plan.entries.emplace_back(Encoding::CommitSignatures{
    identity.signer->Sign(Encoding::LinkOf(identity.Self(), _place, Encoding::LinkKind::Change, writing.created))});
  plan.entries.push_back(std::move(*mark));
  return plan;
}

void AuditLog::Create() noexcept
{
  m_parts.committer.Commit(
    [this](const Encoding::ChainPlace& _place)
    {
      auto plan = BuildCreation(_place);
      if (!plan)
      {
        Fail();
      }
      return plan;
    },
    [this](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        Fail();
        return;
      }
      m_mark = m_writing->mark;
      static_cast<void>(m_parts.identity.creations.Add(m_writing->created, m_writing->creation));
      FindKey();
    });
}

void AuditLog::FindKey() noexcept
{
  if (!m_mark.log || m_writing->keyCount++ == KEY_ATTEMPTS_MAX)
  {
    Fail();
    return;
  }
  m_parts.epochs->FindWritableKey(*m_mark.log, m_parts.port.MonotonicNanoseconds() + AUDIT_KEY_NANOSECONDS,
                                  [this](const Crypto::Hash256* _epoch, const Encoding::EpochKey* _key)
                                  {
                                    if (_epoch == nullptr || _key == nullptr)
                                    {
                                      Fail();
                                      return;
                                    }
                                    Seal(*_epoch, *_key);
                                  });
}

void AuditLog::Seal(const Crypto::Hash256& _epoch, const Encoding::EpochKey& _key) noexcept
{
  const Crypto::Hash256& self = m_parts.identity.Self();
  const Crypto::WriterKey writer{_key, _epoch, self};
  const auto chunk = Encoding::SealChunk(writer, m_writing->content);
  auto bytes = chunk
                 ? Encoding::WriteChunk(*chunk)
                 : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::TooLarge));
  if (!bytes)
  {
    Fail();
    return;
  }
  m_writing->chunk = {.address = Crypto::HashOf(Crypto::HashKind::Chunk, *bytes), .epoch = _epoch, .writer = self};
  auto record = Encoding::WriteBrokerToStore(Encoding::KeepLogChunk{std::move(*bytes)});
  if (!record)
  {
    Fail();
    return;
  }
  m_parts.store.Call(std::move(*record), KEPT_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                     [this](CallResult&& _result)
                     {
                       const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
                       const auto answer = answered != nullptr ? Encoding::ReadBrokerToStoreAnswer(*answered)
                                                               : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                                   std::unexpected(Encoding::EncodingFault::Truncated));
                       if (!answer || answer->outcome != PCode::Outcome::Done)
                       {
                         Fail();
                         return;
                       }
                       Commit();
                     });
}

void AuditLog::Commit() noexcept
{
  m_parts.committer.Commit(
    [this](const Encoding::ChainPlace& _place) -> std::optional<CommitPlan>
    {
      if (!m_mark.log || !m_parts.epochs->MayWriteUnder(*m_mark.log, {&m_writing->chunk, 1}))
      {
        FindKey(); // a device was removed since. Nothing is written under a key it has
        return std::nullopt;
      }
      auto plan = BuildVersion(_place);
      if (!plan)
      {
        Fail();
        return std::nullopt;
      }
      m_isEnding = !m_writing->mark.openSinceNanoseconds.has_value();
      return plan;
    },
    [this](CommitEnd&& _end)
    {
      const bool isDone = PCode::EffectOf(_end.outcome) == PCode::Effect::Done;
      m_isEnding = false;
      if (isDone)
      {
        m_mark = m_writing->mark;
        const std::vector<OnTold> waiting = std::move(m_writing->waiting);
        m_writing.reset();
        if (IsMarked())
        {
          SetDue();
        }
        for (const OnTold& each : waiting)
        {
          each(true);
        }
      }
      else
      {
        Fail();
      }
      if (IsMarked())
      {
        TellBeginning(true);
      }
      else if (!m_beginning.empty() || !IsEmpty())
      {
        KeepMark();
      }
    });
}

std::optional<CommitPlan> AuditLog::BuildVersion(const Encoding::ChainPlace& _place) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  if (!m_mark.log || !identity.authority.CheckSigner(identity.signer->Name()))
  {
    return std::nullopt;
  }
  const Crypto::Hash256 log = *m_mark.log;
  Writing& writing = *m_writing;
  auto manifest = Encoding::WriteManifest({.object = log,
                                           .device = identity.Self(),
                                           .number = _place.number,
                                           .objectType = Encoding::AUDIT_LOG_OBJECT_TYPE,
                                           .contentVersion = Encoding::AUDIT_CONTENT_VERSION,
                                           .chunks = {writing.chunk}});
  auto change =
    manifest ? Encoding::WriteChange({.signer = identity.signer->Name(),
                                      .place = _place,
                                      .position = identity.log.PositionOf(identity.Self()),
                                      .delegation = {},
                                      .intent = {},
                                      .body = Encoding::WriteObject{.object = log,
                                                                    .follows = {m_mark.lastChange.value_or(log)},
                                                                    .manifest = Crypto::HashOf(Crypto::HashKind::Manifest, *manifest)}})
             : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  if (!change)
  {
    return std::nullopt;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, *change);
  // What came since this batch was closed is under the same mark, which then stands from there on.
  std::optional<std::uint64_t> openSince;
  if (!IsEmpty())
  {
    openSince = m_open.openedAtNanoseconds;
  }
  else if (m_underWay != 0 || !m_beginning.empty())
  {
    openSince = Now();
  }
  writing.mark = {.log = log, .nextNumber = m_mark.nextNumber + 1, .lastChange = name, .openSinceNanoseconds = openSince};
  auto mark = EntryOf(writing.mark);
  if (!mark)
  {
    return std::nullopt;
  }
  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Change, .name = name}};
  plan.entries.emplace_back(Encoding::CommitChange{.change = std::move(*change), .manifest = std::move(*manifest), .inheritedHead = {}});
  plan.entries.emplace_back(
    Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(identity.Self(), _place, Encoding::LinkKind::Change, name))});
  plan.entries.push_back(std::move(*mark));
  return plan;
}

// ── For whoever serves a use ──

void BeginUse(ServingParts& _parts, const Encoding::Principal& _caller, AuditLog::OnTold&& _goOn) noexcept
{
  if (_caller.kind == Encoding::PrincipalKind::Agent && _parts.audit != nullptr)
  {
    _parts.audit->Begin(std::move(_goOn));
    return;
  }
  _goOn(true);
}

void NoteUse(ServingParts& _parts, const Encoding::Principal& _caller, AgentUse&& _use) noexcept
{
  if (_caller.kind == Encoding::PrincipalKind::Agent && _parts.audit != nullptr)
  {
    _use.agent = _caller.name;
    _parts.audit->NoteUse(_use);
  }
}

} // namespace Neuron::BrokerCore
