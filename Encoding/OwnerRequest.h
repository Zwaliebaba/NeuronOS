// Encoding/OwnerRequest.h
//
// What the person at the screen asks of the identity broker, and what the broker answers (ADR-076). The screen's process
// hands the bytes to the runtime, the runtime carries them unread (Encoding/RuntimeBrokerCalls.h, OwnerAsks), and the
// broker reads them here.
//
// THE BYTES GIVE NO AUTHORITY. They may come from a screen or a runtime that was taken over. So a request is carried out
// only if any device of yours may do it alone, which is what only takes authority away, or if it carries the signature of
// a root key, which the broker checks as it would if the record had come from another device. Nothing in a request says
// who asks: the asker is the device the broker runs on. A request may arrive twice, and carrying it out again changes
// nothing.
//
// A request names a desk, and each desk reads its own body: the identity's is here, and the tasks' is in a file of its
// own, which this one does not know.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t OWNER_REQUEST_VERSION = 1;
inline constexpr std::uint16_t OWNER_ANSWER_VERSION = 1;
inline constexpr std::uint16_t IDENTITY_REQUEST_VERSION = 1;
inline constexpr std::uint16_t IDENTITY_RESULT_VERSION = 1;

/// What a desk is handed, and what it hands back. A request and an answer are a few bytes longer, and both fit
/// OWNER_RECORD_BYTES_MAX of Encoding/RuntimeBrokerCalls.h.
inline constexpr std::size_t OWNER_BODY_BYTES_MAX = std::size_t{4} * 1024 * 1024;
inline constexpr std::size_t OWNER_REQUEST_BYTES_MAX = OWNER_BODY_BYTES_MAX + 16;

/// Which part of the broker a request is for.
enum class OwnerDesk : std::uint8_t
{
  Identity = 1,  // your devices and root keys: the requests below
  Tasks = 2,     // tasks, sensitivity, hosting and approvals: Encoding/TaskRequests.h
  Reserved3 = 3, // given out in the build plan and not built yet: rejected until it is
  Pairing = 4,   // pairing a device by a code: Encoding/PairingRequest.h
  Backup = 5,    // storage nodes, the backup and coming back from it: Encoding/BackupDesk.h
  Reserved6 = 6, // given out in the build plan and not built yet
  Outside = 7,   // machines that are not yours, and a task's limit to regions: Encoding/OutsideDesk.h
  Lock = 8,      // unlocking this device, the one desk a locked broker serves: Encoding/LockDesk.h (ADR-144)
  RootKeys = 9   // root keys on security keys: Encoding/RootKeyDesk.h
};

struct OwnerRequest
{
  OwnerDesk desk = OwnerDesk::Identity;
  std::vector<std::uint8_t> body; // the desk's own record

  bool operator==(const OwnerRequest&) const = default;
};

/// The outcome is one of the fixed ones and is about what was asked for. The body is the desk's own, and is there when
/// the effect is done; with any other outcome it may be empty.
struct OwnerAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0; // a ServiceDetail
  std::vector<std::uint8_t> body;

  bool operator==(const OwnerAnswer&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerRequest(const OwnerRequest& _request) noexcept;
[[nodiscard]] std::expected<OwnerRequest, EncodingFault> ReadOwnerRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerAnswer(const OwnerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<OwnerAnswer, EncodingFault> ReadOwnerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

// ── The identity's desk: what you wish for ──
//
// An event that a root key signs is made in two steps, because the broker never holds a root key and only the broker
// knows what the event has to say beside your wish: what it rests on, what its signer has seen, where a cut is. First
// the wish is prepared into the event's bytes. Then the root key signs the hash of those bytes, as a key event, and the
// event is submitted with the signature.

/// Lift every suspension of a device that this device holds.
struct LiftWish
{
  Crypto::Hash256 device{};
  std::variant<AcceptNothing, AcceptEverything, AcceptUpTo> accepted;

  bool operator==(const LiftWish&) const = default;
};

/// Remove a device. The cut is the end of its chain as this device holds it. Where it is inherited, the heir is this
/// device, from the last link up to which this device's store holds every item: only a device itself knows what it holds.
struct RemoveWish
{
  Crypto::Hash256 device{};
  bool isInherited = false;
  std::vector<Crypto::Hash256> keeps; // the suspensions the removed device signed that stay, in ascending order

  bool operator==(const RemoveWish&) const = default;
};

/// Name this device the heir of a removed one, from the last link up to which its store holds every item.
struct HeirWish
{
  Crypto::Hash256 removedDevice{};

  bool operator==(const HeirWish&) const = default;
};

/// Accept work that is held for review, up to a link of the device's chain.
struct AcceptWish
{
  Crypto::Hash256 device{};
  ItemLink last;

  bool operator==(const AcceptWish&) const = default;
};

/// Switch to new root keys with the fallback key (Design/Identity.md, "The fallback key"; ADR-078). The switch names
/// every event this device holds but the ones listed here and what rests on them, and so voids those, and every event
/// this device has not seen. Only the public half of the fallback key is here: the key itself signs elsewhere, as a
/// root key does, and never reaches the broker.
struct SwitchWish
{
  KeyGroup fallbackKey;                     // the key the identity committed to, shown for the first time
  std::vector<KeyGroup> rootKeys;           // from then on, in ascending order of their names
  Crypto::Hash256 nextFallbackCommitment{}; // NameOf another fallback key, since this one is spent
  std::vector<Crypto::Hash256> notYours;    // the events held here that the switch leaves unnamed, in ascending order
  /// Root keys that were not yours, by name and in ascending order (ADR-148). Nothing that is kept of what one of them
  /// signed comes back, nor of a key that one of them brought in.
  std::vector<Crypto::Hash256> notYourKeys{};
  /// Devices that are to come back although they were removed or suspended when the log lost them, in ascending order.
  std::vector<Crypto::Hash256> broughtBack{};

  bool operator==(const SwitchWish&) const = default;
};

/// A wish's kind is its place in this list, counted from 1. The recovery key is not asked for here yet. SetAlgorithms
/// states the algorithms your devices accept from then on (ADR-079).
using KeyEventWish =
  std::variant<AddDevice, LiftWish, RemoveWish, HeirWish, AcceptWish, LowerTimeFloor, ReplaceRootKey, SwitchWish, SetAlgorithms>;

/// Make the event for a wish, as `rootKey` is to sign it. Nothing is changed by it. For a switch the key has to be a
/// root key in the past the switch names, which it may no longer be as the log stands.
struct AskPrepare
{
  Crypto::Hash256 rootKey{}; // NameOf the root key that will sign
  KeyEventWish wish;

  bool operator==(const AskPrepare&) const = default;
};

/// Take an event with its signatures, as if another device had sent it: it is checked, judged and kept, and spreads from
/// here. Any key event but a switch may be submitted, also one that was prepared elsewhere.
struct AskSubmit
{
  SignedRecord event;

  bool operator==(const AskSubmit&) const = default;
};

/// Suspend a device, which this device signs itself. Refused on a device nobody sits at.
struct AskSuspend
{
  Crypto::Hash256 device{};

  bool operator==(const AskSuspend&) const = default;
};

/// What this device knows of your devices.
struct AskDevices
{
  bool operator==(const AskDevices&) const = default;
};

/// Take a switch, with the signatures of the fallback key and of a root key of its past. A switch is the one event after
/// which a mistake can't be put right by a root key: if nobody holds the root keys it names, nothing changes your
/// identity again. So each of those keys has to have signed the switch too, here, before it is taken (ADR-078). Those
/// signatures are looked at and not kept: the event counts without them, as it does on every other device.
struct AskSubmitSwitch
{
  SignedRecord event;
  /// A SignatureRecord over the event's name, with a signature of every root key the switch names that is not the one
  /// that signed the event itself. Empty when there is no such key.
  std::vector<std::uint8_t> shown;

  bool operator==(const AskSubmitSwitch&) const = default;
};

/// What this device holds of your key-event log, event by event, for choosing what a switch leaves unnamed.
struct AskEvents
{
  /// As in a SwitchWish: what is kept of these keys' events is not listed.
  std::vector<Crypto::Hash256> notYourKeys{};
  /// The root keys that can be asked to sign where the question comes from, in ascending order. They are told of
  /// before others where not every root key fits the answer.
  std::vector<Crypto::Hash256> keysHere{};

  bool operator==(const AskEvents&) const = default;
};

using IdentityRequest = std::variant<AskPrepare, AskSubmit, AskSuspend, AskDevices, AskSubmitSwitch, AskEvents>;

// ── What the identity's desk answers, in the same order ──

struct EventPrepared
{
  std::vector<std::uint8_t> event; // a KeyEvent. The root key signs HashOf(HashKind::KeyEvent, these bytes)

  bool operator==(const EventPrepared&) const = default;
};

struct EventSubmitted
{
  RecordVerdict verdict = RecordVerdict::Taken;
  /// Whether the event counts as this device's log stands. Later events may change that.
  bool counts = false;

  bool operator==(const EventSubmitted&) const = default;
};

struct DeviceSuspended
{
  Crypto::Hash256 event{}; // the suspension: the new one, or the one of this device's that stood already

  bool operator==(const DeviceSuspended&) const = default;
};

inline constexpr std::size_t KNOWN_DEVICES_MAX = 512;

struct KnownDevice
{
  Crypto::Hash256 device{};
  DeviceRole role = DeviceRole::Home;
  bool isInteractive = false;
  bool isThisDevice = false;
  bool isRemoved = false;
  bool isSuspended = false;
  ItemLink chainEnd;                   // the end of its chain as this device holds it
  std::optional<Crypto::Hash256> heir; // of a removed device
  bool decidesNothing = false;         // a removed device whose line of heirs has stopped: what it decided is frozen

  bool operator==(const KnownDevice&) const = default;
};

struct DevicesKnown
{
  std::vector<KnownDevice> devices; // yours, the removed ones too, in ascending order of their names
  bool isContested = false;
  std::vector<Crypto::Hash256> rootKeys; // that count now, in ascending order

  bool operator==(const DevicesKnown&) const = default;
};

/// The most names in any list of what a switch would change: more than a key-event log holds.
inline constexpr std::size_t SWITCH_NAMES_MAX = 2048;
/// How many root keys a wish names as not yours. Keys that one of them brought in need no naming.
inline constexpr std::size_t NOT_YOUR_KEYS_MAX = 64;

/// A switch as it is to be signed, and what it would do to the log this device holds, worked out by the rules that will
/// judge it. It is shown before anything is signed. What this device has not seen is void after the switch too, and is
/// not here: no device can list what it does not hold.
struct SwitchPrepared
{
  std::vector<std::uint8_t> event; // a KeyEvent. The fallback key and the root key sign HashOf(HashKind::KeyEvent, these bytes)
  /// Whether this device has read, within the freshness period, the key events of another device of yours. Where it has
  /// not, more may be void after the switch than is listed.
  bool isViewFresh = false;
  bool endsContest = false;                   // the identity is contested now, and would not be
  std::vector<Crypto::Hash256> rootKeys;      // that count after it, in ascending order
  std::vector<Crypto::Hash256> rootKeysEnded; // root keys now and not after it: what they approved ends with them
  std::vector<Crypto::Hash256> devicesLost;   // yours now, and after it no device of yours: sessions, hosting and keys end
  std::vector<Crypto::Hash256> devicesBack;   // removed now, and after it not: remove again what is to stay removed
  /// Kept, and not brought back: they were removed or suspended when the log lost the event that said so.
  /// SwitchWish::broughtBack brings one back, as a device like any other.
  std::vector<Crypto::Hash256> devicesHeld{};
  std::vector<Crypto::Hash256> eventsVoided; // every event that counts or is kept now and would not, the above included

  bool operator==(const SwitchPrepared&) const = default;
};

/// One event of the log as this device holds it. The kind is the place of the event's body in KeyEventBody, from 1.
struct KnownEvent
{
  Crypto::Hash256 event{};
  std::uint8_t kind = 0;
  Crypto::Hash256 signer{};  // the root key, or for a suspension the device
  Crypto::Hash256 subject{}; // the device or the root key it is about; all zeros where it is about none
  Crypto::Hash256 added{};   // the root key that a replacement brings in; all zeros for every other event
  bool counts = false;
  bool isKept = false; // a removal that is in force only while the identity is contested

  bool operator==(const KnownEvent&) const = default;
};

/// How many root keys the list of events tells of: those that count, and those that the log or a kept event names.
inline constexpr std::size_t KNOWN_ROOT_KEYS_MAX = 64;
/// How many root keys a question about the events names as being at hand.
inline constexpr std::size_t KEYS_HERE_MAX = 16;
/// One for the inception and one for each switch. More than these are not told, the one that counts first.
inline constexpr std::size_t FALLBACK_COMMITMENTS_MAX = 16;

/// A root key that this device has heard of, whether it counts or not: for saying which were not yours, and for naming
/// in a switch the ones that stay.
struct KnownRootKey
{
  KeyGroup group;
  bool counts = false; // a root key as the log stands
  /// The replacement that named this one, and of several the one with the lowest name, and the root key that signed
  /// it. Both all zeros where no replacement that is held or kept names it: the inception's keys, and a switch's.
  Crypto::Hash256 namedBy{};
  Crypto::Hash256 broughtInBy{};

  bool operator==(const KnownRootKey&) const = default;
};

struct EventsKnown
{
  std::vector<KnownEvent> events; // in ascending order of their names
  bool isContested = false;
  /// In ascending order of their names. Where there are more than KNOWN_ROOT_KEYS_MAX: those that count, those that
  /// the inception or a switch that counts named, and those that the question said are at hand, before the others.
  std::vector<KnownRootKey> rootKeys{};
  std::uint32_t rootKeysLeftOut = 0; // how many more this device has heard of
  /// What the inception and every switch that this device holds committed to for a fallback key, in ascending order.
  /// Only who holds a fallback key adds one. The screen holds a key that is typed against these, so that a wrong paper
  /// is told before anything is written down for it (ADR-158). Whether a switch by that key counts, the rules say.
  std::vector<Crypto::Hash256> fallbackCommitments{};

  bool operator==(const EventsKnown&) const = default;
};

using IdentityResult = std::variant<EventPrepared, EventSubmitted, DeviceSuspended, DevicesKnown, SwitchPrepared, EventsKnown>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteIdentityRequest(const IdentityRequest& _request) noexcept;
[[nodiscard]] std::expected<IdentityRequest, EncodingFault> ReadIdentityRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteIdentityResult(const IdentityResult& _result) noexcept;
[[nodiscard]] std::expected<IdentityResult, EncodingFault> ReadIdentityResult(std::span<const std::uint8_t> _bytes) noexcept;

// ── The stand-in for the screen ──
//
// Until a screen is built, a development tool writes requests into a kept value of the broker's while the installation
// is stopped, and the broker carries each out once when it starts, and keeps the answers (ADR-076). The broker looks at
// the inbox only where its device keys lie open in the store or under a stand-in's lock (ADR-144), which is so for
// fixture keys and for nothing else.

inline constexpr Crypto::Hash256 KEPT_OWNER_INBOX{3};
inline constexpr Crypto::Hash256 KEPT_OWNER_OUTBOX{4};

inline constexpr std::uint16_t OWNER_INBOX_VERSION = 1;
inline constexpr std::uint16_t OWNER_OUTBOX_VERSION = 1;
inline constexpr std::size_t OWNER_INBOX_REQUESTS_MAX = 16;
/// A kept value's own ceiling is what one of these holds, so a request or an answer that is larger does not fit.
inline constexpr std::size_t OWNER_BOX_BYTES_MAX = KEPT_BYTES_MAX;

struct NumberedRecord
{
  std::uint64_t number = 0; // never zero
  std::vector<std::uint8_t> record;

  bool operator==(const NumberedRecord&) const = default;
};

/// Requests in ascending order of their numbers. The tool replaces the whole inbox, and numbers on from the last.
struct OwnerInbox
{
  std::vector<NumberedRecord> requests; // each an OwnerRequest

  bool operator==(const OwnerInbox&) const = default;
};

/// The answers to the latest requests, in ascending order of their numbers, and the number up to which requests were
/// carried out. A request whose number is not above it is passed over.
struct OwnerOutbox
{
  std::uint64_t doneThrough = 0;
  std::vector<NumberedRecord> answers; // each an OwnerAnswer

  bool operator==(const OwnerOutbox&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerInbox(const OwnerInbox& _inbox) noexcept;
[[nodiscard]] std::expected<OwnerInbox, EncodingFault> ReadOwnerInbox(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerOutbox(const OwnerOutbox& _outbox) noexcept;
[[nodiscard]] std::expected<OwnerOutbox, EncodingFault> ReadOwnerOutbox(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
