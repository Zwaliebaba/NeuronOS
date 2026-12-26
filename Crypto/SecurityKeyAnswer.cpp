// Crypto/SecurityKeyAnswer.cpp
//
// Authenticator data is laid out in Web Authentication, "Authenticator Data" and "Attested Credential Data". The key in it
// is a COSE_Key (RFC 9053 section 7.1.1) in CTAP 2's canonical CBOR, which leaves a P-256 key one spelling. Everything here
// is public, and the time taken may say which check failed.
#include "pch.h"
#include "Crypto/SecurityKeyAnswer.h"
#include "Crypto/AuthenticatorData.h"
#include "Crypto/EcdsaP256.h"

#include <algorithm>

namespace Neuron::Crypto
{

namespace
{

static_assert(SECURITY_KEY_ECDSA_BYTES == ECDSA_P256_SIGNATURE_BYTES);

constexpr std::size_t COORDINATE_BYTES = 32;

// Behind the 37 bytes that all authenticator data has: the maker's number for the model, which is not read, and the size of
// the ID, big-endian.
constexpr std::size_t MODEL_BYTES = 16;
constexpr std::size_t ID_SIZE_OFFSET = AUTHENTICATOR_DATA_BYTES_MIN + MODEL_BYTES;
constexpr std::size_t ID_OFFSET = ID_SIZE_OFFSET + 2;

// A map of five: kty (1) is EC2 (2), alg (3) is ES256 (-7), crv (-1) is P-256 (1), x (-2) is 32 bytes, and after them y
// (-3) is 32 bytes.
constexpr std::array<std::uint8_t, 10> COSE_BEFORE_X{0xA5, 0x01, 0x02, 0x03, 0x26, 0x20, 0x01, 0x21, 0x58, 0x20};
constexpr std::array<std::uint8_t, 3> COSE_BEFORE_Y{0x22, 0x58, 0x20};
constexpr std::size_t COSE_Y_LABEL_OFFSET = COSE_BEFORE_X.size() + COORDINATE_BYTES;
constexpr std::size_t COSE_Y_OFFSET = COSE_Y_LABEL_OFFSET + COSE_BEFORE_Y.size();
constexpr std::size_t COSE_KEY_BYTES = COSE_Y_OFFSET + COORDINATE_BYTES;

// The extensions of a credential that is asked for with credProtect alone: a map of one, with that name of 11 letters, and
// level 2 (CTAP 2.1 section 12.1).
constexpr std::array<std::uint8_t, 14> PROTECTED_BY_PIN{0xA1, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', 0x02};

// The extensions of a credential that is asked for with credProtect and hmac-secret: a map of two in CTAP's order, which
// is by the bytes of the names where they are as long as each other. Level 3, and that the key gives secrets (CTAP 2.1
// sections 12.1 and 12.5).
constexpr std::array<std::uint8_t, 27> SECRETS_BEHIND_PIN{0xA2, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', 0x03,
                                                          0x6B, 'h',  'm', 'a', 'c', '-', 's', 'e', 'c', 'r', 'e', 't', 0xF5};

// The INTEGER that `_rest` begins with, written into 32 bytes, and `_rest` moved behind it. False when it is not a positive
// one in its shortest form, or is too large.
bool TakeInteger(std::span<const std::uint8_t>& _rest, std::span<std::uint8_t, COORDINATE_BYTES> _outNumber) noexcept
{
  constexpr std::uint8_t TAG_INTEGER = 0x02;
  constexpr std::uint8_t SIGN_BIT = 0x80;
  if (_rest.size() < 2 || _rest[0] != TAG_INTEGER)
  {
    return false;
  }
  // A size of more than one byte begins with 0x80 or more, which is beyond every size taken here.
  const std::size_t size = _rest[1];
  if (size == 0 || size > COORDINATE_BYTES + 1 || size > _rest.size() - 2)
  {
    return false;
  }
  std::span<const std::uint8_t> value = _rest.subspan(2, size);
  _rest = _rest.subspan(2 + size);
  if ((value[0] & SIGN_BIT) != 0)
  {
    return false;
  }
  if (value[0] == 0)
  {
    // The zero is there to keep a number positive, and for nothing else. Zero itself is refused here.
    if (value.size() < 2 || (value[1] & SIGN_BIT) == 0)
    {
      return false;
    }
    value = value.subspan(1);
  }
  if (value.size() > COORDINATE_BYTES)
  {
    return false;
  }
  std::ranges::fill(_outNumber, std::uint8_t{0});
  std::ranges::copy(value, _outNumber.last(value.size()).begin());
  return true;
}

// ADR-103's 65 bytes of a COSE_Key that is COSE_KEY_BYTES long.
bool ReadCoseKey(std::span<const std::uint8_t> _cose, std::span<std::uint8_t, ECDSA_P256_PUBLIC_KEY_BYTES> _outKey) noexcept
{
  constexpr std::uint8_t UNCOMPRESSED = 0x04;
  if (!std::ranges::equal(_cose.first(COSE_BEFORE_X.size()), COSE_BEFORE_X) ||
      !std::ranges::equal(_cose.subspan(COSE_Y_LABEL_OFFSET, COSE_BEFORE_Y.size()), COSE_BEFORE_Y))
  {
    return false;
  }
  _outKey[0] = UNCOMPRESSED;
  std::ranges::copy(_cose.subspan(COSE_BEFORE_X.size(), COORDINATE_BYTES), _outKey.subspan<1, COORDINATE_BYTES>().begin());
  std::ranges::copy(_cose.subspan(COSE_Y_OFFSET, COORDINATE_BYTES), _outKey.last<COORDINATE_BYTES>().begin());
  return IsEcdsaP256PublicKey(_outKey);
}

} // namespace

std::optional<std::array<std::uint8_t, SECURITY_KEY_ECDSA_BYTES>> ReadEcdsaSignatureFromDer(std::span<const std::uint8_t> _der) noexcept
{
  constexpr std::uint8_t TAG_SEQUENCE = 0x30;
  // A longer signature than two INTEGERs of 33 bytes fails there, so a size of more than one byte needs no check here.
  if (_der.size() < 2 || _der[0] != TAG_SEQUENCE || _der[1] != _der.size() - 2)
  {
    return std::nullopt;
  }
  std::span<const std::uint8_t> rest = _der.subspan(2);
  std::array<std::uint8_t, SECURITY_KEY_ECDSA_BYTES> signature{};
  const std::span<std::uint8_t, SECURITY_KEY_ECDSA_BYTES> parts = signature;
  if (!TakeInteger(rest, parts.first<COORDINATE_BYTES>()) || !TakeInteger(rest, parts.last<COORDINATE_BYTES>()) || !rest.empty())
  {
    return std::nullopt;
  }
  return signature;
}

std::optional<NewCredential> ReadNewCredential(std::span<const std::uint8_t> _authenticatorData, const Hash256& _nameHash) noexcept
{
  if (_authenticatorData.size() < ID_OFFSET || _authenticatorData.size() > AUTHENTICATOR_DATA_BYTES_MAX ||
      !std::ranges::equal(_authenticatorData.first(_nameHash.size()), _nameHash))
  {
    return std::nullopt;
  }
  const std::uint8_t flags = _authenticatorData[AUTHENTICATOR_FLAGS_OFFSET];
  const SecurityKeyUse use = UseOf(flags);
  if (!IsFlagSet(flags, FLAG_ATTESTED_CREDENTIAL) || IsCopyContradicted(flags) || !use.isTouched || !use.isUserVerified || use.isCopyable)
  {
    return std::nullopt;
  }
  const std::size_t idBytes = (std::size_t{_authenticatorData[ID_SIZE_OFFSET]} << 8u) | _authenticatorData[ID_SIZE_OFFSET + 1];
  const std::span<const std::uint8_t> rest = _authenticatorData.subspan(ID_OFFSET);
  if (idBytes == 0 || idBytes > CREDENTIAL_ID_BYTES_MAX || rest.size() < idBytes + COSE_KEY_BYTES ||
      IsFlagSet(flags, FLAG_EXTENSIONS) != (rest.size() > idBytes + COSE_KEY_BYTES))
  {
    return std::nullopt;
  }
  NewCredential credential{.publicKey = {},
                           .id = rest.first(idBytes),
                           .isKeptBehindPin = std::ranges::equal(rest.subspan(idBytes + COSE_KEY_BYTES), PROTECTED_BY_PIN),
                           .isOnlyUsedWithPin = std::ranges::equal(rest.subspan(idBytes + COSE_KEY_BYTES), SECRETS_BEHIND_PIN)};
  const std::span<std::uint8_t, SECURITY_KEY_PUBLIC_KEY_BYTES> publicKey = credential.publicKey;
  if (!ReadCoseKey(rest.subspan(idBytes, COSE_KEY_BYTES), publicKey.first<ECDSA_P256_PUBLIC_KEY_BYTES>()))
  {
    return std::nullopt;
  }
  std::ranges::copy(_nameHash, publicKey.last<HASH256_BYTES>().begin());
  return credential;
}

} // namespace Neuron::Crypto
