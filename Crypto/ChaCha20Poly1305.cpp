// Crypto/ChaCha20Poly1305.cpp
//
// Written from RFC 8439 sections 2.6 and 2.8.
#include "pch.h"
#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/ChaCha20.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/Poly1305.h"
#include "Crypto/SecureWipe.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <array>

namespace Neuron::Crypto
{

namespace
{

// Section 2.6: the key of the authenticator is the start of key stream block 0. The text starts at block 1.
constexpr std::uint32_t FIRST_TEXT_BLOCK = 1;

// Zeros up to the next multiple of sixteen bytes.
std::span<const std::uint8_t> PaddingFor(std::size_t _byteCount) noexcept
{
  static constexpr std::array<std::uint8_t, 16> ZEROS{};
  return std::span(ZEROS).first((ZEROS.size() - _byteCount % ZEROS.size()) % ZEROS.size());
}

// Section 2.8: the tag covers the associated data and the ciphertext, each filled up with zeros, and both sizes.
void ComputeTag(std::span<const std::uint8_t, AEAD_KEY_BYTES> _key, std::span<const std::uint8_t, AEAD_NONCE_BYTES> _nonce,
                std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _ciphertext,
                std::array<std::uint8_t, AEAD_TAG_BYTES>& _outTag) noexcept
{
  static constexpr std::array<std::uint8_t, POLY1305_KEY_BYTES> ZEROS{};
  std::array<std::uint8_t, POLY1305_KEY_BYTES> oneTimeKey{};
  // One block from block 0 always fits, so it can't refuse.
  static_cast<void>(ChaCha20Xor(_key, _nonce, 0, ZEROS, oneTimeKey));

  std::array<std::uint8_t, 16> sizes{};
  CoreLibrary::StoreLe64(sizes.data(), _associated.size());
  CoreLibrary::StoreLe64(sizes.data() + 8, _ciphertext.size());

  Poly1305 authenticator(oneTimeKey);
  authenticator.Add(_associated);
  authenticator.Add(PaddingFor(_associated.size()));
  authenticator.Add(_ciphertext);
  authenticator.Add(PaddingFor(_ciphertext.size()));
  authenticator.Add(sizes);
  authenticator.Finish(_outTag);
  SecureWipeObject(oneTimeKey);
}

} // namespace

bool AeadSeal(std::span<const std::uint8_t, AEAD_KEY_BYTES> _key, std::span<const std::uint8_t, AEAD_NONCE_BYTES> _nonce,
              std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _plaintext,
              std::span<std::uint8_t> _outSealed) noexcept
{
  if (_outSealed.size() < AEAD_TAG_BYTES || _outSealed.size() - AEAD_TAG_BYTES != _plaintext.size())
  {
    return false;
  }
  const std::span<std::uint8_t> ciphertext = _outSealed.first(_plaintext.size());
  if (!ChaCha20Xor(_key, _nonce, FIRST_TEXT_BLOCK, _plaintext, ciphertext))
  {
    return false;
  }
  std::array<std::uint8_t, AEAD_TAG_BYTES> tag{};
  ComputeTag(_key, _nonce, _associated, ciphertext, tag);
  std::ranges::copy(tag, _outSealed.last<AEAD_TAG_BYTES>().begin());
  return true;
}

bool AeadOpen(std::span<const std::uint8_t, AEAD_KEY_BYTES> _key, std::span<const std::uint8_t, AEAD_NONCE_BYTES> _nonce,
              std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _sealed,
              std::span<std::uint8_t> _outPlaintext) noexcept
{
  SecureWipe(_outPlaintext.data(), _outPlaintext.size());
  if (_sealed.size() < AEAD_TAG_BYTES || _sealed.size() - AEAD_TAG_BYTES != _outPlaintext.size())
  {
    return false;
  }
  // Nothing is decrypted before the tag is known to be right.
  const std::span<const std::uint8_t> ciphertext = _sealed.first(_outPlaintext.size());
  std::array<std::uint8_t, AEAD_TAG_BYTES> tag{};
  ComputeTag(_key, _nonce, _associated, ciphertext, tag);
  const bool isAuthentic = ConstantTimeEqual(tag, _sealed.last<AEAD_TAG_BYTES>());
  SecureWipeObject(tag);
  return isAuthentic && ChaCha20Xor(_key, _nonce, FIRST_TEXT_BLOCK, ciphertext, _outPlaintext);
}

} // namespace Neuron::Crypto
