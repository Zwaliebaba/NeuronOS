// Encoding/KeyEvent.cpp
#include "pch.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

namespace
{

/// A group's name, or zeros for one that could not be written, which has already been refused.
[[nodiscard]] Crypto::Hash256 NameOrZeros(const KeyGroup& _group) noexcept
{
  return NameOf(_group).value_or(Crypto::Hash256{});
}

template <class Archive>
void DescribeRootKeys(Archive& _archive, typename Archive::template Field<std::vector<KeyGroup>>& _rootKeys) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_rootKeys, 1, ROOT_KEYS_MAX,
                [&_archive, &previous](auto& _rootKey)
                {
                  Describe(_archive, _rootKey);
                  const Crypto::Hash256 name = NameOrZeros(_rootKey);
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

template <class Archive>
void DescribeReaches(Archive& _archive, typename Archive::template Field<std::vector<SuspensionReach>>& _reaches,
                     std::size_t _minCount) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_reaches, _minCount, SUSPENSION_REACHES_MAX,
                [&_archive, &previous](auto& _reach)
                {
                  DescribeName(_archive, _reach.signer);
                  _archive.Require(previous < _reach.signer, EncodingFault::NotInOrder);
                  previous = _reach.signer;
                  _archive.U64(_reach.number);
                  _archive.Require(_reach.number != 0, EncodingFault::BadLink);
                });
}

/// Whether two lists, each in ascending order, name an event both.
[[nodiscard]] bool ShareAName(const std::vector<Crypto::Hash256>& _names, const std::vector<Crypto::Hash256>& _others) noexcept
{
  return std::ranges::any_of(_names, [&_others](const Crypto::Hash256& _name) { return std::ranges::binary_search(_others, _name); });
}

/// What a root key signs says what it rests on and what else its signer had seen. The reader finds both empty in any
/// other event, where they have no bytes.
template <class Archive> void DescribePast(Archive& _archive, typename Archive::template Field<KeyEvent>& _event) noexcept
{
  if (std::holds_alternative<Inception>(_event.body) || std::holds_alternative<SuspendDevice>(_event.body))
  {
    _archive.Require(_event.restsOn.empty() && _event.hadSeen.empty(), EncodingFault::Contradiction);
    return;
  }
  DescribeNames(_archive, _event.restsOn, 1, RESTS_ON_EVENTS_MAX);
  DescribeNames(_archive, _event.hadSeen, 0, HAD_SEEN_EVENTS_MAX);
  _archive.Require(!ShareAName(_event.restsOn, _event.hadSeen), EncodingFault::Contradiction);
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AcceptedAlgorithms>& _algorithms) noexcept
{
  // An identity that accepts no signature could never change again. One that wraps nothing yet is allowed.
  DescribeAlgorithms(_archive, _algorithms.signing, 1);
  DescribeAlgorithms(_archive, _algorithms.wrapping, 0);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Inception>& _inception) noexcept
{
  DescribeRootKeys(_archive, _inception.rootKeys);
  DescribeName(_archive, _inception.fallbackCommitment);
  Describe(_archive, _inception.recoveryKey);
  Describe(_archive, _inception.algorithms);
}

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

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SuspendDevice>& _suspension) noexcept
{
  Describe(_archive, _suspension.signer);
  Describe(_archive, _suspension.place);
  DescribeName(_archive, _suspension.device);
  Describe(_archive, _suspension.cut);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AcceptUpTo>& _accepted) noexcept
{
  // Up to nothing would be a second spelling of AcceptNothing.
  DescribeItem(_archive, _accepted.last);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LiftSuspension>& _lift) noexcept
{
  DescribeName(_archive, _lift.device);
  DescribeChoice(_archive, _lift.accepted);
  // A lift that ends no suspension would do nothing.
  DescribeReaches(_archive, _lift.reaches, 1);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Heir>& _heir) noexcept
{
  DescribeName(_archive, _heir.device);
  Describe(_archive, _heir.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RemoveDevice>& _removal) noexcept
{
  DescribeName(_archive, _removal.device);
  Describe(_archive, _removal.cut);
  _archive.Optional(_removal.heir,
                    [&_archive, &_removal](auto& _heir)
                    {
                      Describe(_archive, _heir);
                      _archive.Require(_heir.device != _removal.device, EncodingFault::Contradiction);
                      // The start is never above the cut, and at the cut's number it is the cut.
                      _archive.Require(_heir.start.number < _removal.cut.number || _heir.start == _removal.cut,
                                       EncodingFault::Contradiction);
                    });
  DescribeNames(_archive, _removal.keeps, 0, KEPT_SUSPENSIONS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NameHeir>& _naming) noexcept
{
  DescribeName(_archive, _naming.removedDevice);
  Describe(_archive, _naming.heir);
  _archive.Require(_naming.heir.device != _naming.removedDevice, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReplaceRootKey>& _replacement) noexcept
{
  DescribeName(_archive, _replacement.removedKey);
  Describe(_archive, _replacement.addedKey);
  _archive.Require(NameOrZeros(_replacement.addedKey) != _replacement.removedKey, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SwitchRootKeys>& _switch) noexcept
{
  Describe(_archive, _switch.fallbackKey);
  DescribeRootKeys(_archive, _switch.rootKeys);
  DescribeName(_archive, _switch.nextFallbackCommitment);
  _archive.Require(NameOrZeros(_switch.fallbackKey) != _switch.nextFallbackCommitment, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LowerTimeFloor>& _floor) noexcept
{
  DescribeTime(_archive, _floor.timeNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AcceptHeldWork>& _acceptance) noexcept
{
  DescribeName(_archive, _acceptance.device);
  DescribeItem(_archive, _acceptance.last);
  DescribeReaches(_archive, _acceptance.reaches, 0);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SetAlgorithms>& _change) noexcept
{
  Describe(_archive, _change.algorithms);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RotateRecoveryKey>& _rotation) noexcept
{
  Describe(_archive, _rotation.recoveryKey);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyEvent>& _event) noexcept
{
  _archive.ChoiceNumber(_event.body);
  DescribePast(_archive, _event);
  _archive.ChoiceBody(_event.body);
}

std::vector<Crypto::Hash256> WhatItRestsOn(const KeyEvent& _event)
{
  const auto* suspension = std::get_if<SuspendDevice>(&_event.body);
  if (suspension == nullptr)
  {
    return _event.restsOn;
  }
  if (suspension->signer.device == suspension->device)
  {
    return {suspension->device};
  }
  std::vector<Crypto::Hash256> names{suspension->signer.device, suspension->device};
  std::ranges::sort(names);
  return names;
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyEvent(const KeyEvent& _event) noexcept
{
  return WriteRecord(_event, KEY_EVENT_VERSION, KEY_EVENT_BYTES_MAX);
}

std::expected<KeyEvent, EncodingFault> ReadKeyEvent(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<KeyEvent>(_bytes, KEY_EVENT_VERSION, KEY_EVENT_BYTES_MAX);
}

} // namespace Neuron::Encoding
