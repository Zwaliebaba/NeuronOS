// BrokerCore/MachineSigner.h
//
// The keys of a machine that is no device of anyone's yet, and the one thing that is done with them (ADR-125): they sign
// for the machine's session key, so that a machine that was told these keys knows whom it talks to (ADR-124). They
// sign no key event, no change and no call. Once the machine is a device it has a working key for all of that, and this
// is gone.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/SigningKey.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Platform/Port.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// New keys for a machine that has none, from the platform's generator (AGENTS.md R15): one to sign with and one to
/// unwrap with. None when the generator gives nothing.
[[nodiscard]] std::optional<Encoding::MachineKeys> DrawMachineKeys(Platform::Port& _port) noexcept;

class MachineSigner
{
public:
  /// None when a key is of an algorithm this build does not sign with.
  [[nodiscard]] static std::unique_ptr<MachineSigner> Open(const Encoding::MachineKeys& _keys) noexcept;

  /// The keys the machine is known by, and their name, which is the machine's.
  [[nodiscard]] const Encoding::KeyGroup& Group() const noexcept;
  [[nodiscard]] const Crypto::Hash256& Name() const noexcept;

  /// The SignatureRecord of the machine's keys over the name of a certificate for its session key. Empty when it fails.
  [[nodiscard]] std::vector<std::uint8_t> SignSessionCertificate(const Crypto::Hash256& _certificateName) const noexcept;
  /// The signature record over the first certificate of a working key, made when the machine has become a device
  /// (ADR-125). Empty if it could not sign.
  [[nodiscard]] std::vector<std::uint8_t> SignWorkingKeyCertificate(const Crypto::Hash256& _credentialName) const noexcept;
  /// The public keys the machine unwraps with, as the event that adds it has to name them.
  [[nodiscard]] const Encoding::KeyGroup& UnwrappingGroup() const noexcept;

private:
  [[nodiscard]] std::vector<std::uint8_t> Sign(const Crypto::Hash256& _name) const noexcept;

  Encoding::KeyGroup m_group;
  Encoding::KeyGroup m_unwrappingGroup;
  Crypto::Hash256 m_name{};
  std::vector<std::unique_ptr<Crypto::SigningKey>> m_keys; // in the group's order
};

} // namespace Neuron::BrokerCore
