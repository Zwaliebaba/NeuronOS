// BrokerCore/Pairing.cpp
#include "pch.h"
#include "BrokerCore/Pairing.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <utility>

namespace Neuron::BrokerCore
{

namespace
{

/// What a machine that joins commits to besides its random bytes: two parts of a fixed length.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> CommittedOf(const PairingOpening& _opening) noexcept
{
  const auto signing = Encoding::NameOf(_opening.signingKeys);
  const auto unwrapping = Encoding::NameOf(_opening.unwrappingKeys);
  if (!signing || !unwrapping)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes(signing->begin(), signing->end());
  bytes.insert(bytes.end(), unwrapping->begin(), unwrapping->end());
  return bytes;
}

/// What the approving device adds: its identity and the name of the keys it showed for its session.
[[nodiscard]] std::vector<std::uint8_t> BoundOf(const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys) noexcept
{
  std::vector<std::uint8_t> bytes(_identity.begin(), _identity.end());
  bytes.insert(bytes.end(), _approverKeys.begin(), _approverKeys.end());
  return bytes;
}

} // namespace

// ── The exchange ──

Crypto::Hash256 ExchangeCommitmentOf(Crypto::HashKind _kind, std::span<const std::uint8_t> _committed,
                                     const PairingNonce& _askerNonce) noexcept
{
  std::vector<std::uint8_t> bytes(_committed.begin(), _committed.end());
  bytes.insert(bytes.end(), _askerNonce.begin(), _askerNonce.end());
  return Crypto::HashOf(_kind, bytes);
}

std::uint32_t ExchangeNumberOf(Crypto::HashKind _kind, const Crypto::Hash256& _commitment, std::span<const std::uint8_t> _bound,
                               const PairingNonce& _approverNonce, const PairingNonce& _askerNonce) noexcept
{
  std::vector<std::uint8_t> bytes(_commitment.begin(), _commitment.end());
  bytes.insert(bytes.end(), _bound.begin(), _bound.end());
  bytes.insert(bytes.end(), _approverNonce.begin(), _approverNonce.end());
  bytes.insert(bytes.end(), _askerNonce.begin(), _askerNonce.end());
  const Crypto::Hash256 hash = Crypto::HashOf(_kind, bytes);
  // Eight bytes of the hash, so that no number is more likely than another by more than one part in 10^13.
  return static_cast<std::uint32_t>(CoreLibrary::LoadLe64(hash.data()) % PAIRING_CODE_END);
}

ExchangeAsker::ExchangeAsker(const ExchangeKinds& _kinds, std::vector<std::uint8_t> _committed, const PairingNonce& _nonce) noexcept
  : m_kinds(_kinds),
    m_committed(std::move(_committed)),
    m_nonce(_nonce),
    m_commitment(ExchangeCommitmentOf(_kinds.commitment, m_committed, _nonce))
{
}

const Crypto::Hash256& ExchangeAsker::Commitment() const noexcept
{
  return m_commitment;
}

bool ExchangeAsker::TakeChallenge(std::vector<std::uint8_t> _bound, const PairingNonce& _approverNonce) noexcept
{
  if (m_approverNonce)
  {
    return false;
  }
  m_bound = std::move(_bound);
  m_approverNonce = _approverNonce;
  return true;
}

bool ExchangeAsker::IsAnswered() const noexcept
{
  return m_approverNonce.has_value();
}

std::optional<std::uint32_t> ExchangeAsker::Code() const noexcept
{
  if (!m_approverNonce)
  {
    return std::nullopt;
  }
  return ExchangeNumberOf(m_kinds.code, m_commitment, m_bound, *m_approverNonce, m_nonce);
}

PairingStep ExchangeAsker::TypeConfirmation(std::uint32_t _confirmation) noexcept
{
  if (!m_approverNonce || m_attemptsLeft == 0)
  {
    return PairingStep::Ended;
  }
  if (_confirmation == ExchangeNumberOf(m_kinds.confirmation, m_commitment, m_bound, *m_approverNonce, m_nonce))
  {
    m_isConfirmed = true;
    return PairingStep::Matches;
  }
  --m_attemptsLeft;
  return m_attemptsLeft == 0 ? PairingStep::Ended : PairingStep::Mismatch;
}

bool ExchangeAsker::IsConfirmed() const noexcept
{
  return m_isConfirmed;
}

ExchangeApprover::ExchangeApprover(const ExchangeKinds& _kinds, const Crypto::Hash256& _commitment, std::vector<std::uint8_t> _bound,
                                   const PairingNonce& _approverNonce, std::uint64_t _endsAtNanoseconds) noexcept
  : m_kinds(_kinds),
    m_commitment(_commitment),
    m_bound(std::move(_bound)),
    m_approverNonce(_approverNonce),
    m_endsAtNanoseconds(_endsAtNanoseconds)
{
}

const PairingNonce& ExchangeApprover::Challenge() const noexcept
{
  return m_approverNonce;
}

const Crypto::Hash256& ExchangeApprover::Commitment() const noexcept
{
  return m_commitment;
}

bool ExchangeApprover::TakeOpening(std::span<const std::uint8_t> _committed, const PairingNonce& _askerNonce) noexcept
{
  if (m_isEnded || m_askerNonce)
  {
    return false;
  }
  if (ExchangeCommitmentOf(m_kinds.commitment, _committed, _askerNonce) != m_commitment)
  {
    // Whoever sent the commitment did not hold this, or changed its mind after seeing the challenge.
    m_isEnded = true;
    return false;
  }
  m_askerNonce = _askerNonce;
  return true;
}

bool ExchangeApprover::IsOpened() const noexcept
{
  return m_askerNonce.has_value();
}

void ExchangeApprover::End() noexcept
{
  m_isEnded = true;
}

PairingStep ExchangeApprover::TypeCode(std::uint32_t _code, std::uint64_t _nowNanoseconds) noexcept
{
  if (IsOver(_nowNanoseconds))
  {
    m_isEnded = true;
    return PairingStep::Ended;
  }
  if (!m_askerNonce)
  {
    // The asking side shows its code before its opening has arrived here. A person who types fast has typed nothing
    // wrong, and nothing can be compared: the exchange goes on, and no attempt is used.
    return PairingStep::Waiting;
  }
  if (_code == ExchangeNumberOf(m_kinds.code, m_commitment, m_bound, m_approverNonce, *m_askerNonce))
  {
    m_hasMatched = true;
    return PairingStep::Matches;
  }
  --m_attemptsLeft;
  m_isEnded = m_attemptsLeft == 0;
  return m_isEnded ? PairingStep::Ended : PairingStep::Mismatch;
}

bool ExchangeApprover::HasMatched(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_hasMatched && m_askerNonce && !IsOver(_nowNanoseconds);
}

bool ExchangeApprover::IsOver(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_isEnded || _nowNanoseconds >= m_endsAtNanoseconds;
}

std::optional<std::uint32_t> ExchangeApprover::Confirmation(std::uint64_t _nowNanoseconds) const noexcept
{
  if (!HasMatched(_nowNanoseconds) || !m_askerNonce)
  {
    return std::nullopt;
  }
  return ExchangeNumberOf(m_kinds.confirmation, m_commitment, m_bound, m_approverNonce, *m_askerNonce);
}

std::optional<std::uint32_t> DrawPairingNumber(Platform::Port& _port) noexcept
{
  // What falls in the uneven rest of 2^32 is drawn again.
  constexpr std::uint32_t EVEN_END = UINT32_MAX - UINT32_MAX % EXCHANGE_NUMBER_END;
  std::array<std::uint8_t, 4> drawn{};
  for (int attempt = 0; attempt < 64; ++attempt)
  {
    if (!_port.FillRandom(drawn))
    {
      return std::nullopt;
    }
    if (const std::uint32_t number = CoreLibrary::LoadLe32(drawn.data()); number < EVEN_END)
    {
      return number % EXCHANGE_NUMBER_END;
    }
  }
  return std::nullopt;
}

// ── A machine joins: the same exchange, with keys for its bytes ──

std::optional<Crypto::Hash256> PairingCommitmentOf(const PairingOpening& _opening) noexcept
{
  const auto committed = CommittedOf(_opening);
  return committed ? std::optional(ExchangeCommitmentOf(JOINING_KINDS.commitment, *committed, _opening.joinerNonce)) : std::nullopt;
}

std::uint32_t PairingCodeOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                            const PairingNonce& _approverNonce, const PairingNonce& _joinerNonce) noexcept
{
  return ExchangeNumberOf(JOINING_KINDS.code, _commitment, BoundOf(_identity, _approverKeys), _approverNonce, _joinerNonce);
}

std::uint32_t PairingConfirmationOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity,
                                    const Crypto::Hash256& _approverKeys, const PairingNonce& _approverNonce,
                                    const PairingNonce& _joinerNonce) noexcept
{
  return ExchangeNumberOf(JOINING_KINDS.confirmation, _commitment, BoundOf(_identity, _approverKeys), _approverNonce, _joinerNonce);
}

Encoding::PlaceName PairingPlaceOf(std::uint32_t _number) noexcept
{
  std::array<std::uint8_t, sizeof(std::uint32_t)> bytes{};
  CoreLibrary::StoreLe32(bytes.data(), _number);
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::PairingPlace, bytes);
  Encoding::PlaceName place{};
  std::copy_n(hash.begin(), place.size(), place.begin());
  return place;
}

PairingJoiner::PairingJoiner(PairingOpening _opening) noexcept
  : m_opening(std::move(_opening))
{
  if (auto committed = CommittedOf(m_opening))
  {
    m_exchange.emplace(JOINING_KINDS, std::move(*committed), m_opening.joinerNonce);
  }
}

bool PairingJoiner::IsValid() const noexcept
{
  return m_exchange.has_value();
}

const Crypto::Hash256& PairingJoiner::Commitment() const noexcept
{
  static constexpr Crypto::Hash256 NONE{};
  return m_exchange ? m_exchange->Commitment() : NONE;
}

const PairingOpening* PairingJoiner::TakeChallenge(const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                                                   const PairingNonce& _approverNonce) noexcept
{
  if (!m_exchange || !m_exchange->TakeChallenge(BoundOf(_identity, _approverKeys), _approverNonce))
  {
    return nullptr;
  }
  m_identity = _identity;
  return &m_opening;
}

const PairingOpening* PairingJoiner::Opening() const noexcept
{
  return m_exchange && m_exchange->IsAnswered() ? &m_opening : nullptr;
}

std::optional<std::uint32_t> PairingJoiner::Code() const noexcept
{
  return m_exchange ? m_exchange->Code() : std::nullopt;
}

std::optional<Crypto::Hash256> PairingJoiner::Identity() const noexcept
{
  return m_identity;
}

PairingStep PairingJoiner::TypeConfirmation(std::uint32_t _confirmation) noexcept
{
  return m_exchange ? m_exchange->TypeConfirmation(_confirmation) : PairingStep::Ended;
}

bool PairingJoiner::IsConfirmed() const noexcept
{
  return m_exchange && m_exchange->IsConfirmed();
}

PairingApprover::PairingApprover(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                                 const PairingNonce& _approverNonce, std::uint64_t _endsAtNanoseconds) noexcept
  : m_exchange(JOINING_KINDS, _commitment, BoundOf(_identity, _approverKeys), _approverNonce, _endsAtNanoseconds)
{
}

const PairingNonce& PairingApprover::Challenge() const noexcept
{
  return m_exchange.Challenge();
}

const Crypto::Hash256& PairingApprover::Commitment() const noexcept
{
  return m_exchange.Commitment();
}

bool PairingApprover::TakeOpening(PairingOpening _opening) noexcept
{
  const auto committed = CommittedOf(_opening);
  if (!committed)
  {
    m_exchange.End(); // keys that do not encode are what nobody committed to
    return false;
  }
  if (!m_exchange.TakeOpening(*committed, _opening.joinerNonce))
  {
    return false;
  }
  m_opening = std::move(_opening);
  return true;
}

PairingStep PairingApprover::TypeCode(std::uint32_t _code, std::uint64_t _nowNanoseconds) noexcept
{
  return m_exchange.TypeCode(_code, _nowNanoseconds);
}

const PairingOpening* PairingApprover::Admitted(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_opening && m_exchange.HasMatched(_nowNanoseconds) ? &*m_opening : nullptr;
}

const PairingOpening* PairingApprover::Opening() const noexcept
{
  return m_opening ? &*m_opening : nullptr;
}

bool PairingApprover::IsOver(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_exchange.IsOver(_nowNanoseconds);
}

std::optional<std::uint32_t> PairingApprover::Confirmation(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_exchange.Confirmation(_nowNanoseconds);
}

} // namespace Neuron::BrokerCore
