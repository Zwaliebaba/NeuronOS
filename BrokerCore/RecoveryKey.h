// BrokerCore/RecoveryKey.h
//
// The private half of your recovery key on a home device (Design/Objects.md, "Encryption and keys"; ADR-136). The
// device keeps it locked, once for each root key, as the broker's kept value 11. The person opens it at the backup
// desk with the secret one root security key gives after its PIN. Open, it stays in this process's memory for at most
// an hour and never over a restart, and an epoch whose key was wrapped for devices that are gone is opened through it
// (BrokerCore/EpochKeys.h). Nothing here asks a security key for anything: the screen does, and hands the secret in.
//
// THE FORMATS AND THE CODE HAVE HAD NO INDEPENDENT REVIEW. Until they have, this protects no real secret.
#pragma once

#include "BrokerCore/OwnerDoor.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/XWing.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/RecoveryKeyLocks.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long the private half stays open after the person opened it.
inline constexpr std::uint64_t RECOVERY_KEY_OPEN_NANOSECONDS = std::uint64_t{3600} * 1'000'000'000ULL;

class RecoveryKey
{
public:
  using OnAnswer = OwnerDoor::OnAnswer;

  explicit RecoveryKey(ServingParts& _parts) noexcept;
  RecoveryKey(const RecoveryKey&) = delete;
  RecoveryKey& operator=(const RecoveryKey&) = delete;

  /// Reads the locks the store keeps. Until they are read, every ask is answered Busy.
  void Start() noexcept;

  [[nodiscard]] static bool IsAskedHere(const Encoding::BackupRequest& _request) noexcept;
  void Serve(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept;

  /// Wipes the private half once its hour is over.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

  /// The private half, while it is open and is that of the recovery key the log names now. Else nothing.
  [[nodiscard]] const Crypto::XWingPrivateKey* Opened() const noexcept;

  /// The locks as a storage node keeps them, if this device holds any.
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> LocksForBackup() const noexcept;
  /// How many root keys, as the log stands, have a lock here that a backup carries.
  [[nodiscard]] std::uint32_t LockedRootKeyCount() const noexcept;

private:
  struct Open
  {
    explicit Open(std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES> _seed) noexcept;

    Crypto::SecretBytes<Crypto::XWING_SEED_BYTES> seed;
    Crypto::XWingPrivateKey key;
    Crypto::Hash256 name{}; // NameOf the public half as a key group
    std::uint64_t untilNanoseconds = 0;
  };

  [[nodiscard]] Encoding::RecoveryKeyState State() const noexcept;
  [[nodiscard]] bool IsRootKey(const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] bool HasLockOf(const Crypto::Hash256& _rootKey) const noexcept;
  [[nodiscard]] bool MayUse(Encoding::LockSecretKind _kind) const noexcept;
  void Unlock(const Encoding::AskUnlockRecoveryKey& _asked, OnAnswer&& _onAnswer) noexcept;
  void Lock(const Encoding::AskLockRecoveryKey& _asked, OnAnswer&& _onAnswer) noexcept;

  ServingParts& m_parts;
  std::optional<Encoding::RecoveryKeyLocks> m_locks; // none: this device holds no lock
  std::unique_ptr<Open> m_open;
  bool m_isRead = false;
  bool m_isKeeping = false;
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace Neuron::BrokerCore
