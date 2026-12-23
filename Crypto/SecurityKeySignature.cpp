// Crypto/SecurityKeySignature.cpp
//
// The names of the flags and of the client data's members are those of Web Authentication, "Authenticator Data" and
// "Client Data Used in WebAuthn Signatures". Everything here is public, and the time taken may say which check failed.
#include "pch.h"
#include "Crypto/SecurityKeySignature.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/EcdsaP256.h"
#include "Crypto/Sha256.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace Neuron::Crypto
{

namespace
{

static_assert(SECURITY_KEY_PUBLIC_KEY_BYTES == ECDSA_P256_PUBLIC_KEY_BYTES + HASH256_BYTES);

constexpr std::size_t SIZE_BYTES = 4;
constexpr std::size_t FLAGS_OFFSET = 32;

constexpr std::uint8_t FLAG_USER_PRESENT = 0x01;
constexpr std::uint8_t FLAG_USER_VERIFIED = 0x04;
constexpr std::uint8_t FLAG_BACKUP_ELIGIBLE = 0x08;
constexpr std::uint8_t FLAG_BACKUP_STATE = 0x10;
constexpr std::uint8_t FLAG_ATTESTED_CREDENTIAL = 0x40;
constexpr std::uint8_t FLAG_EXTENSIONS = 0x80;

// How every client data begins that asks an existing key for a signature. The order and the spelling are fixed by
// WebAuthn's serialization, so that a verifier needs no reader of JSON.
constexpr std::string_view CLIENT_DATA_START = R"({"type":"webauthn.get","challenge":")";
// 32 bytes in base64url, without padding.
constexpr std::size_t CHALLENGE_CHARACTERS = 43;
constexpr std::size_t CLIENT_DATA_PREFIX_BYTES = CLIENT_DATA_START.size() + CHALLENGE_CHARACTERS + 1;

bool IsSet(std::uint8_t _flags, std::uint8_t _flag) noexcept
{
  return (_flags & _flag) != 0;
}

bool IsAuthenticatorData(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() < AUTHENTICATOR_DATA_BYTES_MIN || _bytes.size() > AUTHENTICATOR_DATA_BYTES_MAX)
  {
    return false;
  }
  const std::uint8_t flags = _bytes[FLAGS_OFFSET];
  // A new key's data comes only with its making, and a key that can't be copied has no copy.
  if (IsSet(flags, FLAG_ATTESTED_CREDENTIAL) || (IsSet(flags, FLAG_BACKUP_STATE) && !IsSet(flags, FLAG_BACKUP_ELIGIBLE)))
  {
    return false;
  }
  // What an extension says is signed like the rest, and is not read.
  return IsSet(flags, FLAG_EXTENSIONS) == (_bytes.size() > AUTHENTICATOR_DATA_BYTES_MIN);
}

bool IsWellFormed(const SecurityKeySignatureParts& _parts) noexcept
{
  return _parts.ecdsa.size() == ECDSA_P256_SIGNATURE_BYTES && IsAuthenticatorData(_parts.authenticatorData) && !_parts.clientData.empty() &&
         _parts.clientData.size() <= CLIENT_DATA_BYTES_MAX;
}

// The client data of a question about `_hash`, up to and with the quote that ends the challenge.
std::array<std::uint8_t, CLIENT_DATA_PREFIX_BYTES> ClientDataPrefix(const Hash256& _hash) noexcept
{
  constexpr std::string_view BASE64URL = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::array<std::uint8_t, CLIENT_DATA_PREFIX_BYTES> prefix{};
  std::size_t end = 0;
  for (const char character : CLIENT_DATA_START)
  {
    prefix[end++] = static_cast<std::uint8_t>(character);
  }
  std::uint32_t pending = 0;
  std::uint32_t pendingBits = 0;
  for (const std::uint8_t byte : _hash)
  {
    pending = ((pending << 8u) | byte) & 0xFFFFu;
    pendingBits += 8;
    while (pendingBits >= 6)
    {
      pendingBits -= 6;
      prefix[end++] = static_cast<std::uint8_t>(BASE64URL[(pending >> pendingBits) & 0x3Fu]);
    }
  }
  // 256 bits are 42 characters and four bits, which the last character holds above two zeros.
  prefix[end++] = static_cast<std::uint8_t>(BASE64URL[(pending << (6 - pendingBits)) & 0x3Fu]);
  prefix[end] = static_cast<std::uint8_t>('"');
  return prefix;
}

std::array<std::uint8_t, SHA256_HASH_BYTES> SignedDigest(const SecurityKeySignatureParts& _parts) noexcept
{
  std::array<std::uint8_t, SHA256_HASH_BYTES> digest{};
  Sha256 sha;
  sha.Update(_parts.clientData);
  sha.Finish(digest);
  sha.Update(_parts.authenticatorData);
  sha.Update(digest);
  sha.Finish(digest);
  return digest;
}

bool IsGenuine(std::span<const std::uint8_t> _publicKey, const Hash256& _hash, const SecurityKeySignatureParts& _parts) noexcept
{
  if (_publicKey.size() != SECURITY_KEY_PUBLIC_KEY_BYTES)
  {
    return false;
  }
  const std::array<std::uint8_t, CLIENT_DATA_PREFIX_BYTES> prefix = ClientDataPrefix(_hash);
  return ConstantTimeEqual(_parts.authenticatorData.first(HASH256_BYTES), _publicKey.last(HASH256_BYTES)) &&
         ConstantTimeEqual(_parts.clientData.first(std::min(prefix.size(), _parts.clientData.size())), prefix) &&
         VerifyEcdsaP256(_publicKey.first<ECDSA_P256_PUBLIC_KEY_BYTES>(), SignedDigest(_parts),
                         _parts.ecdsa.first<ECDSA_P256_SIGNATURE_BYTES>());
}

} // namespace

std::optional<SecurityKeySignatureParts> ReadSecurityKeySignature(std::span<const std::uint8_t> _signature) noexcept
{
  constexpr std::size_t HEAD_BYTES = ECDSA_P256_SIGNATURE_BYTES + SIZE_BYTES;
  if (_signature.size() < HEAD_BYTES)
  {
    return std::nullopt;
  }
  std::uint32_t authenticatorDataBytes = 0;
  for (std::size_t index = SIZE_BYTES; index-- > 0;)
  {
    authenticatorDataBytes = (authenticatorDataBytes << 8u) | _signature[ECDSA_P256_SIGNATURE_BYTES + index];
  }
  const std::span<const std::uint8_t> rest = _signature.subspan(HEAD_BYTES);
  if (authenticatorDataBytes > rest.size())
  {
    return std::nullopt;
  }
  const SecurityKeySignatureParts parts{.ecdsa = _signature.first(ECDSA_P256_SIGNATURE_BYTES),
                                        .authenticatorData = rest.first(authenticatorDataBytes),
                                        .clientData = rest.subspan(authenticatorDataBytes)};
  return IsWellFormed(parts) ? std::optional(parts) : std::nullopt;
}

std::optional<std::vector<std::uint8_t>> WriteSecurityKeySignature(const SecurityKeySignatureParts& _parts)
{
  if (!IsWellFormed(_parts))
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> signature(_parts.ecdsa.begin(), _parts.ecdsa.end());
  for (std::size_t index = 0; index < SIZE_BYTES; ++index)
  {
    signature.push_back(static_cast<std::uint8_t>((_parts.authenticatorData.size() >> (8 * index)) & 0xFFu));
  }
  signature.insert(signature.end(), _parts.authenticatorData.begin(), _parts.authenticatorData.end());
  signature.insert(signature.end(), _parts.clientData.begin(), _parts.clientData.end());
  return signature;
}

SignatureFault VerifySecurityKeySignature(const PublicKeyView& _publicKey, const Hash256& _hash, const SignatureView& _signature,
                                          SecurityKeyUse& _outUse) noexcept
{
  _outUse = {};
  if (!IsKnownSignatureAlgorithm(_publicKey.algorithm) || !IsKnownSignatureAlgorithm(_signature.algorithm))
  {
    return SignatureFault::UnsupportedAlgorithm;
  }
  if (_publicKey.algorithm != SignatureAlgorithm::SecurityKeyP256 || _signature.algorithm != SignatureAlgorithm::SecurityKeyP256)
  {
    return SignatureFault::Refused;
  }
  const std::optional<SecurityKeySignatureParts> parts = ReadSecurityKeySignature(_signature.bytes);
  if (!parts || !IsGenuine(_publicKey.bytes, _hash, *parts))
  {
    return SignatureFault::Refused;
  }
  const std::uint8_t flags = parts->authenticatorData[FLAGS_OFFSET];
  _outUse = {.isTouched = IsSet(flags, FLAG_USER_PRESENT),
             .isUserVerified = IsSet(flags, FLAG_USER_VERIFIED),
             .isCopyable = IsSet(flags, FLAG_BACKUP_ELIGIBLE)};
  return SignatureFault::None;
}

} // namespace Neuron::Crypto
