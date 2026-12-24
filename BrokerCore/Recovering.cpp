// BrokerCore/Recovering.cpp
#include "pch.h"
#include "BrokerCore/Recovering.h"
#include "BrokerCore/Pairing.h"
#include "Crypto/HashKind.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServiceAnswer.h"
#include "Platform/Program.h"

#include <algorithm>
#include <expected>
#include <set>
#include <tuple>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::BackupTrouble;
using Encoding::OwnerAnswer;
using Encoding::RecoveryStage;
using PCode::Outcome;

[[nodiscard]] OwnerAnswer Refused(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .body = {}};
}

[[nodiscard]] OwnerAnswer BadValue() noexcept
{
  return Refused(Outcome::Rejected, static_cast<std::uint32_t>(PCode::Detail::BadValue));
}

[[nodiscard]] OwnerAnswer Done(const Encoding::BackupResult& _result) noexcept
{
  auto body = Encoding::WriteBackupResult(_result);
  if (!body)
  {
    return Refused(Outcome::Rejected, static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)};
}

/// The device of the log that was added with exactly these keys and is accepted, if there is one.
[[nodiscard]] std::optional<Crypto::Hash256> DeviceWith(const KeyLog& _log, const Encoding::KeyGroup& _signing,
                                                        const Encoding::KeyGroup& _unwrapping) noexcept
{
  for (const Crypto::Hash256& device : _log.Members())
  {
    const Encoding::AddDevice* added = _log.FindDevice(device);
    if (added != nullptr && _log.IsAccepted(device) && added->signingKeys == _signing && added->unwrappingKeys == _unwrapping)
    {
      return device;
    }
  }
  return std::nullopt;
}

/// The events that may be kept, each after what it rests on. `_isKept` says which are looked at at all.
[[nodiscard]] std::vector<Encoding::SignedRecord> InOrder(std::span<const Encoding::SignedRecord> _events,
                                                          const std::vector<bool>& _isKept) noexcept
{
  struct Waiting
  {
    std::size_t index = 0;
    Crypto::Hash256 name{};
    std::vector<Crypto::Hash256> restsOn;
  };
  std::vector<Waiting> waiting;
  for (std::size_t index = 0; index != _events.size(); ++index)
  {
    const auto read = _isKept[index]
                        ? Encoding::ReadKeyEvent(_events[index].record)
                        : std::expected<Encoding::KeyEvent, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
    if (read && !std::holds_alternative<Encoding::SuspendDevice>(read->body))
    {
      waiting.push_back({.index = index,
                         .name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _events[index].record),
                         .restsOn = Encoding::WhatItRestsOn(*read)});
    }
  }
  std::vector<Encoding::SignedRecord> ordered;
  std::set<Crypto::Hash256> names;
  // Each pass takes what rests only on what was taken. A pass that takes nothing ends it, so it is at most as many
  // passes as there are events, and the log is bounded by whoever read it.
  for (bool isAnyTaken = true; isAnyTaken;)
  {
    isAnyTaken = false;
    for (auto it = waiting.begin(); it != waiting.end();)
    {
      const bool isReady = !names.contains(it->name) &&
                           std::ranges::all_of(it->restsOn, [&names](const Crypto::Hash256& _name) { return names.contains(_name); });
      if (!isReady)
      {
        ++it;
        continue;
      }
      names.insert(it->name);
      ordered.push_back(_events[it->index]);
      it = waiting.erase(it);
      isAnyTaken = true;
    }
  }
  return ordered;
}

} // namespace

SettledLog SettleLog(const Crypto::Hash256& _identity, std::span<const Encoding::SignedRecord> _events) noexcept
{
  // First what may be kept at all, in order. Then what a log judged from that takes, which may leave out something
  // that others rested on. Then the log of exactly what is left.
  std::vector<Encoding::SignedRecord> kept = InOrder(_events, std::vector<bool>(_events.size(), true));
  {
    KeyLog judged(_identity);
    const std::vector<Encoding::RecordVerdict> verdicts = judged.TakeEvents(kept);
    std::vector<bool> isTaken(kept.size());
    for (std::size_t index = 0; index != kept.size(); ++index)
    {
      isTaken[index] = verdicts[index] == Encoding::RecordVerdict::Taken;
    }
    kept = InOrder(kept, isTaken);
  }
  SettledLog settled{.log = std::make_unique<KeyLog>(_identity), .events = {}};
  const std::vector<Encoding::RecordVerdict> verdicts = settled.log->TakeEvents(kept);
  for (std::size_t index = 0; index != kept.size(); ++index)
  {
    if (verdicts[index] != Encoding::RecordVerdict::Taken)
    {
      // It was taken a moment ago with the same events before it: so nothing is left out here. If it ever is, the
      // log is not one this machine keeps.
      return {.log = std::make_unique<KeyLog>(_identity), .events = {}};
    }
  }
  settled.events = std::move(kept);
  return settled;
}

Recovering::Recovering(Platform::Port& _port, Neighbor& _store, PeerSessions& _sessions, NodeHost& _node, const TrustedClock& _clock,
                       const MachineSigner& _signer) noexcept
  : m_port(_port),
    m_sessions(_sessions),
    m_node(_node),
    m_clock(_clock),
    m_signer(_signer),
    m_adopting(_port, _store, _clock, _signer)
{
}

bool Recovering::IsAskedHere(const Encoding::BackupRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::AskBeginRecovery>(_request) || std::holds_alternative<Encoding::AskReadBackup>(_request) ||
         std::holds_alternative<Encoding::AskRecoveryState>(_request) || std::holds_alternative<Encoding::AskRecover>(_request) ||
         std::holds_alternative<Encoding::AskContinueFromBackup>(_request);
}

bool Recovering::HasEnded() const noexcept
{
  return m_hasEnded;
}

bool Recovering::IsUnderWay() const noexcept
{
  return m_hasEnded || (m_attempt && m_attempt->stage != RecoveryStage::Failed);
}

Encoding::RecoveryState Recovering::State() const noexcept
{
  Encoding::RecoveryState state;
  if (m_attempt)
  {
    state.stage = m_attempt->stage;
    state.trouble = m_attempt->trouble;
    if (m_attempt->stage == RecoveryStage::AwaitingSignature)
    {
      state.addDevice = m_attempt->addDevice;
    }
    state.areLocksCut = m_attempt->areLocksCut;
  }
  return state;
}

void Recovering::Fail(Encoding::BackupTrouble _trouble, std::string_view _why) noexcept
{
  if (m_attempt)
  {
    m_attempt->stage = RecoveryStage::Failed;
    m_attempt->trouble = _trouble;
    m_attempt->log.reset();
    m_attempt->events.clear();
  }
  static_cast<void>(m_port.WriteLine(_why).has_value());
}

void Recovering::Ask(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  if (m_hasEnded || (m_attempt && m_attempt->stage == RecoveryStage::Adopting))
  {
    _onAnswer(std::holds_alternative<Encoding::AskRecoveryState>(_request) ? Done(State()) : Refused(Outcome::Busy, 0));
    return;
  }
  if (const auto* begin = std::get_if<Encoding::AskBeginRecovery>(&_request))
  {
    Begin(*begin, std::move(_onAnswer));
  }
  else if (const auto* read = std::get_if<Encoding::AskReadBackup>(&_request))
  {
    Read(*read, std::move(_onAnswer));
  }
  else if (std::holds_alternative<Encoding::AskRecoveryState>(_request))
  {
    _onAnswer(Done(State()));
  }
  else if (const auto* recover = std::get_if<Encoding::AskRecover>(&_request))
  {
    Recover(*recover, std::move(_onAnswer));
  }
  else
  {
    // To go on from a backup as it is is asked of the device this machine becomes.
    _onAnswer(Refused(Outcome::Rejected, static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
  }
}

void Recovering::Begin(const Encoding::AskBeginRecovery& _asked, OnAnswer&& _onAnswer) noexcept
{
  // A machine that keeps other machines' backups stays that: a device's store is not a node's.
  if (m_node.IsNode())
  {
    _onAnswer(Refused(Outcome::Rejected, static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
    return;
  }
  Attempt attempt;
  attempt.identity = _asked.identity;
  attempt.rootKey = _asked.rootKey;
  attempt.nodes.push_back(_asked.backup);
  if (_asked.checkpoint)
  {
    attempt.nodes.push_back(*_asked.checkpoint);
  }
  const std::uint64_t now = m_clock.NowNanoseconds();
  for (const Encoding::NamedNode& node : attempt.nodes)
  {
    const auto name = Encoding::NameOf(node.keys);
    const bool isRole = node.role == (&node == &attempt.nodes.front() ? Encoding::NodeRole::Backup : Encoding::NodeRole::Checkpoint);
    auto permit =
      name && isRole && *name != m_signer.Name()
        ? Encoding::WriteBackupPermit({.identity = _asked.identity,
                                       .node = *name,
                                       .reader = m_signer.Name(),
                                       .issuedAtNanoseconds = now,
                                       .expiresAtNanoseconds = now + Encoding::BACKUP_PERMIT_NANOSECONDS_MAX,
                                       .fallbackKey = std::nullopt})
        : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Contradiction));
    if (!permit)
    {
      _onAnswer(BadValue());
      return;
    }
    attempt.permits.push_back(std::move(*permit));
  }
  if (attempt.nodes.size() == 2 && attempt.nodes[0].keys == attempt.nodes[1].keys)
  {
    _onAnswer(BadValue()); // the checkpoint is somewhere else, or it says nothing the backup node does not
    return;
  }
  // The one before it, if any, is over: its readers go, and with them every answer still on its way.
  m_attempt.emplace(std::move(attempt));
  _onAnswer(Done(Encoding::RecoveryBegun{.permits = m_attempt->permits}));
}

void Recovering::Read(const Encoding::AskReadBackup& _asked, OnAnswer&& _onAnswer) noexcept
{
  if (!m_attempt || m_attempt->stage != RecoveryStage::AwaitingPermits || _asked.permits.size() != m_attempt->permits.size())
  {
    _onAnswer(BadValue());
    return;
  }
  Attempt& attempt = *m_attempt;
  std::vector<Encoding::KnownMachine> machines;
  for (std::size_t index = 0; index != attempt.nodes.size(); ++index)
  {
    // What was handed out and nothing else: this machine shows a node no permission it did not write itself.
    if (_asked.permits[index].permit != attempt.permits[index] || _asked.permits[index].signatures.empty())
    {
      _onAnswer(BadValue());
      return;
    }
    machines.push_back({.keys = attempt.nodes[index].keys, .address = attempt.nodes[index].address});
  }
  m_node.KnowAlso(machines);
  for (std::size_t index = 0; index != attempt.nodes.size(); ++index)
  {
    attempt.readers.push_back(std::make_unique<NodeReader>(
      m_port, m_sessions, Encoding::RecoveryNode{.node = attempt.nodes[index], .permit = _asked.permits[index]}));
  }
  attempt.stage = RecoveryStage::Reading;
  _onAnswer(Done(State()));
  ReadLogOf(0);
}

void Recovering::ReadLogOf(std::size_t _node) noexcept
{
  if (!m_attempt || m_attempt->stage != RecoveryStage::Reading)
  {
    return;
  }
  if (_node == m_attempt->readers.size())
  {
    // The checkpoint's events go first. A backup node that fills its log up to the bound, with events or with rubbish,
    // then leaves the checkpoint's word standing: that a root key was replaced, for one.
    Attempt& attempt = *m_attempt;
    for (std::size_t node = attempt.readers.size(); node-- > 0;)
    {
      for (Encoding::SignedRecord& event : attempt.eventsOf[node])
      {
        if (attempt.events.size() < PAIRING_LOG_EVENTS_MAX && Encoding::ReadKeyEvent(event.record) &&
            std::ranges::find(attempt.events, event) == attempt.events.end())
        {
          attempt.events.push_back(std::move(event));
        }
      }
    }
    attempt.eventsOf.clear();
    ReadLocks();
    return;
  }
  m_attempt->readers[_node]->ReadLog(PAIRING_LOG_EVENTS_MAX, PAIRING_LOG_BYTES_MAX,
                                     [this, _node](std::optional<std::vector<Encoding::SignedRecord>>&& _events)
                                     {
                                       if (!m_attempt || m_attempt->stage != RecoveryStage::Reading)
                                       {
                                         return;
                                       }
                                       if (!_events && _node == 0)
                                       {
                                         Fail(BackupTrouble::Unreachable,
                                              "The backup was not read: the storage node did not answer, or does not take the "
                                              "permission it was shown. Check its address, its keys and this machine's clock.");
                                         return;
                                       }
                                       // The checkpoint's part of the log is a help and no more: the backup is judged
                                       // against the checkpoint later, by the device this machine becomes.
                                       m_attempt->eventsOf.resize(m_attempt->readers.size());
                                       m_attempt->eventsOf[_node] = std::move(_events).value_or(std::vector<Encoding::SignedRecord>{});
                                       ReadLogOf(_node + 1);
                                     });
}

void Recovering::ReadLocks() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  // The recovery key's private half, locked, as the backup node holds it (ADR-136). A node that holds none, or does not
  // say, leaves the machine without: it comes back all the same, and opens nothing that was encrypted for lost devices.
  // One more is asked for than is read, so that a list that was cut is known to be (the review's finding 30).
  m_attempt->readers[0]->List(Encoding::NodeItemKind::RecoveryKeyLocks, RECOVERY_LOCK_ITEMS_MAX + 1,
                              [this](std::optional<std::vector<Crypto::Hash256>>&& _names)
                              {
                                if (!m_attempt || m_attempt->stage != RecoveryStage::Reading)
                                {
                                  return;
                                }
                                // A list that does not come is locks that may have been left out, like one cut short.
                                m_attempt->areLocksCut = !_names.has_value();
                                std::vector<Crypto::Hash256> names = std::move(_names).value_or(std::vector<Crypto::Hash256>{});
                                if (names.size() > RECOVERY_LOCK_ITEMS_MAX)
                                {
                                  names.resize(RECOVERY_LOCK_ITEMS_MAX);
                                  m_attempt->areLocksCut = true;
                                }
                                ReadLocksOf(std::move(names), 0);
                              });
}

void Recovering::ReadLocksOf(std::vector<Crypto::Hash256>&& _names, std::size_t _next) noexcept
{
  if (!m_attempt)
  {
    return;
  }
  if (_next == _names.size())
  {
    Prepare();
    return;
  }
  const Encoding::NodeItemName item{.kind = Encoding::NodeItemKind::RecoveryKeyLocks, .name = _names[_next]};
  m_attempt->readers[0]->ReadItem(
    item,
    [this, names = std::move(_names), _next](NodeReader::Read _read, std::vector<std::uint8_t>&& _bytes) mutable
    {
      if (!m_attempt || m_attempt->stage != RecoveryStage::Reading)
      {
        return;
      }
      auto locks =
        _read == NodeReader::Read::Whole
          ? Encoding::ReadRecoveryKeyLocks(_bytes)
          : std::expected<Encoding::RecoveryKeyLocks, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      if (!locks)
      {
        m_attempt->areLocksCut = true; // listed, and not given or not a record: what it held is not known
      }
      else if (locks->identity == m_attempt->identity)
      {
        m_attempt->locks.push_back(std::move(*locks));
      }
      ReadLocksOf(std::move(names), _next + 1);
    });
}

void Recovering::ChooseLocks(const KeyLog& _log) noexcept
{
  // Of the recovery key the log names now, from every copy the node gave. Nobody signed them, and nothing here can tell
  // a lock that opens from one that does not: the secret does, when the person unlocks (BrokerCore/RecoveryKey.h). So
  // two that differ in the sealed bytes alone are both kept, and when there are more than can be kept, those of the
  // root keys that stand go first and the person is told that some were left out.
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  const Encoding::KeyGroup* recovery = _log.RecoveryKey();
  const auto name = recovery != nullptr ? Encoding::NameOf(*recovery) : std::unexpected(Encoding::EncodingFault::Truncated);
  attempt.locksToKeep = {.identity = attempt.identity, .recoveryKey = name.value_or(Crypto::Hash256{}), .locks = {}};
  if (!name)
  {
    return;
  }
  std::vector<Encoding::RecoveryKeyLock>& kept = attempt.locksToKeep.locks;
  for (const Encoding::RecoveryKeyLocks& locks : attempt.locks)
  {
    if (locks.recoveryKey == *name)
    {
      kept.insert(kept.end(), locks.locks.begin(), locks.locks.end());
    }
  }
  std::ranges::sort(kept, Encoding::IsLockBefore);
  const auto twice = std::ranges::unique(kept);
  kept.erase(twice.begin(), twice.end());
  const Rules::JudgedLog& judged = _log.Judged();
  std::ranges::stable_partition(kept, [&judged](const Encoding::RecoveryKeyLock& _lock)
                                { return std::ranges::find(judged.rootKeys, _lock.rootKey) != judged.rootKeys.end(); });
  if (kept.size() > Encoding::RECOVERY_KEY_LOCKS_MAX)
  {
    kept.resize(Encoding::RECOVERY_KEY_LOCKS_MAX);
    attempt.areLocksCut = true;
  }
  std::ranges::sort(kept, Encoding::IsLockBefore);
}

std::optional<std::vector<std::uint8_t>> Recovering::LocksToKeep() const noexcept
{
  if (!m_attempt || m_attempt->locksToKeep.locks.empty())
  {
    return std::nullopt;
  }
  auto bytes = Encoding::WriteRecoveryKeyLocks(m_attempt->locksToKeep);
  return bytes ? std::optional(std::move(*bytes)) : std::nullopt;
}

void Recovering::Prepare() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  // Judged here, by the identity the person named and by nothing a node says.
  SettledLog settled = SettleLog(attempt.identity, attempt.events);
  if (!settled.log->Judged().hasInception || settled.log->FindRootKey(attempt.rootKey) == nullptr)
  {
    Fail(BackupTrouble::Damaged, "The backup was not read: what the storage node holds is not the log of the identity that was "
                                 "named, or the root key that was named is none of its root keys.");
    return;
  }
  ChooseLocks(*settled.log);
  // Its lists come from the log as this machine will keep it, so it rests on nothing that is left out.
  const Encoding::KeyEvent event = settled.log->WithLists({.restsOn = {},
                                                           .hadSeen = {},
                                                           .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                       .nodePlace = std::nullopt,
                                                                                       .isInteractive = true,
                                                                                       .signingKeys = m_signer.Group(),
                                                                                       .unwrappingKeys = m_signer.UnwrappingGroup()}},
                                                          attempt.rootKey);
  auto record = Encoding::WriteKeyEvent(event);
  if (!record)
  {
    Fail(BackupTrouble::Damaged, "The backup was not read: the event that adds this machine could not be written.");
    return;
  }
  attempt.addDevice = std::move(*record);
  attempt.events = std::move(settled.events);
  attempt.log = std::move(settled.log);
  attempt.stage = RecoveryStage::AwaitingSignature;
}

void Recovering::Recover(const Encoding::AskRecover& _asked, OnAnswer&& _onAnswer) noexcept
{
  if (!m_attempt || m_attempt->stage != RecoveryStage::AwaitingSignature || _asked.addDevice.record != m_attempt->addDevice)
  {
    _onAnswer(BadValue());
    return;
  }
  Attempt& attempt = *m_attempt;
  // The signature is the root key's or the event does not count, and then no device of the log has these keys.
  const Encoding::RecordVerdict verdict = attempt.log->TakeEvent(_asked.addDevice);
  attempt.log->Judge();
  const std::optional<Crypto::Hash256> device = DeviceWith(*attempt.log, m_signer.Group(), m_signer.UnwrappingGroup());
  if (verdict != Encoding::RecordVerdict::Taken || !device ||
      *device != Crypto::HashOf(Crypto::HashKind::KeyEvent, _asked.addDevice.record))
  {
    // The log took nothing, or holds it without counting it. Either way the person signs again after a new reading.
    Fail(BackupTrouble::Damaged, "This machine was not made a device: the event that adds it is not signed by the root key that "
                                 "was named, or does not count in the log.");
    _onAnswer(Refused(Outcome::Rejected, static_cast<std::uint32_t>(Encoding::ServiceDetail::EventSpent)));
    return;
  }
  Encoding::RecoveryNote note{.backup = attempt.readers[0]->Node(), .checkpoint = std::nullopt};
  note.areLocksCut = attempt.areLocksCut;
  if (attempt.readers.size() == 2)
  {
    note.checkpoint = attempt.readers[1]->Node();
  }
  auto noted = Encoding::WriteRecoveryNote(note);
  if (!noted)
  {
    Fail(BackupTrouble::Damaged, "This machine was not made a device: it could not keep where its backup is.");
    _onAnswer(BadValue());
    return;
  }
  Adoption adoption{.identity = attempt.identity,
                    .device = *device,
                    .position = attempt.log->LiftsToCite(*device),
                    .events = std::move(attempt.events),
                    .alsoKept = {}};
  adoption.events.push_back(_asked.addDevice);
  adoption.alsoKept.push_back({.name = Encoding::KEPT_RECOVERY_NOTE, .bytes = std::move(*noted)});
  if (auto locks = LocksToKeep())
  {
    adoption.alsoKept.push_back({.name = Encoding::KEPT_RECOVERY_KEY_LOCKS, .bytes = std::move(*locks)});
  }
  attempt.events.clear();
  attempt.stage = RecoveryStage::Adopting;
  _onAnswer(Done(State()));
  m_adopting.Begin(std::move(adoption),
                   [this](bool _wasAsked, std::string_view _why)
                   {
                     if (_wasAsked)
                     {
                       m_hasEnded = true;
                       return;
                     }
                     Fail(BackupTrouble::StoreFailed, _why);
                   });
}

} // namespace Neuron::BrokerCore
