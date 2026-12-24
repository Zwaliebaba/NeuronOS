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
#include "Encoding/PeerMessages.h"
#include "Encoding/RecoveryKeyLocks.h"

#include <cstdint>
#include <functional>
#include <map>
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
  /// True: they need not be told again as they are. False: tell them again later.
  using OnTaken = std::function<void(bool)>;
  /// Another home device tells the locks it holds itself (ADR-137). They are kept under its name.
  void Receive(const Crypto::Hash256& _from, Encoding::PeerLocks&& _told, OnTaken&& _onTaken) noexcept;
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
  /// A record of locks that may open the recovery key here.
  struct Held
  {
    Encoding::RecoveryKeyLocks locks;
    std::optional<Crypto::Hash256> ofDevice; // the device that told it or whose backup brought it; none: this device's own
  };
  /// This device's own record first, then those other home devices told, then those the lost devices backed up; only
  /// those of `_recoveryKey`.
  [[nodiscard]] std::vector<Held> HeldFor(const Crypto::Hash256& _recoveryKey) const noexcept;
  [[nodiscard]] std::optional<Crypto::Hash256> NameInLog() const noexcept;
  [[nodiscard]] Encoding::RecoveryKeyLocks OwnWith(const Encoding::RecoveryKeyLock& _lock) const noexcept;
  void Adopt(const Encoding::RecoveryKeyLock& _lock, OnAnswer&& _onAnswer) noexcept;
  void Keep(Encoding::RecoveryKeyLocks&& _locks, OnAnswer&& _onAnswer) noexcept;
  void ReadTold() noexcept;
  void TellOthers() noexcept;
  [[nodiscard]] bool IsHomeDeviceOfMine(const Crypto::Hash256& _device) const noexcept;
  void Unlock(const Encoding::AskUnlockRecoveryKey& _asked, OnAnswer&& _onAnswer) noexcept;
  void Lock(const Encoding::AskLockRecoveryKey& _asked, OnAnswer&& _onAnswer) noexcept;

  ServingParts& m_parts;
  std::optional<Encoding::RecoveryKeyLocks> m_locks;   // none: this device holds no lock
  Encoding::ToldLocks m_told;                          // the locks as other home devices hold them, each under its name
  std::map<Crypto::Hash256, Crypto::Hash256> m_toldTo; // a home device, and the record it was last told in this life
  std::uint64_t m_tellAtNanoseconds = 0;
  bool m_isTelling = false;
  bool m_hasUntold = true; // some home device may not have been told this device's record: looked at each minute
  std::unique_ptr<Open> m_open;
  bool m_isRead = false;
  bool m_isKeeping = false;
  Crypto::Hash256 m_askedLast{}; // the home device that was told last, taken or not
  bool m_isKeepingTold = false;  // what another device told is being kept: the desk does not wait for it (finding 43)
  std::map<Crypto::Hash256, std::uint64_t> m_toldAtNanoseconds; // a teller, and when a record of it was last kept here
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace Neuron::BrokerCore
