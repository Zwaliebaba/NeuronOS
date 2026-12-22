// Rules/KeyEventLog.h
//
// The rules that judge a key-event log (Design/Identity.md, "Concurrent identity events"; ADR-032, ADR-033). JudgeLog is a
// function of the events it is given and of nothing else: not of their order in the span, not of when they arrived
// and not of a clock (AGENTS.md R21, R25). Every device that holds the same events gets the same answer.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/KeyEvent.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Rules
{

/// Key events are judged in four layers, and no layer can fill another (ADR-033): 0 the inception and the switches,
/// 1 the replacements of a root key, 2 everything else a root key signs, 3 the suspensions, which devices sign.
inline constexpr std::size_t KEY_EVENT_LAYER_COUNT = 4;

/// The most events of each layer JudgeLog judges (AGENTS.md R16). A layer with more is not judged at all, and neither
/// is what rests on it; the layers above it are.
inline constexpr std::array<std::size_t, KEY_EVENT_LAYER_COUNT> KEY_EVENT_LAYER_CEILINGS{32, 512, 512, 512};

/// The most events JudgeLog takes at all: every layer full.
inline constexpr std::size_t KEY_EVENT_CEILING = 32 + 512 + 512 + 512;

/// The most suspensions one device has in force. Of more that are given, void ones included, those with the lowest
/// numbers stay, and of equal numbers those with the lower hash, so that every holder of the same events keeps the
/// same ones. The rest do not count toward the ceiling of their layer.
inline constexpr std::size_t SUSPENSIONS_PER_DEVICE_CEILING = 64;

[[nodiscard]] std::size_t LayerOf(KeyEventKind _kind) noexcept;

inline constexpr std::size_t NO_EVENT = static_cast<std::size_t>(-1);

struct JudgedLog;

enum class EventStanding : std::uint8_t
{
  /// Its signers had the authority to sign it, according to its past, and nothing voids it.
  Counts,
  /// Its signers did not have the authority, according to its past, or it asks for what its past does not allow.
  NotAuthorized,
  /// It was voided: by a removal that had not seen it, by a switch, by a conflict, or because what it rests on is void.
  Void,
  /// An event it rests on is not among those given or is not judged, or its layer holds more events than are judged.
  /// It is not judged and has no effect.
  Incomplete,
  /// A removal of a device that is void only because the identity is contested. Until a switch ends the contest the
  /// device stays removed and the cut holds, and nothing else the event says has effect: it names no heir (ADR-032).
  Kept,
  /// A suspension by a device that has signed more than one device may have in force. It is not judged and has no
  /// effect.
  Surplus
};

/// Whether the event at `_event` removes a device as things stand: a removal that counts or is kept.
[[nodiscard]] bool IsRemovalInForce(const JudgedLog& _log, std::size_t _event) noexcept;

enum class LogFault : std::uint32_t
{
  None,
  /// More events than every layer full. Nothing is judged.
  TooManyEvents,
  DuplicateEvent,
  /// A layer holds more events than its ceiling. `isLayerOverCeiling` says which; the rest is judged.
  LayerOverCeiling
};

/// A key-event log and what the rules make of it. JudgeLog fills it in and nothing else writes it.
struct JudgedLog
{
  LogFault fault = LogFault::None;
  std::array<bool, KEY_EVENT_LAYER_COUNT> isLayerOverCeiling{};
  /// The events, ordered by id. The lists are empty in these copies: what an event had seen is in `ancestors`.
  std::vector<KeyEvent> events;
  /// One per event, in the same order.
  std::vector<EventStanding> standings;
  /// One per event: 1 when the event can be left out. It has no effect, and a holder that drops it and takes it again
  /// whenever it is offered and would not be dropped ends with the same events as every other such holder (ADR-033).
  std::vector<std::uint8_t> isSpent;
  /// Row e, `wordCount` words long: bit a is set when event a is in the past of event e. The past of an event is what
  /// it rests on, all the way down, what it names, and the suspensions it reaches or keeps. It is not what those had
  /// seen or rest on.
  std::vector<std::uint64_t> ancestors;
  std::size_t wordCount = 0;
  /// Two events that rest on root authority conflict. Both are void, and so is everything that rests on root
  /// authority and that either of them had not seen.
  bool isContested = false;
  bool hasInception = false;
  std::array<Crypto::Hash256, 2> rootKeys{};
  Crypto::Hash256 fallbackCommitment{};
};

/// `_identity` is the hash of the inception event, which is what an identity is.
[[nodiscard]] JudgedLog JudgeLog(std::span<const KeyEvent> _events, const Crypto::Hash256& _identity) noexcept;

/// The place of an event in `_log.events`, or NO_EVENT.
[[nodiscard]] std::size_t FindEvent(const JudgedLog& _log, const Crypto::Hash256& _id) noexcept;

/// Whether `_earlier` is in the past of `_later`.
[[nodiscard]] bool HasSeen(const JudgedLog& _log, std::size_t _later, std::size_t _earlier) noexcept;

/// A position in the log: the events a signed item names, and no others. A name that is not held is not there.
struct LogPosition
{
  /// Bit e is set when event e is at the position.
  std::vector<std::uint64_t> contains;
};

[[nodiscard]] LogPosition PositionOf(const JudgedLog& _log, std::span<const Crypto::Hash256> _names) noexcept;
[[nodiscard]] bool Contains(const LogPosition& _position, std::size_t _event) noexcept;

struct DeviceStanding
{
  /// The event that would have added it is in the log.
  bool isKnown = false;
  /// That event counts: it is a device of yours, or was one until it was removed.
  bool isYours = false;
  bool isRemoved = false;
  /// A suspension of it stands: one that no lift reaches.
  bool isSuspended = false;
  DeviceRole role = DeviceRole::Home;
  bool isInteractive = false;
  bool isRented = false;
};

/// A device is named by the hash of the event that added it.
[[nodiscard]] DeviceStanding StandingOf(const JudgedLog& _log, const Crypto::Hash256& _device) noexcept;

/// How many devices are yours and not removed.
[[nodiscard]] std::size_t MemberCount(const JudgedLog& _log) noexcept;

struct Heir
{
  bool isNamed = false;
  Crypto::Hash256 device{};
  ChainLink start{};
  /// The event that names it: the removal, or a later event that names an heir.
  std::size_t namedBy = NO_EVENT;
};

/// The heir of a removed device. Where several events name one, the lowest start stands, and of equal starts the event
/// with the lower hash.
[[nodiscard]] Heir HeirOf(const JudgedLog& _log, const Crypto::Hash256& _removedDevice) noexcept;

/// Whether an event that counts names `_device` as the heir of `_removedDevice` and is not the one that stands.
[[nodiscard]] bool IsLosingHeir(const JudgedLog& _log, const Crypto::Hash256& _removedDevice, const Crypto::Hash256& _device) noexcept;

/// The latest time a root key has lowered the time floor to, by the lowest: UINT64_MAX when none has.
[[nodiscard]] std::uint64_t LoweredTimeFloor(const JudgedLog& _log) noexcept;

} // namespace Neuron::Rules
