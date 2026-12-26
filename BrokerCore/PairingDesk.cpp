// BrokerCore/PairingDesk.cpp
#include "pch.h"
#include "BrokerCore/PairingDesk.h"
#include "CoreLibrary/LittleEndian.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Keys.h"
#include "Platform/Program.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <array>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

/// How long the gate has to take what it is told about a place, and more than its answer takes.
constexpr std::uint64_t GATE_NANOSECONDS = 5'000'000'000;
constexpr std::uint32_t GATE_ANSWER_BYTES_MAX = 64;

using Encoding::OwnerAnswer;
using PCode::Outcome;

static_assert(Encoding::PAIRING_RANDOM_BYTES == PAIRING_NONCE_BYTES);

/// The store may hand over more than one answer to the joining machine holds, and is asked again for the rest.

[[nodiscard]] OwnerAnswer Refused(std::uint32_t _detail) noexcept
{
  return {.outcome = Outcome::Rejected, .detail = _detail, .body = {}};
}

[[nodiscard]] OwnerAnswer Done(const Encoding::PairingResult& _result) noexcept
{
  auto body = Encoding::WritePairingResult(_result);
  if (!body)
  {
    return Refused(DetailOf(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)};
}

} // namespace

PairingDesk::PairingDesk(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void PairingDesk::Serve(std::span<const std::uint8_t> _body, OwnerDoor::OnAnswer&& _onAnswer) noexcept
{
  const auto request = Encoding::ReadPairingRequest(_body);
  if (!request)
  {
    const bool isOfALaterBuild = request.error() == Encoding::EncodingFault::UnsupportedVersion;
    _onAnswer({.outcome = isOfALaterBuild ? Outcome::UnsupportedVersion : Outcome::Rejected,
               .detail = isOfALaterBuild ? 0 : DetailOf(PCode::Detail::BadValue),
               .body = {}});
    return;
  }
  Turn();
  if (std::holds_alternative<Encoding::AskOpenPairing>(*request))
  {
    // Only where somebody sits: a node or a device in a cupboard that was taken over would otherwise open pairings for
    // whoever took it. And only a device that is yours as the log stands.
    if (!MayApprove())
    {
      _onAnswer(Refused(DetailOf(Encoding::ServiceDetail::NobodySitsHere)));
      return;
    }
    // And only for a log that a machine can take: said now, before a root key signs for a machine that could not join.
    // Room is left for the event that adds it.
    ReadStoredKeyEvents(m_parts.port, m_parts.store, PAIRING_LOG_EVENTS_MAX - 1, PAIRING_LOG_BYTES_MAX - Encoding::KEY_EVENT_BYTES_MAX,
                        [this, onAnswer = std::move(_onAnswer)](StoredKeyEvents&& _events)
                        {
                          if (!_events)
                          {
                            // Too long is said as that. A store that did not answer may answer the next time.
                            onAnswer(_events.error() == StoredKeyEventsFault::TooMany
                                       ? Refused(DetailOf(Encoding::ServiceDetail::LogTooLongToJoin))
                                       : OwnerAnswer{.outcome = Outcome::NotCommitted, .detail = 0, .body = {}});
                            return;
                          }
                          onAnswer(MayApprove() ? Done(OpenOne()) : Refused(DetailOf(Encoding::ServiceDetail::NobodySitsHere)));
                        });
  }
  else if (const auto* typed = std::get_if<Encoding::AskTypeCode>(&*request))
  {
    _onAnswer(Done(m_open
                     ? TypeCode(*m_open, typed->code)
                     : Encoding::PairingResult(Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Ended, .admitted = std::nullopt})));
  }
  else
  {
    // To join is asked of a machine that is no device. This one is.
    _onAnswer(Refused(DetailOf(PCode::Detail::BadValue)));
  }
}

Encoding::PairingResult PairingDesk::OpenOne() noexcept
{
  Close();
  const std::optional<std::uint32_t> drawn = DrawPairingNumber(m_parts.port);
  if (!drawn)
  {
    return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Ended, .admitted = std::nullopt}; // no generator, no pairing
  }
  const std::uint32_t number = *drawn;
  m_open = Open{.number = number,
                .endsAtNanoseconds = m_parts.port.MonotonicNanoseconds() + PAIRING_NANOSECONDS,
                .joiner = {},
                .approver = std::nullopt,
                .log = std::nullopt,
                .isReadingLog = false};
  m_parts.sessions.OpenPairing(true);
  // A new machine on this network that was typed the number finds this device by it, with no address (ADR-153).
  TellGate(Encoding::WaitAtPlace{.place = PairingPlaceOf(number)});
  return Encoding::PairingIsOpen{.number = number};
}

Encoding::PairingResult PairingDesk::TypeCode(Open& _pairing, std::uint32_t _code) noexcept
{
  PairingApprover* const approver = _pairing.approver ? &*_pairing.approver : nullptr;
  if (approver == nullptr)
  {
    return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Waiting, .admitted = std::nullopt};
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  switch (approver->TypeCode(_code, now))
  {
  case PairingStep::Matches:
    if (const PairingOpening* opening = approver->Admitted(now))
    {
      // Which device these keys are already, and how it stands: a suspended or a removed one is no new machine.
      const std::optional<KeysOwner> owner = OwnerOfKeys(m_parts.identity.log, opening->signingKeys, opening->unwrappingKeys);
      return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Matches,
                                 .admitted =
                                   Encoding::AdmittedKeys{.signingKeys = opening->signingKeys,
                                                          .unwrappingKeys = opening->unwrappingKeys,
                                                          .confirmation = approver->Confirmation(now).value_or(0),
                                                          .device = owner ? std::optional<Crypto::Hash256>(owner->device) : std::nullopt,
                                                          .standing = owner ? owner->standing : Encoding::KeysStanding::New}};
    }
    break;
  case PairingStep::Mismatch:
    return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Mismatch, .admitted = std::nullopt};
  case PairingStep::Waiting:
    return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Waiting, .admitted = std::nullopt};
  case PairingStep::Ended:
    break;
  }
  Close();
  return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Ended, .admitted = std::nullopt};
}

void PairingDesk::Receive(const Crypto::Hash256& _joiner, Encoding::PeerRequest&& _request, OnReceived&& _onReceived) noexcept
{
  Turn();
  std::optional<Encoding::PeerAnswer> answer;
  if (!m_open)
  {
    // No pairing, no answer.
  }
  else if (const auto* commit = std::get_if<Encoding::PairingCommit>(&_request))
  {
    answer = Take(*m_open, _joiner, *commit);
  }
  else if (const auto* open = std::get_if<Encoding::PairingOpen>(&_request))
  {
    answer = Take(*m_open, _joiner, *open);
  }
  else if (const auto* fetch = std::get_if<Encoding::PairingFetch>(&_request))
  {
    Fetch(*m_open, _joiner, *fetch, std::move(_onReceived));
    return;
  }
  _onReceived(std::move(answer));
}

std::optional<Encoding::PeerAnswer> PairingDesk::Take(Open& _pairing, const Crypto::Hash256& _joiner,
                                                      const Encoding::PairingCommit& _commit) noexcept
{
  PairingApprover* const approver = _pairing.approver ? &*_pairing.approver : nullptr;
  // Without the number it is a stranger, and it is told nothing: not that a pairing is open, and not that this was wrong.
  const std::optional<Crypto::Hash256> identity = Identity();
  const std::optional<Crypto::Hash256> ownKeys = OwnKeys();
  if (_commit.number != _pairing.number || !identity || !ownKeys)
  {
    return std::nullopt;
  }
  if (approver != nullptr)
  {
    // One pairing, with one machine and one commitment. The same again was lost on its way and is answered as before.
    if (_pairing.joiner != _joiner || approver->Commitment() != _commit.commitment)
    {
      return std::nullopt;
    }
    return Encoding::PairingChallenge{.identity = *identity, .approverRandom = approver->Challenge()};
  }
  PairingNonce nonce{};
  if (!m_parts.port.FillRandom(nonce))
  {
    return std::nullopt;
  }
  _pairing.joiner = _joiner;
  m_parts.sessions.KeepPairingPeer(_joiner);
  _pairing.approver.emplace(_commit.commitment, *identity, *ownKeys, nonce, _pairing.endsAtNanoseconds);
  return Encoding::PairingChallenge{.identity = *identity, .approverRandom = nonce};
}

std::optional<Encoding::PeerAnswer> PairingDesk::Take(Open& _pairing, const Crypto::Hash256& _joiner,
                                                      const Encoding::PairingOpen& _open) noexcept
{
  PairingApprover* const approver = _pairing.approver ? &*_pairing.approver : nullptr;
  if (approver == nullptr || _pairing.joiner != _joiner)
  {
    return std::nullopt;
  }
  PairingOpening opening{.signingKeys = _open.signingKeys, .unwrappingKeys = _open.unwrappingKeys, .joinerNonce = _open.joinerRandom};
  if (const PairingOpening* taken = approver->Opening())
  {
    return *taken == opening ? std::optional<Encoding::PeerAnswer>(Encoding::PairingOpened{}) : std::nullopt;
  }
  // The session has shown that the other end holds the keys it is named by. The keys it asks to be added with are those,
  // and no others: nobody opens a pairing for a key it does not hold.
  const auto name = Encoding::NameOf(opening.signingKeys);
  if (!name || *name != _joiner || !approver->TakeOpening(std::move(opening)))
  {
    Close(); // it committed to something else than it opened: this pairing is over
    return std::nullopt;
  }
  return Encoding::PairingOpened{};
}

void PairingDesk::Fetch(Open& _pairing, const Crypto::Hash256& _joiner, const Encoding::PairingFetch& _fetch,
                        OnReceived&& _onReceived) noexcept
{
  PairingApprover* const approver = _pairing.approver ? &*_pairing.approver : nullptr;
  if (approver == nullptr || _pairing.joiner != _joiner || approver->Opening() == nullptr)
  {
    _onReceived(std::nullopt);
    return;
  }
  // Not before the person compared the code, and not before a root key signed for these keys.
  const PairingOpening* admitted = approver->Admitted(m_parts.port.MonotonicNanoseconds());
  if (admitted == nullptr || !AddedAs(*admitted) || _pairing.isReadingLog)
  {
    _onReceived(Encoding::PairingLog{.isAdded = false, .events = {}, .isLast = false});
    return;
  }
  if (_pairing.log)
  {
    _onReceived(PartOf(*_pairing.log, _fetch.start));
    return;
  }
  // The events as the store holds them, read once for this pairing and handed over from that reading. The store drops
  // spent events, and what comes after them moves up: asked part by part, it would leave one out between two parts.
  _pairing.isReadingLog = true;
  ReadStoredKeyEvents(m_parts.port, m_parts.store, PAIRING_LOG_EVENTS_MAX, PAIRING_LOG_BYTES_MAX,
                      [this, number = _pairing.number, endsAt = _pairing.endsAtNanoseconds, start = _fetch.start,
                       onReceived = std::move(_onReceived)](StoredKeyEvents&& _events)
                      {
                        if (!m_open || m_open->number != number || m_open->endsAtNanoseconds != endsAt)
                        {
                          onReceived(std::nullopt); // that pairing is over
                          return;
                        }
                        m_open->isReadingLog = false;
                        if (!_events)
                        {
                          onReceived(Encoding::PairingLog{.isAdded = false, .events = {}, .isLast = false});
                          return;
                        }
                        m_open->log = std::move(*_events);
                        onReceived(PartOf(*m_open->log, start));
                      });
}

Encoding::PairingLog PairingDesk::PartOf(std::span<const Encoding::SignedRecord> _log, std::uint64_t _start) noexcept
{
  Encoding::PairingLog part{.isAdded = true, .events = {}, .isLast = false};
  std::size_t byteCount = 0;
  std::size_t index = _start < _log.size() ? static_cast<std::size_t>(_start) : _log.size();
  for (; index < _log.size(); ++index)
  {
    byteCount += _log[index].record.size() + _log[index].signatures.size();
    if (part.events.size() == Encoding::PAIRING_EVENTS_MAX || (byteCount > Encoding::PAIRING_EVENT_BYTES_MAX && !part.events.empty()))
    {
      break;
    }
    part.events.push_back(_log[index]);
  }
  part.isLast = index == _log.size();
  return part;
}

std::optional<KeysOwner> OwnerOfKeys(const KeyLog& _log, const Encoding::KeyGroup& _signingKeys,
                                     const Encoding::KeyGroup& _unwrappingKeys) noexcept
{
  const Rules::JudgedLog& judged = _log.Judged();
  std::optional<KeysOwner> owner;
  for (const Rules::KeyEvent& event : judged.events) // ordered by name, so every device gives the same answer
  {
    const Encoding::AddDevice* added = event.kind == Rules::KeyEventKind::AddDevice ? _log.FindDevice(event.id) : nullptr;
    const Rules::DeviceStanding standing = Rules::StandingOf(judged, event.id);
    if (added == nullptr || !standing.isYours)
    {
      continue;
    }
    const bool hasBoth = added->signingKeys == _signingKeys && added->unwrappingKeys == _unwrappingKeys;
    const bool hasOne = added->signingKeys == _signingKeys || added->unwrappingKeys == _unwrappingKeys;
    Encoding::KeysStanding says = Encoding::KeysStanding::New;
    if (standing.isRemoved)
    {
      says = hasOne ? Encoding::KeysStanding::Removed : says;
    }
    else if (!_log.IsAccepted(event.id))
    {
      says = hasOne ? Encoding::KeysStanding::Suspended : says;
    }
    else if (added->signingKeys == _signingKeys)
    {
      says = Encoding::KeysStanding::Yours;
    }
    // Yours is 2, suspended 3, removed 4: the lowest wins, and of two that stand alike the one with both groups, then
    // the first.
    const bool isBetter = !owner || says < owner->standing || (says == owner->standing && hasBoth && !owner->hasBoth);
    if (says != Encoding::KeysStanding::New && isBetter)
    {
      owner = KeysOwner{.device = event.id, .standing = says, .hasBoth = hasBoth};
    }
  }
  return owner;
}

std::optional<Crypto::Hash256> PairingDesk::AddedAs(const PairingOpening& _opening) const noexcept
{
  const std::optional<KeysOwner> owner = OwnerOfKeys(m_parts.identity.log, _opening.signingKeys, _opening.unwrappingKeys);
  // The log goes to the machine only where it is that device to the last key.
  const bool isAdded = owner && owner->standing == Encoding::KeysStanding::Yours && owner->hasBoth;
  return isAdded ? std::optional<Crypto::Hash256>(owner->device) : std::nullopt;
}

bool PairingDesk::MayApprove() const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Rules::DeviceStanding self = Rules::StandingOf(identity.log.Judged(), identity.Self());
  return self.isYours && !self.isRemoved && !self.isSuspended && self.isInteractive && Identity().has_value();
}

std::optional<Crypto::Hash256> PairingDesk::OwnKeys() const noexcept
{
  // As this device's proof for a session shows them (BrokerCore/SessionProofs.cpp).
  const Encoding::AddDevice* self = m_parts.identity.log.FindDevice(m_parts.identity.Self());
  const auto name = self != nullptr
                      ? Encoding::NameOf(self->signingKeys)
                      : std::expected<Crypto::Hash256, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  return name ? std::optional(*name) : std::nullopt;
}

std::optional<Crypto::Hash256> PairingDesk::Identity() const noexcept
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

void PairingDesk::Close() noexcept
{
  if (m_open)
  {
    m_open.reset();
    m_parts.sessions.OpenPairing(false);
    TellGate(Encoding::LeavePlaces{});
  }
}

void PairingDesk::TellGate(const Encoding::BrokerToGate& _asked) noexcept
{
  if (m_parts.gate == nullptr)
  {
    return;
  }
  auto record = Encoding::WriteBrokerToGate(_asked);
  if (record)
  {
    // A gate that does not take it answers nobody on the local network. The typed address still finds this device.
    m_parts.gate->Call(std::move(*record), GATE_ANSWER_BYTES_MAX, m_parts.port.MonotonicNanoseconds() + GATE_NANOSECONDS,
                       [](CallResult&&) {});
  }
}

bool PairingDesk::IsOpen() const noexcept
{
  return m_open.has_value();
}

void PairingDesk::Turn() noexcept
{
  // Over when the five minutes are, and when this device stopped being one that may approve: suspended or removed
  // meanwhile, it shows no second number and hands no log over.
  if (m_open && (m_parts.port.MonotonicNanoseconds() >= m_open->endsAtNanoseconds || !MayApprove()))
  {
    Close();
  }
}

std::uint64_t PairingDesk::NextWakeNanoseconds() const noexcept
{
  return m_open ? m_open->endsAtNanoseconds : Platform::WAIT_FOREVER;
}

} // namespace Neuron::BrokerCore
