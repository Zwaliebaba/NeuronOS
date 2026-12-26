// BrokerCore/Introducing.cpp
#include "pch.h"
#include "BrokerCore/Introducing.h"
#include "Encoding/Keys.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/ServiceAnswer.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <expected>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::OwnerAnswer;
using PCode::Outcome;

static_assert(Encoding::PAIRING_RANDOM_BYTES == PAIRING_NONCE_BYTES);
static_assert(Encoding::INTRODUCTION_NUMBER_END == EXCHANGE_NUMBER_END);
static_assert(Encoding::INTRODUCTION_CODE_END == PAIRING_CODE_END);

/// What one message to the node has, and from one try to the next.
constexpr std::uint64_t MESSAGE_NANOSECONDS = std::uint64_t{10} * NANOSECONDS_PER_SECOND;
constexpr std::uint64_t FIRST_WAIT_NANOSECONDS = NANOSECONDS_PER_SECOND;
/// How long after the book was not kept this device tries again by itself.
constexpr std::uint64_t KEEP_AGAIN_NANOSECONDS = 2 * NANOSECONDS_PER_SECOND;
constexpr std::uint64_t LAST_WAIT_NANOSECONDS = std::uint64_t{15} * NANOSECONDS_PER_SECOND;

[[nodiscard]] OwnerAnswer Refused(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .body = {}};
}

[[nodiscard]] OwnerAnswer Busy() noexcept
{
  return Refused(Outcome::Busy, 0);
}

[[nodiscard]] OwnerAnswer Done(const Encoding::BackupResult& _result) noexcept
{
  auto body = Encoding::WriteBackupResult(_result);
  if (!body)
  {
    return Refused(Outcome::Rejected, DetailOf(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)};
}

[[nodiscard]] OwnerAnswer Typed(Encoding::IntroductionVerdict _verdict) noexcept
{
  return Done(Encoding::IntroductionCodeTyped{.verdict = _verdict, .asked = std::nullopt, .confirmation = std::nullopt});
}

[[nodiscard]] std::vector<std::uint8_t> BytesOf(const Crypto::Hash256& _name) noexcept
{
  return {_name.begin(), _name.end()};
}

} // namespace

std::optional<std::vector<std::uint8_t>> IntroductionCommittedOf(const Encoding::KeyGroup& _deviceKeys, const Crypto::Hash256& _identity,
                                                                 Encoding::NodeRole _use) noexcept
{
  const auto keys = Encoding::NameOf(_deviceKeys);
  if (!keys)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes(keys->begin(), keys->end());
  bytes.insert(bytes.end(), _identity.begin(), _identity.end());
  bytes.push_back(static_cast<std::uint8_t>(_use));
  return bytes;
}

// ── The node ──

NodeIntroduction::NodeIntroduction(Platform::Port& _port, PeerSessions& _sessions, NodeHost& _node, const MachineSigner& _signer) noexcept
  : m_port(_port),
    m_sessions(_sessions),
    m_node(_node),
    m_signer(_signer)
{
}

bool NodeIntroduction::IsAskedHere(const Encoding::BackupRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::AskOpenIntroduction>(_request) ||
         std::holds_alternative<Encoding::AskTypeIntroductionCode>(_request);
}

bool NodeIntroduction::IsOpen() const noexcept
{
  return m_open.has_value();
}

void NodeIntroduction::Ask(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  Turn();
  if (std::holds_alternative<Encoding::AskOpenIntroduction>(_request))
  {
    OpenOne(std::move(_onAnswer));
  }
  else if (const auto* typed = std::get_if<Encoding::AskTypeIntroductionCode>(&_request))
  {
    TypeCode(*typed, std::move(_onAnswer));
  }
  else
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
  }
}

void NodeIntroduction::OpenOne(OnAnswer&& _onAnswer) noexcept
{
  // Not while a list is on its way to the store for the one before: its second number would be shown for nothing.
  if (m_open && m_open->isKeeping)
  {
    _onAnswer(Busy());
    return;
  }
  Close();
  const std::optional<std::uint32_t> number = DrawPairingNumber(m_port);
  if (!number)
  {
    _onAnswer(Typed(Encoding::IntroductionVerdict::Ended)); // no generator, no introduction
    return;
  }
  ++m_openCount;
  m_open.emplace();
  m_open->number = *number;
  m_open->endsAtNanoseconds = m_port.MonotonicNanoseconds() + PAIRING_NANOSECONDS;
  // A stranger may come now, also where no machine is served yet. It is a reader, as at any node, and is told nothing
  // unless it brings the number.
  m_node.LetStrangersIn(true);
  _onAnswer(Done(Encoding::IntroductionIsOpen{.number = *number}));
}

void NodeIntroduction::Receive(const Session::PeerName& _peer, Encoding::PeerRequest&& _request, OnReceived&& _onReceived) noexcept
{
  Turn();
  std::optional<Encoding::PeerAnswer> answer;
  if (!m_open)
  {
    // No introduction, no answer.
  }
  else if (const auto* commit = std::get_if<Encoding::IntroductionCommit>(&_request))
  {
    answer = Take(*m_open, _peer, *commit);
  }
  else if (const auto* opening = std::get_if<Encoding::IntroductionOpen>(&_request))
  {
    answer = Take(*m_open, _peer, *opening);
  }
  _onReceived(std::move(answer));
}

std::optional<Encoding::PeerAnswer> NodeIntroduction::Take(Open& _open, const Session::PeerName& _peer,
                                                           const Encoding::IntroductionCommit& _commit) noexcept
{
  // Without the number it is a stranger, and it is told nothing: not that an introduction is open, and not that this
  // was wrong. Its connection ends as it does when none is open.
  if (_commit.number != _open.number)
  {
    return std::nullopt;
  }
  if (_open.approver)
  {
    // One introduction, with one machine and one commitment. The same again was lost on its way and is answered as before.
    if (_open.device != _peer || _open.approver->Commitment() != _commit.commitment)
    {
      return std::nullopt;
    }
    return Encoding::IntroductionChallenge{.nodeKeys = m_signer.Group(), .nodeRandom = _open.approver->Challenge()};
  }
  PairingNonce nonce{};
  if (!m_port.FillRandom(nonce))
  {
    return std::nullopt;
  }
  _open.device = _peer;
  // The one that brought the number makes way for no stranger. A machine on the list has a place of its own.
  if (_peer.kind == Session::PeerKind::Reader)
  {
    m_sessions.KeepReader(_peer.name);
    _open.isReaderKept = true;
  }
  // The code is of the name of this node's keys as its sessions show them: somebody who passes the messages on between
  // two sessions of its own shows the device other keys, and the two ends get different codes.
  _open.approver.emplace(INTRODUCING_KINDS, _commit.commitment, BytesOf(m_signer.Name()), nonce, _open.endsAtNanoseconds);
  return Encoding::IntroductionChallenge{.nodeKeys = m_signer.Group(), .nodeRandom = nonce};
}

std::optional<Encoding::PeerAnswer> NodeIntroduction::Take(Open& _open, const Session::PeerName& _peer,
                                                           const Encoding::IntroductionOpen& _opening) noexcept
{
  if (!_open.approver || _open.device != _peer)
  {
    return std::nullopt;
  }
  if (_open.opening)
  {
    return *_open.opening == _opening ? std::optional<Encoding::PeerAnswer>(Encoding::IntroductionOpened{}) : std::nullopt;
  }
  // The session has shown that the other end holds the keys it is named by. The keys it asks to be served with are
  // those, and no others: nobody is put on the list with keys it does not hold.
  const auto committed = IntroductionCommittedOf(_opening.signingKeys, _opening.identity, _opening.use);
  const auto name = Encoding::NameOf(_opening.signingKeys);
  if (!committed || !name || *name != _peer.name || !_open.approver->TakeOpening(*committed, _opening.deviceRandom))
  {
    Close(); // it committed to something else than it opened, or opened other keys than its own: this one is over
    return std::nullopt;
  }
  _open.opening = _opening;
  return Encoding::IntroductionOpened{};
}

std::optional<Encoding::IntroducedDevice> NodeIntroduction::Describe(const Encoding::IntroductionOpen& _opening) const noexcept
{
  Encoding::IntroducedDevice device{.keys = _opening.signingKeys,
                                    .identity = _opening.identity,
                                    .use = _opening.use,
                                    .sameIdentity = {},
                                    .logSays = Encoding::HoldingWord::NoLog};
  // The name of the identity is the device's word, and it opens a holding. So the person is shown whom this node
  // already stores for of that identity, before saying how much room this one gets.
  const auto own = Encoding::NameOf(_opening.signingKeys);
  for (const Encoding::ServedMachine& served : m_node.Served().machines)
  {
    const auto name = Encoding::NameOf(served.keys);
    if (served.holding == _opening.identity && name && name != own)
    {
      device.sameIdentity.push_back(*name);
    }
  }
  std::ranges::sort(device.sameIdentity);
  const KeyLog* log = m_node.LogOf(_opening.identity);
  if (log == nullptr)
  {
    return device;
  }
  // What that identity's log, as far as this node holds it, says of these keys. It may be behind, so that it does not
  // name them proves nothing. That it names them as a removed device's does.
  bool isNamed = false;
  bool isStanding = false;
  for (const Rules::KeyEvent& event : log->Judged().events)
  {
    const Encoding::AddDevice* added = event.kind == Rules::KeyEventKind::AddDevice ? log->FindDevice(event.id) : nullptr;
    if (added == nullptr || added->signingKeys != _opening.signingKeys)
    {
      continue;
    }
    const Rules::DeviceStanding standing = Rules::StandingOf(log->Judged(), event.id);
    isNamed = isNamed || standing.isYours;
    isStanding = isStanding || (standing.isYours && !standing.isRemoved);
  }
  if (isNamed && !isStanding)
  {
    return std::nullopt;
  }
  device.logSays = isNamed ? Encoding::HoldingWord::Names : Encoding::HoldingWord::DoesNotName;
  return device;
}

void NodeIntroduction::TypeCode(const Encoding::AskTypeIntroductionCode& _typed, OnAnswer&& _onAnswer) noexcept
{
  if (!m_open)
  {
    _onAnswer(Typed(Encoding::IntroductionVerdict::Ended));
    return;
  }
  Open& open = *m_open;
  if (open.isKeeping)
  {
    _onAnswer(Busy());
    return;
  }
  if (!open.approver)
  {
    _onAnswer(Typed(Encoding::IntroductionVerdict::Waiting));
    return;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  switch (open.approver->TypeCode(_typed.code, now))
  {
  case PairingStep::Matches:
    break;
  case PairingStep::Mismatch:
    _onAnswer(Typed(Encoding::IntroductionVerdict::Mismatch));
    return;
  case PairingStep::Waiting:
    _onAnswer(Typed(Encoding::IntroductionVerdict::Waiting));
    return;
  case PairingStep::Ended:
    Close();
    _onAnswer(Typed(Encoding::IntroductionVerdict::Ended));
    return;
  }
  // A code matches only an opening that was taken.
  if (!open.opening)
  {
    _onAnswer(Typed(Encoding::IntroductionVerdict::Waiting));
    return;
  }
  const Encoding::IntroductionOpen opening = *open.opening;
  if (m_node.IsLogUnread(opening.identity))
  {
    // It stores for that identity and can't say what its log says of these keys: that is not the same as no log.
    _onAnswer(Busy());
    return;
  }
  std::optional<Encoding::IntroducedDevice> asked = Describe(opening);
  if (!asked)
  {
    Close();
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::DeviceWasRemoved)));
    return;
  }
  if (open.isKept)
  {
    // On the list already: the second number again, for as long as the introduction lasts.
    _onAnswer(Done(Encoding::IntroductionCodeTyped{
      .verdict = Encoding::IntroductionVerdict::Matches, .asked = std::move(asked), .confirmation = open.approver->Confirmation(now)}));
    return;
  }
  if (!_typed.roomBytes || !open.wasShown)
  {
    // What asked is shown first. The room counts in a request after this one.
    open.wasShown = true;
    _onAnswer(Done(Encoding::IntroductionCodeTyped{
      .verdict = Encoding::IntroductionVerdict::Matches, .asked = std::move(asked), .confirmation = std::nullopt}));
    return;
  }
  // Only this puts the device on the list, as the node's own desk does for whole keys: an entry with the same keys is
  // replaced, which is how a device whose second number never arrived begins again. A code never gives the right to
  // read: what the device asks for is one of the two rights that store, and no other is given this way.
  const Encoding::ServedMachine machine{.keys = opening.signingKeys,
                                        .holding = opening.identity,
                                        .right = opening.use == Encoding::NodeRole::Checkpoint ? Encoding::MachineRight::Checkpoint
                                                                                               : Encoding::MachineRight::Store,
                                        .roomBytes = *_typed.roomBytes,
                                        .untilNanoseconds = 0};
  auto body = Encoding::WriteBackupRequest(Encoding::BackupRequest{Encoding::AskServeMachine{.machine = machine}});
  if (!body)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  open.isKeeping = true;
  m_node.Ask(*body,
             [this, count = m_openCount, asked = std::move(asked), onAnswer = std::move(_onAnswer)](OwnerAnswer&& _answer) mutable
             {
               const bool isSame = m_open && m_openCount == count;
               if (isSame)
               {
                 m_open->isKeeping = false;
               }
               if (_answer.outcome != Outcome::Done)
               {
                 // The store did not keep the list, or the list has no room: no second number is shown, and the
                 // device stays where it was.
                 onAnswer(std::move(_answer));
                 return;
               }
               if (!isSame)
               {
                 onAnswer(Typed(Encoding::IntroductionVerdict::Ended));
                 return;
               }
               // The list is durable. Only now is there a second number to bring to the device.
               m_open->isKept = true;
               const std::optional<std::uint32_t> confirmation = m_open->approver->Confirmation(m_port.MonotonicNanoseconds());
               if (!confirmation)
               {
                 Close();
                 onAnswer(Typed(Encoding::IntroductionVerdict::Ended));
                 return;
               }
               onAnswer(Done(Encoding::IntroductionCodeTyped{
                 .verdict = Encoding::IntroductionVerdict::Matches, .asked = std::move(asked), .confirmation = confirmation}));
             });
}

void NodeIntroduction::Close() noexcept
{
  if (!m_open)
  {
    return;
  }
  // The stranger that brought the number holds its place no longer, unless a permission holds it. That goes for one
  // that is on the list now too: it would hold a stranger's place again as soon as it left the list.
  if (m_open->isReaderKept && !m_node.IsReaderKept(m_open->device.name))
  {
    m_sessions.DismissReader(m_open->device.name);
  }
  m_open.reset();
  m_node.LetStrangersIn(false);
}

void NodeIntroduction::Turn() noexcept
{
  if (m_open && !m_open->isKeeping && m_port.MonotonicNanoseconds() >= m_open->endsAtNanoseconds)
  {
    Close();
  }
}

std::uint64_t NodeIntroduction::NextWakeNanoseconds() const noexcept
{
  return m_open && !m_open->isKeeping ? m_open->endsAtNanoseconds : Platform::WAIT_FOREVER;
}

// ── The device ──

DeviceIntroduction::DeviceIntroduction(ServingParts& _parts, Backup& _backup) noexcept
  : m_parts(_parts),
    m_backup(_backup)
{
}

bool DeviceIntroduction::IsAskedHere(const Encoding::BackupRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::AskIntroduceNode>(_request) || std::holds_alternative<Encoding::AskConfirmNode>(_request);
}

bool DeviceIntroduction::IsUnderWay() const noexcept
{
  // Once the second number was right the exchange is over, and what is left may take as long as a backup runs.
  return m_asking && !m_asking->confirmed;
}

std::optional<Crypto::Hash256> DeviceIntroduction::Identity() const noexcept
{
  for (const Rules::KeyEvent& event : m_parts.identity.log.Judged().events)
  {
    if (event.kind == Rules::KeyEventKind::Inception)
    {
      return event.id;
    }
  }
  return std::nullopt;
}

void DeviceIntroduction::Serve(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  Turn();
  if (const auto* asked = std::get_if<Encoding::AskIntroduceNode>(&_request))
  {
    Begin(*asked, std::move(_onAnswer));
  }
  else if (const auto* confirm = std::get_if<Encoding::AskConfirmNode>(&_request))
  {
    Confirm(*confirm, std::move(_onAnswer));
  }
  else
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
  }
}

Encoding::NodeAsked DeviceIntroduction::State() const noexcept
{
  const std::optional<std::uint32_t> code = m_asking ? m_asking->exchange.Code() : std::nullopt;
  if (!m_asking)
  {
    return {.stage = Encoding::NodeAskStage::Ended, .code = 0, .detail = 0};
  }
  return code ? Encoding::NodeAsked{.stage = Encoding::NodeAskStage::CodeShown, .code = *code, .detail = 0}
              : Encoding::NodeAsked{.stage = Encoding::NodeAskStage::Asking, .code = 0, .detail = 0};
}

void DeviceIntroduction::Begin(const Encoding::AskIntroduceNode& _asked, OnAnswer&& _onAnswer) noexcept
{
  // The same again asks how it stands. What one ended with is said once, so that the same again after that begins anew.
  if (m_asking && m_asking->asked == _asked)
  {
    _onAnswer(Done(State()));
    return;
  }
  if (!m_asking && m_ended && m_ended->asked == _asked)
  {
    const Encoding::NodeAsked how = m_ended->how;
    m_ended.reset();
    _onAnswer(Done(how));
    return;
  }
  m_ended.reset();
  if (m_asking && (m_asking->isKeeping || m_asking->confirmed))
  {
    _onAnswer(Busy()); // the book is being kept for the one before, or waits for a backup that runs
    return;
  }
  // Only a device that is yours as the log stands, and that writes: one that only reads has nothing to back up.
  const LocalIdentity& identity = m_parts.identity;
  const Rules::DeviceStanding standing = Rules::StandingOf(identity.log.Judged(), identity.Self());
  const Encoding::AddDevice* self = identity.log.FindDevice(identity.Self());
  const std::optional<Crypto::Hash256> identityName = Identity();
  if (identity.isReadOnly || !standing.isYours || standing.isRemoved || standing.isSuspended || self == nullptr ||
      self->role != Encoding::DeviceRole::Home || !identityName)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::NobodySitsHere)));
    return;
  }
  PairingNonce nonce{};
  auto committed = IntroductionCommittedOf(self->signingKeys, *identityName, _asked.use);
  if (!committed || !m_parts.port.FillRandom(nonce))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  ++m_askingCount;
  m_addedUnasked.reset();
  m_asking.emplace(Asking{.asked = _asked,
                          .endsAtNanoseconds = m_parts.port.MonotonicNanoseconds() + PAIRING_NANOSECONDS,
                          .ownKeys = self->signingKeys,
                          .identity = *identityName,
                          .nonce = nonce,
                          .exchange = ExchangeAsker(INTRODUCING_KINDS, std::move(*committed), nonce),
                          .nodeKeys = std::nullopt,
                          .isOpened = false,
                          .isAsking = false,
                          .isKeeping = false,
                          .confirmed = std::nullopt,
                          .keepAtNanoseconds = 0,
                          .sendAtNanoseconds = 0,
                          .waitNanoseconds = FIRST_WAIT_NANOSECONDS});
  // From here the one dial to that address takes whoever answers, as a peer this device takes nothing from. Every
  // other dial is as it was.
  m_parts.sessions.SetIntroduced(_asked.address);
  Send();
  _onAnswer(Done(State()));
}

void DeviceIntroduction::Send() noexcept
{
  if (!m_asking)
  {
    return;
  }
  Asking& asking = *m_asking;
  if (asking.isAsking || asking.isOpened)
  {
    return;
  }
  Encoding::PeerRequest request = Encoding::IntroductionCommit{.number = asking.asked.number, .commitment = asking.exchange.Commitment()};
  if (asking.exchange.IsAnswered())
  {
    request = Encoding::IntroductionOpen{
      .signingKeys = asking.ownKeys, .identity = asking.identity, .use = asking.asked.use, .deviceRandom = asking.nonce};
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  auto record = Encoding::WritePeerRequest(request);
  asking.isAsking = record && m_parts.sessions.AskIntroduced(
                                std::move(*record), std::min(now + MESSAGE_NANOSECONDS, asking.endsAtNanoseconds),
                                [this, number = m_askingCount](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer)
                                { OnEnded(number, _outcome, std::move(_answer)); });
  if (!asking.isAsking)
  {
    asking.sendAtNanoseconds = now + asking.waitNanoseconds;
  }
}

void DeviceIntroduction::OnEnded(std::uint64_t _asking, Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) noexcept
{
  if (!m_asking || _asking != m_askingCount)
  {
    return;
  }
  Asking& asking = *m_asking;
  asking.isAsking = false;
  if (_outcome != Session::RequestOutcome::Answered)
  {
    // Lost on its way, or the node ended the connection: it says nothing to a number that is not its introduction's.
    // Either message may be sent again, and is answered as before.
    asking.sendAtNanoseconds = m_parts.port.MonotonicNanoseconds() + asking.waitNanoseconds;
    asking.waitNanoseconds = std::min(asking.waitNanoseconds * 2, LAST_WAIT_NANOSECONDS);
    return;
  }
  const auto answer = Encoding::ReadPeerAnswer(_answer);
  const auto* challenge = answer ? std::get_if<Encoding::IntroductionChallenge>(&*answer) : nullptr;
  if (challenge != nullptr && !asking.exchange.IsAnswered())
  {
    TakeChallenge(asking, *challenge);
    return;
  }
  if (answer && std::holds_alternative<Encoding::IntroductionOpened>(*answer) && asking.exchange.IsAnswered())
  {
    asking.isOpened = true;
    return;
  }
  // An answer of another kind is no answer, and whoever gave it is not what the person asked.
  End(Encoding::NodeAskStage::Ended, 0);
}

void DeviceIntroduction::TakeChallenge(Asking& _asking, const Encoding::IntroductionChallenge& _challenge) noexcept
{
  // The keys that go into the book are the ones the session was made with, and no others that the answer may name.
  const auto name = Encoding::NameOf(_challenge.nodeKeys);
  const std::optional<Crypto::Hash256>& shown = m_parts.sessions.IntroducedKeys();
  if (!name || !shown || *name != *shown)
  {
    End(Encoding::NodeAskStage::Ended, 0);
    return;
  }
  // Refused before a code is shown: the node this device has for the other use already. A backup and its checkpoint on
  // one machine check nothing, and a recovery refuses them on the day it is needed.
  const bool hasOtherUse = std::ranges::any_of(m_backup.Nodes(), [&](const Encoding::NamedNode& _node)
                                               { return _node.role != _asking.asked.use && Encoding::NameOf(_node.keys) == name; });
  if (hasOtherUse)
  {
    End(Encoding::NodeAskStage::Refused, DetailOf(Encoding::ServiceDetail::NodeHasOtherUse));
    return;
  }
  if (!_asking.exchange.TakeChallenge(BytesOf(*name), _challenge.nodeRandom))
  {
    End(Encoding::NodeAskStage::Ended, 0);
    return;
  }
  _asking.nodeKeys = _challenge.nodeKeys;
  _asking.waitNanoseconds = FIRST_WAIT_NANOSECONDS;
  Send(); // the opening; the code is shown from now
}

void DeviceIntroduction::Confirm(const Encoding::AskConfirmNode& _confirm, OnAnswer&& _onAnswer) noexcept
{
  if (!m_asking && m_addedUnasked && *m_addedUnasked == _confirm.confirmation)
  {
    m_addedUnasked.reset();
    _onAnswer(Done(Encoding::NodeConfirmed{.verdict = Encoding::NodeConfirmation::Added}));
    return;
  }
  if (!m_asking || !m_asking->nodeKeys)
  {
    _onAnswer(Done(Encoding::NodeConfirmed{.verdict = Encoding::NodeConfirmation::Ended}));
    return;
  }
  Asking& asking = *m_asking;
  if (asking.isKeeping)
  {
    _onAnswer(Busy());
    return;
  }
  if (asking.confirmed)
  {
    // It was typed right before, and the book was not kept then. Nothing is counted any more.
    if (*asking.confirmed != _confirm.confirmation)
    {
      _onAnswer(Done(Encoding::NodeConfirmed{.verdict = Encoding::NodeConfirmation::Wrong}));
      return;
    }
    Keep(std::move(_onAnswer));
    return;
  }
  switch (asking.exchange.TypeConfirmation(_confirm.confirmation))
  {
  case PairingStep::Matches:
    asking.confirmed = _confirm.confirmation;
    break;
  case PairingStep::Mismatch:
  case PairingStep::Waiting:
    _onAnswer(Done(Encoding::NodeConfirmed{.verdict = Encoding::NodeConfirmation::Wrong}));
    return;
  case PairingStep::Ended:
    End(Encoding::NodeAskStage::Ended, 0);
    _onAnswer(Done(Encoding::NodeConfirmed{.verdict = Encoding::NodeConfirmation::Ended}));
    return;
  }
  Keep(std::move(_onAnswer));
}

void DeviceIntroduction::Keep(OnAnswer&& _onAnswer) noexcept
{
  if (!m_asking || !m_asking->nodeKeys || !m_asking->confirmed)
  {
    return;
  }
  Asking& asking = *m_asking;
  // Only this puts the node in the book, as the desk does for whole keys: with the address that was typed, in place of
  // an entry of the same use or the same keys. It is said as added once the store has the book.
  auto body = Encoding::WriteBackupRequest(Encoding::BackupRequest{
    Encoding::AskNameNode{.node = {.keys = *asking.nodeKeys, .address = asking.asked.address, .role = asking.asked.use}}});
  if (!body)
  {
    End(Encoding::NodeAskStage::Ended, 0);
    if (_onAnswer)
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    }
    return;
  }
  asking.isKeeping = true;
  m_backup.Serve(*body,
                 [this, number = m_askingCount, onAnswer = std::move(_onAnswer)](OwnerAnswer&& _answer)
                 {
                   const bool isSame = m_asking && m_askingCount == number;
                   if (isSame)
                   {
                     m_asking->isKeeping = false;
                     m_asking->keepAtNanoseconds = m_parts.port.MonotonicNanoseconds() + KEEP_AGAIN_NANOSECONDS;
                   }
                   if (_answer.outcome != Outcome::Done)
                   {
                     // The book was not kept: a backup is on its way to the nodes as they are named, or the store
                     // did not take it. The number was right and stays so. This device tries again by itself, and
                     // the number may be typed again.
                     // A refusal is for good: a device that may not change its book never gets there.
                     if (isSame && _answer.outcome == Outcome::Rejected)
                     {
                       End(Encoding::NodeAskStage::Ended, 0);
                     }
                     if (onAnswer)
                     {
                       onAnswer(std::move(_answer));
                     }
                     return;
                   }
                   if (isSame)
                   {
                     if (!onAnswer)
                     {
                       m_addedUnasked = m_asking->confirmed;
                     }
                     m_asking.reset();
                     m_parts.sessions.SetIntroduced(std::nullopt);
                   }
                   if (onAnswer)
                   {
                     onAnswer(Done(Encoding::NodeConfirmed{.verdict = Encoding::NodeConfirmation::Added}));
                   }
                 });
}

void DeviceIntroduction::End(Encoding::NodeAskStage _stage, std::uint32_t _detail) noexcept
{
  if (!m_asking)
  {
    return;
  }
  m_ended = Ended{.asked = m_asking->asked, .how = {.stage = _stage, .code = 0, .detail = _detail}};
  m_asking.reset(); // nothing is kept of what it was made of
  m_parts.sessions.SetIntroduced(std::nullopt);
}

void DeviceIntroduction::Turn() noexcept
{
  if (!m_asking || m_asking->isKeeping)
  {
    return;
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  // Over when the five minutes are, and when this device stopped being one that backs up.
  const LocalIdentity& identity = m_parts.identity;
  if (identity.isReadOnly || !identity.log.IsAccepted(identity.Self()))
  {
    End(Encoding::NodeAskStage::Ended, 0);
    return;
  }
  if (m_asking->confirmed)
  {
    // Both people have done their part. What is left is this device's own, and no five minutes end it.
    if (now >= m_asking->keepAtNanoseconds)
    {
      Keep({});
    }
    return;
  }
  if (now >= m_asking->endsAtNanoseconds)
  {
    End(Encoding::NodeAskStage::Ended, 0);
    return;
  }
  switch (m_parts.sessions.IntroductionRefusal())
  {
  case SessionProofs::NodeRefusal::Outside:
    if (!m_parts.sessions.IntroducedKeys())
    {
      End(Encoding::NodeAskStage::Refused, DetailOf(Encoding::ServiceDetail::NodeIsOutside));
      return;
    }
    break;
  case SessionProofs::NodeRefusal::None:
    break;
  case SessionProofs::NodeRefusal::OfTheLog:
  case SessionProofs::NodeRefusal::Algorithms:
    // Said only where nobody was taken: once the node has answered, a second answerer changes nothing by being refused.
    if (!m_parts.sessions.IntroducedKeys())
    {
      End(Encoding::NodeAskStage::Refused, DetailOf(Encoding::ServiceDetail::NodeKeysRefused));
      return;
    }
    break;
  case SessionProofs::NodeRefusal::Another:
    // Somebody else answered at that address than the one the code is of: it is over.
    End(Encoding::NodeAskStage::Ended, 0);
    return;
  }
  if (!m_asking->isAsking && !m_asking->isOpened && now >= m_asking->sendAtNanoseconds)
  {
    Send();
  }
}

std::uint64_t DeviceIntroduction::NextWakeNanoseconds() const noexcept
{
  if (!m_asking || m_asking->isKeeping)
  {
    return Platform::WAIT_FOREVER; // the store's answer wakes it
  }
  if (m_asking->confirmed)
  {
    return m_asking->keepAtNanoseconds;
  }
  const bool isToSend = !m_asking->isAsking && !m_asking->isOpened;
  return isToSend ? std::min(m_asking->sendAtNanoseconds, m_asking->endsAtNanoseconds) : m_asking->endsAtNanoseconds;
}

} // namespace Neuron::BrokerCore
