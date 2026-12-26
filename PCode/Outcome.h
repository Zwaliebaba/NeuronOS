// PCode/Outcome.h
//
// The fixed outcomes of an operation that may involve another machine (Design/Failure.md, "Outcomes"), numbered 1 to
// 14 in the order of that table, and the details NeuronCore gives itself (Design/Components.md, "Writing an
// interface"). `calli` puts an outcome in the low half of a slot and its detail in the upper half.
//
// Apps/Nc/Nc.h, which an app includes, names the same numbers in C and can't include this one. NccCoreTests holds the two to
// each other by reading them as text, so every enumerator says its number (ADR-001).
#pragma once

#include <cstdint>

namespace Neuron::PCode
{

enum class Outcome : std::uint32_t
{
  Done = 1,
  NotYetSynced = 2,
  NotConfirmed = 3,
  WaitingForApproval = 4,
  NotAvailableOffline = 5,
  NotCommitted = 6,
  Conflict = 7,
  Busy = 8,
  Unreachable = 9,
  Rejected = 10,
  UnsupportedVersion = 11,
  NotTrusted = 12,
  TimedOut = 13,
  NeedsChecking = 14
};

inline constexpr std::uint32_t OUTCOME_FIRST = 1;
inline constexpr std::uint32_t OUTCOME_LAST = 14;

/// What happened to the effect. Every outcome states one of these three, so no caller infers it from a name.
enum class Effect : std::uint8_t
{
  None,
  Done,
  Unknown
};

[[nodiscard]] constexpr Effect EffectOf(Outcome _outcome) noexcept
{
  switch (_outcome)
  {
  case Outcome::Done:
  case Outcome::NotYetSynced:
    return Effect::Done;
  case Outcome::NotConfirmed:
  case Outcome::TimedOut:
  case Outcome::NeedsChecking:
    return Effect::Unknown;
  case Outcome::WaitingForApproval:
  case Outcome::NotAvailableOffline:
  case Outcome::NotCommitted:
  case Outcome::Conflict:
  case Outcome::Busy:
  case Outcome::Unreachable:
  case Outcome::Rejected:
  case Outcome::UnsupportedVersion:
  case Outcome::NotTrusted:
    return Effect::None;
  }
  // A number that is not an outcome. Nothing was promised about it, so nothing is assumed to have happened or not.
  return Effect::Unknown;
}

/// The details NeuronCore gives itself. Numbers 21 to 255 are kept for it, and an interface's own begin at 256.
enum class Detail : std::uint32_t
{
  None = 0,
  NoSuchHandle = 1,
  WrongInterface = 2,
  Closed = 3,
  OutOfOrder = 4,
  Unresolved = 5,
  NothingToRetry = 6,
  RetryDiffers = 7,
  BadValue = 8,
  TooLarge = 9,
  ResultTooLarge = 10,
  CapabilityInvalid = 11,
  CapabilityExpired = 12,
  CapabilityRevoked = 13,
  Faulted = 14,
  NotPublished = 15,  // no publication you signed holds the component
  LinkMismatch = 16,  // the app's links are not those its components declare
  NeverHappened = 17, // a lookup's: the write did not happen, and never will
  StillUnknown = 18,  // a lookup's: what became of the write is not known yet, or not to whoever was asked
  RetryAllowed = 19,  // `lookupi` on a write that may still be retried, which finds out and carries it out
  RestsOnItsWord = 20 // with a result: a machine that is not yours gave it answers that nobody checked (ADR-092)
};

inline constexpr std::uint32_t DETAIL_FIRST_OF_AN_INTERFACE = 256;

/// An outcome and its detail as `calli` leaves them in a slot: the outcome in the low half, the detail in the upper.
[[nodiscard]] constexpr std::uint64_t MakeResultWord(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return static_cast<std::uint64_t>(_outcome) | (static_cast<std::uint64_t>(_detail) << 32u);
}

} // namespace Neuron::PCode
