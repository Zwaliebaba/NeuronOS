// Crypto/XWing.cpp
//
// Written from draft-connolly-cfrg-xwing-kem-11 section 5. The suffixes M and X are the draft's, for the two halves.
#include "pch.h"
#include "Crypto/XWing.h"
#include "Crypto/Keccak.h"

#include <algorithm>

namespace Neuron::Crypto
{

namespace
{

// Section 5.3: the bytes of "\./" and "/^\".
constexpr std::array<std::uint8_t, 6> LABEL{0x5C, 0x2E, 0x2F, 0x2F, 0x5E, 0x5C};

// Section 5.3. ML-KEM's ciphertext is not in it, which is safe for ML-KEM-768 and not for any scheme in its place.
void Combine(const SecretBytes<MLKEM768_SHARED_BYTES>& _sharedM, const SecretBytes<X25519_KEY_BYTES>& _sharedX,
             std::span<const std::uint8_t, X25519_KEY_BYTES> _ciphertextX, std::span<const std::uint8_t, X25519_KEY_BYTES> _publicKeyX,
             std::span<std::uint8_t, XWING_SHARED_BYTES> _outShared) noexcept
{
  Keccak hash(KeccakFunction::Sha3With256Bits);
  hash.Add(_sharedM.View());
  hash.Add(_sharedX.View());
  hash.Add(_ciphertextX);
  hash.Add(_publicKeyX);
  hash.Add(LABEL);
  hash.Squeeze(_outShared);
}

} // namespace

XWingPrivateKey::ExpandedSeed XWingPrivateKey::Expand(std::span<const std::uint8_t, XWING_SEED_BYTES> _seed) noexcept
{
  ExpandedSeed expanded;
  Keccak xof(KeccakFunction::Shake256);
  xof.Add(_seed);
  xof.Squeeze(expanded.Fill());
  return expanded;
}

XWingPrivateKey::XWingPrivateKey(std::span<const std::uint8_t, XWING_SEED_BYTES> _seed) noexcept
  : XWingPrivateKey(Expand(_seed))
{
}

XWingPrivateKey::XWingPrivateKey(const ExpandedSeed& _expanded) noexcept
  : m_mlKem(_expanded.View().first<MLKEM768_SEED_BYTES>())
{
  std::ranges::copy(_expanded.View().last<X25519_KEY_BYTES>(), m_x25519.Fill().begin());
  std::ranges::copy(m_mlKem.PublicKey(), m_publicKey.begin());
  X25519PublicKey(m_x25519.View(), std::span(m_publicKey).last<X25519_KEY_BYTES>());
}

std::span<const std::uint8_t, XWING_PUBLIC_KEY_BYTES> XWingPrivateKey::PublicKey() const noexcept
{
  return m_publicKey;
}

void XWingPrivateKey::Decapsulate(std::span<const std::uint8_t, XWING_CIPHERTEXT_BYTES> _ciphertext,
                                  std::span<std::uint8_t, XWING_SHARED_BYTES> _outShared) const noexcept
{
  const std::span<const std::uint8_t, X25519_KEY_BYTES> ciphertextX = _ciphertext.last<X25519_KEY_BYTES>();
  SecretBytes<MLKEM768_SHARED_BYTES> sharedM;
  m_mlKem.Decapsulate(_ciphertext.first<MLKEM768_CIPHERTEXT_BYTES>(), sharedM.Fill());
  SecretBytes<X25519_KEY_BYTES> sharedX;
  // The draft goes on with a secret of all zeros: ML-KEM's half still holds, and the hash covers the point sent.
  static_cast<void>(X25519(m_x25519.View(), ciphertextX, sharedX.Fill()));
  Combine(sharedM, sharedX, ciphertextX, std::span(m_publicKey).last<X25519_KEY_BYTES>(), _outShared);
}

bool XWingEncapsulate(std::span<const std::uint8_t, XWING_PUBLIC_KEY_BYTES> _publicKey,
                      std::span<const std::uint8_t, XWING_RANDOM_BYTES> _random,
                      std::span<std::uint8_t, XWING_CIPHERTEXT_BYTES> _outCiphertext,
                      std::span<std::uint8_t, XWING_SHARED_BYTES> _outShared) noexcept
{
  SecretBytes<MLKEM768_SHARED_BYTES> sharedM;
  if (!MlKem768Encapsulate(_publicKey.first<MLKEM768_PUBLIC_KEY_BYTES>(), _random.first<MLKEM768_RANDOM_BYTES>(),
                           _outCiphertext.first<MLKEM768_CIPHERTEXT_BYTES>(), sharedM.Fill()))
  {
    return false;
  }
  const std::span<const std::uint8_t, X25519_KEY_BYTES> ephemeralX = _random.last<X25519_KEY_BYTES>();
  const std::span<const std::uint8_t, X25519_KEY_BYTES> publicKeyX = _publicKey.last<X25519_KEY_BYTES>();
  const std::span<std::uint8_t, X25519_KEY_BYTES> ciphertextX = _outCiphertext.last<X25519_KEY_BYTES>();
  X25519PublicKey(ephemeralX, ciphertextX);
  SecretBytes<X25519_KEY_BYTES> sharedX;
  static_cast<void>(X25519(ephemeralX, publicKeyX, sharedX.Fill()));
  Combine(sharedM, sharedX, ciphertextX, publicKeyX, _outShared);
  return true;
}

} // namespace Neuron::Crypto
