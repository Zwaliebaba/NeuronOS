// Crypto/Signature.cpp
#include "pch.h"
#include "Crypto/Signature.h"
#include "Crypto/EcdsaP256.h"
#include "Crypto/Ed25519.h"
#include "Crypto/SlhDsa.h"

#include <algorithm>

namespace Neuron::Crypto
{

namespace
{

bool IsKnown(SignatureAlgorithm _algorithm) noexcept
{
  return _algorithm == SignatureAlgorithm::Ed25519 || _algorithm == SignatureAlgorithm::SlhDsaSha2Small128 ||
         _algorithm == SignatureAlgorithm::EcdsaP256;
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

bool IsGenuineEcdsaP256(std::span<const std::uint8_t> _publicKey, const Hash256& _hash, std::span<const std::uint8_t> _signature) noexcept
{
  return _publicKey.size() == ECDSA_P256_PUBLIC_KEY_BYTES && _signature.size() == ECDSA_P256_SIGNATURE_BYTES &&
         VerifyEcdsaP256(_publicKey.first<ECDSA_P256_PUBLIC_KEY_BYTES>(), _hash, _signature.first<ECDSA_P256_SIGNATURE_BYTES>());
}

bool IsGenuine(SignatureAlgorithm _algorithm, std::span<const std::uint8_t> _publicKey, const Hash256& _hash,
               std::span<const std::uint8_t> _signature) noexcept
{
  switch (_algorithm)
  {
  case SignatureAlgorithm::Ed25519:
    return IsGenuineEd25519(_publicKey, _hash, _signature);
  case SignatureAlgorithm::SlhDsaSha2Small128:
    return IsGenuineSlhDsa(_publicKey, _hash, _signature);
  case SignatureAlgorithm::EcdsaP256:
    return IsGenuineEcdsaP256(_publicKey, _hash, _signature);
  }
  return false;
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
  return IsGenuine(_publicKey.algorithm, _publicKey.bytes, _hash, _signature.bytes) ? SignatureFault::None : SignatureFault::Refused;
}

} // namespace Neuron::Crypto
