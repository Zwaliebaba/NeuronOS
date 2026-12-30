// BrokerCore/Recovering.cpp
#include "pch.h"
#include "BrokerCore/Recovering.h"
#include "BrokerCore/BackupEgress.h"
#include "BrokerCore/Pairing.h"
#include "Crypto/HashKind.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServiceAnswer.h"
#include "Platform/Program.h"

#include <algorithm>
#include <expected>
#include <set>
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

/// How long a storage node has to answer the dial that looks for it, and then to answer the proof.
constexpr std::uint64_t NODE_SEEK_NANOSECONDS = std::uint64_t{20} * NANOSECONDS_PER_SECOND;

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
                       const MachineSigner& _signer, const KeyLock& _lock) noexcept
  : m_port(_port),
    m_sessions(_sessions),
    m_node(_node),
    m_clock(_clock),
    m_signer(_signer),
    m_adopting(_port, _store, _clock, _signer, _lock)
{
}

bool Recovering::IsAskedHere(const Encoding::BackupRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::AskBeginRecovery>(_request) || std::holds_alternative<Encoding::AskReadBackup>(_request) ||
         std::holds_alternative<Encoding::AskRecoveryState>(_request) || std::holds_alternative<Encoding::AskRecover>(_request) ||
         std::holds_alternative<Encoding::AskContinueFromBackup>(_request) || std::holds_alternative<Encoding::AskStopRecovery>(_request);
}

std::vector<Encoding::KeyGroup> Recovering::RootKeys() const noexcept
{
  return m_attempt ? m_attempt->rootKeys : std::vector<Encoding::KeyGroup>{};
}

bool Recovering::IsPrepared(Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey,
                            std::span<const std::uint8_t> _record) const noexcept
{
  if (!m_attempt)
  {
    return false;
  }
  const auto isIt = [_record](const std::vector<std::uint8_t>& _written) { return std::ranges::equal(_written, _record); };
  // Any of them may sign the permissions, and the one that did signs the event.
  return _kind == Encoding::RootKeySigns::BackupPermit
           ? m_attempt->stage == RecoveryStage::AwaitingPermits && std::ranges::any_of(m_attempt->permits, isIt)
           : _kind == Encoding::RootKeySigns::KeyEvent && m_attempt->stage == RecoveryStage::AwaitingSignature &&
               _rootKey == m_attempt->rootKey && isIt(m_attempt->addDevice);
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
    state.troubleAt = m_attempt->stage == RecoveryStage::Failed ? m_attempt->troubleAt : std::nullopt;
    if (m_attempt->stage == RecoveryStage::AwaitingSignature)
    {
      state.addDevice = m_attempt->addDevice;
    }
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
  else if (std::holds_alternative<Encoding::AskStopRecovery>(_request))
  {
    // The person does not go on. Nothing was kept before the last step, so forgetting the attempt forgets all of it:
    // the readers and their permissions go with it, an answer still on its way finds no attempt of its number, and
    // nobody is looked for at any address. The machine is free again to begin anew, to join or to serve.
    // One thing stays until the broker starts again, as after an attempt that failed: once the nodes were read, they
    // are machines this one knows by their keys (NodeHost::KnowAlso). They get nothing by it: only the list of whom it
    // serves lets a machine store or read here.
    if (m_attempt)
    {
      m_attempt.reset();
      m_sessions.SetSought(std::nullopt, {});
    }
    _onAnswer(Done(State()));
  }
  else
  {
    // To go on from a backup as it is is asked of the device this machine becomes.
    _onAnswer(Refused(Outcome::Rejected, static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
  }
}

void Recovering::Begin(const Encoding::AskBeginRecovery& _asked, OnAnswer&& _onAnswer) noexcept
{
  // A machine that keeps other machines' backups stays that: a device's store is not a node's. As for a join.
  if (m_node.IsNode())
  {
    _onAnswer(Refused(Outcome::Rejected, static_cast<std::uint32_t>(Encoding::ServiceDetail::ServesMachines)));
    return;
  }
  // The same request again asks how it stands. Only one that failed is begun again by it.
  if (m_attempt && m_attempt->asked == _asked &&
      (m_attempt->stage == RecoveryStage::FindingNodes || m_attempt->stage == RecoveryStage::AwaitingPermits))
  {
    _onAnswer(Done(Encoding::RecoveryBegun{
      .permits = m_attempt->permits, .rootKeys = m_attempt->permits.empty() ? std::vector<Encoding::KeyGroup>{} : m_attempt->rootKeys}));
    return;
  }
  // The checkpoint is somewhere else, or it says nothing the backup node does not.
  if (_asked.checkpoint && (_asked.checkpoint->number == _asked.backup.number || _asked.checkpoint->address == _asked.backup.address))
  {
    _onAnswer(BadValue());
    return;
  }
  // The one before it, if any, is over: its readers go, and with them every answer still on its way.
  Attempt& attempt = m_attempt.emplace();
  attempt.asked = _asked;
  attempt.serial = ++m_attemptCount;
  attempt.sought.push_back(_asked.backup);
  if (_asked.checkpoint)
  {
    attempt.sought.push_back(*_asked.checkpoint);
  }
  _onAnswer(Done(Encoding::RecoveryBegun{.permits = {}, .rootKeys = {}}));
  Seek();
}

bool Recovering::IsSeeking(std::uint64_t _serial) const noexcept
{
  return m_attempt && m_attempt->serial == _serial && m_attempt->stage == RecoveryStage::FindingNodes;
}

void Recovering::FailSeeking(Encoding::BackupTrouble _trouble, std::string_view _why) noexcept
{
  m_sessions.SetSought(std::nullopt, {});
  if (m_attempt)
  {
    // The backup node is looked for first, so with none found yet it is that one.
    m_attempt->troubleAt = m_attempt->nodes.empty() ? Encoding::NodeRole::Backup : Encoding::NodeRole::Checkpoint;
  }
  Fail(_trouble, _why);
}

void Recovering::Seek() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  if (attempt.nodes.size() == attempt.sought.size())
  {
    m_sessions.SetSought(std::nullopt, {});
    WritePermits();
    return;
  }
  // One at a time: whoever answers this dial is taken only if its keys give this number, and otherwise is sent nothing.
  const Encoding::SoughtNode& sought = attempt.sought[attempt.nodes.size()];
  m_sessions.SetSought(sought.address, sought.number);
  const std::uint64_t serial = attempt.serial;
  const bool isAsked =
    m_sessions.ReachIntroduced(m_port.MonotonicNanoseconds() + NODE_SEEK_NANOSECONDS,
                               [this, serial](bool _isReached)
                               {
                                 if (!IsSeeking(serial))
                                 {
                                   return;
                                 }
                                 if (_isReached && m_sessions.SoughtKeys())
                                 {
                                   ShowProof(serial);
                                 }
                                 else if (m_sessions.WasAnotherSought())
                                 {
                                   FailSeeking(BackupTrouble::NotYourNode, "broker: at a storage node's address somebody else answers");
                                 }
                                 else
                                 {
                                   FailSeeking(BackupTrouble::Unreachable, "broker: a storage node does not answer");
                                 }
                               });
  if (!isAsked)
  {
    FailSeeking(BackupTrouble::Unreachable, "broker: a storage node could not be dialled");
  }
}

void Recovering::ShowProof(std::uint64_t _serial) noexcept
{
  // The number itself is never sent. The proof is of the keys this session is named by at both ends, so the node can
  // pass it on to nobody, and a node that does not hold the identity learns nothing it can try numbers against but a
  // hash of 120 bits it does not know.
  const auto sought = m_sessions.SoughtKeys();
  if (!m_attempt || !sought)
  {
    FailSeeking(BackupTrouble::Unreachable, "broker: the storage node that answered is gone");
    return;
  }
  const Encoding::KeyGroup& keys = *sought;
  const auto name = Encoding::NameOf(keys);
  const Encoding::NodeRequest request = Encoding::NodeShowProof{
    .proof = Encoding::RecoveryProofOf(m_attempt->asked.identity, name.value_or(Crypto::Hash256{}), m_signer.Name())};
  auto bytes =
    name && MayLeaveForRestore(request)
      ? Encoding::WriteNodeRequest(request)
      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Contradiction));
  auto record = bytes ? Encoding::WritePeerRequest(Encoding::PeerBackup{.request = std::move(*bytes)})
                      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
  const bool isAsked =
    record && m_sessions.AskIntroduced(
                std::move(*record), m_port.MonotonicNanoseconds() + NODE_SEEK_NANOSECONDS,
                [this, _serial, keys](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
                {
                  if (!IsSeeking(_serial))
                  {
                    return;
                  }
                  const auto answer =
                    _outcome == Session::RequestOutcome::Answered
                      ? Encoding::ReadPeerAnswer(_bytes)
                      : std::expected<Encoding::PeerAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
                  const auto* backup = answer ? std::get_if<Encoding::PeerBackupAnswer>(&*answer) : nullptr;
                  const auto told =
                    backup != nullptr
                      ? Encoding::ReadNodeAnswer(backup->answer)
                      : std::expected<Encoding::NodeAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
                  const auto* named = told ? std::get_if<Encoding::NodeProofAnswer>(&*told) : nullptr;
                  if (named == nullptr)
                  {
                    // A node says nothing to a machine whose proof fits no identity it stores for, as to any stranger.
                    FailSeeking(BackupTrouble::Refused, "broker: a storage node does not hold the identity of that number");
                    return;
                  }
                  TakeName(keys, *named);
                });
  if (!isAsked)
  {
    FailSeeking(BackupTrouble::Unreachable, "broker: a storage node could not be asked");
  }
}

void Recovering::TakeName(const Encoding::KeyGroup& _keys, const Encoding::NodeProofAnswer& _named) noexcept
{
  if (!m_attempt)
  {
    return;
  }
  const Crypto::Hash256& identity = _named.identity;
  // The node's word for the name is held against what the person wrote down, here and by nobody else. A node that
  // names another identity, or two nodes that name two, lead nowhere.
  Attempt& attempt = *m_attempt;
  if (Encoding::IdentityNumberOf(identity) != attempt.asked.identity || (!attempt.nodes.empty() && attempt.identity != identity))
  {
    FailSeeking(BackupTrouble::NotYourNode, "broker: a storage node names an identity that is not of the number");
    return;
  }
  attempt.identity = identity;
  const bool isFirst = attempt.nodes.empty();
  // Nothing here rests on the root keys a node names: they go to whoever holds a signature and has to place it.
  for (const Encoding::KeyGroup& rootKey : _named.rootKeys)
  {
    if (std::ranges::find(attempt.rootKeys, rootKey) == attempt.rootKeys.end() &&
        attempt.rootKeys.size() < Encoding::RECOVERY_PERMITS_MAX * Encoding::RECOVERY_ROOT_KEYS_MAX)
    {
      attempt.rootKeys.push_back(rootKey);
    }
  }
  attempt.nodes.push_back({.keys = _keys,
                           .address = attempt.sought[attempt.nodes.size()].address,
                           .role = isFirst ? Encoding::NodeRole::Backup : Encoding::NodeRole::Checkpoint});
  Seek();
}

void Recovering::WritePermits() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  const std::uint64_t now = m_clock.NowNanoseconds();
  for (const Encoding::NamedNode& node : attempt.nodes)
  {
    const auto name = Encoding::NameOf(node.keys);
    auto permit =
      name && *name != m_signer.Name()
        ? Encoding::WriteBackupPermit({.identity = attempt.identity,
                                       .node = *name,
                                       .reader = m_signer.Name(),
                                       .issuedAtNanoseconds = now,
                                       .expiresAtNanoseconds = now + Encoding::BACKUP_PERMIT_NANOSECONDS_MAX,
                                       .fallbackKey = std::nullopt})
        : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Contradiction));
    if (!permit)
    {
      attempt.permits.clear();
      Fail(BackupTrouble::NotYourNode, "broker: no permission can be written for a storage node");
      return;
    }
    attempt.permits.push_back(std::move(*permit));
  }
  attempt.stage = RecoveryStage::AwaitingPermits;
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
    Prepare();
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

void Recovering::Prepare() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  // Judged here, by the identity the person named and by nothing a node says.
  SettledLog settled = SettleLog(attempt.identity, attempt.events);
  // Which root key it is was not asked: it is the one whose signature let the backup node show this log. A record of
  // signatures names each group that signed, and the first of them that this log knows as a root key is it.
  attempt.rootKey = {};
  const auto signatures =
    attempt.readers.empty()
      ? std::expected<Encoding::SignatureRecord, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated))
      : Encoding::ReadSignatureRecord(attempt.readers.front()->Node().permit.signatures);
  if (signatures)
  {
    const auto signer = std::ranges::find_if(signatures->groups, [&settled](const Encoding::GroupSignature& _group)
                                             { return settled.log->FindRootKey(_group.keyGroup) != nullptr; });
    if (signer != signatures->groups.end())
    {
      attempt.rootKey = signer->keyGroup;
    }
  }
  if (!settled.log->Judged().hasInception || settled.log->FindRootKey(attempt.rootKey) == nullptr)
  {
    Fail(BackupTrouble::Damaged, "The backup was not read: what the storage node holds is not the log of the identity of that "
                                 "number, or the key that signed the permission is none of its root keys.");
    return;
  }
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
  Encoding::RecoveryNote note;
  note.backup = attempt.readers[0]->Node();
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
