// Crypto/Signature.cpp
#include "pch.h"
#include "Crypto/Signature.h"
#include "Crypto/Ed25519.h"
#include "Crypto/SlhDsa.h"

#include <algorithm>

namespace Neuron::Crypto
{

namespace
{

bool IsKnown(SignatureAlgorithm _algorithm) noexcept
{
  return _algorithm == SignatureAlgorithm::Ed25519 || _algorithm == SignatureAlgorithm::SlhDsaSha2Small128;
}

bool IsGenuineEd25519(std::span<const std::uint8_t> _publicKey, const Hash256& _hash, std::span<const std::uint8_t> _signature) noexcept
{
  return _publicKey.size() == ED25519_PUBLIC_KEY_BYTES && _signature.size() == ED25519_SIGNATURE_BYTES &&
         VerifyEd25519(_publicKey.first<ED25519_PUBLIC_KEY_BYTES>(), _hash, _signature.first<ED25519_SIGNATURE_BYTES>());
}

bool IsGenuineSlhDsa(std::span<const std::uint8_t> _publicKey, const Hash256& _hash, std::span<const std::uint8_t> _signature) noexcept
{
  return _publicKey.size() == SLHDSA_PUBLIC_KEY_BYTES && _signature.size() == SLHDSA_SIGNATURE_BYTES &&
         VerifySlhDsa(_publicKey.first<SLHDSA_PUBLIC_KEY_BYTES>(), _hash, {}, _signature.first<SLHDSA_SIGNATURE_BYTES>());
}

} // namespace

SignatureFault VerifySignature(const PublicKeyView& _publicKey, const Hash256& _hash, const SignatureView& _signature) noexcept
{
  if (!IsKnown(_publicKey.algorithm) || !IsKnown(_signature.algorithm))
  {
    return SignatureFault::UnsupportedAlgorithm;
  }
  if (_publicKey.algorithm != _signature.algorithm)
  {
    return SignatureFault::Refused;
  }
  const bool isGenuine = (_publicKey.algorithm == SignatureAlgorithm::Ed25519) ? IsGenuineEd25519(_publicKey.bytes, _hash, _signature.bytes)
                                                                               : IsGenuineSlhDsa(_publicKey.bytes, _hash, _signature.bytes);
  return isGenuine ? SignatureFault::None : SignatureFault::Refused;
}

} // namespace Neuron::Crypto
