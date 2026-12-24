// RuntimeServiceCore/RootKeySigner.h
//
// What signs with a root key when the person has said yes to a question (ADR-041, ADR-107). In the product that is a
// security key which the person touches, and until that is built (P36) nothing: whatever takes a root key then can't be
// approved there. A test and an installation of fixtures hand in a key in software, and the question says so.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RecoveryKeyLocks.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// What opens or makes one lock of the recovery key (Encoding/RecoveryKeyLocks.h). Whoever takes it wipes the secret.
struct LockSecret
{
  Crypto::Hash256 salt{};
  Encoding::LockSecretKind kind = Encoding::LockSecretKind::SecurityKeyAfterPin;
  std::vector<std::uint8_t> secret; // LOCK_SECRET_BYTES
};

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

  // The two below are for stand-ins alone. The secret of a security key never comes through the runtime: the broker asks
  // for it itself (ADR-146), and is told only the root key and the salt.

  /// The secret of that root key for a lock with this salt, or nothing.
  [[nodiscard]] virtual std::optional<LockSecret> SecretOfLock(const Crypto::Hash256& _rootKey, const Crypto::Hash256& _salt) noexcept = 0;
  /// The same for a lock that is to be made, with a salt from the platform's generator that no lock had before.
  [[nodiscard]] virtual std::optional<LockSecret> SecretForNewLock(const Crypto::Hash256& _rootKey) noexcept = 0;
};

} // namespace Neuron::RuntimeServiceCore
