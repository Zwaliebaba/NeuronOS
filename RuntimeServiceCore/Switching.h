// RuntimeServiceCore/Switching.h
//
// The switch to new root keys, as a person makes it at the screen (ADR-078), with what it brings back (ADR-148): which
// root keys and which events were not theirs, which root keys stay, what the broker says the switch would do, and
// handing it in. The broker works all of it out. This asks it, step by step, and says what a screen shows of it. The
// signatures are its host's to get: it hands out what is to be signed, and takes what came of it.
#pragma once

#include "Encoding/Keys.h"
#include "Encoding/OwnerRequest.h"
#include "Views/ShownWorkspace.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class Switching
{
public:
  using OnIdentity = std::function<void(const Encoding::OwnerAnswer&, const Encoding::IdentityResult*)>;
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<void(const Encoding::IdentityRequest&, OnIdentity)> ask;
    std::function<std::vector<Crypto::Hash256>()> keysHere; // the root keys that can be asked to sign here
    std::function<void()> onChanged;
    std::function<void(const Encoding::OwnerAnswer&)> sayRefused;
    std::function<void()> onTaken = {}; // the switch counts here from now on
  };

  /// The root keys that the rules judge after a switch.
  static constexpr std::size_t ROOT_KEYS_AFTER = 2;

  explicit Switching(Host _host) noexcept;

  /// Nothing until a person began it here.
  [[nodiscard]] const std::optional<Views::ShownSwitch>& Shown() const noexcept;

  /// Asks the broker what there is to choose from.
  void Begin() noexcept;
  /// Nothing was changed by it: a switch that is not handed in is nothing.
  void Stop() noexcept;

  // What the person says. Each takes back what the broker had prepared, but for BringBack, which has it prepared anew.

  void SayOfKey(const Crypto::Hash256& _rootKey, bool _isNotYours) noexcept;
  void SayOfEvent(const Crypto::Hash256& _event, bool _isNotYours) noexcept;
  /// The same of everything that root key signed which the person is still to say of.
  void SayOfRest(const Crypto::Hash256& _rootKey, bool _isNotYours) noexcept;
  /// Whether it is a root key after the switch. One that is none of yours stays for nothing.
  void Keep(const Crypto::Hash256& _rootKey, bool _stays) noexcept;
  /// A root key that was made here for the switch. It stays.
  void AddNew(const Encoding::KeyGroup& _rootKey) noexcept;
  /// A device that something held when the log lost it comes back all the same, or does not after all.
  void BringBack(const Crypto::Hash256& _device, bool _comesBack) noexcept;

  /// Whether as many root keys stay as a switch names, and one of yours is here to sign it.
  [[nodiscard]] bool CanPrepare() const noexcept;
  /// Has the broker make the switch and say what it would do. Nothing is changed by it.
  void Prepare(const Encoding::KeyGroup& _fallbackKey, const Crypto::Hash256& _nextFallbackCommitment) noexcept;

  /// What the identity committed to for a fallback key, as the broker told it. Whoever takes the key holds it against
  /// these before the person writes anything down for it.
  [[nodiscard]] const std::vector<Crypto::Hash256>& FallbackCommitments() const noexcept;

  /// The switch as it is to be signed, while it is prepared. Else empty.
  [[nodiscard]] const std::vector<std::uint8_t>& Event() const noexcept;
  /// The root key that signs it beside the fallback key: one of yours in the past the switch names.
  [[nodiscard]] const Crypto::Hash256& Signer() const noexcept;
  /// The root keys the switch names that are not that one, in ascending order. Each shows itself by signing too.
  [[nodiscard]] std::vector<Crypto::Hash256> ToShow() const noexcept;
  /// `_signatures` are the fallback key's and the signer's over the event, `_shown` those of ToShow, or empty for none.
  void Submit(std::vector<std::uint8_t> _signatures, std::vector<std::uint8_t> _shown) noexcept;

private:
  void AskWhatThereIs(Views::ShownSwitch& _shown) noexcept;
  void Take(Views::ShownSwitch& _shown, const Encoding::EventsKnown& _known) noexcept;
  /// Works out what follows from what the person said, and takes back what was prepared.
  void Settle(Views::ShownSwitch& _shown) noexcept;
  void AskPrepared(Views::ShownSwitch& _shown) noexcept;

  Host m_host;
  std::optional<Views::ShownSwitch> m_shown;
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_groups; // of every key that is shown
  std::vector<Crypto::Hash256> m_fallbackCommitments;
  Encoding::KeyGroup m_fallbackKey;
  Crypto::Hash256 m_nextFallbackCommitment{};
  Crypto::Hash256 m_signer{};
  std::vector<std::uint8_t> m_noEvent;
  std::uint32_t m_count = 0;
};

} // namespace Neuron::RuntimeServiceCore
