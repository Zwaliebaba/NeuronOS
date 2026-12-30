// BrokerCore/Joiner.cpp
#include "pch.h"
#include "BrokerCore/Joiner.h"
#include "Encoding/KnownMachines.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/PairingRequest.h"
#include "Platform/Program.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::OwnerAnswer;
using PCode::Outcome;

constexpr std::uint64_t SECOND = 1'000'000'000;
/// How long one message may take, how soon the device is asked again whether this machine was added, and how long
/// after a message that was lost the next one goes: doubled each time, up to the last.
constexpr std::uint64_t MESSAGE_NANOSECONDS = 10 * SECOND;
constexpr std::uint64_t ASK_AGAIN_NANOSECONDS = 2 * SECOND;
constexpr std::uint64_t FIRST_WAIT_NANOSECONDS = SECOND;
constexpr std::uint64_t LAST_WAIT_NANOSECONDS = 30 * SECOND;
/// How long after the first machine answered at the place a second one is waited for. The question goes out every
/// second (GateCore/Places.h), so whoever else answers has been asked at least once more by then.
constexpr std::uint64_t SECOND_ANSWER_NANOSECONDS = 3 * SECOND / 2;
/// How long the gate has to take what it is told about a place, and more than its answer takes.
constexpr std::uint64_t GATE_NANOSECONDS = 5 * SECOND;
constexpr std::uint32_t GATE_ANSWER_BYTES_MAX = 64;

[[nodiscard]] OwnerAnswer Refused(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .body = {}};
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

} // namespace

Joiner::Joiner(Platform::Port& _port, Neighbor& _gate, Neighbor& _store, PeerSessions& _sessions, const TrustedClock& _clock,
               const MachineSigner& _signer, const KeyLock& _lock) noexcept
  : m_port(_port),
    m_gate(_gate),
    m_sessions(_sessions),
    m_signer(_signer),
    m_adopting(_port, _store, _clock, _signer, _lock)
{
}

void Joiner::Ask(std::span<const std::uint8_t> _request, OnAnswer&& _onAnswer) noexcept
{
  // The one thing a person can ask of a machine that has no identity is that it joins one.
  const auto request = Encoding::ReadOwnerRequest(_request);
  if (!request)
  {
    const bool isOfALaterBuild = request.error() == Encoding::EncodingFault::UnsupportedVersion;
    _onAnswer(
      Refused(isOfALaterBuild ? Outcome::UnsupportedVersion : Outcome::Rejected, isOfALaterBuild ? 0 : DetailOf(PCode::Detail::BadValue)));
    return;
  }
  const auto asked =
    request->desk == Encoding::OwnerDesk::Pairing
      ? Encoding::ReadPairingRequest(request->body)
      : std::expected<Encoding::PairingRequest, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  std::optional<Encoding::PairingResult> result;
  // With the device's address, or with the number alone, which looks for the device on the local network.
  const auto* const join = asked ? std::get_if<Encoding::AskJoin>(&*asked) : nullptr;
  const auto* const nearby = asked ? std::get_if<Encoding::AskJoinNear>(&*asked) : nullptr;
  if (!m_hasEnded &&
      ((join != nullptr && Begin(join->number, join->address)) || (nearby != nullptr && Begin(nearby->number, std::nullopt))))
  {
    result = Encoding::JoinBegun{};
  }
  else if (const auto* confirm = asked ? std::get_if<Encoding::AskConfirmJoin>(&*asked) : nullptr)
  {
    result = Confirm(*confirm);
  }
  else if (asked && std::holds_alternative<Encoding::AskJoinState>(*asked))
  {
    result = State();
  }
  auto body = result
                ? Encoding::WritePairingResult(*result)
                : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  if (!body)
  {
    // Another desk's request, one that only a device carries out, or one for which this is not the moment.
    const bool isOfThisDesk = request->desk == Encoding::OwnerDesk::Pairing;
    _onAnswer(Refused(Outcome::Rejected, isOfThisDesk ? DetailOf(PCode::Detail::BadValue) : DetailOf(Encoding::ServiceDetail::NoIdentity)));
    return;
  }
  _onAnswer({.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)});
}

std::optional<Encoding::PairingResult> Joiner::Confirm(const Encoding::AskConfirmJoin& _confirm) noexcept
{
  Turn();
  if (!m_attempt || m_attempt->stage != Stage::Confirming)
  {
    return std::nullopt;
  }
  switch (m_attempt->pairing.TypeConfirmation(_confirm.confirmation))
  {
  case PairingStep::Matches:
    m_attempt->stage = Stage::Fetching;
    Send();
    return Encoding::JoinConfirmed{.isRight = true};
  case PairingStep::Mismatch:
    break;
  case PairingStep::Waiting:
  case PairingStep::Ended:
    GiveUp("This machine stops asking to be added: the number typed here was wrong three times.");
    break;
  }
  return Encoding::JoinConfirmed{.isRight = false};
}

Encoding::JoinState Joiner::State() noexcept
{
  Turn();
  // Once the store was asked to keep this machine as a device there is no way back, whatever it answers.
  if (m_hasEnded)
  {
    return {.stage = Encoding::JoinStage::Confirmed, .code = 0};
  }
  if (!m_attempt)
  {
    const Encoding::JoinStage ended = m_haveTwoAnswered ? Encoding::JoinStage::EndedTwoAnswered : Encoding::JoinStage::Ended;
    return {.stage = m_hasGivenUp ? ended : Encoding::JoinStage::NotAsked, .code = 0};
  }
  switch (m_attempt->stage)
  {
  case Stage::Finding:
  case Stage::Committing:
    break;
  case Stage::Opening:
  case Stage::Confirming:
    // The code is there from the moment the other device answered, which is when it goes to the console.
    if (const auto code = m_attempt->pairing.Code())
    {
      return {.stage = Encoding::JoinStage::CodeShown, .code = *code};
    }
    break;
  case Stage::Fetching:
  case Stage::Adopting:
    return {.stage = Encoding::JoinStage::Confirmed, .code = 0};
  }
  return {.stage = Encoding::JoinStage::Asking, .code = 0};
}

void Joiner::TellGate(const Encoding::BrokerToGate& _asked) noexcept
{
  auto record = Encoding::WriteBrokerToGate(_asked);
  if (record)
  {
    m_gate.Call(std::move(*record), GATE_ANSWER_BYTES_MAX, m_port.MonotonicNanoseconds() + GATE_NANOSECONDS,
                [](CallResult&&)
                {
                  // A gate that did not take it asks nobody, and then the asking ends as one that nobody answered.
                });
  }
}

void Joiner::OnPlaceAnswered(const Encoding::PlaceAnswered& _answered) noexcept
{
  if (!m_attempt || m_attempt->stage != Stage::Finding || _answered.place != PairingPlaceOf(m_attempt->number) ||
      _answered.address.portNumber == 0)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  if (!attempt.found)
  {
    attempt.found = _answered.address;
    attempt.foundAtNanoseconds = m_port.MonotonicNanoseconds();
  }
  else if (*attempt.found != _answered.address)
  {
    // One of the two is not the device the person sat at. Nothing was sent to either, so neither has this machine's keys.
    GiveUp("This machine stops asking to be added: two machines on this network say that they showed the number. Begin "
           "again at both devices, and if it happens again, type the device's address.");
    m_haveTwoAnswered = true;
  }
}

bool Joiner::Begin(std::uint32_t _number, const std::optional<Encoding::PeerAddress>& _address) noexcept
{
  // Asked again, it begins again: the person typed something wrong, or the five minutes went by.
  if (m_attempt && m_attempt->stage == Stage::Adopting)
  {
    return false;
  }
  PairingOpening opening{.signingKeys = m_signer.Group(), .unwrappingKeys = m_signer.UnwrappingGroup(), .joinerNonce = {}};
  if (_number >= Encoding::PAIRING_NUMBER_END || (_address && _address->portNumber == 0) || !m_port.FillRandom(opening.joinerNonce))
  {
    return false;
  }
  PairingJoiner pairing(std::move(opening));
  if (!pairing.IsValid())
  {
    return false;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  // An earlier asking that was still looking for its device ends here, and the gate asks for the new place alone.
  if (m_attempt && m_attempt->stage == Stage::Finding)
  {
    TellGate(Encoding::LeavePlaces{});
  }
  ++m_attemptNumber;
  m_hasGivenUp = false;
  m_haveTwoAnswered = false;
  m_attempt.emplace(Attempt{.pairing = std::move(pairing),
                            .number = _number,
                            .address = _address.value_or(Encoding::PeerAddress{}),
                            .found = std::nullopt,
                            .foundAtNanoseconds = 0,
                            .endsAtNanoseconds = now + PAIRING_NANOSECONDS,
                            .stage = _address ? Stage::Committing : Stage::Finding,
                            .events = {},
                            .eventBytes = 0,
                            .sendAtNanoseconds = now,
                            .waitNanoseconds = FIRST_WAIT_NANOSECONDS,
                            .isAsking = false});
  if (!_address)
  {
    // Nobody is dialled yet, so nobody is shown this machine's keys before its person's device was found.
    m_sessions.SetApprover(std::nullopt);
    TellGate(Encoding::AskForPlace{.place = PairingPlaceOf(_number)});
    return true;
  }
  m_sessions.SetApprover(*_address);
  Send();
  return true;
}

void Joiner::GiveUp(std::string_view _why) noexcept
{
  if (m_attempt)
  {
    if (m_attempt->stage == Stage::Finding)
    {
      TellGate(Encoding::LeavePlaces{});
    }
    m_attempt.reset();
    m_hasGivenUp = true;
    ++m_attemptNumber;
    m_sessions.SetApprover(std::nullopt);
    static_cast<void>(m_port.WriteLine(_why).has_value());
  }
}

void Joiner::Send() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  Encoding::PeerRequest request;
  switch (attempt.stage)
  {
  case Stage::Committing:
    request = Encoding::PairingCommit{.number = attempt.number, .commitment = attempt.pairing.Commitment()};
    break;
  case Stage::Opening:
    if (const PairingOpening* opening = attempt.pairing.Opening())
    {
      request = Encoding::PairingOpen{
        .signingKeys = opening->signingKeys, .unwrappingKeys = opening->unwrappingKeys, .joinerRandom = opening->joinerNonce};
    }
    break;
  case Stage::Fetching:
    request = Encoding::PairingFetch{.start = attempt.events.size()};
    break;
  case Stage::Finding:
  case Stage::Confirming:
  case Stage::Adopting:
    return;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  auto record = Encoding::WritePeerRequest(request);
  attempt.isAsking =
    record && m_sessions.AskApprover(std::move(*record), std::min(now + MESSAGE_NANOSECONDS, attempt.endsAtNanoseconds),
                                     [this, number = m_attemptNumber](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer)
                                     { OnEnded(number, _outcome, std::move(_answer)); });
  if (!attempt.isAsking)
  {
    attempt.sendAtNanoseconds = now + attempt.waitNanoseconds;
  }
}

void Joiner::OnEnded(std::uint64_t _attempt, Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) noexcept
{
  if (!m_attempt || _attempt != m_attemptNumber)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  attempt.isAsking = false;
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (_outcome != Session::RequestOutcome::Answered)
  {
    // Lost on its way, or the device ended the connection: it says nothing to a number that is not its pairing's. Each
    // of the three messages may be sent again, and is answered as before.
    attempt.sendAtNanoseconds = now + attempt.waitNanoseconds;
    attempt.waitNanoseconds = std::min(attempt.waitNanoseconds * 2, LAST_WAIT_NANOSECONDS);
    return;
  }
  attempt.waitNanoseconds = FIRST_WAIT_NANOSECONDS;
  auto answer = Encoding::ReadPeerAnswer(_answer);
  if (!answer || !Take(std::move(*answer)))
  {
    GiveUp("This machine stops asking to be added: what the other device answered is no answer to what it was asked.");
  }
}

bool Joiner::Take(Encoding::PeerAnswer&& _answer) noexcept
{
  if (!m_attempt)
  {
    return false;
  }
  Attempt& attempt = *m_attempt;
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  switch (attempt.stage)
  {
  case Stage::Finding:
    break;
  case Stage::Committing:
    if (const auto* challenge = std::get_if<Encoding::PairingChallenge>(&_answer))
    {
      // The code is also of the keys that the answering device showed for its session (BrokerCore/Pairing.h).
      const std::optional<Crypto::Hash256>& approverKeys = m_sessions.ApproverKeys();
      if (!approverKeys || attempt.pairing.TakeChallenge(challenge->identity, *approverKeys, challenge->approverRandom) == nullptr)
      {
        return false;
      }
      // Six digits, with the zeros in front: the person types what they read.
      std::string line = "Pairing code: 000000";
      std::uint32_t rest = attempt.pairing.Code().value_or(0);
      for (std::size_t place = line.size(); rest != 0 && place != 0; rest /= 10)
      {
        line[--place] = static_cast<char>('0' + rest % 10);
      }
      static_cast<void>(m_port.WriteLine(line).has_value());
      static_cast<void>(
        m_port.WriteLine("Type it at the device that adds this machine. That device then shows a number: type that one here.").has_value());
      attempt.stage = Stage::Opening;
      Send();
      return true;
    }
    return false;
  case Stage::Opening:
    if (std::holds_alternative<Encoding::PairingOpened>(_answer))
    {
      attempt.stage = Stage::Confirming; // nothing more is sent until the person has compared
      return true;
    }
    return false;
  case Stage::Confirming:
    break;
  case Stage::Fetching:
    if (auto* log = std::get_if<Encoding::PairingLog>(&_answer))
    {
      if (!log->isAdded)
      {
        attempt.sendAtNanoseconds = now + ASK_AGAIN_NANOSECONDS; // the person has not typed the code, or no root key has signed
        return true;
      }
      for (Encoding::SignedRecord& event : log->events)
      {
        attempt.eventBytes += event.record.size() + event.signatures.size();
        attempt.events.push_back(std::move(event));
      }
      if (attempt.events.size() > PAIRING_LOG_EVENTS_MAX || attempt.eventBytes > PAIRING_LOG_BYTES_MAX ||
          (log->events.empty() && !log->isLast))
      {
        return false;
      }
      if (log->isLast)
      {
        Adopt();
      }
      else
      {
        Send();
      }
      return true;
    }
    return false;
  case Stage::Adopting:
    break;
  }
  return false;
}

void Joiner::Adopt() noexcept
{
  if (!m_attempt)
  {
    return;
  }
  Attempt& attempt = *m_attempt;
  attempt.stage = Stage::Adopting;
  // Judged here, by the identity the code was of and by nothing the other device says: an event counts only if the
  // root keys of that identity's inception lead to it. So the log of another identity adds nobody.
  const std::optional<Crypto::Hash256> identity = attempt.pairing.Identity();
  if (!identity)
  {
    GiveUp("This machine stops asking to be added: it was not told which identity.");
    return;
  }
  // What the store takes in a commit of this machine's own: no suspension, which is an item of its signer's chain and
  // comes with that chain by sync, and nothing that rests on an event left out. The log is judged without them, as it
  // will be at every start until a sync has brought the rest.
  // The devices that those suspensions name are kept beside the log, and are no devices of this one's until a sync has
  // brought the suspensions: otherwise the new device would take a stolen one for a peer. Their signatures can't be
  // checked here, since the certificates they were signed under come by sync too. A name that is there wrongly keeps
  // one device out until the first sync, and only the device that the person sat at could put it there.
  std::set<Crypto::Hash256> suspended;
  for (const Encoding::SignedRecord& event : attempt.events)
  {
    const auto read = Encoding::ReadKeyEvent(event.record);
    if (const auto* suspension = read ? std::get_if<Encoding::SuspendDevice>(&read->body) : nullptr)
    {
      suspended.insert(suspension->device);
    }
  }
  if (suspended.size() > Encoding::WITHHELD_DEVICES_MAX)
  {
    GiveUp("This machine was not added: more devices are suspended than it can keep in mind before its first sync.");
    return;
  }
  // R16: one log, for this one commit.
  const auto log = std::make_unique<KeyLog>(*identity);
  std::vector<Encoding::SignedRecord> kept;
  // Twice: first what may be judged at all, then what the judged log still holds of it.
  for (const bool isJudged : {false, true})
  {
    const std::vector<Encoding::RecordVerdict> verdicts =
      isJudged ? log->TakeEvents(attempt.events)
               : std::vector<Encoding::RecordVerdict>(attempt.events.size(), Encoding::RecordVerdict::Taken);
    std::set<Crypto::Hash256> names;
    kept.clear();
    for (std::size_t index = 0; index != attempt.events.size(); ++index)
    {
      const Encoding::SignedRecord& event = attempt.events[index];
      const auto read = Encoding::ReadKeyEvent(event.record);
      if (!read || std::holds_alternative<Encoding::SuspendDevice>(read->body) || verdicts[index] != Encoding::RecordVerdict::Taken)
      {
        continue;
      }
      const std::vector<Crypto::Hash256> restsOn = Encoding::WhatItRestsOn(*read);
      if (std::ranges::all_of(restsOn, [&names](const Crypto::Hash256& _name) { return names.contains(_name); }))
      {
        names.insert(Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record));
        kept.push_back(event);
      }
    }
    attempt.events = kept;
  }
  const std::optional<Crypto::Hash256> device = DeviceWith(*log, m_signer.Group(), m_signer.UnwrappingGroup());
  const bool isAddedByWhatIsKept =
    device && std::ranges::any_of(kept, [&device](const Encoding::SignedRecord& _event)
                                  { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record) == *device; });
  if (!log->Judged().hasInception || !isAddedByWhatIsKept)
  {
    GiveUp("This machine was not added: what it was handed does not add it to the identity whose code it showed.");
    return;
  }
  // Whoever handed the log over has to be a device of it: the one whose keys the code was of. Its name is kept with the
  // names of the suspended devices, since only a round with that device ends the list. Another device of yours may be
  // behind, and hold none of these suspensions.
  const std::optional<Crypto::Hash256>& approverKeys = m_sessions.ApproverKeys();
  std::optional<Crypto::Hash256> teller;
  for (const Crypto::Hash256& member : log->Members())
  {
    const Encoding::AddDevice* added = log->FindDevice(member);
    const auto name = added != nullptr
                        ? Encoding::NameOf(added->signingKeys)
                        : std::expected<Crypto::Hash256, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
    if (approverKeys && name && *name == *approverKeys && log->IsAccepted(member))
    {
      teller = member;
    }
  }
  if (!teller)
  {
    GiveUp("This machine was not added: the device that answered it is no device of the identity whose code it showed.");
    return;
  }
  suspended.erase(*device);
  std::optional<std::vector<std::uint8_t>> withheld;
  if (!suspended.empty())
  {
    auto written = Encoding::WriteWithheldDevices({.teller = *teller, .devices = {suspended.begin(), suspended.end()}});
    if (!written)
    {
      GiveUp("This machine was not added: it could not keep which devices are suspended.");
      return;
    }
    withheld = std::move(*written);
  }
  Adoption adoption{
    .identity = *identity, .device = *device, .position = log->LiftsToCite(*device), .events = std::move(kept), .alsoKept = {}};
  if (withheld)
  {
    adoption.alsoKept.push_back({.name = Encoding::KEPT_WITHHELD_DEVICES, .bytes = std::move(*withheld)});
  }
  // Where the device that added this machine is: the one address this machine has, and the others follow from it
  // (ADR-140). A hint, so a start without it is a start that asks the person for an address.
  Encoding::DeviceAddresses addresses;
  addresses.devices.push_back({.device = *teller, .seen = {attempt.address}, .heard = {}});
  if (auto written = Encoding::WriteDeviceAddresses(addresses))
  {
    adoption.alsoKept.push_back({.name = Encoding::KEPT_DEVICE_ADDRESSES, .bytes = std::move(*written)});
  }
  attempt.events.clear();
  // The log in parts, and with the last part the first certificate and this machine's keys as a device's
  // (BrokerCore/Adopting.h). From here the join does not end by the clock, and is not begun again.
  m_adopting.Begin(std::move(adoption),
                   [this](bool _wasAsked, std::string_view _why)
                   {
                     if (!_wasAsked)
                     {
                       // What was kept so far stays, and makes no device: a later try finds it and goes on from there.
                       GiveUp(_why);
                       return;
                     }
                     // Kept or not: only the store knows, and the next start goes by it.
                     m_sessions.SetApprover(std::nullopt);
                     m_hasEnded = true;
                   });
}

void Joiner::Turn() noexcept
{
  if (!m_attempt || m_attempt->stage == Stage::Adopting)
  {
    return;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (now >= m_attempt->endsAtNanoseconds)
  {
    GiveUp("This machine stops asking to be added: five minutes have passed. Begin again at both devices.");
  }
  else if (m_attempt->stage == Stage::Finding)
  {
    Attempt& attempt = *m_attempt;
    if (attempt.found && now - attempt.foundAtNanoseconds >= SECOND_ANSWER_NANOSECONDS)
    {
      // Only one answered while the question went out more than once. It is asked as if its address had been typed.
      attempt.address = *attempt.found;
      attempt.stage = Stage::Committing;
      attempt.sendAtNanoseconds = now;
      TellGate(Encoding::LeavePlaces{});
      m_sessions.SetApprover(attempt.address);
      Send();
    }
  }
  else if (m_attempt->stage != Stage::Confirming && !m_attempt->isAsking && now >= m_attempt->sendAtNanoseconds)
  {
    Send();
  }
}

std::uint64_t Joiner::NextWakeNanoseconds() const noexcept
{
  if (!m_attempt || m_attempt->stage == Stage::Adopting)
  {
    return Platform::WAIT_FOREVER;
  }
  if (m_attempt->stage == Stage::Finding)
  {
    return m_attempt->found ? std::min(m_attempt->endsAtNanoseconds, m_attempt->foundAtNanoseconds + SECOND_ANSWER_NANOSECONDS)
                            : m_attempt->endsAtNanoseconds;
  }
  const bool isWaiting = m_attempt->isAsking || m_attempt->stage == Stage::Confirming;
  return isWaiting ? m_attempt->endsAtNanoseconds : std::min(m_attempt->endsAtNanoseconds, m_attempt->sendAtNanoseconds);
}

bool Joiner::HasEnded() const noexcept
{
  return m_hasEnded;
}

bool Joiner::EndUndecided() noexcept
{
  if (State().stage == Encoding::JoinStage::Confirmed)
  {
    return false;
  }
  GiveUp("This machine no longer asks to be added: it makes new keys.");
  return true;
}

bool Joiner::IsUnderWay() const noexcept
{
  return m_attempt.has_value() || m_hasEnded;
}

} // namespace Neuron::BrokerCore
