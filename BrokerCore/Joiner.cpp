// BrokerCore/Joiner.cpp
#include "pch.h"
#include "BrokerCore/Joiner.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Encoding/KnownMachines.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SigningKey.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Platform/Program.h"

#include <algorithm>
#include <array>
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
constexpr std::uint32_t KEYS_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::DEVICE_KEYS_BYTES_MAX) + 256;
constexpr std::uint32_t ED25519 = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);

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

Joiner::Joiner(Platform::Port& _port, Neighbor& _store, PeerSessions& _sessions, const TrustedClock& _clock,
               const MachineSigner& _signer) noexcept
  : m_port(_port),
    m_store(_store),
    m_sessions(_sessions),
    m_clock(_clock),
    m_signer(_signer)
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
  if (const auto* join = asked ? std::get_if<Encoding::AskJoin>(&*asked) : nullptr; join != nullptr && !m_hasEnded && Begin(*join))
  {
    result = Encoding::JoinBegun{};
  }
  else if (const auto* confirm = asked ? std::get_if<Encoding::AskConfirmJoin>(&*asked) : nullptr)
  {
    result = Confirm(*confirm);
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

bool Joiner::Begin(const Encoding::AskJoin& _join) noexcept
{
  // Asked again, it begins again: the person typed something wrong, or the five minutes went by.
  if (m_attempt && m_attempt->stage == Stage::Adopting)
  {
    return false;
  }
  PairingOpening opening{.signingKeys = m_signer.Group(), .unwrappingKeys = m_signer.UnwrappingGroup(), .joinerNonce = {}};
  if (_join.number >= Encoding::PAIRING_NUMBER_END || _join.address.portNumber == 0 || !m_port.FillRandom(opening.joinerNonce))
  {
    return false;
  }
  PairingJoiner pairing(std::move(opening));
  if (!pairing.IsValid())
  {
    return false;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  ++m_attemptNumber;
  m_attempt.emplace(Attempt{.pairing = std::move(pairing),
                            .number = _join.number,
                            .endsAtNanoseconds = now + PAIRING_NANOSECONDS,
                            .stage = Stage::Committing,
                            .events = {},
                            .eventBytes = 0,
                            .sendAtNanoseconds = now,
                            .waitNanoseconds = FIRST_WAIT_NANOSECONDS,
                            .isAsking = false,
                            .adoption = std::nullopt});
  m_sessions.SetApprover(_join.address);
  Send();
  return true;
}

void Joiner::GiveUp(std::string_view _why) noexcept
{
  if (m_attempt)
  {
    m_attempt.reset();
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
  attempt.adoption = Adoption{.identity = *identity,
                              .device = *device,
                              .position = log->LiftsToCite(*device),
                              .withheld = std::move(withheld),
                              .events = std::move(kept)};
  attempt.events.clear();
  // An earlier try may have left key events in the store: it keeps them in parts, and the keys with the last. What is
  // there and is in this log is not kept twice. Anything else is of another identity, or was dropped from this one's
  // log as spent since, and this machine can't join over it.
  ReadStoredKeyEvents(m_port, m_store, PAIRING_LOG_EVENTS_MAX, PAIRING_LOG_BYTES_MAX,
                      [this, number = m_attemptNumber](StoredKeyEvents&& _held)
                      {
                        if (!m_attempt || number != m_attemptNumber || !m_attempt->adoption)
                        {
                          return;
                        }
                        if (!_held)
                        {
                          GiveUp("This machine was not made a device: the object store did not say which key events it holds.");
                          return;
                        }
                        std::vector<Encoding::SignedRecord>& events = m_attempt->adoption->events;
                        for (const Encoding::SignedRecord& held : *_held)
                        {
                          if (std::erase(events, held) == 0)
                          {
                            GiveUp("This machine was not made a device: its store holds key events of an earlier try that are "
                                   "not in the log it was handed. Erase its store and begin again.");
                            return;
                          }
                        }
                        CommitPart();
                      });
}

void Joiner::CommitPart() noexcept
{
  if (!m_attempt || !m_attempt->adoption)
  {
    return;
  }
  // As many of the first events as one commit holds. They are in an order in which each rests on those before it, so
  // the store takes each part. The last part goes with the keys.
  std::vector<Encoding::SignedRecord>& events = m_attempt->adoption->events;
  std::size_t count = 0;
  std::size_t byteCount = 0;
  while (count < events.size() && count < COMMIT_PART_EVENTS_MAX)
  {
    byteCount += events[count].record.size() + events[count].signatures.size();
    if (byteCount > COMMIT_PART_BYTES_MAX && count > 0)
    {
      break;
    }
    ++count;
  }
  if (count == events.size())
  {
    ReadKeys();
    return;
  }
  Encoding::BrokerToStore request{Encoding::CommitEntries{}};
  auto* commit = std::get_if<Encoding::CommitEntries>(&request);
  commit->entries.reserve(count * 2);
  for (std::size_t index = 0; index < count; ++index)
  {
    commit->entries.emplace_back(Encoding::CommitKeyEvent{std::move(events[index].record)});
    commit->entries.emplace_back(Encoding::CommitSignatures{std::move(events[index].signatures)});
  }
  events.erase(events.begin(), events.begin() + static_cast<std::ptrdiff_t>(count));
  auto record = Encoding::WriteBrokerToStore(request);
  if (!record)
  {
    GiveUp("This machine was not made a device: a part of the log is more than one commit holds.");
    return;
  }
  m_store.Call(std::move(*record), 4096, Ipc::NO_DEADLINE,
               [this, number = m_attemptNumber](CallResult&& _result)
               {
                 if (!m_attempt || number != m_attemptNumber)
                 {
                   return;
                 }
                 const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = answered != nullptr ? Encoding::ReadBrokerToStoreAnswer(*answered)
                                                         : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                             std::unexpected(Encoding::EncodingFault::Truncated));
                 if (!answer || answer->outcome != Outcome::Done)
                 {
                   // What was kept so far stays, and makes no device: a later try finds it and goes on from there.
                   GiveUp("This machine was not made a device: the object store did not keep the log it was handed.");
                   return;
                 }
                 CommitPart();
               });
}

void Joiner::ReadKeys() noexcept
{
  // The keys are with the store, and held here only while the certificate is signed and they are written anew.
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_MACHINE_KEYS}});
  m_store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), KEYS_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
               [this, number = m_attemptNumber](CallResult&& _result)
               {
                 if (!m_attempt || number != m_attemptNumber)
                 {
                   return;
                 }
                 const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                 const auto* read = answer && answer->results ? std::get_if<Encoding::KeptValueRead>(&*answer->results) : nullptr;
                 const auto keys =
                   read != nullptr && read->bytes
                     ? Encoding::ReadMachineKeys(*read->bytes)
                     : std::expected<Encoding::MachineKeys, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
                 if (!keys)
                 {
                   GiveUp("This machine stops asking to be added: the object store did not hand it its keys.");
                   return;
                 }
                 Finish(*keys);
               });
}

void Joiner::Finish(const Encoding::MachineKeys& _keys) noexcept
{
  if (!m_attempt || !m_attempt->adoption)
  {
    return;
  }
  Adoption& adoption = *m_attempt->adoption;
  // The first working key, from the platform's generator (AGENTS.md R15), under a certificate that the keys this
  // machine was added with sign.
  Encoding::KeyGroup working;
  Encoding::DeviceKeys ownKeys{.sealing = _keys.sealing,
                               .identity = adoption.identity,
                               .device = adoption.device,
                               .certificate = {},
                               .deviceKeys = _keys.signingKeys,
                               .workingKeys = {},
                               .unwrappingKeys = _keys.unwrappingKeys};
  for (std::size_t index = 0; index != _keys.signingKeys.size(); ++index)
  {
    std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> seed{};
    if (_keys.signingKeys[index].algorithm != ED25519 || !m_port.FillRandom(seed))
    {
      GiveUp("This machine was not made a device: it could make no working key.");
      return;
    }
    ownKeys.workingKeys.emplace_back(ED25519, seed);
    const Crypto::SigningKey key(seed);
    Crypto::SecureWipeObject(seed);
    const Crypto::PublicKeyView made = key.PublicKey();
    working.keys.push_back({.algorithm = ED25519, .bytes = {made.bytes.begin(), made.bytes.end()}});
  }
  const std::uint64_t now = m_clock.NowNanoseconds();
  constexpr std::uint64_t LASTS = FIRST_CERTIFICATE_SECONDS * SECOND;
  auto item = Encoding::WriteWorkingKeyCertificate({.device = adoption.device,
                                                    .position = adoption.position,
                                                    .workingKeys = std::move(working),
                                                    .issuedAtNanoseconds = now,
                                                    .expiresAtNanoseconds = LASTS > UINT64_MAX - now ? UINT64_MAX : now + LASTS});
  Encoding::Credential credential{.kind = Encoding::CredentialKind::WorkingKeyCertificate,
                                  .item = std::move(item).value_or(std::vector<std::uint8_t>{}),
                                  .signatures = {}};
  ownKeys.certificate = Encoding::NameOf(credential);
  credential.signatures = m_signer.SignWorkingKeyCertificate(ownKeys.certificate);
  auto keys = Encoding::WriteDeviceKeys(ownKeys);
  auto credentials =
    credential.item.empty() || credential.signatures.empty()
      ? std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated))
      : Encoding::WriteCredentials({.items = {std::move(credential)}});
  if (!keys || !credentials)
  {
    GiveUp("This machine was not made a device: it could not write its keys or its certificate.");
    return;
  }
  // The rest of the events, the certificate, and its keys as a device's, in one commit: so that no start finds a device
  // without its log. A start before this one finds events and no keys, which is a machine that is no device yet.
  Encoding::BrokerToStore request{Encoding::CommitEntries{}};
  auto* commit = std::get_if<Encoding::CommitEntries>(&request);
  commit->entries.reserve(adoption.events.size() * 2 + 4);
  for (Encoding::SignedRecord& event : adoption.events)
  {
    commit->entries.emplace_back(Encoding::CommitKeyEvent{std::move(event.record)});
    commit->entries.emplace_back(Encoding::CommitSignatures{std::move(event.signatures)});
  }
  commit->entries.emplace_back(Encoding::CommitCredentials{std::move(*credentials)});
  commit->entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                         .value = {.name = Encoding::KEPT_DEVICE_KEYS, .bytes = std::move(*keys)}});
  commit->entries.emplace_back(Encoding::ForgetKeptValue{Encoding::KEPT_MACHINE_KEYS});
  if (adoption.withheld)
  {
    commit->entries.emplace_back(
      Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                .value = {.name = Encoding::KEPT_WITHHELD_DEVICES, .bytes = std::move(*adoption.withheld)}});
  }
  auto record = Encoding::WriteBrokerToStore(request);
  for (Encoding::CommitEntry& entry : commit->entries)
  {
    if (auto* value = std::get_if<Encoding::CommitKeptValue>(&entry))
    {
      Crypto::SecureWipe(value->value.bytes.data(), value->value.bytes.size()); // AGENTS.md R15
    }
  }
  if (!record)
  {
    GiveUp("This machine was not made a device: what it has to keep is more than one commit holds.");
    return;
  }
  m_store.Call(std::move(*record), 4096, Ipc::NO_DEADLINE,
               [this](CallResult&& _result)
               {
                 const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = answered != nullptr ? Encoding::ReadBrokerToStoreAnswer(*answered)
                                                         : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                             std::unexpected(Encoding::EncodingFault::Truncated));
                 static_cast<void>(m_port
                                     .WriteLine(answer && answer->outcome == Outcome::Done
                                                  ? "This machine is a device of yours now. The identity broker starts again as one."
                                                  : "The object store did not say that it keeps this machine as a device. The identity "
                                                    "broker starts again and reads what is there.")
                                     .has_value());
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
  const bool isWaiting = m_attempt->isAsking || m_attempt->stage == Stage::Confirming;
  return isWaiting ? m_attempt->endsAtNanoseconds : std::min(m_attempt->endsAtNanoseconds, m_attempt->sendAtNanoseconds);
}

bool Joiner::HasEnded() const noexcept
{
  return m_hasEnded;
}

} // namespace Neuron::BrokerCore
