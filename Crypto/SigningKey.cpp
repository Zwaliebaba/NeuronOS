// Crypto/SigningKey.cpp
#include "pch.h"
#include "Crypto/SigningKey.h"
#include "Crypto/Ed25519.h"
#include "Crypto/SecureWipe.h"

namespace Neuron::Crypto
{

SigningKey::SigningKey(std::span<const std::uint8_t, ED25519_SEED_BYTES> _seed) noexcept
{
  ExpandEd25519(_seed, m_secret);
}

SigningKey::~SigningKey()
{
  SecureWipeObject(m_secret);
}

SignatureAlgorithm SigningKey::Algorithm() const noexcept
{
  return SignatureAlgorithm::Ed25519;
}

PublicKeyView SigningKey::PublicKey() const noexcept
{
  return {.algorithm = Algorithm(), .bytes = m_secret.publicKey};
}

std::size_t SigningKey::SignatureBytes() const noexcept
{
  return ED25519_SIGNATURE_BYTES;
}

bool SigningKey::Sign(const Hash256& _hash, std::span<std::uint8_t> _outSignature) const noexcept
{
  if (_outSignature.size() != ED25519_SIGNATURE_BYTES)
  {
    return false;
  }
  SignEd25519(m_secret, _hash, _outSignature.first<ED25519_SIGNATURE_BYTES>());
  return true;
}

} // namespace Neuron::Crypto
