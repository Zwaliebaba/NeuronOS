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

/// Ends the suspensions of the device that this event had seen.
struct LiftSuspension
{
  Crypto::Hash256 device{};
  std::variant<AcceptNothing, AcceptEverything, AcceptUpTo> accepted;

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

/// Accepts work that was held for review: raises the device's cut to `last`.
struct AcceptHeldWork
{
  Crypto::Hash256 device{};
  ItemLink last;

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

struct KeyEvent
{
  LogPosition seen; // empty for the inception, and for nothing else
  KeyEventBody body;

  bool operator==(const KeyEvent&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyEvent(const KeyEvent& _event) noexcept;
[[nodiscard]] std::expected<KeyEvent, EncodingFault> ReadKeyEvent(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
