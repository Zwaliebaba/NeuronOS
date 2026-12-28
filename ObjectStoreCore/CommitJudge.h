// ObjectStoreCore/CommitJudge.h
//
// Whether a commit fits with what the object store holds: that everything it names is here, that a write follows what
// it says it follows, and that a number is the next on its chain (ADR-054). Whether a signer had the authority is the
// identity broker's to say, and so is whether a change counts.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <cstdint>
#include <expected>
#include <map>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// Who answers for a commit.
enum class CommitOrigin : std::uint8_t
{
  /// This device makes it now: it goes on from the present state or is refused.
  Own = 1,
  /// It is settled: another device made it, or this store took it before. What is held already is passed over.
  Settled = 2
};

/// Why a commit was refused, with what the refused one needs to go on.
struct Refusal
{
  StoreFault fault = StoreFault::Unreadable;
  Encoding::CommitRefusal present;
};

/// Manifests by their names.
using ManifestsByName = std::map<Crypto::Hash256, std::vector<std::uint8_t>>;

/// What the broker says of its own writes as an heir (ADR-077): for a change, by its name, the last entry of its
/// object's order, which it has to follow.
using InheritedHeads = std::map<Crypto::Hash256, Crypto::Hash256>;

/// Whether a commit only takes away, so that a store that is full takes it too.
[[nodiscard]] bool IsDrop(const Encoding::StoreCommit& _commit) noexcept;

/// Judges a commit against what the index holds, and against `_manifests`, which are to be taken before it.
/// `_periodDays` is for how many days of the store's count a version has to have grown old before a note of this
/// store's own gives it up (ADR-130). `_self` is the device this store is of, where it knows: on any other device than
/// the one that decides an object, a version goes only on that device's word that it did not stand long.
[[nodiscard]] std::expected<JudgedCommit, Refusal> JudgeCommit(const StoreIndex& _index, const Encoding::StoreCommit& _commit,
                                                               CommitOrigin _origin, const ManifestsByName& _manifests,
                                                               const InheritedHeads& _inheritedHeads, std::uint64_t _periodDays,
                                                               const std::optional<Crypto::Hash256>& _self) noexcept;

} // namespace Neuron::ObjectStoreCore
