// BrokerCore/SignatureCheck.h
//
// Whether the keys of a group signed a hash (ADR-050). A group signs with every one of its keys, so all of them are
// checked, and one that does not hold is enough to refuse.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"

#include <cstdint>

namespace Neuron::BrokerCore
{

enum class SignatureVerdict : std::uint8_t
{
  Holds,
  Fails,
  Unsupported // an algorithm this build can't check, which is not a no (Crypto/Signature.h)
};

[[nodiscard]] SignatureVerdict CheckGroup(const Encoding::KeyGroup& _group, const Crypto::Hash256& _subject,
                                          const Encoding::GroupSignature& _signature) noexcept;

} // namespace Neuron::BrokerCore
