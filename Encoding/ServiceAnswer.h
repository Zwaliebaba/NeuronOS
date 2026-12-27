// Encoding/ServiceAnswer.h
//
// What every call between two of NeuronCore's own processes has in common (ADR-111). For each pair that shares a
// channel there is one header, which lists the calls either end serves:
//
//   Encoding/RuntimeInstanceCalls.h    the runtime and an instance
//   Encoding/RuntimeBrokerCalls.h      the runtime and the identity broker
//   Encoding/RuntimeStoreCalls.h       the runtime and the object store
//   Encoding/RuntimePlacementCalls.h   the runtime and the placement scheduler
//   Encoding/BrokerStoreCalls.h        the identity broker and the object store
//   Encoding/BrokerGateCalls.h         the identity broker and the network gate
//
// The launcher's are its own (Encoding/LauncherRecords.h).
//
// What one end asks of the other is a std::variant with one alternative for each call, and its answer has a variant
// with one alternative for each call too, in the same order. The deadline and the room for the answer are not in
// these records: the IPC carries both beside every call (ADR-044), and a call without an answer ends as Ipc/CallEvent.h
// says.
//
// Both ends are always of one build, and none of these records is stored or leaves the machine. So a layout here may
// change with any build, unlike the records of ADR-043, except for the parts that Encoding/ServiceParts.h names. A
// record of ADR-043 that travels in one is carried as its own bytes and read by its own reader.
#pragma once

#include "Encoding/CallRecord.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t SERVICE_CALLS_VERSION = 1;

/// The largest record the IPC carries, which Ipc/Frame.h states for itself as RECORD_BYTES_MAX.
inline constexpr std::size_t SERVICE_RECORD_BYTES_MAX = std::size_t{16} * 1024 * 1024;

/// How many elements a list in one of these records may have, where nothing else sets it. A longer list is asked for
/// in parts.
inline constexpr std::size_t SERVICE_LIST_MAX = 1024;

/// The first number of a ServiceDetail. The last is the one before PCode::DETAIL_FIRST_OF_AN_INTERFACE, and the numbers
/// below stay free for PCode::Detail.
inline constexpr std::uint32_t SERVICE_DETAIL_FIRST = 64;

/// Why a service did not do what another asked, where the outcome alone does not say. They stay between the services:
/// what an app is told is a PCode::Detail, and these numbers are outside that list's own. They are also below the
/// numbers of an interface (PCode::DETAIL_FIRST_OF_AN_INTERFACE): what stands there an app says, or a machine that is
/// not yours, and a person would read it as NeuronCore's word (ADR-111).
enum class ServiceDetail : std::uint32_t
{
  None = 0,
  NotKept = 68,               // the content is of an old version that this device gave up, as the object allows (ADR-130)
  ShapeDiffers = 69,          // a component is not what the manifest of its app says of it, so its instance did not start (ADR-142)
  NodeKeysRefused = 74,       // it is no storage node for this device: its keys are of yours, or of no accepted algorithm (ADR-131)
  NodeHasOtherUse = 75,       // it is this device's node for the other use already, and one machine for both checks nothing (ADR-131)
  DeviceWasRemoved = 76,      // the identity's log names these keys as a removed device's (ADR-076, ADR-131)
  ServesMachines = 77,        // a machine that stores for others does not become a device until it serves nobody (ADR-131)
  AgentStopped = 78,          // somebody stopped the agent, which is for good (ADR-090)
  AgentHasOtherScope = 79,    // the agent was given something else to do, and its scope never changes: make another agent
  TrailNotKept = 80,          // the audit trail could not note that an agent is at work, so the agent did nothing (ADR-091)
  EvidenceFails = 82,         // the evidence of a machine that is not yours is missing, doesn't hold or falls short (ADR-092)
  ResultDiffers = 83,         // the component was run again here on what the result is said to rest on, and gave another (ADR-092)
  RegionNotAllowed = 84,      // the task is limited to regions, and this is none of them (ADR-093)
  NodeIsOutside = 85,         // it is on the list of machines that are not yours, and becomes no storage node while it is (ADR-093)
  DeviceLocked = 86,          // this device is locked: its broker has no key, and serves the desk that unlocks it alone (ADR-144)
  WrongLockSecret = 87,       // no lock of that kind on this device opens for that secret (ADR-144)
  NoMoreTries = 88,           // what counts the guesses takes no more for now (ADR-144)
  NotHere = 192,              // the answerer holds nothing by that name
  ChunkMissing = 193,         // a manifest names a chunk that is not stored
  ManifestMissing = 194,      // a change names a manifest that neither came with it nor is stored
  ChainMoved = 195,           // the item does not follow the end of this device's chain
  HeadsMoved = 196,           // on an object one device decides: the change does not follow its head. The outcome is Conflict
  IntentKnown = 197,          // the intent has been served before, and its record comes with the answer
  NotDecidedHere = 198,       // another device decides the object, or is the only one that writes it
  NotAHost = 199,             // this device holds no hosting decision for the object that is in force
  DeviceUnknown = 200,        // no such device in the key-event log, or no address for it
  EgressRefused = 201,        // the egress check refused what was to be sent
  TooFarBehind = 202,         // the key-event log here lacks an event that the item cites
  NoRoom = 203,               // the store holds as much as it may. The outcome is NotCommitted
  EpochMissing = 204,         // a manifest names an epoch whose record is not stored, or is another object's
  EpochEnded = 205,           // a version is under an epoch this device may not write under now. Finding one again helps
  NoWrap = 206,               // a reader has no key this build wraps for, or the log accepts no way of wrapping it knows
  ViewNotFresh = 207,         // this device has heard too little of your other devices lately to take what was asked (ADR-077)
  NobodySitsHere = 208,       // asked of a device nobody sits at, which may not do it (ADR-076)
  EventSpent = 209,           // a key event the log has no use for as it stands (ADR-033, ADR-076)
  IdentityContested = 210,    // the two root keys contradict each other, and nothing a root key signs now would count (ADR-076)
  ApprovalNeeded = 213,       // it takes an approval by a root key, and none that is in force allows it
  TaskSensitive = 214,        // the task is sensitive, and a rented node hosts nothing of one, whatever was approved
  AlreadyEnded = 215,         // what is asked for again was given once and has been withdrawn
  SwitchWouldNotCount = 222,  // a switch as it was asked for would be void: the wrong fallback key, or no root key of its past
  RootKeyNotShown = 223,      // a root key that a switch names has not signed it, so nobody is known to hold it (ADR-078)
  AlgorithmsLockOut = 224,    // under the list asked for this device could sign nothing, or a root key approve nothing (ADR-079)
  DeviceNotYours = 225,       // this device is no device of yours any more: the event that added it is void (ADR-078)
  KeyIsNoRootKey = 226,       // the key to replace is no root key as this device judges: it was replaced already (ADR-151)
  TaskMismatch = 230,         // something that is named belongs to another task than the instance was started in (ADR-088)
  DecisionNeeded = 231,       // no export decision that is in force lets these fields leave for that destination (ADR-089)
  EffectNotApproved = 232,    // no approval that is in force lets this principal cause that effect there (ADR-089)
  AmountExceeded = 233,       // the approval's amount does not cover what the effect may spend, with what is reserved and spent
  PredecessorUnknown = 234,   // an heir can't tell whether the device that decided before it has sent this intent (ADR-088)
  NoWayOut = 235,             // nothing here reaches the destination, so nothing was sent
  NoMachineFits = 238,        // a constraint rules out every machine that was offered, and the answer says which (ADR-094)
  PictureRefused = 240,       // a list of NeuronCore's own breaks a rule of ADR-120, so the screen shows what it did (ADR-106)
  NoIdentity = 242,           // this machine is no device of anyone's yet: its broker checks nothing and signs nothing (ADR-125)
  LogTooLongToJoin = 243,     // the identity's key events are more than a machine that joins by a code takes (ADR-076)
  DeviceIsSuspended = 244,    // the keys to add are a suspended device's: a lift ends a suspension, no second adding (ADR-076)
  DeviceHasTheseKeys = 245,   // the keys to add are an accepted device's already: two devices never share keys (ADR-076)
  IntentForgotten = 248,      // the intent ends no later than one this device has forgotten, so its record may be gone (ADR-115)
  IntentNotEnded = 249,       // an intent was to be forgotten whose end the mark that came with it does not cover (ADR-115)
  RecoveryKeyNotOpened = 250, // no lock this device holds opens for that root key, kind and secret (ADR-136)
  RecoveryKeyShut = 251       // the recovery key's private half is not open here, and what was asked needs it open
};

/// How a call was answered. The outcome is one of the fixed ones and is about what the call asked for
/// (Design/Failure.md, "Outcomes"). Where its effect is done the results are there. Where it is anything else they are
/// there only if they say more about why, as the present heads do with Conflict.
template <class Results> struct ServiceAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0; // a ServiceDetail, or a PCode::Detail that is meant for the app
  std::optional<Results> results;

  bool operator==(const ServiceAnswer&) const = default;
};

/// Whether an answer's results are those of the call it is taken for. An answer for which this is false comes from an
/// end that broke the contract.
template <class Request, class Results>
[[nodiscard]] constexpr bool AnswersRequest(const ServiceAnswer<Results>& _answer, const Request& _request) noexcept
{
  return !_answer.results.has_value() || _answer.results->index() == _request.index();
}

} // namespace Neuron::Encoding
