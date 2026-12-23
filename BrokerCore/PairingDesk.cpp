// BrokerCore/PairingDesk.cpp
#include "pch.h"
#include "BrokerCore/PairingDesk.h"
#include "CoreLibrary/LittleEndian.h"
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

using Encoding::OwnerAnswer;
using PCode::Outcome;

static_assert(Encoding::PAIRING_RANDOM_BYTES == PAIRING_NONCE_BYTES);

/// The store may hand over more than one answer to the joining machine holds, and is asked again for the rest.
constexpr std::uint32_t EVENTS_ANSWER_BYTES_MAX = std::uint32_t{16} * 1024 * 1024;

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
    const LocalIdentity& identity = m_parts.identity;
    const Rules::DeviceStanding self = Rules::StandingOf(identity.log.Judged(), identity.Self());
    if (!self.isYours || self.isRemoved || self.isSuspended || !self.isInteractive || !Identity())
    {
      _onAnswer(Refused(DetailOf(Encoding::ServiceDetail::NobodySitsHere)));
      return;
    }
    _onAnswer(Done(OpenOne()));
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
  // Eight digits, each number as likely as any other: what falls in the uneven rest of 2^32 is drawn again.
  constexpr std::uint32_t EVEN_END = UINT32_MAX - UINT32_MAX % Encoding::PAIRING_NUMBER_END;
  std::array<std::uint8_t, 4> drawn{};
  std::uint32_t number = EVEN_END;
  for (int attempt = 0; attempt < 64 && number >= EVEN_END; ++attempt)
  {
    if (!m_parts.port.FillRandom(drawn))
    {
      break;
    }
    number = CoreLibrary::LoadLe32(drawn.data());
  }
  if (number >= EVEN_END)
  {
    return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Ended, .admitted = std::nullopt}; // no generator, no pairing
  }
  number %= Encoding::PAIRING_NUMBER_END;
  m_open = Open{.number = number,
                .endsAtNanoseconds = m_parts.port.MonotonicNanoseconds() + PAIRING_NANOSECONDS,
                .joiner = {},
                .approver = std::nullopt};
  m_parts.sessions.OpenPairing(true);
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
      return Encoding::CodeTyped{.verdict = Encoding::CodeVerdict::Matches,
                                 .admitted = Encoding::AdmittedKeys{.signingKeys = opening->signingKeys,
                                                                    .unwrappingKeys = opening->unwrappingKeys,
                                                                    .confirmation = approver->Confirmation(now).value_or(0)}};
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
  if (_commit.number != _pairing.number || !identity)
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
  _pairing.approver.emplace(_commit.commitment, *identity, nonce, _pairing.endsAtNanoseconds);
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
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeyEvents{_fetch.start}});
  if (admitted == nullptr || !IsAdded(*admitted) || !record)
  {
    _onReceived(Encoding::PairingLog{.isAdded = false, .events = {}, .isLast = false});
    return;
  }
  // The events as the store holds them, in its order, which never changes: so the joining machine can ask on from where
  // it is.
  m_parts.store.Call(
    std::move(*record), EVENTS_ANSWER_BYTES_MAX, m_parts.port.MonotonicNanoseconds() + 30 * NANOSECONDS_PER_SECOND,
    [onReceived = std::move(_onReceived)](CallResult&& _result)
    {
      const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
      auto answer =
        bytes != nullptr
          ? Encoding::ReadBrokerToStoreAnswer(*bytes)
          : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      auto* read =
        answer && answer->outcome == Outcome::Done && answer->results ? std::get_if<Encoding::KeyEventsRead>(&*answer->results) : nullptr;
      Encoding::PairingLog log{.isAdded = false, .events = {}, .isLast = false};
      if (read != nullptr)
      {
        log.isAdded = true;
        std::size_t byteCount = 0;
        for (Encoding::SignedRecord& event : read->events)
        {
          byteCount += event.record.size() + event.signatures.size();
          if (log.events.size() == Encoding::PAIRING_EVENTS_MAX || (byteCount > Encoding::PAIRING_EVENT_BYTES_MAX && !log.events.empty()))
          {
            break;
          }
          log.events.push_back(std::move(event));
        }
        log.isLast = read->isLast && log.events.size() == read->events.size();
      }
      onReceived(std::move(log));
    });
}

bool PairingDesk::IsAdded(const PairingOpening& _opening) const noexcept
{
  const KeyLog& log = m_parts.identity.log;
  return std::ranges::any_of(log.Members(),
                             [&](const Crypto::Hash256& _device)
                             {
                               const Encoding::AddDevice* added = log.FindDevice(_device);
                               return added != nullptr && log.IsAccepted(_device) && added->signingKeys == _opening.signingKeys &&
                                      added->unwrappingKeys == _opening.unwrappingKeys;
                             });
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
  }
}

void PairingDesk::Turn() noexcept
{
  if (m_open && m_parts.port.MonotonicNanoseconds() >= m_open->endsAtNanoseconds)
  {
    Close();
  }
}

std::uint64_t PairingDesk::NextWakeNanoseconds() const noexcept
{
  return m_open ? m_open->endsAtNanoseconds : Platform::WAIT_FOREVER;
}

} // namespace Neuron::BrokerCore
