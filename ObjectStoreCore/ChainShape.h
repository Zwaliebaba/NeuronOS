// ObjectStoreCore/ChainShape.h
//
// What sync reads off the signing chains this store holds (ADR-062, ADR-063): the ways through a chain, how much of
// each is stored whole, what this store states of them to another, and how far another store's statement agrees with
// what is here. All of it is counted within what this device and the other share (ADR-118).
//
// A chain is one line as long as its device signs one item for each number. Where it signed two, the chain forks, and
// the store keeps both (ADR-054). The line is the way the store follows, along the entries it held first, and a branch
// is any other way from the first item to an end.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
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

/// What this device and another share, as the identity broker said it for one round or one message. Until it has
/// said anything, that is nothing.
class SharedObjects
{
public:
  SharedObjects() noexcept = default;
  explicit SharedObjects(const Encoding::SyncScope& _scope) noexcept;

  /// Between two home devices.
  [[nodiscard]] static SharedObjects Everything() noexcept;

  /// Whether both ends count this change among what they hold: every change of an object that is shared or withheld,
  /// and the creation of one that is only described.
  [[nodiscard]] bool Counts(const Crypto::Hash256& _name, const HeldChange& _change) const noexcept;

  /// Whether this change may be sent to the other device.
  [[nodiscard]] bool MayBeSent(const Crypto::Hash256& _name, const HeldChange& _change) const noexcept;

  /// Whether nothing but the creation of this object passes between the two.
  [[nodiscard]] bool IsOnlyDescribed(const Crypto::Hash256& _object) const noexcept;

  bool operator==(const SharedObjects&) const = default;

private:
  bool m_isEverything = false;
  std::map<Crypto::Hash256, Encoding::ScopeReach> m_objects;
};

/// Whether what stands behind an entry is stored here: a change, which is only here with its manifest and chunks, or
/// a key event.
[[nodiscard]] bool HoldsItemOf(const StoreIndex& _index, const Encoding::ChainEntry& _entry) noexcept;

/// The link that the entry at `_place` of a path makes. The place counts from zero.
[[nodiscard]] Encoding::ItemLink LinkAt(const Crypto::Hash256& _device, ChainPath _path, std::size_t _place) noexcept;

/// For each entry of a path, the items up to it and including it that are stored here: how many, and their names folded
/// together. A change counts only if the two devices share it. A key event does not count.
[[nodiscard]] std::vector<Sync::RecordDigest> ItemDigests(const StoreIndex& _index, ChainPath _path, const SharedObjects& _shared) noexcept;

/// The branches beside the line, each from number 1 to its end, in the order of their ends' links, and no more than
/// `_countMax` of them. Empty for a chain that does not fork.
[[nodiscard]] std::vector<std::vector<Encoding::ChainEntry>> SideBranches(const Crypto::Hash256& _device, const HeldChain& _chain,
                                                                          std::size_t _countMax) noexcept;

/// The numbers on each device's chain inside which this store vouches for no content: those of the versions it noted as
/// taken without content (ADR-130), whichever branch they are on. No more than Sync::CONTENT_SPANS_MAX for a chain: of
/// more, the two that are nearest are joined into one that covers what lies between, until they are few enough.
[[nodiscard]] std::map<Crypto::Hash256, std::vector<Sync::NumberSpan>> SpansWithoutContent(const StoreIndex& _index) noexcept;

/// What this store states of the chains it holds, in the order of the devices' names. `_examined` has, for a chain, the
/// link up to which the round that asks has been through what the other store offered.
[[nodiscard]] std::vector<Sync::ChainStatement> StateChains(const StoreIndex& _index,
                                                            const std::map<Crypto::Hash256, Encoding::ItemLink>& _examined,
                                                            const SharedObjects& _shared) noexcept;

/// The highest number at which a path has one of these stated places, with the same items stored here as the statement
/// says are stored there. Zero if there is none: the two then agree on nothing but the chain's beginning.
[[nodiscard]] std::uint64_t AgreedNumber(const Crypto::Hash256& _device, ChainPath _path, std::span<const Sync::RecordDigest> _digests,
                                         std::span<const Sync::StatedPlace> _places) noexcept;

} // namespace Neuron::ObjectStoreCore
