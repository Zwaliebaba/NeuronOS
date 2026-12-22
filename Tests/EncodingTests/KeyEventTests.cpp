// Tests/EncodingTests/KeyEventTests.cpp
#include "pch.h"
#include "Encoding/KeyEvent.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::KeyEvent;

[[nodiscard]] Crypto::Hash256 NameOfGroup(const Encoding::KeyGroup& _group)
{
  const auto name = Encoding::NameOf(_group);
  Assert::IsTrue(name.has_value());
  return *name;
}

[[nodiscard]] std::vector<Encoding::KeyGroup> ByName(Encoding::KeyGroup _one, Encoding::KeyGroup _two)
{
  std::vector<Encoding::KeyGroup> groups{std::move(_one), std::move(_two)};
  if (NameOfGroup(groups[1]) < NameOfGroup(groups[0]))
  {
    std::swap(groups[0], groups[1]);
  }
  return groups;
}

[[nodiscard]] KeyEvent Event(Encoding::KeyEventBody _body)
{
  return {.seen = {Name(0x21)}, .body = std::move(_body)};
}

[[nodiscard]] Encoding::Inception SampleInception()
{
  return {.rootKeys = ByName(RootOne(), RootTwo()),
          .fallbackCommitment = NameOfGroup(Fallback()),
          .recoveryKey = Pair(),
          .algorithms = {.signing = {1, 2}, .wrapping = {7}}};
}

[[nodiscard]] Encoding::AddDevice SampleNode()
{
  return {.role = Encoding::DeviceRole::Node,
          .nodePlace = Encoding::NodePlace::Rented,
          .isInteractive = false,
          .signingKeys = RootOne(),
          .unwrappingKeys = Pair()};
}

void RequireEvent(std::string_view _hex, std::string_view _nameHex, const KeyEvent& _event)
{
  RequireSample(_hex, _nameHex, Crypto::HashKind::KeyEvent, _event, Encoding::WriteKeyEvent, Encoding::ReadKeyEvent);
}

void RequireRefused(EncodingFault _fault, const KeyEvent& _event)
{
  RequireFault(_fault, Encoding::WriteKeyEvent(_event));
}

} // namespace

TEST_CLASS(KeyEventTests)
{
public:
  TEST_METHOD(TheEventsThatMakeAnIdentityAndItsDevices)
  {
    RequireEvent(SAMPLE_INCEPTION, SAMPLE_INCEPTION_HASH, {.seen = {}, .body = SampleInception()});
    RequireEvent(
      SAMPLE_ADD_HOME_DEVICE, SAMPLE_ADD_HOME_DEVICE_HASH,
      Event(Encoding::AddDevice{
        .role = Encoding::DeviceRole::Home, .nodePlace = {}, .isInteractive = true, .signingKeys = Pair(), .unwrappingKeys = RootOne()}));
    RequireEvent(SAMPLE_ADD_RENTED_NODE, SAMPLE_ADD_RENTED_NODE_HASH, {.seen = Position(), .body = SampleNode()});
  }

  TEST_METHOD(TheEventsOfASuspension)
  {
    RequireEvent(SAMPLE_SUSPEND, SAMPLE_SUSPEND_HASH,
                 Event(Encoding::SuspendDevice{
                   .signer = Signer(), .place = {.number = 7, .previous = Name(0x41)}, .device = Name(0x42), .cut = Link(5, 0x43)}));
    RequireEvent(SAMPLE_LIFT_ACCEPTING_NOTHING, SAMPLE_LIFT_ACCEPTING_NOTHING_HASH,
                 Event(Encoding::LiftSuspension{.device = Name(0x42), .accepted = Encoding::AcceptNothing{}}));
    RequireEvent(SAMPLE_LIFT_ACCEPTING_EVERYTHING, SAMPLE_LIFT_ACCEPTING_EVERYTHING_HASH,
                 Event(Encoding::LiftSuspension{.device = Name(0x42), .accepted = Encoding::AcceptEverything{}}));
    RequireEvent(SAMPLE_LIFT_ACCEPTING_UP_TO, SAMPLE_LIFT_ACCEPTING_UP_TO_HASH,
                 Event(Encoding::LiftSuspension{.device = Name(0x42), .accepted = Encoding::AcceptUpTo{.last = Link(6, 0x44)}}));
    RequireEvent(SAMPLE_ACCEPT_HELD_WORK, SAMPLE_ACCEPT_HELD_WORK_HASH,
                 Event(Encoding::AcceptHeldWork{.device = Name(0x42), .last = Link(9, 0x48)}));
  }

  TEST_METHOD(TheEventsOfARemoval)
  {
    const Encoding::Heir heir{.device = Name(0x45), .start = Link(4, 0x46)};
    RequireEvent(SAMPLE_REMOVE_WITHOUT_HEIR, SAMPLE_REMOVE_WITHOUT_HEIR_HASH,
                 Event(Encoding::RemoveDevice{.device = Name(0x42), .cut = {}, .heir = {}}));
    RequireEvent(SAMPLE_REMOVE_WITH_HEIR, SAMPLE_REMOVE_WITH_HEIR_HASH,
                 Event(Encoding::RemoveDevice{.device = Name(0x42), .cut = Link(5, 0x43), .heir = heir}));
    RequireEvent(SAMPLE_NAME_HEIR, SAMPLE_NAME_HEIR_HASH, Event(Encoding::NameHeir{.removedDevice = Name(0x42), .heir = heir}));
  }

  TEST_METHOD(TheEventsThatChangeKeysAndRules)
  {
    RequireEvent(SAMPLE_REPLACE_ROOT_KEY, SAMPLE_REPLACE_ROOT_KEY_HASH,
                 Event(Encoding::ReplaceRootKey{.removedKey = NameOfGroup(RootOne()), .addedKey = RootTwo()}));
    RequireEvent(SAMPLE_SWITCH_ROOT_KEYS, SAMPLE_SWITCH_ROOT_KEYS_HASH,
                 Event(Encoding::SwitchRootKeys{
                   .fallbackKey = Fallback(), .rootKeys = ByName(RootTwo(), Pair()), .nextFallbackCommitment = Name(0x47)}));
    RequireEvent(SAMPLE_LOWER_TIME_FLOOR, SAMPLE_LOWER_TIME_FLOOR_HASH,
                 Event(Encoding::LowerTimeFloor{.timeNanoseconds = START_NANOSECONDS}));
    RequireEvent(SAMPLE_SET_ALGORITHMS, SAMPLE_SET_ALGORITHMS_HASH,
                 Event(Encoding::SetAlgorithms{.algorithms = {.signing = {2}, .wrapping = {}}}));
    RequireEvent(SAMPLE_ROTATE_RECOVERY_KEY, SAMPLE_ROTATE_RECOVERY_KEY_HASH, Event(Encoding::RotateRecoveryKey{.recoveryKey = Pair()}));
  }

  TEST_METHOD(OnlyTheInceptionHasSeenNothing)
  {
    RequireRefused(EncodingFault::CountOutOfRange, {.seen = {Name(0x21)}, .body = SampleInception()});
    RequireRefused(EncodingFault::CountOutOfRange, {.seen = {}, .body = SampleNode()});
  }

  TEST_METHOD(WhatWasSeenIsInOneOrder)
  {
    RequireRefused(EncodingFault::NotInOrder, {.seen = {Name(0x22), Name(0x21)}, .body = SampleNode()});
    RequireRefused(EncodingFault::NotInOrder, {.seen = {Name(0x21), Name(0x21)}, .body = SampleNode()});
    RequireRefused(EncodingFault::NameMissing, {.seen = {Name(0)}, .body = SampleNode()});

    Encoding::LogPosition names{Name(0x22), Name(0x21), Name(0x22)};
    Encoding::SortNames(names);
    Assert::IsTrue(names == Position());
  }

  TEST_METHOD(RootKeysAreInOneOrder)
  {
    Encoding::Inception inception = SampleInception();
    std::ranges::reverse(inception.rootKeys);
    RequireRefused(EncodingFault::NotInOrder, {.seen = {}, .body = inception});
    inception.rootKeys = {RootOne(), RootOne()};
    RequireRefused(EncodingFault::NotInOrder, {.seen = {}, .body = inception});
    inception.rootKeys.clear();
    RequireRefused(EncodingFault::CountOutOfRange, {.seen = {}, .body = inception});
  }

  TEST_METHOD(AlgorithmsAreInOneOrder)
  {
    RequireRefused(EncodingFault::NotInOrder, Event(Encoding::SetAlgorithms{.algorithms = {.signing = {2, 1}, .wrapping = {}}}));
    RequireRefused(EncodingFault::UnknownNumber, Event(Encoding::SetAlgorithms{.algorithms = {.signing = {0}, .wrapping = {}}}));
    RequireRefused(EncodingFault::CountOutOfRange, Event(Encoding::SetAlgorithms{.algorithms = {.signing = {}, .wrapping = {1}}}));
  }

  TEST_METHOD(OnlyANodeHasAPlaceAndItIsNeverInteractive)
  {
    Encoding::AddDevice node = SampleNode();
    node.nodePlace.reset();
    RequireRefused(EncodingFault::Contradiction, Event(node));
    node = SampleNode();
    node.isInteractive = true;
    RequireRefused(EncodingFault::Contradiction, Event(node));
    node = SampleNode();
    node.role = Encoding::DeviceRole::Cache;
    RequireRefused(EncodingFault::Contradiction, Event(node));
    node.role = static_cast<Encoding::DeviceRole>(4);
    node.nodePlace.reset();
    RequireRefused(EncodingFault::UnknownNumber, Event(node));
  }

  TEST_METHOD(ALinkHasANumberAndAHashOrNeither)
  {
    Encoding::RemoveDevice removal{.device = Name(0x42), .cut = {.number = 3, .hash = {}}, .heir = {}};
    RequireRefused(EncodingFault::BadLink, Event(removal));
    removal.cut = {.number = 0, .hash = Name(1)};
    RequireRefused(EncodingFault::BadLink, Event(removal));
    // Up to nothing has a spelling already.
    RequireRefused(EncodingFault::BadLink,
                   Event(Encoding::LiftSuspension{.device = Name(0x42), .accepted = Encoding::AcceptUpTo{.last = {}}}));
    RequireRefused(EncodingFault::BadLink, Event(Encoding::AcceptHeldWork{.device = Name(0x42), .last = {}}));
  }

  TEST_METHOD(APlaceOnAChainNamesTheItemBefore)
  {
    Encoding::SuspendDevice suspension{.signer = Signer(), .place = {.number = 1, .previous = {}}, .device = Name(0x42), .cut = {}};
    Assert::IsTrue(Encoding::WriteKeyEvent(Event(suspension)).has_value());
    suspension.place = {.number = 0, .previous = {}};
    RequireRefused(EncodingFault::BadLink, Event(suspension));
    suspension.place = {.number = 1, .previous = Name(1)};
    RequireRefused(EncodingFault::BadLink, Event(suspension));
    suspension.place = {.number = 2, .previous = {}};
    RequireRefused(EncodingFault::BadLink, Event(suspension));
  }

  TEST_METHOD(AnHeirIsAnotherDeviceAndStartsNoHigherThanTheCut)
  {
    Encoding::RemoveDevice removal{
      .device = Name(0x42), .cut = Link(5, 0x43), .heir = Encoding::Heir{.device = Name(0x45), .start = Link(5, 0x43)}};
    Assert::IsTrue(Encoding::WriteKeyEvent(Event(removal)).has_value());
    removal.heir->start = Link(5, 0x44);
    RequireRefused(EncodingFault::Contradiction, Event(removal));
    removal.heir->start = Link(6, 0x44);
    RequireRefused(EncodingFault::Contradiction, Event(removal));
    removal.heir = Encoding::Heir{.device = Name(0x42), .start = {}};
    RequireRefused(EncodingFault::Contradiction, Event(removal));
    RequireRefused(EncodingFault::Contradiction,
                   Event(Encoding::NameHeir{.removedDevice = Name(0x42), .heir = {.device = Name(0x42), .start = {}}}));
  }

  TEST_METHOD(AKeyIsNotReplacedByItself)
  {
    RequireRefused(EncodingFault::Contradiction,
                   Event(Encoding::ReplaceRootKey{.removedKey = NameOfGroup(RootOne()), .addedKey = RootOne()}));
    RequireRefused(EncodingFault::Contradiction,
                   Event(Encoding::SwitchRootKeys{
                     .fallbackKey = Fallback(), .rootKeys = {RootOne()}, .nextFallbackCommitment = NameOfGroup(Fallback())}));
  }

  TEST_METHOD(ATimeIsOneAPortsClockCanSay)
  {
    RequireRefused(EncodingFault::TimeOutOfRange, Event(Encoding::LowerTimeFloor{.timeNanoseconds = 0}));
    RequireRefused(EncodingFault::TimeOutOfRange, Event(Encoding::LowerTimeFloor{.timeNanoseconds = std::uint64_t{1} << 63u}));
  }
};

} // namespace Neuron::EncodingTests
