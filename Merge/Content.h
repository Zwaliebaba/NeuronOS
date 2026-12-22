// Merge/Content.h
//
// The operations of one change to a merge object, as bytes (ADR-053): what a version's chunks hold. One list of
// operations has one spelling, and a reader refuses every other.
//
// An operation does not carry its own id. Its change is the one whose content this is, its number is its place in the
// list, and its height is worked out from the history by whoever reads. An operation it names is written as a number,
// when it is an earlier one of the same change, or as another change's hash and a number. Heights are never written:
// a signer does not get to state one.
#pragma once

#include "Merge/Map.h"
#include "Merge/OperationId.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace Neuron::Merge
{

inline constexpr std::uint16_t CONTENT_VERSION = 1;

/// The most bytes one change's content may have, and the most operations.
inline constexpr std::size_t CONTENT_BYTES_MAX = std::size_t{4} * 1024 * 1024;
inline constexpr std::size_t CONTENT_OPERATIONS_MAX = 65536;

enum class ContentFault : std::uint32_t
{
  None,
  /// The content states a version this build does not know. Nothing else in it was looked at.
  UnsupportedVersion,
  /// The bytes are not content of this version in its one spelling.
  Malformed,
  /// More bytes or more operations than the ceilings allow.
  TooLarge,
  /// Asked to write operations that are not one change's: they are not numbered from 0 in order, or do not share one
  /// change and one height.
  NotOneChange
};

/// Writes the operations of one change. Operation `i` has the id of number `i` in that change, whose hash is not
/// known when its content is written: any one stand-in hash will do, as long as every operation of the change carries
/// it and no other change is named by it. An operation on the object itself, whatever its kind, names `MAP_ROOT`.
[[nodiscard]] ContentFault WriteContent(std::span<const MapOperation> _operations, std::vector<std::uint8_t>& _outBytes) noexcept;

/// Reads the content of the change `_ownChange`, which is at `_ownHeight`. Each operation gets its id from those two
/// and its place. An operation named in another change gets that change's hash, its number and height 0, which
/// `SetHeights` then fills in: until it has, a merge type refuses the operation that names it.
[[nodiscard]] ContentFault ReadContent(std::span<const std::uint8_t> _bytes, const ChangeId& _ownChange, std::uint64_t _ownHeight,
                                       std::vector<MapOperation>& _outOperations) noexcept;

/// The changes whose heights `SetHeights` will ask for: every change named with height 0, in ascending order.
[[nodiscard]] std::vector<ChangeId> ChangesWithoutHeight(std::span<const MapOperation> _operations) noexcept;

/// Gives every name of height 0 the height `_heights` has for its change. False, with nothing changed, when a change
/// is missing from `_heights` or has height 0 there.
[[nodiscard]] bool SetHeights(std::span<MapOperation> _operations, const std::map<ChangeId, std::uint64_t>& _heights) noexcept;

} // namespace Neuron::Merge
