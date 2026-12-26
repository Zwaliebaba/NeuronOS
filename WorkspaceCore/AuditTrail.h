// WorkspaceCore/AuditTrail.h
//
// The audit trail as a person reads it (Design/Workspace.md, "Audit trail"; ADR-091): the logs of all your devices put
// together, and beside them what is not there. It takes what a store holds and says nothing of who may ask.
//
// Whoever calls this hands in versions whose changes count, each opened with the key of its epoch. What a device wrote
// into its own log is that device's word: one that was taken over writes there what it likes.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AuditBatch.h"

#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::WorkspaceCore
{

/// A version of a device's audit log.
struct LogVersion
{
  Crypto::Hash256 log{};
  Crypto::Hash256 device{}; // that signed the change
  /// The batch, without the byte that every content begins with. None where it could not be opened.
  std::optional<std::vector<std::uint8_t>> batch;
};

/// What is known of a device where agents could work, which is any that a delegation names or that has a log.
struct TrailDevice
{
  Crypto::Hash256 device{};
  /// Until when all that it wrote is known to be here: for this device now, once its log was flushed, and for another
  /// the time by this device's clock when something of it last came in, by whichever way. Zero where that was never.
  /// Its log is not said to be complete beyond this, whatever times it holds.
  std::uint64_t heardUntilNanoseconds = 0;
  bool isRemoved = false;
};

/// An intent that a write of a task's object names: the device that decides the task took it, whatever its log says.
struct TakenIntent
{
  Crypto::Hash256 task{};
  Crypto::Hash256 intent{};
  Crypto::Hash256 device{}; // that signed the write

  bool operator==(const TakenIntent&) const = default;
};

struct TrailEffect
{
  /// As the last row about it says. Where there is none, only the task and the intent are filled in.
  Encoding::AuditEffect effect;
  bool hasRow = true;
  /// That it ended, and how, is known. Where it is not, it may or may not have been carried out.
  bool isConfirmed = false;
  /// That the device whose log this is in signed the write that took the intent. Where it is not, either no such write
  /// was handed in, or another device took it: an heir says so of what it found, and so can one that was taken over.
  bool isByTaker = false;

  bool operator==(const TrailEffect&) const = default;
};

struct TrailEntry
{
  /// By the clock of its device, so two entries of two devices may stand the wrong way round. Zero for an effect that
  /// no row tells of: nothing says when it was.
  std::uint64_t atNanoseconds = 0;
  Crypto::Hash256 device{};
  std::variant<Encoding::AuditUse, TrailEffect> what;

  bool operator==(const TrailEntry&) const = default;
};

enum class TrailState : std::uint8_t
{
  Complete,    // up to `until`, all that its broker saw is here, but for what the other states say. Reads are the runtime's word
  Interrupted, // it stopped without writing. Uses in that time may be missing, for good
  Missing,     // versions of its log are not here yet, or could not be opened
  Doubled,     // two batches bear one number, or it has two logs: its store was put back from an old copy, or it was taken over
  Lost,        // it was removed. Nothing after `since` will come, and an agent may have worked there until its delegation ended
  NeverHeard   // it has no log here: either no agent ever worked there, or its log never came
};

struct TrailSpan
{
  TrailState state = TrailState::Complete;
  std::uint64_t sinceNanoseconds = 0; // zero where it is from the beginning
  std::uint64_t untilNanoseconds = 0; // zero where no end is known

  bool operator==(const TrailSpan&) const = default;
};

struct DeviceTrail
{
  Crypto::Hash256 device{};
  std::vector<TrailSpan> spans; // the interruptions and what is missing by their time, and last how far it reaches
  std::uint64_t uncounted = 0;  // uses and rows of effects that there was no room to name

  bool operator==(const DeviceTrail&) const = default;
};

struct AuditTrail
{
  std::vector<TrailEntry> entries;  // by time
  std::vector<DeviceTrail> devices; // by name
};

/// Puts it together. The order of what is handed in makes no difference.
[[nodiscard]] AuditTrail ReadTrail(std::span<const LogVersion> _versions, std::span<const TrailDevice> _devices,
                                   std::span<const TakenIntent> _taken) noexcept;

} // namespace Neuron::WorkspaceCore
