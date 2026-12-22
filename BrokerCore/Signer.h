// BrokerCore/Signer.h
//
// This device's keys, and all that is done with them (AGENTS.md R26, ADR-050). They are made from the kept record when the
// broker starts, wiped when it ends, and handed to nobody.
#pragma once

#include "BrokerCore/KeyLog.h"
#include "Crypto/Hash256.h"
#include "Crypto/SigningKey.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/SigningChain.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace Neuron::BrokerCore
{

class Signer
{
public:
  /// Makes the working key, and checks that both keys are the ones the log and the certificate name. None when they are
  /// not, with the reason in `_outReason`, which is for the person.
  [[nodiscard]] static std::unique_ptr<Signer> Open(const Encoding::DeviceKeys& _keys, const KeyLog& _log,
                                                    std::string_view& _outReason) noexcept;

  [[nodiscard]] const Encoding::SigningDevice& Name() const noexcept;
  [[nodiscard]] std::uint64_t ExpiresAtNanoseconds() const noexcept;

  /// The SignatureRecord of the working key over a hash.
  [[nodiscard]] std::vector<std::uint8_t> Sign(const Crypto::Hash256& _subject) const noexcept;

private:
  Signer() = default;

  Encoding::SigningDevice m_name;
  std::uint64_t m_expiresAtNanoseconds = 0;
  Crypto::Hash256 m_group{};
  std::vector<std::unique_ptr<Crypto::SigningKey>> m_keys; // in the group's order
};

} // namespace Neuron::BrokerCore
