// Tools/FixtureCore/OwnerBox.h
//
// The stand-in for the person at the screen, until there is a screen (ADR-076). While an installation is stopped, the
// tool leaves requests in the object store for the identity broker, which carries each out once when it next starts
// and leaves its answers beside them. The broker looks there only where its keys are fixture keys.
//
// The tool also plays the holder of a root key: it signs an event the broker prepared with one of the fixture's
// software root keys. And it plays the holder of the fallback key, which signs a switch to new root keys (ADR-078).
// THOSE ARE NOT SECRETS (Tools/FixtureCore/FixtureKeys.h), and no identity that anything real is kept under has such
// a key.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Port.h"
#include "RuntimeServiceCore/FallbackKeys.h"
#include "RuntimeServiceCore/RootKeys.h"
#include "Tools/FixtureCore/FixtureFault.h"
#include "Tools/FixtureCore/FixtureKeys.h"

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::FixtureCore
{

/// What the store held before anything was added: the answers the broker left, and the last number given out.
struct OwnerBoxes
{
  Encoding::OwnerOutbox outbox;
  std::uint64_t lastNumber = 0;  // of any request ever left
  std::uint64_t firstNumber = 0; // of the requests left now, which are numbered on from it; zero when none was left
};

/// Reads the answers from the installation's object store, and leaves the requests given, each an OwnerRequest, as the
/// whole inbox. It returns once they are durable. The installation is opened on the port already, and is stopped: a
/// store that a running installation holds open is not written. It waits no longer than `_timeoutNanoseconds` for
/// each thing the store has to say.
[[nodiscard]] std::expected<OwnerBoxes, FixtureFault>
ExchangeOwnerBoxes(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _requests, std::uint64_t _timeoutNanoseconds) noexcept;

/// Which of a fixture's two root keys, or the one that can take the place of either.
enum class FixtureRootKey : std::uint8_t
{
  One,
  Two,
  // The two that a fixture's switch names (SwitchWishFor). They are root keys only after it.
  Three,
  Four
};

/// The name of a fixture's root key, as a request to prepare an event states it.
[[nodiscard]] std::expected<Crypto::Hash256, FixtureFault> RootKeyName(FixtureSeed _seed, FixtureRootKey _key) noexcept;

/// The software root keys of a fixture as what signs when the person at a screen says yes (ADR-107), for a test. They
/// answer before the call returns. The third is made once, and is there from then on.
class FixtureRootKeys final : public RuntimeServiceCore::RootKeys
{
public:
  explicit FixtureRootKeys(FixtureSeed _seed) noexcept;

  [[nodiscard]] std::vector<Crypto::Hash256> Keys() const noexcept override;
  [[nodiscard]] bool IsStandIn() const noexcept override;
  void Make(bool _isUnsureAllowed, OnMade _onProgress) noexcept override;
  void Sign(const Crypto::Hash256& _rootKey, RuntimeServiceCore::SignedKind _kind, std::span<const std::uint8_t> _record,
            OnSigned _onProgress) noexcept override;
  void GoOn() noexcept override;
  void GiveUp() noexcept override;
  /// The fixture's own locks open with these, and so do those made here. Neither secret nor salt is random.
  [[nodiscard]] std::optional<RuntimeServiceCore::LockSecret> SecretOfLock(const Crypto::Hash256& _rootKey,
                                                                           const Crypto::Hash256& _salt) noexcept override;
  [[nodiscard]] std::optional<RuntimeServiceCore::LockSecret> SecretForNewLock(const Crypto::Hash256& _rootKey) noexcept override;

private:
  [[nodiscard]] std::optional<FixtureRootKey> Find(const Crypto::Hash256& _rootKey) const noexcept;

  FixtureSeed m_seed;
  bool m_isThirdMade = false;
  std::uint32_t m_madeCount = 0;
};

/// The fallback key of a fixture, in software, as what holds the fallback key while a person switches at a screen
/// (ADR-078), for a test. It answers before the call returns. The next key is one that nobody has, so a fixture
/// identity switches once.
class FixtureFallbackKeys final : public RuntimeServiceCore::FallbackKeys
{
public:
  explicit FixtureFallbackKeys(FixtureSeed _seed) noexcept;

  [[nodiscard]] bool IsStandIn() const noexcept override;
  void Open(std::span<const Crypto::Hash256> _commitments, OnOpened _onOpened) noexcept override;
  void MakeNext(OnNext _onNext) noexcept override;
  void Sign(const Crypto::Hash256& _name, OnSigned _onSigned) noexcept override;
  void GiveUp() noexcept override;

private:
  FixtureSeed m_seed;
};

/// The signature record of a fixture's root key over a name: what a key event or a backup permit is submitted with.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, FixtureFault> SignNameWithRootKey(FixtureSeed _seed, FixtureRootKey _key,
                                                                                         const Crypto::Hash256& _name) noexcept;

/// A prepared key event with the signature of a fixture's root key, as it is submitted.
[[nodiscard]] std::expected<Encoding::SignedRecord, FixtureFault> SignWithRootKey(FixtureSeed _seed, FixtureRootKey _key,
                                                                                  std::span<const std::uint8_t> _event) noexcept;

/// The group of the fallback key that every fixture identity commits to.
[[nodiscard]] Encoding::KeyGroup FallbackKeyGroup() noexcept;

/// The wish to switch a fixture identity to its root keys three and four, leaving the given events unnamed. It commits
/// to a next fallback key that nobody has, so a fixture identity switches once.
[[nodiscard]] std::expected<Encoding::SwitchWish, FixtureFault> SwitchWishFor(FixtureSeed _seed,
                                                                              std::vector<Crypto::Hash256> _notYours) noexcept;

/// A prepared switch as it is submitted: with the signatures of the fallback key and of a root key of the past it
/// names, and with its two new root keys shown by their signatures. Making the fallback key and its one signature
/// takes about a second in an optimized build and twenty in one that is not.
[[nodiscard]] std::expected<Encoding::AskSubmitSwitch, FixtureFault> SignSwitch(FixtureSeed _seed, FixtureRootKey _key,
                                                                                std::span<const std::uint8_t> _event) noexcept;

} // namespace Neuron::FixtureCore
