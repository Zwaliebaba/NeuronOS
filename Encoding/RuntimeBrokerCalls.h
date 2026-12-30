// Encoding/RuntimeBrokerCalls.h
//
// The calls between the runtime and the identity broker (ADR-111). The runtime holds instances, handles and content.
// The broker holds the keys, judges, numbers and signs, and is the only way out of the machine.
//
// Whatever takes a number on this device's signing chain is asked of the broker, which numbers it, signs it and has
// the object store commit it, before it answers or sends anything. What must become durable in the same step goes
// with the request.
//
// A call to an active object takes the same road wherever its host is. One whose receiver is this device comes back
// to the runtime as ServeCall without passing the gate.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Change.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Manifest.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/RegionName.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "Encoding/Token.h"
#include "PCode/ComponentShape.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::size_t HOSTS_MAX = 256;
/// The largest request of the person at the screen, and the largest answer to one: a record that holds 4 MiB, sealed.
inline constexpr std::size_t OWNER_RECORD_BYTES_MAX = std::size_t{4} * 1024 * 1024 + 16;

/// A key of the content cipher as a call carries it (Crypto/ContentCipher.h, CONTENT_KEY_BYTES). The channel between two
/// services of one installation is the only place it is ever written to.
using SecretKeyBytes = std::array<std::uint8_t, 32>;

// ── The runtime asks the broker ──

/// Which machines may run an active object, by the hosting decisions the broker holds that are in force.
struct FindHosts
{
  Crypto::Hash256 object{};

  bool operator==(const FindHosts&) const = default;
};

/// What a principal of this device's holds: what an activation or a started instance is handed.
struct FindCapabilities
{
  Principal holder;

  bool operator==(const FindCapabilities&) const = default;
};

/// Whether a holder still has a capability. *Rejected* with a PCode::Detail that says why not.
struct CheckCapability
{
  Principal holder;
  RemoteCapability capability;

  bool operator==(const CheckCapability&) const = default;
};

/// Calls an active object. The broker adds what a call between machines needs beyond this (Encoding/CallRecord.h),
/// makes the egress check, and answers with what the receiver said. *Unreachable* means that nothing was sent.
struct SendCall
{
  Principal caller;
  Crypto::Hash256 receiver{}; // a device, which may be this one
  RemoteCapability capability;
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  CallPurpose purpose;
  EvidencePolicy evidence = EvidencePolicy::Yours;
  std::vector<RemoteCapability> passedHandles;
  std::vector<std::uint8_t> values;
  /// Durable together with the call's link and before anything is sent: the runtime's own record that the intent has
  /// been sent, and to whom. Only with a first send; empty otherwise.
  std::vector<KeptValue> kept;
  /// The task of a program that runs as no object, which the runtime says: its label (Design/Execution.md, "Egress";
  /// ADR-088). Of a caller that is an active object the broker reads the task from the object's creation, and this is
  /// either left out or the same. The broker holds every object the call names against the task, and refuses one of
  /// another.
  std::optional<Crypto::Hash256> task;

  bool operator==(const SendCall&) const = default;
};

/// Writes a new version of an object. Its chunks are in the object store already. The broker makes the manifest and
/// the change, because both hold the number that only it gives. *Conflict* where one device decides the object and
/// the change does not follow its head.
struct CommitVersion
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> follows; // in ascending order
  std::optional<Delegation> delegation; // where the write is an agent's or an active object's
  std::optional<Crypto::Hash256> intent;
  std::uint32_t objectType = 0;
  std::uint32_t contentVersion = 0;
  std::vector<ManifestChunk> chunks;
  std::optional<ServedIntent> served; // durable in the same step as the effect (AGENTS.md R22)
  std::vector<KeptValue> kept;        // and so are these

  bool operator==(const CommitVersion&) const = default;
};

/// Which of these changes count, by the key-event log and the chains as the broker holds them now.
struct JudgeChanges
{
  std::vector<std::vector<std::uint8_t>> changes; // Change records

  bool operator==(const JudgeChanges&) const = default;
};

/// Answered once a round trip with the device succeeds, and otherwise ends at its deadline. This is how work that
/// waits for a machine learns that the way is open again.
struct AwaitDevice
{
  Crypto::Hash256 device{};

  bool operator==(const AwaitDevice&) const = default;
};

/// The key of one epoch of an object, which the broker unwraps for the runtime (ADR-072). Without `epoch` it is the one
/// to write under now, and the broker starts one where none will do: the runtime names it beside each chunk it encrypts,
/// and a chunk that a new version keeps from an older one keeps the epoch and the writer it had. With `epoch` it is that
/// one, to read what a manifest says was encrypted under it, and asks for no right to write. The object need not be the
/// one that is being served.
struct FindEpoch
{
  Crypto::Hash256 object{};
  std::optional<Crypto::Hash256> epoch;

  bool operator==(const FindEpoch&) const = default;
};

/// The key the runtime seals its own records with before the object store keeps them (ADR-073).
struct FindKeepingKey
{
  bool operator==(const FindKeepingKey&) const = default;
};

/// What the person at the screen asks of the broker. The runtime carries it and doesn't read it, as signed records travel.
struct OwnerAsks
{
  std::vector<std::uint8_t> request;

  bool operator==(const OwnerAsks&) const = default;
};

/// Creates an object, which has no content yet. The broker makes the change, whose hash is the object's name. Nothing is
/// created that this device could not write: a merge object, or one that this device decides or writes. A task is always
/// decided by one device. An active object is made for a task and is bound to an app that is known here. That its
/// component is one the app published is judged whenever it is run (ADR-097), not here.
struct CommitCreation
{
  CreateObject creation;
  std::vector<KeptValue> kept; // durable in the same step, so that the runtime can find what it made after a crash

  bool operator==(const CommitCreation&) const = default;
};

/// Asked before each read of an object that a program makes as an agent (ADR-091): whether the agent may read it now, on
/// this device. The broker has counted the read before it says yes, and the runtime gives nothing out before that. So a
/// read shows in the audit trail, and an agent that was stopped reads nothing more here.
struct ReadAsAgent
{
  Crypto::Hash256 agent{};
  Crypto::Hash256 object{};

  bool operator==(const ReadAsAgent&) const = default;
};

/// What the runtime knows of the seat at a device that a person unlocked (ADR-144, "Two layers").
enum class SeatState : std::uint8_t
{
  Taken = 1, // somebody typed or moved the pointer since the runtime last said so
  Left = 2   // the person locks the device, or the platform says that the seat was left
};

/// Says how the seat stands. The broker locks a device that a person unlocked when it is told that the seat was left,
/// and when nobody has told it for a while that the seat is taken: the broker holds the keys, so it keeps that time, and
/// a runtime or a screen that hangs keeps no device open. A broker that is locked answers it like everything else.
struct TellSeat
{
  SeatState seat = SeatState::Taken;

  bool operator==(const TellSeat&) const = default;
};

using RuntimeToBroker = std::variant<FindHosts, FindCapabilities, CheckCapability, SendCall, CommitVersion, JudgeChanges, AwaitDevice,
                                     FindEpoch, FindKeepingKey, OwnerAsks, CommitCreation, ReadAsAgent, TellSeat>;

/// Whether the task an object belongs to is sensitive, as far as the broker can tell now.
enum class TaskSensitivity : std::uint8_t
{
  Unknown = 1, // the object names no task, or its creation is not here
  NotSensitive = 2,
  Sensitive = 3
};

struct HostsFound
{
  std::vector<HostCandidate> hosts;                       // in the hosting set's order
  TaskSensitivity sensitivity = TaskSensitivity::Unknown; // of the object's task, for whoever plans where it runs
  RegionLimit limit;                                      // of the same task, by what this device holds

  bool operator==(const HostsFound&) const = default;
};

/// `view` counts the broker's views of your identity: whatever was found under one is asked again once ViewChanged
/// has named a later one.
struct CapabilitiesFound
{
  std::uint64_t view = 0;
  std::vector<GrantedCapability> capabilities;

  bool operator==(const CapabilitiesFound&) const = default;
};

struct CapabilityChecked
{
  std::uint64_t view = 0;
  GrantedCapability granted;

  bool operator==(const CapabilityChecked&) const = default;
};

struct CallAnswered
{
  bool isWorkOwed = false;
  std::vector<GrantedCapability> handles;
  std::vector<std::uint8_t> values;

  bool operator==(const CallAnswered&) const = default;
};

struct VersionCommitted
{
  std::optional<ItemLink> change; // the change's place on this device's chain and its name; none when it was refused
  CommitRefusal refusal;

  bool operator==(const VersionCommitted&) const = default;
};

enum class ChangeVerdict : std::uint8_t
{
  Admitted = 1,
  Held = 2,    // for review: above its signer's cut
  Refused = 3, // its signer never had the authority, or it is not on its signer's chain
  NotYet = 4   // the broker lacks an event or a link that judging it takes
};

struct ChangesJudged
{
  std::uint64_t view = 0;
  std::vector<ChangeVerdict> verdicts; // one for each change, in the same order

  bool operator==(const ChangesJudged&) const = default;
};

struct DeviceReached
{
  bool operator==(const DeviceReached&) const = default;
};

struct EpochFound
{
  Crypto::Hash256 epoch{};  // the name of its record
  Crypto::Hash256 writer{}; // this device
  /// The epoch's key. A secret: whoever reads this puts it where it is wiped (Crypto/SecretBytes.h) and drops the record.
  SecretKeyBytes key{};

  bool operator==(const EpochFound&) const = default;
};

struct KeepingKeyFound
{
  SecretKeyBytes key{}; // a secret, as an epoch's key is
  /// What the broker takes the time to be, as with every call it hands over (ServeCall). The runtime has asked for the
  /// key before it does anything, so it has a time before it judges or forgets anything. Never zero.
  std::uint64_t timeNanoseconds = 0;

  bool operator==(const KeepingKeyFound&) const = default;
};

struct OwnerAnswered
{
  std::vector<std::uint8_t> answer; // as unread as the request

  bool operator==(const OwnerAnswered&) const = default;
};

struct ReadAllowed
{
  bool operator==(const ReadAllowed&) const = default;
};

struct ObjectCreated
{
  std::optional<ItemLink> change; // its place on this device's chain, and the object's name; none when it was refused
  CommitRefusal refusal;

  bool operator==(const ObjectCreated&) const = default;
};

struct SeatTold
{
  /// The broker goes by it: a person unlocked this device, so it locks when the seat is left, which is now where that
  /// was told, and it ends for that and the device starts again locked. False where there is nothing to lock with: the
  /// machine's lock opens by itself, or it has none.
  bool isKept = false;

  bool operator==(const SeatTold&) const = default;
};

using RuntimeToBrokerAnswer =
  ServiceAnswer<std::variant<HostsFound, CapabilitiesFound, CapabilityChecked, CallAnswered, VersionCommitted, ChangesJudged, DeviceReached,
                             EpochFound, KeepingKeyFound, OwnerAnswered, ObjectCreated, ReadAllowed, SeatTold>>;

// ── The broker asks the runtime ──

/// A call for an active object here, from any of your machines, this one included. The broker has checked the caller,
/// the capability, and that this device is a host. An intent that was served before is the runtime's to recognize.
struct ServeCall
{
  Crypto::Hash256 callerDevice{};
  Principal caller;
  GrantedCapability capability; // of the object that is called
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  CallPurpose purpose;
  EvidencePolicy evidence = EvidencePolicy::Yours;
  Crypto::Hash256 fingerprint{}; // FingerprintOf the call as it was signed
  /// Whether this device is the one the intent is bound to, as the caller signed. Only a retry or a lookup can come elsewhere.
  bool isBoundHere = true;
  std::vector<GrantedCapability> passedHandles;
  std::vector<std::uint8_t> values;
  /// What the broker took the time to be when it handed the call over: never behind its time floor (ADR-115). The runtime
  /// judges the end of the intent by it, and not by a clock of its own. Never zero.
  std::uint64_t timeNanoseconds = 0;

  bool operator==(const ServeCall&) const = default;
};

/// The key-event log, a token or a hosting decision changed, or one expired. The runtime asks again about each
/// handle it holds and each object it has open.
struct ViewChanged
{
  std::uint64_t view = 0;

  bool operator==(const ViewChanged&) const = default;
};

/// Runs a component again that a machine which isn't yours says it ran (ADR-092), with nothing beside what is in here. A
/// call it makes is answered from `answers`, in their order, or not at all: it holds no capability, reads no clock, and
/// nothing it does is kept.
struct CheckResult
{
  std::vector<std::uint8_t> component;
  PCode::ComponentShape shape; // as the order had it; only the instance holds the component against it (ADR-142)
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  std::vector<std::uint8_t> values;
  std::vector<RecordedAnswer> answers;
  // What the machine says came of it.
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::vector<std::uint8_t> result;

  bool operator==(const CheckResult&) const = default;
};

using BrokerToRuntime = std::variant<ServeCall, ViewChanged, CheckResult>;

struct CallServed
{
  bool isWorkOwed = false; // only ever with Outcome::Done
  std::vector<RemoteCapability> handles;
  std::vector<std::uint8_t> values;

  bool operator==(const CallServed&) const = default;
};

struct ViewTaken
{
  bool operator==(const ViewTaken&) const = default;
};

/// Only once it ran here to an end. Where it did not, the answer's outcome says why, and nothing is known of the result.
struct ResultChecked
{
  bool isSame = false;

  bool operator==(const ResultChecked&) const = default;
};

using BrokerToRuntimeAnswer = ServiceAnswer<std::variant<CallServed, ViewTaken, ResultChecked>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToBroker(const RuntimeToBroker& _request) noexcept;
[[nodiscard]] std::expected<RuntimeToBroker, EncodingFault> ReadRuntimeToBroker(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteRuntimeToBrokerAnswer(const RuntimeToBrokerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<RuntimeToBrokerAnswer, EncodingFault> ReadRuntimeToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToRuntime(const BrokerToRuntime& _request) noexcept;
[[nodiscard]] std::expected<BrokerToRuntime, EncodingFault> ReadBrokerToRuntime(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteBrokerToRuntimeAnswer(const BrokerToRuntimeAnswer& _answer) noexcept;
[[nodiscard]] std::expected<BrokerToRuntimeAnswer, EncodingFault> ReadBrokerToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
