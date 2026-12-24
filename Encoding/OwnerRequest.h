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
  Reserved7 = 7, // the same
  Lock = 8       // unlocking this device, the one desk a locked broker serves: Encoding/LockDesk.h (ADR-144)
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

/// A wish's kind is its place in this list, counted from 1. The switch, the accepted algorithms and the recovery key
/// are not asked for here yet.
using KeyEventWish = std::variant<AddDevice, LiftWish, RemoveWish, HeirWish, AcceptWish, LowerTimeFloor, ReplaceRootKey>;

/// Make the event for a wish, as `rootKey` is to sign it. Nothing is changed by it.
struct AskPrepare
{
  Crypto::Hash256 rootKey{}; // NameOf the root key that will sign
  KeyEventWish wish;

  bool operator==(const AskPrepare&) const = default;
};

/// Take an event with its signatures, as if another device had sent it: it is checked, judged and kept, and spreads from
/// here. Any key event may be submitted, also one that was prepared elsewhere.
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

using IdentityRequest = std::variant<AskPrepare, AskSubmit, AskSuspend, AskDevices>;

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

using IdentityResult = std::variant<EventPrepared, EventSubmitted, DeviceSuspended, DevicesKnown>;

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
