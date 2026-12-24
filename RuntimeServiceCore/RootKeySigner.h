// RuntimeServiceCore/RootKeySigner.h
//
// What signs with a root key when the person has said yes to a question (ADR-041, ADR-107). In the product that is a
// security key which the person touches, and until that is built (P36) nothing: whatever takes a root key then can't be
// approved there. A test and an installation of fixtures hand in a key in software, and the question says so.
#pragma once

#include "Crypto/Hash256.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class RootKeySigner
{
public:
  virtual ~RootKeySigner() = default;

  /// The root keys it can sign with now, by the names of their groups.
  [[nodiscard]] virtual std::vector<Crypto::Hash256> Keys() const noexcept = 0;
  /// A key in software, which whoever runs this program could use without the person.
  [[nodiscard]] virtual bool IsStandIn() const noexcept = 0;
  /// A SignatureRecord over `_subject`, or nothing.
  [[nodiscard]] virtual std::optional<std::vector<std::uint8_t>> Sign(const Crypto::Hash256& _rootKey,
                                                                      const Crypto::Hash256& _subject) noexcept = 0;
};

} // namespace Neuron::RuntimeServiceCore
