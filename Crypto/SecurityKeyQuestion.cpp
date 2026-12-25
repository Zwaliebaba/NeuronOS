// Crypto/SecurityKeyQuestion.cpp
//
// The client data is what Web Authentication's serialization gives for an origin of https:// and the name. Everything here
// is public, and the time taken may say which check failed.
#include "pch.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Crypto/AuthenticatorData.h"
#include "Crypto/Base64Url.h"
#include "Crypto/Sha256.h"

#include <algorithm>
#include <array>

namespace Neuron::Crypto
{

namespace
{

constexpr std::string_view MAKING_CLIENT_DATA_START = R"({"type":"webauthn.create","challenge":")";
constexpr std::string_view SECRET_TEXT = "NeuronCore asks for a secret";
constexpr std::size_t SECRET_CHALLENGE_BYTES = SECRET_TEXT.size() + SECRET_SALT_BYTES + SECRET_FRESH_BYTES;
static_assert(SECRET_CHALLENGE_BYTES > HASH256_BYTES);

void Append(std::vector<std::uint8_t>& _bytes, std::string_view _text)
{
  _bytes.insert(_bytes.end(), _text.begin(), _text.end());
}

std::vector<std::uint8_t> ClientData(std::string_view _start, SecurityKeyPurpose _purpose, std::span<const std::uint8_t> _challenge)
{
  std::vector<std::uint8_t> text;
  Append(text, _start);
  const std::size_t start = text.size();
  text.resize(start + Base64UrlCharacters(_challenge.size()));
  WriteBase64Url(_challenge, std::span(text).subspan(start));
  Append(text, R"(","origin":"https://)");
  Append(text, NameOf(_purpose));
  Append(text, R"(","crossOrigin":false})");
  return text;
}

} // namespace

std::string_view NameOf(SecurityKeyPurpose _purpose) noexcept
{
  switch (_purpose)
  {
  case SecurityKeyPurpose::Signing:
    return "signing.neuroncore.invalid";
  case SecurityKeyPurpose::RecoverySecret:
    return "recovery.neuroncore.invalid";
  case SecurityKeyPurpose::UnlockingSecret:
    return "unlocking.neuroncore.invalid";
  }
  return {};
}

Hash256 NameHashOf(SecurityKeyPurpose _purpose) noexcept
{
  Hash256 hash{};
  Sha256 sha;
  for (const char character : NameOf(_purpose))
  {
    sha.Update(std::array{static_cast<std::uint8_t>(character)});
  }
  sha.Finish(hash);
  return hash;
}

std::vector<std::uint8_t> MakingClientData(SecurityKeyPurpose _purpose, const Hash256& _owner)
{
  return ClientData(MAKING_CLIENT_DATA_START, _purpose, _owner);
}

std::vector<std::uint8_t> SigningClientData(const Hash256& _hash)
{
  return ClientData(CLIENT_DATA_START, SecurityKeyPurpose::Signing, _hash);
}

std::vector<std::uint8_t> SecretClientData(SecurityKeyPurpose _purpose, std::span<const std::uint8_t, SECRET_SALT_BYTES> _salt,
                                           std::span<const std::uint8_t, SECRET_FRESH_BYTES> _fresh)
{
  std::vector<std::uint8_t> challenge;
  challenge.reserve(SECRET_CHALLENGE_BYTES);
  Append(challenge, SECRET_TEXT);
  challenge.insert(challenge.end(), _salt.begin(), _salt.end());
  challenge.insert(challenge.end(), _fresh.begin(), _fresh.end());
  return ClientData(CLIENT_DATA_START, _purpose, challenge);
}

bool VerifySecretAnswer(std::span<const std::uint8_t> _publicKey, SecurityKeyPurpose _purpose,
                        std::span<const std::uint8_t, SECRET_SALT_BYTES> _salt, std::span<const std::uint8_t, SECRET_FRESH_BYTES> _fresh,
                        std::span<const std::uint8_t> _ecdsa, std::span<const std::uint8_t> _authenticatorData)
{
  if ((_purpose != SecurityKeyPurpose::RecoverySecret && _purpose != SecurityKeyPurpose::UnlockingSecret) ||
      _publicKey.size() != SECURITY_KEY_PUBLIC_KEY_BYTES || !std::ranges::equal(_publicKey.last(HASH256_BYTES), NameHashOf(_purpose)))
  {
    return false;
  }
  const std::vector<std::uint8_t> clientData = SecretClientData(_purpose, _salt, _fresh);
  const SecurityKeySignatureParts parts{.ecdsa = _ecdsa, .authenticatorData = _authenticatorData, .clientData = clientData};
  if (!IsSignedBy(_publicKey, parts))
  {
    return false;
  }
  const SecurityKeyUse use = UseOf(_authenticatorData[AUTHENTICATOR_FLAGS_OFFSET]);
  return use.isTouched && use.isUserVerified && !use.isCopyable;
}

} // namespace Neuron::Crypto
