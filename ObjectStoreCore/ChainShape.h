// ObjectStoreCore/ChainShape.h
//
// What sync reads off the signing chains this store holds (ADR-062, ADR-063): the ways through a chain, how much of
// each is stored whole, what this store states of them to another, and how far another store's statement agrees with
// what is here.
//
// A chain is one line as long as its device signs one item for each number. Where it signed two, the chain forks, and
// the store keeps both (ADR-054). The line is the way the store follows, along the entries it held first, and a branch
// is any other way from the first item to an end.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// Entries from number 1 on, each following the one before it.
using ChainPath = std::span<const Encoding::ChainEntry>;

/// Whether what stands behind an entry is stored here: a change, which is only here with its manifest and chunks, or
/// a key event.
[[nodiscard]] bool HoldsItemOf(const StoreIndex& _index, const Encoding::ChainEntry& _entry) noexcept;

/// The link that the entry at `_place` of a path makes. The place counts from zero.
[[nodiscard]] Encoding::ItemLink LinkAt(const Crypto::Hash256& _device, ChainPath _path, std::size_t _place) noexcept;

/// For each entry of a path, the items up to it and including it that are stored here: how many, and their names folded
/// together.
[[nodiscard]] std::vector<Sync::RecordDigest> ItemDigests(const StoreIndex& _index, ChainPath _path) noexcept;

/// The branches beside the line, each from number 1 to its end, in the order of their ends' links, and no more than
/// `_countMax` of them. Empty for a chain that does not fork.
[[nodiscard]] std::vector<std::vector<Encoding::ChainEntry>> SideBranches(const Crypto::Hash256& _device, const HeldChain& _chain,
                                                                          std::size_t _countMax) noexcept;

/// What this store states of the chains it holds, in the order of the devices' names. `_examined` has, for a chain, the
/// link up to which the round that asks has been through what the other store offered.
[[nodiscard]] std::vector<Sync::ChainStatement> StateChains(const StoreIndex& _index,
                                                            const std::map<Crypto::Hash256, Encoding::ItemLink>& _examined) noexcept;

/// The highest number at which a path has one of these stated places, with the same items stored here as the statement
/// says are stored there. Zero if there is none: the two then agree on nothing but the chain's beginning.
[[nodiscard]] std::uint64_t AgreedNumber(const Crypto::Hash256& _device, ChainPath _path, std::span<const Sync::RecordDigest> _digests,
                                         std::span<const Sync::StatedPlace> _places) noexcept;

} // namespace Neuron::ObjectStoreCore
