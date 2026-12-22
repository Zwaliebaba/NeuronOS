// Merge/ApplyResult.h
//
// What a merge type says of an operation it was handed (ADR-048). None of these depends on the order in which
// operations arrived, except that `Waiting` becomes `Applied` in effect once what was missing is there.
#pragma once

#include <cstdint>

namespace Neuron::Merge
{

enum class ApplyResult : std::uint32_t
{
  /// The operation is now in the object.
  Applied,
  /// The object already held this operation, and nothing changed.
  AlreadyApplied,
  /// The object already holds an operation of this id with other content. The first stays. An id's hash is the hash
  /// of the change that holds the operation, so this means the caller handed over something that was not signed.
  Mismatch,
  /// The operation breaks a rule that is judged from the operation alone, so every device refuses it: a name that
  /// does not point backwards, a list of names out of order or too long, a value too large, an id of height 0.
  Refused,
  /// The operation is of the wrong kind for the object it names, and has no effect on any device.
  WrongKind,
  /// The object the operation names is not here yet. The operation is kept, and takes effect when the object is.
  Waiting
};

} // namespace Neuron::Merge
