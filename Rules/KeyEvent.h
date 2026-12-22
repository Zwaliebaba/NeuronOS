// Rules/KeyEvent.h
//
// One event of a key-event log as the rules read it (Design/Identity.md, ADR-032). This is not an encoding: the
// reader of a key event's bytes fills one of these in, after it has checked the event's hash and its signatures. The
// rules trust `id` and `signer` and check everything else.
#pragma once

#include "Crypto/Hash256.h"

#include <array>
#include <cstdint>
#include <span>

namespace Neuron::Rules
{

/// A link of a device's signing chain: an item's number and the hash of its link (ADR-043), which covers the links
/// before it. Number 0 is "nothing": no item at all.
struct ChainLink
{
  std::uint64_t number = 0;
  Crypto::Hash256 hash{};
};

enum class KeyEventKind : std::uint8_t
{
  Inception,
  AddDevice,
  Suspend,
  Lift,
  Remove,
  NameHeir,
  ReplaceRootKey,
  Switch,
  LowerTimeFloor,
  AcceptHeld,
  StateAlgorithms,
  RotateRecoveryKey
};

enum class DeviceRole : std::uint8_t
{
  Home,
  Cache,
  Node
};

/// What a lift accepts of the work the device signed while it was suspended. Nothing is what not choosing gives.
enum class LiftAccepts : std::uint8_t
{
  Nothing,
  Everything,
  UpToLink
};

/// A public aggregate (AGENTS.md R8). Which fields a kind reads is said beside each; the rest are ignored for it.
struct KeyEvent
{
  /// The event's hash, which names it.
  Crypto::Hash256 id{};
  KeyEventKind kind = KeyEventKind::Inception;
  /// Who signed. A suspension: the device, named by the event that added it. A switch: the root key that signed
  /// beside the fallback key. Every other kind but the inception: the root key.
  Crypto::Hash256 signer{};
  /// The events the signer had seen: the frontier, by hash. The inception has none.
  std::span<const Crypto::Hash256> seen;
  /// Suspend, Lift, Remove, NameHeir, AcceptHeld: the device. ReplaceRootKey: the root key that is removed.
  Crypto::Hash256 subject{};
  /// Suspend, Remove: the cut. Lift with UpToLink: the link it accepts up to. AcceptHeld: the link the cut is raised to.
  ChainLink link{};
  /// Lift.
  LiftAccepts accepts = LiftAccepts::Nothing;
  /// Remove: whether it names an heir. NameHeir always does.
  bool namesHeir = false;
  /// Remove, NameHeir: the heir, and the link of the removed device's chain it starts from.
  Crypto::Hash256 heir{};
  ChainLink heirStart{};
  /// Inception, Switch: the two root keys from then on.
  std::array<Crypto::Hash256, 2> rootKeys{};
  /// ReplaceRootKey: the root key that is added.
  Crypto::Hash256 addedKey{};
  /// Inception, Switch: the hash of the fallback key that is committed to.
  Crypto::Hash256 fallbackCommitment{};
  /// Switch: the hash of the fallback key that signed it.
  Crypto::Hash256 fallbackKey{};
  /// AddDevice: what kind of device it is.
  DeviceRole role = DeviceRole::Home;
  bool isInteractive = false;
  bool isRented = false;
  /// LowerTimeFloor: the time the floor is lowered to.
  std::uint64_t timeSeconds = 0;
};

} // namespace Neuron::Rules
