// BrokerCore/Signer.cpp
#include "pch.h"
#include "BrokerCore/Signer.h"
#include "Encoding/Keys.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <cstddef>
#include <span>

namespace Neuron::BrokerCore
{
namespace
{

using Keys = std::vector<std::unique_ptr<Crypto::SigningKey>>;

/// The keys the secrets make, or none when one is of an algorithm this build does not sign with.
[[nodiscard]] Keys Make(const std::vector<Encoding::SigningSecret>& _secrets) noexcept
{
  Keys keys;
  for (const Encoding::SigningSecret& secret : _secrets)
  {
    if (secret.algorithm != static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519) ||
        secret.Bytes().size() != Crypto::ED25519_SEED_BYTES)
    {
      return {};
    }
    keys.push_back(std::make_unique<Crypto::SigningKey>(secret.Bytes().first<Crypto::ED25519_SEED_BYTES>()));
  }
  return keys;
}

[[nodiscard]] bool Are(const Keys& _keys, const Encoding::KeyGroup& _group) noexcept
{
  return !_keys.empty() && std::ranges::equal(_keys, _group.keys,
                                              [](const std::unique_ptr<Crypto::SigningKey>& _key, const Encoding::PublicKey& _public)
                                              {
                                                const Crypto::PublicKeyView own = _key->PublicKey();
                                                return static_cast<std::uint32_t>(own.algorithm) == _public.algorithm &&
                                                       std::ranges::equal(own.bytes, _public.bytes);
                                              });
}

} // namespace

std::unique_ptr<Signer> Signer::Open(const Encoding::DeviceKeys& _keys, const KeyLog& _log, std::string_view& _outReason) noexcept
{
  const Encoding::AddDevice* device = _log.FindDevice(_keys.device);
  if (device == nullptr)
  {
    // A root key's event took this device's addition away, and it is kept (ADR-148). The broker starts as the device
    // it was, which is not a device of yours, so that a switch can be prepared here that brings it back.
    device = _log.FindShelvedDevice(_keys.device);
  }
  if (device == nullptr)
  {
    _outReason = "the key-event log does not name this device";
    return nullptr;
  }
  if (!Are(Make(_keys.deviceKeys), device->signingKeys))
  {
    _outReason = "the device key is not the one the key-event log names";
    return nullptr;
  }
  const Encoding::WorkingKeyCertificate* certificate = _log.FindCertificate(_keys.certificate);
  if (certificate == nullptr || certificate->device != _keys.device)
  {
    _outReason = "the working key has no certificate";
    return nullptr;
  }
  // R16: what is made here is one object, for as long as the process runs.
  auto signer = std::make_unique<Signer>();
  signer->m_keys = Make(_keys.workingKeys);
  if (!Are(signer->m_keys, certificate->workingKeys) || !_log.AreAlgorithmsAccepted(certificate->workingKeys))
  {
    _outReason = "the working key is not the one its certificate names";
    return nullptr;
  }
  signer->m_name = {.device = _keys.device, .certificate = _keys.certificate};
  signer->m_expiresAtNanoseconds = certificate->expiresAtNanoseconds;
  signer->m_group = Encoding::NameOf(certificate->workingKeys).value_or(Crypto::Hash256{});
  return signer;
}

const Encoding::SigningDevice& Signer::Name() const noexcept
{
  return m_name;
}

std::uint64_t Signer::ExpiresAtNanoseconds() const noexcept
{
  return m_expiresAtNanoseconds;
}

std::vector<std::uint8_t> Signer::Sign(const Crypto::Hash256& _subject) const noexcept
{
  Encoding::GroupSignature group{.keyGroup = m_group, .signatures = {}};
  for (const std::unique_ptr<Crypto::SigningKey>& key : m_keys)
  {
    Encoding::Signature signature{.algorithm = static_cast<std::uint32_t>(key->Algorithm()),
                                  .bytes = std::vector<std::uint8_t>(key->SignatureBytes())};
    if (!key->Sign(_subject, signature.bytes))
    {
      return {};
    }
    group.signatures.push_back(std::move(signature));
  }
  return Encoding::WriteSignatureRecord({.subject = _subject, .groups = {std::move(group)}}).value_or(std::vector<std::uint8_t>{});
}

} // namespace Neuron::BrokerCore
