// BrokerCore/MachineSigner.cpp
#include "pch.h"
#include "BrokerCore/MachineSigner.h"

#include "Crypto/KeyWrap.h"
#include "Crypto/SecureWipe.h"

#include <array>
#include <utility>

namespace Neuron::BrokerCore
{

std::optional<Encoding::MachineKeys> DrawMachineKeys(Platform::Port& _port) noexcept
{
  std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> signing{};
  std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> unwrapping{};
  std::optional<Encoding::MachineKeys> keys;
  if (_port.FillRandom(signing) && _port.FillRandom(unwrapping))
  {
    keys.emplace();
    keys->signingKeys.emplace_back(static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), signing);
    keys->unwrappingKeys.emplace_back(Crypto::WRAP_ALGORITHM_XWING, unwrapping);
  }
  Crypto::SecureWipeObject(signing);
  Crypto::SecureWipeObject(unwrapping);
  return keys;
}

std::unique_ptr<MachineSigner> MachineSigner::Open(const Encoding::MachineKeys& _keys) noexcept
{
  // R16: what is made here is one object, for as long as the process runs.
  auto signer = std::make_unique<MachineSigner>();
  for (const Encoding::SigningSecret& secret : _keys.signingKeys)
  {
    if (secret.algorithm != static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519) ||
        secret.Bytes().size() != Crypto::ED25519_SEED_BYTES)
    {
      return nullptr;
    }
    signer->m_keys.push_back(std::make_unique<Crypto::SigningKey>(secret.Bytes().first<Crypto::ED25519_SEED_BYTES>()));
    const Crypto::PublicKeyView made = signer->m_keys.back()->PublicKey();
    signer->m_group.keys.push_back({.algorithm = secret.algorithm, .bytes = {made.bytes.begin(), made.bytes.end()}});
  }
  for (const Encoding::SigningSecret& secret : _keys.unwrappingKeys)
  {
    if (secret.algorithm != Crypto::WRAP_ALGORITHM_XWING || secret.Bytes().size() != Crypto::XWING_SEED_BYTES)
    {
      return nullptr;
    }
    const Crypto::XWingPrivateKey key(secret.Bytes().first<Crypto::XWING_SEED_BYTES>());
    const auto made = key.PublicKey();
    signer->m_unwrappingGroup.keys.push_back({.algorithm = secret.algorithm, .bytes = {made.begin(), made.end()}});
  }
  const auto name = Encoding::NameOf(signer->m_group);
  if (!name)
  {
    return nullptr;
  }
  signer->m_name = *name;
  return signer;
}

const Encoding::KeyGroup& MachineSigner::Group() const noexcept
{
  return m_group;
}

const Crypto::Hash256& MachineSigner::Name() const noexcept
{
  return m_name;
}

const Encoding::KeyGroup& MachineSigner::UnwrappingGroup() const noexcept
{
  return m_unwrappingGroup;
}

std::vector<std::uint8_t> MachineSigner::SignSessionCertificate(const Crypto::Hash256& _certificateName) const noexcept
{
  return Sign(_certificateName);
}

std::vector<std::uint8_t> MachineSigner::SignWorkingKeyCertificate(const Crypto::Hash256& _credentialName) const noexcept
{
  return Sign(_credentialName);
}

// What a name is of is in the name: each kind of record is hashed under a kind of its own (AGENTS.md R28).
std::vector<std::uint8_t> MachineSigner::Sign(const Crypto::Hash256& _certificateName) const noexcept
{
  Encoding::GroupSignature group{.keyGroup = m_name, .signatures = {}};
  for (const std::unique_ptr<Crypto::SigningKey>& key : m_keys)
  {
    Encoding::Signature signature{.algorithm = static_cast<std::uint32_t>(key->Algorithm()),
                                  .bytes = std::vector<std::uint8_t>(key->SignatureBytes())};
    if (!key->Sign(_certificateName, signature.bytes))
    {
      return {};
    }
    group.signatures.push_back(std::move(signature));
  }
  return Encoding::WriteSignatureRecord({.subject = _certificateName, .groups = {std::move(group)}}).value_or(std::vector<std::uint8_t>{});
}

} // namespace Neuron::BrokerCore
