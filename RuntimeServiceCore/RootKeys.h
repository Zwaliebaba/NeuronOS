// RuntimeServiceCore/RootKeys.h
//
// What makes a root key, and signs with one when the person has said yes to a question (ADR-041, ADR-107). In the product
// that is a security key which the person touches, and until that is built (P36) nothing: whatever takes a root key then
// can't be approved there. A test and an installation of fixtures hand in keys in software, and the question says so.
//
// A person looks for a key and touches it, so every answer comes later, and maybe never. RootKeyDesk is the one caller.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Views/ShownKeyStep.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// What a root key signs here. The name of the record is made from its bytes and this.
enum class SignedKind : std::uint8_t
{
  KeyEvent = 1,
  Approval = 2,
  BackupPermit = 3 // that a machine without an identity may read a storage node (Encoding/BackupMessages.h)
};

struct RootKeyProgress
{
  Views::RootKeyStage stage = Views::RootKeyStage::Touch;
  std::uint32_t step = 0; // of so many: a new key takes several touches
  std::uint32_t stepCount = 0;
  std::optional<Crypto::Hash256> rootKey{}; // while a new one is made: one of yours that has to be put in first, or now
  bool mayLeaveEntry = false;               // the security key may hold an entry for the new one, which nothing will use
};

/// What opens or makes one lock of the recovery key (Encoding/RecoveryKeyLocks.h). Whoever takes it wipes the secret.
struct LockSecret
{
  Crypto::Hash256 salt{};
  Encoding::LockSecretKind kind = Encoding::LockSecretKind::SecurityKeyAfterPin;
  std::vector<std::uint8_t> secret; // LOCK_SECRET_BYTES
};

class RootKeys
{
public:
  /// With Done, the key group that was made. It is null with every other stage.
  using OnMade = std::function<void(const RootKeyProgress&, const Encoding::KeyGroup*)>;
  /// With Done, the bytes of a SignatureRecord.
  using OnSigned = std::function<void(const RootKeyProgress&, const std::vector<std::uint8_t>*)>;

  virtual ~RootKeys() = default;

  /// The root keys it may sign with, by the names of their groups. It can't say which of them is plugged in. At a machine
  /// that comes back from a backup nobody knows them until the storage nodes were found, and then they are the nodes' word.
  [[nodiscard]] virtual std::vector<Crypto::Hash256> Keys() const noexcept = 0;
  /// Keys in software, which whoever runs this program could use without the person.
  [[nodiscard]] virtual bool IsStandIn() const noexcept = 0;

  // One of the two runs at a time. It says how it goes, as often as that changes and maybe before the call returns, and
  // nothing more after a stage that ends it.

  /// Makes a root key on a security key that holds none of yours. Nothing of yours knows the new one yet. Where that can't
  /// be told it ends with CannotTell, unless the person was asked and `_isUnsureAllowed`.
  virtual void Make(bool _isUnsureAllowed, OnMade _onProgress) noexcept = 0;
  /// Signs a prepared event, a drafted approval or a permission that was handed out. The whole record goes in and not its
  /// name, so that whoever signs can hold it against what was prepared. A permission may be signed by any root key of the
  /// identity, whichever the person still has: the record says which it was.
  virtual void Sign(const Crypto::Hash256& _rootKey, SignedKind _kind, std::span<const std::uint8_t> _record,
                    OnSigned _onProgress) noexcept = 0;
  /// The person put the other key in, after SwapKeys.
  virtual void GoOn() noexcept = 0;
  /// The person wants no more of it, or nobody can see any more what they are to do.
  virtual void GiveUp() noexcept = 0;

  // The two below are for stand-ins alone. The secret of a security key never comes through the runtime: the broker asks
  // for it itself (ADR-146), and is told only the root key and the salt.

  /// The secret of that root key for a lock with this salt, or nothing.
  [[nodiscard]] virtual std::optional<LockSecret> SecretOfLock(const Crypto::Hash256& _rootKey, const Crypto::Hash256& _salt) noexcept = 0;
  /// The same for a lock that is to be made, with a salt from the platform's generator that no lock had before.
  [[nodiscard]] virtual std::optional<LockSecret> SecretForNewLock(const Crypto::Hash256& _rootKey) noexcept = 0;
};

} // namespace Neuron::RuntimeServiceCore
