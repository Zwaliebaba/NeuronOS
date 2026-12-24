// Encoding/ServiceParts.h
//
// What more than one of the pairs in Encoding/ServiceAnswer.h speaks of.
//
// ServedIntent and ChainEntry are part of the object store's own record on disk too (Encoding/StoreRecord.h). A change
// to either is a new version of that record.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/CallRecord.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/SigningChain.h"
#include "Encoding/Token.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::Encoding
{

/// The most key events that one commit drops.
inline constexpr std::size_t DROPPED_KEY_EVENTS_MAX = 1024;

/// Opaque bytes a service has the object store keep, and the reply kept with an intent.
inline constexpr std::size_t KEPT_BYTES_MAX = std::size_t{1024} * 1024;
inline constexpr std::size_t KEPT_VALUES_PER_COMMIT_MAX = 16;

/// The values of a call to another machine, or of its answer. A kept intent and a kept reply hold them whole, with
/// their handles, in KEPT_BYTES_MAX. Anything larger is an object, and travels by its name.
inline constexpr std::size_t REMOTE_VALUES_BYTES_MAX = std::size_t{896} * 1024;

/// A capability as the identity broker found it.
struct GrantedCapability
{
  RemoteCapability capability;
  std::uint32_t rights = 0;                          // the token's: RIGHT_READ and its like
  std::optional<std::uint64_t> expiresAtNanoseconds; // none for a device's own authority, which does not expire

  bool operator==(const GrantedCapability&) const = default;
};

/// A record that is signed by itself, with the SignatureRecord over it.
struct SignedRecord
{
  std::vector<std::uint8_t> record;
  std::vector<std::uint8_t> signatures;

  bool operator==(const SignedRecord&) const = default;
};

/// One item of a device's signing chain, as its link is made (Encoding/SigningChain.h, LinkOf): what a commit says of an
/// item the store does not hold.
struct ChainEntry
{
  std::uint64_t number = 0;
  LinkKind kind = LinkKind::None; // what it is, which is in its link (ADR-129); a kind that was not set is none
  Crypto::Hash256 item{};         // its name
  Crypto::Hash256 previous{};     // the link before it; zeros for number 1, and for no other

  bool operator==(const ChainEntry&) const = default;
};

/// Items of one device's chain that follow each other, which FollowChain works the links out of. Whoever passes them on
/// proves nothing by it: they are the device's only if a link they lead to is one that the device signed.
struct ChainStretch
{
  ItemLink start;                // the link the first of them follows
  std::vector<LinkedItem> items; // their kinds and names, in order

  bool operator==(const ChainStretch&) const = default;
};

/// Bytes the object store keeps under a name for the service that gave them, and shows to no other. It can't read
/// them, so a service seals what is secret before it hands it over.
struct KeptValue
{
  Crypto::Hash256 name{};
  std::vector<std::uint8_t> bytes;

  bool operator==(const KeptValue&) const = default;
};

/// What a receiver keeps of an intent it has carried out (Design/Failure.md, "Intents and safe retries").
struct ServedIntent
{
  Crypto::Hash256 intent{};
  Principal caller;
  Crypto::Hash256 fingerprint{};
  std::uint64_t endsAtNanoseconds = 0; // it is not forgotten before
  std::vector<std::uint8_t> reply;     // the runtime's, sealed by it: the answer is content

  bool operator==(const ServedIntent&) const = default;
};

/// Why a commit was refused, beyond its detail. All of it is empty when it was not.
struct CommitRefusal
{
  std::vector<Crypto::Hash256> heads;      // with HeadsMoved: the present ones, in ascending order
  std::optional<ServedIntent> knownIntent; // with IntentKnown
  std::optional<ItemLink> chainEnd;        // with ChainMoved

  bool operator==(const CommitRefusal&) const = default;
};

/// A machine that may run an active object, in the hosting set's order.
struct HostCandidate
{
  Crypto::Hash256 device{};
  DeviceRole role = DeviceRole::Home;
  std::optional<NodePlace> nodePlace; // of a node, and of nothing else
  bool isThisDevice = false;
  bool isReachable = false; // when the broker last heard; a plan may go by it, and no outcome may
  /// There and back, as this device's session with it measures it now. None without a session, and for this device.
  std::optional<std::uint64_t> latencyMicroseconds = std::nullopt;

  bool operator==(const HostCandidate&) const = default;
};

} // namespace Neuron::Encoding
