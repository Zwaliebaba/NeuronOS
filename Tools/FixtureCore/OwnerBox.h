// Tools/FixtureCore/OwnerBox.h
//
// The stand-in for the person at the screen, until there is a screen (ADR-076). While an installation is stopped, the
// tool leaves requests in the object store for the identity broker, which carries each out once when it next starts
// and leaves its answers beside them. The broker looks there only where its keys are fixture keys.
//
// The tool also plays the holder of a root key: it signs an event the broker prepared with one of the fixture's
// software root keys. THOSE ARE NOT SECRETS (Tools/FixtureCore/FixtureKeys.h), and no identity that anything real is
// kept under has such a key.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Port.h"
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
  Three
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

/// The signature record of a fixture's root key over a name: what a key event or a backup permit is submitted with.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, FixtureFault> SignNameWithRootKey(FixtureSeed _seed, FixtureRootKey _key,
                                                                                         const Crypto::Hash256& _name) noexcept;

/// A prepared key event with the signature of a fixture's root key, as it is submitted.
[[nodiscard]] std::expected<Encoding::SignedRecord, FixtureFault> SignWithRootKey(FixtureSeed _seed, FixtureRootKey _key,
                                                                                  std::span<const std::uint8_t> _event) noexcept;

} // namespace Neuron::FixtureCore
