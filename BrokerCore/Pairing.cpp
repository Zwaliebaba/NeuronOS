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

std::uint32_t PairingCodeOf(const Crypto::Hash256& _commitment, const PairingNonce& _approverNonce,
                            const PairingNonce& _joinerNonce) noexcept
{
  std::array<std::uint8_t, Crypto::HASH256_BYTES + 2 * PAIRING_NONCE_BYTES> bytes{};
  auto next = std::ranges::copy(_commitment, bytes.begin()).out;
  next = std::ranges::copy(_approverNonce, next).out;
  std::ranges::copy(_joinerNonce, next);
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::PairingCode, bytes);
  // Eight bytes of the hash, so that no code is more likely than another by more than one part in 10^13.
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

const PairingOpening* PairingJoiner::TakeChallenge(const PairingNonce& _approverNonce) noexcept
{
  if (!m_commitment || m_approverNonce)
  {
    return nullptr;
  }
  m_approverNonce = _approverNonce;
  return &m_opening;
}

std::optional<std::uint32_t> PairingJoiner::Code() const noexcept
{
  if (!m_commitment || !m_approverNonce)
  {
    return std::nullopt;
  }
  return PairingCodeOf(*m_commitment, *m_approverNonce, m_opening.joinerNonce);
}

// ── The approving device ──

PairingApprover::PairingApprover(const Crypto::Hash256& _commitment, const PairingNonce& _approverNonce,
                                 std::uint64_t _nowNanoseconds) noexcept
  : m_commitment(_commitment),
    m_approverNonce(_approverNonce),
    m_endsAtNanoseconds(_nowNanoseconds + PAIRING_NANOSECONDS)
{
}

const PairingNonce& PairingApprover::Challenge() const noexcept
{
  return m_approverNonce;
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
  if (IsOver(_nowNanoseconds) || !m_opening)
  {
    m_isEnded = true;
    return PairingStep::Ended;
  }
  if (_code == PairingCodeOf(m_commitment, m_approverNonce, m_opening->joinerNonce))
  {
    m_hasMatched = true;
    return PairingStep::Matches;
  }
  --m_attemptsLeft;
  m_isEnded = m_attemptsLeft == 0;
  return m_isEnded ? PairingStep::Ended : PairingStep::Mismatch;
}

const PairingOpening* PairingApprover::Admitted() const noexcept
{
  return m_hasMatched && m_opening ? &*m_opening : nullptr;
}

bool PairingApprover::IsOver(std::uint64_t _nowNanoseconds) const noexcept
{
  return m_isEnded || _nowNanoseconds >= m_endsAtNanoseconds;
}

} // namespace Neuron::BrokerCore
