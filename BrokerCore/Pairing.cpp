// BrokerCore/Pairing.cpp
#include "pch.h"
#include "BrokerCore/Pairing.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <utility>

namespace Neuron::BrokerCore
{

std::optional<Crypto::Hash256> PairingCommitmentOf(const PairingOpening& _opening) noexcept
{
  const auto signing = Encoding::NameOf(_opening.signingKeys);
  const auto unwrapping = Encoding::NameOf(_opening.unwrappingKeys);
  if (!signing || !unwrapping)
  {
    return std::nullopt;
  }
  // Three parts of a fixed length each, so no two openings give the same bytes.
  std::array<std::uint8_t, 2 * Crypto::HASH256_BYTES + PAIRING_NONCE_BYTES> bytes{};
  auto next = std::ranges::copy(*signing, bytes.begin()).out;
  next = std::ranges::copy(*unwrapping, next).out;
  std::ranges::copy(_opening.joinerNonce, next);
  return Crypto::HashOf(Crypto::HashKind::PairingCommitment, bytes);
}

std::uint32_t PairingCodeOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                            const PairingNonce& _approverNonce, const PairingNonce& _joinerNonce) noexcept
{
  // Five parts of a fixed length each.
  std::array<std::uint8_t, 3 * Crypto::HASH256_BYTES + 2 * PAIRING_NONCE_BYTES> bytes{};
  auto next = std::ranges::copy(_commitment, bytes.begin()).out;
  next = std::ranges::copy(_identity, next).out;
  next = std::ranges::copy(_approverKeys, next).out;
  next = std::ranges::copy(_approverNonce, next).out;
  std::ranges::copy(_joinerNonce, next);
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::PairingCode, bytes);
  // Eight bytes of the hash, so that no code is more likely than another by more than one part in 10^13.
  return static_cast<std::uint32_t>(CoreLibrary::LoadLe64(hash.data()) % PAIRING_CODE_END);
}

std::uint32_t PairingConfirmationOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity,
                                    const Crypto::Hash256& _approverKeys, const PairingNonce& _approverNonce,
                                    const PairingNonce& _joinerNonce) noexcept
{
  // The same five parts under a kind of its own, so the one number says nothing about the other.
  std::array<std::uint8_t, 3 * Crypto::HASH256_BYTES + 2 * PAIRING_NONCE_BYTES> bytes{};
  auto next = std::ranges::copy(_commitment, bytes.begin()).out;
  next = std::ranges::copy(_identity, next).out;
  next = std::ranges::copy(_approverKeys, next).out;
  next = std::ranges::copy(_approverNonce, next).out;
  std::ranges::copy(_joinerNonce, next);
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::PairingConfirmation, bytes);
  return static_cast<std::uint32_t>(CoreLibrary::LoadLe64(hash.data()) % PAIRING_CODE_END);
}

// ── The joining device ──

PairingJoiner::PairingJoiner(PairingOpening _opening) noexcept
  : m_opening(std::move(_opening)),
    m_commitment(PairingCommitmentOf(m_opening))
{
}

bool PairingJoiner::IsValid() const noexcept
{
  return m_commitment.has_value();
}

const Crypto::Hash256& PairingJoiner::Commitment() const noexcept
{
  static constexpr Crypto::Hash256 NONE{};
  return m_commitment ? *m_commitment : NONE;
}

const PairingOpening* PairingJoiner::TakeChallenge(const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                                                   const PairingNonce& _approverNonce) noexcept
{
  if (!m_commitment || m_approverNonce)
  {
    return nullptr;
  }
  m_identity = _identity;
  m_approverKeys = _approverKeys;
  m_approverNonce = _approverNonce;
  return &m_opening;
}

const PairingOpening* PairingJoiner::Opening() const noexcept
{
  return m_approverNonce ? &m_opening : nullptr;
}

std::optional<std::uint32_t> PairingJoiner::Code() const noexcept
{
  if (!m_commitment || !m_approverNonce || !m_identity)
  {
    return std::nullopt;
  }
  return PairingCodeOf(*m_commitment, *m_identity, m_approverKeys, *m_approverNonce, m_opening.joinerNonce);
}

std::optional<Crypto::Hash256> PairingJoiner::Identity() const noexcept
{
  return m_identity;
}

PairingStep PairingJoiner::TypeConfirmation(std::uint32_t _confirmation) noexcept
{
  if (!m_commitment || !m_approverNonce || !m_identity || m_attemptsLeft == 0)
  {
    return PairingStep::Ended;
  }
  if (_confirmation == PairingConfirmationOf(*m_commitment, *m_identity, m_approverKeys, *m_approverNonce, m_opening.joinerNonce))
  {
    m_isConfirmed = true;
    return PairingStep::Matches;
  }
  --m_attemptsLeft;
  return m_attemptsLeft == 0 ? PairingStep::Ended : PairingStep::Mismatch;
}

bool PairingJoiner::IsConfirmed() const noexcept
{
  return m_isConfirmed;
}

// ── The approving device ──

PairingApprover::PairingApprover(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                                 const PairingNonce& _approverNonce, std::uint64_t _endsAtNanoseconds) noexcept
  : m_commitment(_commitment),
    m_identity(_identity),
    m_approverKeys(_approverKeys),
    m_approverNonce(_approverNonce),
    m_endsAtNanoseconds(_endsAtNanoseconds)
{
}

const PairingNonce& PairingApprover::Challenge() const noexcept
{
  return m_approverNonce;
}

const Crypto::Hash256& PairingApprover::Commitment() const noexcept
{
  return m_commitment;
}

bool PairingApprover::TakeOpening(PairingOpening _opening) noexcept
{
  if (m_isEnded || m_opening)
  {
    return false;
  }
  if (PairingCommitmentOf(_opening) != m_commitment)
  {
    // Whoever sent the commitment did not hold this, or changed its mind after seeing the challenge.
    m_isEnded = true;
    return false;
  }
  m_opening = std::move(_opening);
  return true;
}

PairingStep PairingApprover::TypeCode(std::uint32_t _code, std::uint64_t _nowNanoseconds) noexcept
{
  if (IsOver(_nowNanoseconds))
  {
    m_isEnded = true;
    return PairingStep::Ended;
  }
  if (!m_opening)
  {
    // The joining device shows its code before its opening has arrived here. A person who types fast has typed nothing
    // wrong, and nothing can be compared: the pairing goes on, and no attempt is used.
    return PairingStep::Waiting;
  }
  if (_code == PairingCodeOf(m_commitment, m_identity, m_approverKeys, m_approverNonce, m_opening->joinerNonce))
  {
    m_hasMatched = true;
    return PairingStep::Matches;
  }
  --m_attemptsLeft;
  m_isEnded = m_attemptsLeft == 0;
  return m_isEnded ? PairingStep::Ended : PairingStep::Mismatch;
}

const PairingOpening* PairingApprover::Admitted(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_hasMatched && m_opening && !IsOver(_nowNanoseconds) ? &*m_opening : nullptr;
}

const PairingOpening* PairingApprover::Opening() const noexcept
{
  return m_opening ? &*m_opening : nullptr;
}

bool PairingApprover::IsOver(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_isEnded || _nowNanoseconds >= m_endsAtNanoseconds;
}

std::optional<std::uint32_t> PairingApprover::Confirmation(std::uint64_t _nowNanoseconds) const noexcept
{
  const PairingOpening* admitted = Admitted(_nowNanoseconds);
  if (admitted == nullptr)
  {
    return std::nullopt;
  }
  return PairingConfirmationOf(m_commitment, m_identity, m_approverKeys, m_approverNonce, admitted->joinerNonce);
}

} // namespace Neuron::BrokerCore
