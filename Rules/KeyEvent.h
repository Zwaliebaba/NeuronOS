// Rules/KeyEvent.h
//
// One event of a key-event log as the rules read it (Design/Identity.md, ADR-032, ADR-033). This is not an encoding:
// the reader of a key event's bytes fills one of these in, after it has checked the event's hash and its signatures
// and that no list is longer than its ceiling. The rules trust `id` and `signer` and check everything else.
#pragma once

#include "Crypto/Hash256.h"

#include <array>
#include <cstddef>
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

/// The most names an event's `restsOn` and `hadSeen` hold (ADR-033). The reader of the bytes refuses a longer list.
inline constexpr std::size_t RESTS_ON_CEILING = 16;
inline constexpr std::size_t HAD_SEEN_CEILING = 2048;

/// How far a lift or an acceptance of held work reaches among the suspensions one device signed: every suspension of
/// the event's subject that `signer` signed with a number up to `number` (ADR-033).
struct SuspensionReach
{
  Crypto::Hash256 signer{};
  std::uint64_t number = 0;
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
  /// Every kind a root key signs: the events its authority and what it asks for rest on, by hash (ADR-033). The event
  /// that made the signing key a root key; for a switch also the one that committed to the fallback key; for a
  /// replacement the one that made the removed key a root key; the additions of the devices it names; for the naming
  /// of an heir the removal. The event is not judged until all of them are held. A suspension has no list: it rests on
  /// the additions of its signer and of its subject, which it names already. The inception rests on nothing.
  std::span<const Crypto::Hash256> restsOn;
  /// Every kind a root key signs: the other events its signer says it had seen, by hash. It reaches no further:
  /// having seen an event is not having seen what that event had seen or rests on. A name that is not held, or that
  /// names a suspension, is not there.
  std::span<const Crypto::Hash256> hadSeen;
  /// Suspend, Lift, Remove, NameHeir, AcceptHeld: the device. ReplaceRootKey: the root key that is removed.
  Crypto::Hash256 subject{};
  /// Suspend, Remove: the cut. Lift with UpToLink: the link it accepts up to. AcceptHeld: the link the cut is raised to.
  ChainLink link{};
  /// Suspend: its number among what its signer has signed. It is the signer's claim: nothing checks it against a
  /// chain, and the rules only compare it (ADR-033).
  std::uint64_t number = 0;
  /// Lift, AcceptHeld: the suspensions of the subject it reaches. A lift ends them. Either accepts work above them.
  std::span<const SuspensionReach> reaches;
  /// Remove: the suspensions the removed device signed that stay, by hash. Every other one is void.
  std::span<const Crypto::Hash256> keeps;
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
