// Encoding/KeyEvent.h
//
// An event of an identity's key-event log (Design/Identity.md). Its name is HashOf(HashKind::KeyEvent, its bytes): the
// inception's names the identity, and that of the event that added a device names the device. Its signatures lie in a
// SignatureRecord beside it (Encoding/Keys.h).
//
// The reader says that an event is well-formed. Whether it counts is for the rules that judge the log, which look at
// what its signers were at the position it cites (AGENTS.md R25).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t KEY_EVENT_VERSION = 1;
inline constexpr std::size_t KEY_EVENT_BYTES_MAX = std::size_t{256} * 1024;

/// Two is what the design has. The rest is room for a third security key.
inline constexpr std::size_t ROOT_KEYS_MAX = 8;
inline constexpr std::size_t ACCEPTED_ALGORITHMS_MAX = 32;

/// What an event may rest on, and what else it may say it had seen (ADR-033). A switch voids every event of a root key
/// that it does not name, so the second has room for all that may be in force.
inline constexpr std::size_t RESTS_ON_EVENTS_MAX = 16;
inline constexpr std::size_t HAD_SEEN_EVENTS_MAX = 2048;

inline constexpr std::size_t KEPT_SUSPENSIONS_MAX = 16;
inline constexpr std::size_t SUSPENSION_REACHES_MAX = 64;

/// The algorithms the identity's devices accept, each list in ascending order. A later event replaces both.
struct AcceptedAlgorithms
{
  std::vector<std::uint32_t> signing;
  std::vector<std::uint32_t> wrapping;

  bool operator==(const AcceptedAlgorithms&) const = default;
};

/// The first event, which has seen no other. Any one of the root keys acts alone; a root key that is several keys
/// used together is a group of them.
struct Inception
{
  std::vector<KeyGroup> rootKeys;       // in ascending order of their names
  Crypto::Hash256 fallbackCommitment{}; // NameOf the fallback key as a group; the key is not in the event
  KeyGroup recoveryKey;                 // the public half, which every object key is wrapped for
  AcceptedAlgorithms algorithms;

  bool operator==(const Inception&) const = default;
};

enum class DeviceRole : std::uint8_t
{
  Home = 1,
  Cache = 2,
  Node = 3
};

enum class NodePlace : std::uint8_t
{
  OnPremises = 1,
  Rented = 2
};

struct AddDevice
{
  DeviceRole role = DeviceRole::Home;
  std::optional<NodePlace> nodePlace; // of a node, and of nothing else
  bool isInteractive = false;         // never of a node
  KeyGroup signingKeys;               // what signs the certificates of the device's working keys
  KeyGroup unwrappingKeys;

  bool operator==(const AddDevice&) const = default;
};

/// The one event a device signs, and so the one that is a link on a signing chain. It is signed over that link, which
/// its own fields give, so a device that holds nothing else of the chain can check it.
struct SuspendDevice
{
  SigningDevice signer;
  ChainPlace place;
  Crypto::Hash256 device{};
  ItemLink cut;

  bool operator==(const SuspendDevice&) const = default;
};

struct AcceptNothing
{
  bool operator==(const AcceptNothing&) const = default;
};
struct AcceptEverything
{
  bool operator==(const AcceptEverything&) const = default;
};
struct AcceptUpTo
{
  ItemLink last;

  bool operator==(const AcceptUpTo&) const = default;
};

/// The suspensions of one device that `signer` signed at the places up to `number` of its chain. The number is a bare
/// one, because a suspension is accepted from a device whose chain nobody else holds, and only its signer can write
/// one that is too low.
struct SuspensionReach
{
  Crypto::Hash256 signer{};
  std::uint64_t number = 0;

  bool operator==(const SuspensionReach&) const = default;
};

/// Ends the suspensions of the device that it reaches, of which there is at least one.
struct LiftSuspension
{
  Crypto::Hash256 device{};
  std::variant<AcceptNothing, AcceptEverything, AcceptUpTo> accepted;
  std::vector<SuspensionReach> reaches; // in ascending order of the signers, one for each

  bool operator==(const LiftSuspension&) const = default;
};

/// The device that takes over what a removed one decided and what only it wrote, from `start` on.
struct Heir
{
  Crypto::Hash256 device{};
  ItemLink start; // a link of the removed device's chain, never above the cut

  bool operator==(const Heir&) const = default;
};

struct RemoveDevice
{
  Crypto::Hash256 device{};
  ItemLink cut;
  std::optional<Heir> heir;
  std::vector<Crypto::Hash256> keeps; // the suspensions the removed device signed that stay, in ascending order

  bool operator==(const RemoveDevice&) const = default;
};

/// For a device that was removed without an heir.
struct NameHeir
{
  Crypto::Hash256 removedDevice{};
  Heir heir;

  bool operator==(const NameHeir&) const = default;
};

struct ReplaceRootKey
{
  Crypto::Hash256 removedKey{}; // NameOf the root key
  KeyGroup addedKey;

  bool operator==(const ReplaceRootKey&) const = default;
};

/// Signed by the fallback key and by a key that was a root key at the position the event cites.
struct SwitchRootKeys
{
  KeyGroup fallbackKey;                     // shown for the first time: its name is the commitment
  std::vector<KeyGroup> rootKeys;           // from here on, in ascending order of their names
  Crypto::Hash256 nextFallbackCommitment{}; // of another key, since this one is spent

  bool operator==(const SwitchRootKeys&) const = default;
};

struct LowerTimeFloor
{
  std::uint64_t timeNanoseconds = 0; // since 1970-01-01 00:00 UTC

  bool operator==(const LowerTimeFloor&) const = default;
};

/// Accepts work that was held for review: raises the device's cut to `last`, over the suspensions it reaches.
struct AcceptHeldWork
{
  Crypto::Hash256 device{};
  ItemLink last;
  std::vector<SuspensionReach> reaches; // in ascending order of the signers, one for each; none where a removal set the cut

  bool operator==(const AcceptHeldWork&) const = default;
};

struct SetAlgorithms
{
  AcceptedAlgorithms algorithms;

  bool operator==(const SetAlgorithms&) const = default;
};

struct RotateRecoveryKey
{
  KeyGroup recoveryKey;

  bool operator==(const RotateRecoveryKey&) const = default;
};

/// An event's kind is its place in this list, counted from 1. A new kind goes at the end, with a new version.
using KeyEventBody = std::variant<Inception, AddDevice, SuspendDevice, LiftSuspension, RemoveDevice, NameHeir, ReplaceRootKey,
                                  SwitchRootKeys, LowerTimeFloor, AcceptHeldWork, SetAlgorithms, RotateRecoveryKey>;

/// Both lists are of what a root key signs, and are empty for an inception and a suspension: the first rests on nothing,
/// and the second on the events that added its signer and the device it suspends, which it names already. Each is in
/// ascending order, and no name is in both.
///
/// An event can't be judged before the events in `restsOn` are held, and is void if one of them is: the event that made
/// its signer a root key, and those that made what it acts on what it is. A name in `hadSeen` says that and no more. It
/// may be of an event that nobody holds, and what that event had seen is not seen by this one.
struct KeyEvent
{
  std::vector<Crypto::Hash256> restsOn;
  std::vector<Crypto::Hash256> hadSeen;
  KeyEventBody body;

  bool operator==(const KeyEvent&) const = default;
};

/// The events that have to be held before `_event` can be judged: its list, or for a suspension the events that added
/// its signer and the device it suspends, which are those devices' names. In ascending order.
[[nodiscard]] std::vector<Crypto::Hash256> WhatItRestsOn(const KeyEvent& _event);

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyEvent(const KeyEvent& _event) noexcept;
[[nodiscard]] std::expected<KeyEvent, EncodingFault> ReadKeyEvent(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
