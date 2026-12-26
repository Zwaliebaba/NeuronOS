// Encoding/SharedLayouts.h
//
// The layouts of what several records are made of: names, times, links, keys, principals and chunks.
// Like Encoding/Layout.h, this header is for the .cpp files of Encoding.
#pragma once

#include "Crypto/HashKind.h"
#include "Encoding/Credentials.h"
#include "Encoding/HardwareKind.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Layout.h"
#include "Encoding/Manifest.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/RegionName.h"
#include "Encoding/SigningChain.h"
#include "Encoding/Token.h"
#include "PCode/ComponentShape.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace Neuron::Encoding
{

template <> struct LastNumber<LinkKind>
{
  static constexpr LinkKind VALUE = LinkKind::BackupManifest;
};
template <> struct LastNumber<CredentialKind>
{
  static constexpr CredentialKind VALUE = CredentialKind::TaskRegions;
};

template <class Archive> void DescribeCredentialKind(Archive& _archive, typename Archive::template Field<CredentialKind>& _kind) noexcept
{
  _archive.Enumerated(_kind);
  _archive.Require(IsCredentialKind(_kind), EncodingFault::UnknownNumber);
}

/// What a port's wall clock can say: nanoseconds since 1970 in a signed 64-bit number.
inline constexpr std::uint64_t TIME_NANOSECONDS_MAX = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

[[nodiscard]] inline bool IsZero(const Crypto::Hash256& _hash) noexcept
{
  return _hash == Crypto::Hash256{};
}

/// A hash where something has to be named. Zeros are what a field holds that nobody filled in.
template <class Archive> void DescribeName(Archive& _archive, typename Archive::template Field<Crypto::Hash256>& _name) noexcept
{
  _archive.Hash(_name);
  _archive.Require(!IsZero(_name), EncodingFault::NameMissing);
}

/// Names that are a set: in ascending order, compared as bytes, and each once.
template <class Archive>
void DescribeNames(Archive& _archive, typename Archive::template Field<std::vector<Crypto::Hash256>>& _names, std::size_t _minCount,
                   std::size_t _maxCount) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_names, _minCount, _maxCount,
                [&_archive, &previous](auto& _name)
                {
                  DescribeName(_archive, _name);
                  // The first is above zeros too, since no name is zeros.
                  _archive.Require(previous < _name, EncodingFault::NotInOrder);
                  previous = _name;
                });
}

/// What an item of `_device` says it had seen. The event that added the device is named by the device's own name, so
/// naming it here would say it twice.
template <class Archive>
void DescribeLogPosition(Archive& _archive, typename Archive::template Field<LogPosition>& _position,
                         const Crypto::Hash256& _device) noexcept
{
  DescribeNames(_archive, _position, 0, LOG_POSITION_EVENTS_MAX);
  _archive.Require(!std::ranges::binary_search(_position, _device), EncodingFault::Contradiction);
}

/// Nanoseconds since 1970-01-01 00:00 UTC.
template <class Archive> void DescribeTime(Archive& _archive, typename Archive::template Field<std::uint64_t>& _timeNanoseconds) noexcept
{
  _archive.U64(_timeNanoseconds);
  _archive.Require(_timeNanoseconds >= 1 && _timeNanoseconds <= TIME_NANOSECONDS_MAX, EncodingFault::TimeOutOfRange);
}

/// When something was issued, and when it ends, which is later.
template <class Archive>
void DescribeLifetime(Archive& _archive, typename Archive::template Field<std::uint64_t>& _issuedAtNanoseconds,
                      typename Archive::template Field<std::uint64_t>& _expiresAtNanoseconds) noexcept
{
  DescribeTime(_archive, _issuedAtNanoseconds);
  DescribeTime(_archive, _expiresAtNanoseconds);
  _archive.Require(_issuedAtNanoseconds < _expiresAtNanoseconds, EncodingFault::TimeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ItemLink>& _link) noexcept
{
  _archive.U64(_link.number);
  _archive.Hash(_link.hash);
  _archive.Require((_link.number == 0) == IsZero(_link.hash), EncodingFault::BadLink);
}

/// A link that names an item, and not the place before the first.
template <class Archive> void DescribeItem(Archive& _archive, typename Archive::template Field<ItemLink>& _link) noexcept
{
  Describe(_archive, _link);
  _archive.Require(_link.number != 0, EncodingFault::BadLink);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainPlace>& _place) noexcept
{
  _archive.U64(_place.number);
  _archive.Hash(_place.previous);
  _archive.Require(_place.number != 0 && (_place.number == 1) == IsZero(_place.previous), EncodingFault::BadLink);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SigningDevice>& _signer) noexcept
{
  DescribeName(_archive, _signer.device);
  DescribeName(_archive, _signer.certificate);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Delegation>& _delegation) noexcept
{
  DescribeName(_archive, _delegation.token);
  _archive.Optional(_delegation.hostingDecision, [&_archive](auto& _decision) { DescribeName(_archive, _decision); });
}

/// Algorithm numbers in ascending order, each once. `_previous` starts at zero, which is never an algorithm.
template <class Archive>
void DescribeAlgorithm(Archive& _archive, typename Archive::template Field<std::uint32_t>& _algorithm, std::uint32_t& _previous) noexcept
{
  _archive.U32(_algorithm);
  _archive.Require(_algorithm != 0, EncodingFault::UnknownNumber);
  _archive.Require(_previous < _algorithm, EncodingFault::NotInOrder);
  _previous = _algorithm;
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyGroup>& _group) noexcept
{
  std::uint32_t previous = 0;
  _archive.List(_group.keys, 1, KEY_GROUP_KEYS_MAX,
                [&_archive, &previous](auto& _key)
                {
                  DescribeAlgorithm(_archive, _key.algorithm, previous);
                  _archive.Bytes(_key.bytes, 1, PUBLIC_KEY_BYTES_MAX);
                });
}

template <> struct LastNumber<DeviceRole>
{
  static constexpr DeviceRole VALUE = DeviceRole::Node;
};

template <> struct LastNumber<NodePlace>
{
  static constexpr NodePlace VALUE = NodePlace::Rented;
};

// What an event of the key-event log and a wish for one both say (Encoding/KeyEvent.h, Encoding/OwnerRequest.h).

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AddDevice>& _added) noexcept
{
  _archive.Enumerated(_added.role);
  const bool isNode = _added.role == DeviceRole::Node;
  _archive.Implied(_added.nodePlace, isNode, [&_archive](auto& _place) { _archive.Enumerated(_place); });
  _archive.Flag(_added.isInteractive);
  _archive.Require(!isNode || !_added.isInteractive, EncodingFault::Contradiction);
  Describe(_archive, _added.signingKeys);
  Describe(_archive, _added.unwrappingKeys);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AcceptUpTo>& _accepted) noexcept
{
  // Up to nothing would be a second spelling of AcceptNothing.
  DescribeItem(_archive, _accepted.last);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReplaceRootKey>& _replacement) noexcept
{
  DescribeName(_archive, _replacement.removedKey);
  Describe(_archive, _replacement.addedKey);
  _archive.Require(NameOf(_replacement.addedKey).value_or(Crypto::Hash256{}) != _replacement.removedKey, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LowerTimeFloor>& _floor) noexcept
{
  DescribeTime(_archive, _floor.timeNanoseconds);
}

/// The root keys of an identity, each a group, in ascending order of their names. A group that could not be written
/// has no name and has already been refused.
template <class Archive>
void DescribeRootKeys(Archive& _archive, typename Archive::template Field<std::vector<KeyGroup>>& _rootKeys) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_rootKeys, 1, ROOT_KEYS_MAX,
                [&_archive, &previous](auto& _rootKey)
                {
                  Describe(_archive, _rootKey);
                  const Crypto::Hash256 name = NameOf(_rootKey).value_or(Crypto::Hash256{});
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                });
}

template <class Archive>
void DescribeAlgorithms(Archive& _archive, typename Archive::template Field<std::vector<std::uint32_t>>& _algorithms,
                        std::size_t _minCount) noexcept
{
  std::uint32_t previous = 0;
  _archive.List(_algorithms, _minCount, ACCEPTED_ALGORITHMS_MAX,
                [&_archive, &previous](auto& _algorithm) { DescribeAlgorithm(_archive, _algorithm, previous); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AcceptedAlgorithms>& _algorithms) noexcept
{
  // An identity that accepts no signature could never change again. One that wraps nothing yet is allowed.
  DescribeAlgorithms(_archive, _algorithms.signing, 1);
  DescribeAlgorithms(_archive, _algorithms.wrapping, 0);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SetAlgorithms>& _change) noexcept
{
  Describe(_archive, _change.algorithms);
}

template <> struct LastNumber<PrincipalKind>
{
  static constexpr PrincipalKind VALUE = PrincipalKind::ActiveObject;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Principal>& _principal) noexcept
{
  _archive.Enumerated(_principal.kind);
  DescribeName(_archive, _principal.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ManifestChunk>& _chunk) noexcept
{
  DescribeName(_archive, _chunk.address);
  DescribeName(_archive, _chunk.epoch);
  DescribeName(_archive, _chunk.writer);
}

template <class Archive> void DescribeRegion(Archive& _archive, typename Archive::template Field<RegionName>& _region) noexcept
{
  _archive.Bytes(_region, 1, REGION_NAME_BYTES_MAX);
  _archive.Require(IsRegionName(_region), EncodingFault::UnknownNumber);
}

/// Regions that are a set: in ascending order, compared as bytes, and each once.
template <class Archive>
void DescribeRegions(Archive& _archive, typename Archive::template Field<std::vector<RegionName>>& _regions, std::size_t _minCount) noexcept
{
  RegionName previous;
  _archive.List(_regions, _minCount, REGIONS_MAX,
                [&_archive, &previous](auto& _region)
                {
                  DescribeRegion(_archive, _region);
                  _archive.Require(previous < _region, EncodingFault::NotInOrder);
                  previous = _region;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RegionLimit>& _limit) noexcept
{
  _archive.Flag(_limit.isLimited);
  DescribeRegions(_archive, _limit.regions, 0);
  _archive.Require(_limit.isLimited || _limit.regions.empty(), EncodingFault::Contradiction);
}

/// Where a machine is to be dialled.
template <class Archive> void DescribeAddress(Archive& _archive, typename Archive::template Field<PeerAddress>& _address) noexcept
{
  for (auto& octet : _address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_address.portNumber);
  _archive.Require(_address.portNumber != 0, EncodingFault::Contradiction);
}

template <> struct LastNumber<HardwareKind>
{
  static constexpr HardwareKind VALUE = HardwareKind::Gpu;
};

/// Numbers of a stated list in ascending order, so that none is there twice.
template <class Archive, class Numbers>
void DescribeNumbers(Archive& _archive, Numbers& _numbers, std::size_t _minCount, std::size_t _maxCount) noexcept
{
  std::uint8_t previous = 0;
  _archive.List(_numbers, _minCount, _maxCount,
                [&_archive, &previous](auto& _number)
                {
                  _archive.Enumerated(_number);
                  _archive.Require(previous < static_cast<std::uint8_t>(_number), EncodingFault::NotInOrder);
                  previous = static_cast<std::uint8_t>(_number);
                });
}

template <> struct LastNumber<PCode::InterfaceRole>
{
  static constexpr PCode::InterfaceRole VALUE = PCode::InterfaceRole::Named;
};

template <> struct LastNumber<PCode::LinkKind>
{
  static constexpr PCode::LinkKind VALUE = PCode::LinkKind::Splittable;
};

template <> struct LastNumber<PCode::OperationKind>
{
  static constexpr PCode::OperationKind VALUE = PCode::OperationKind::Write;
};

/// The interfaces of a component's shape, in the order the component lists them.
template <class Archive>
void DescribeInterfaces(Archive& _archive, typename Archive::template Field<std::vector<PCode::InterfaceShape>>& _interfaces) noexcept
{
  _archive.List(_interfaces, 0, PCode::SHAPE_INTERFACES_MAX,
                [&_archive](auto& _entry)
                {
                  _archive.Enumerated(_entry.role);
                  DescribeName(_archive, _entry.hash);
                  _archive.Enumerated(_entry.linkKind);
                  _archive.List(_entry.operations, 0, PCode::SHAPE_OPERATIONS_MAX,
                                [&_archive](auto& _operation) { _archive.Enumerated(_operation); });
                });
}

/// A whole shape: the interfaces, and what the component takes of memory.
template <class Archive> void DescribeShape(Archive& _archive, typename Archive::template Field<PCode::ComponentShape>& _shape) noexcept
{
  DescribeInterfaces(_archive, _shape.interfaces);
  _archive.U64(_shape.memoryBytes);
  _archive.U64(_shape.frameSlotCount);
}

} // namespace Neuron::Encoding
