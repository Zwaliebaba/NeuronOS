// Crypto/Signature.cpp
#include "pch.h"
#include "Crypto/Signature.h"
#include "Crypto/Ed25519.h"

namespace Neuron::Crypto
{

namespace
{

bool IsKnown(SignatureAlgorithm _algorithm) noexcept
{
  return _algorithm == SignatureAlgorithm::Ed25519;
}

} // namespace

SignatureFault VerifySignature(const PublicKeyView& _publicKey, const Hash256& _hash, const SignatureView& _signature) noexcept
{
  if (!IsKnown(_publicKey.algorithm) || !IsKnown(_signature.algorithm))
  {
    return SignatureFault::UnsupportedAlgorithm;
  }
  if (_publicKey.algorithm != _signature.algorithm || _publicKey.bytes.size() != ED25519_PUBLIC_KEY_BYTES ||
      _signature.bytes.size() != ED25519_SIGNATURE_BYTES)
  {
    return SignatureFault::Refused;
  }
  const bool isGenuine =
    VerifyEd25519(_publicKey.bytes.first<ED25519_PUBLIC_KEY_BYTES>(), _hash, _signature.bytes.first<ED25519_SIGNATURE_BYTES>());
  return isGenuine ? SignatureFault::None : SignatureFault::Refused;
}

} // namespace Neuron::Crypto
