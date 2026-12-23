// BrokerCore/Unwrapper.h
//
// The key this device unwraps object keys with, and what is derived from it for this device alone (AGENTS.md R26,
// ADR-072). It is made from the kept record when the broker starts, wiped when it ends, and handed to nobody.
#pragma once

#include "BrokerCore/KeyLog.h"
#include "Crypto/ContentCipher.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/XWing.h"
#include "Encoding/DeviceKeys.h"

#include <memory>
#include <string_view>

namespace Neuron::BrokerCore
{

class Unwrapper
{
public:
  /// Makes the key, and checks that it is the one the log names for this device. None when it is not, with the reason in
  /// `_outReason`, which is for the person.
  [[nodiscard]] static std::unique_ptr<Unwrapper> Open(const Encoding::DeviceKeys& _keys, const KeyLog& _log,
                                                       std::string_view& _outReason) noexcept;

  /// The name of the group in the log, as a wrap names its reader.
  [[nodiscard]] const Crypto::Hash256& Group() const noexcept;
  [[nodiscard]] const Crypto::XWingPrivateKey& Key() const noexcept;
  /// What this device's runtime seals its own records under. It never leaves the device, and a device that has the
  /// unwrapping key has this one.
  [[nodiscard]] const Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>& KeepingKey() const noexcept;
  /// What the broker mixes into every key and every wrap it makes, beside what the platform's generator gives. It stays
  /// in the broker.
  [[nodiscard]] const Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>& HedgingKey() const noexcept;

  /// Only Open makes one.
  explicit Unwrapper(std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES> _seed) noexcept;

private:
  Crypto::XWingPrivateKey m_key;
  Crypto::Hash256 m_group{};
  Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES> m_keepingKey;
  Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES> m_hedgingKey;
};

} // namespace Neuron::BrokerCore
