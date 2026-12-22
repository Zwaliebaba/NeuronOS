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
  return {.restsOn = {Name(0x21)}, .hadSeen = {}, .body = std::move(_body)};
}

/// An inception or a suspension, which has neither list.
[[nodiscard]] KeyEvent Alone(Encoding::KeyEventBody _body)
{
  return {.restsOn = {}, .hadSeen = {}, .body = std::move(_body)};
}

/// How far a lift reaches in the samples.
[[nodiscard]] std::vector<Encoding::SuspensionReach> Reaches()
{
  return {{.signer = Name(0x11), .number = 7}};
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
    RequireEvent(SAMPLE_INCEPTION, SAMPLE_INCEPTION_HASH, Alone(SampleInception()));
    RequireEvent(
      SAMPLE_ADD_HOME_DEVICE, SAMPLE_ADD_HOME_DEVICE_HASH,
      Event(Encoding::AddDevice{
        .role = Encoding::DeviceRole::Home, .nodePlace = {}, .isInteractive = true, .signingKeys = Pair(), .unwrappingKeys = RootOne()}));
    RequireEvent(SAMPLE_ADD_RENTED_NODE, SAMPLE_ADD_RENTED_NODE_HASH,
                 {.restsOn = Position(), .hadSeen = {Name(0x23), Name(0x24)}, .body = SampleNode()});
  }

  TEST_METHOD(TheEventsOfASuspension)
  {
    RequireEvent(SAMPLE_SUSPEND, SAMPLE_SUSPEND_HASH,
                 Alone(Encoding::SuspendDevice{
                   .signer = Signer(), .place = {.number = 7, .previous = Name(0x41)}, .device = Name(0x42), .cut = Link(5, 0x43)}));
    RequireEvent(SAMPLE_LIFT_ACCEPTING_NOTHING, SAMPLE_LIFT_ACCEPTING_NOTHING_HASH,
                 Event(Encoding::LiftSuspension{.device = Name(0x42), .accepted = Encoding::AcceptNothing{}, .reaches = Reaches()}));
    RequireEvent(SAMPLE_LIFT_ACCEPTING_EVERYTHING, SAMPLE_LIFT_ACCEPTING_EVERYTHING_HASH,
                 Event(Encoding::LiftSuspension{.device = Name(0x42),
                                                .accepted = Encoding::AcceptEverything{},
                                                .reaches = {{.signer = Name(0x11), .number = 7}, {.signer = Name(0x13), .number = 2}}}));
    RequireEvent(
      SAMPLE_LIFT_ACCEPTING_UP_TO, SAMPLE_LIFT_ACCEPTING_UP_TO_HASH,
      Event(Encoding::LiftSuspension{.device = Name(0x42), .accepted = Encoding::AcceptUpTo{.last = Link(6, 0x44)}, .reaches = Reaches()}));
    RequireEvent(SAMPLE_ACCEPT_HELD_WORK, SAMPLE_ACCEPT_HELD_WORK_HASH,
                 Event(Encoding::AcceptHeldWork{.device = Name(0x42), .last = Link(9, 0x48), .reaches = Reaches()}));
  }

  TEST_METHOD(TheEventsOfARemoval)
  {
    const Encoding::Heir heir{.device = Name(0x45), .start = Link(4, 0x46)};
    RequireEvent(SAMPLE_REMOVE_WITHOUT_HEIR, SAMPLE_REMOVE_WITHOUT_HEIR_HASH,
                 Event(Encoding::RemoveDevice{.device = Name(0x42), .cut = {}, .heir = {}, .keeps = {}}));
    RequireEvent(
      SAMPLE_REMOVE_WITH_HEIR, SAMPLE_REMOVE_WITH_HEIR_HASH,
      Event(Encoding::RemoveDevice{.device = Name(0x42), .cut = Link(5, 0x43), .heir = heir, .keeps = {Name(0x49), Name(0x4A)}}));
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

  TEST_METHOD(OnlyWhatARootKeySignsSaysWhatItRestsOn)
  {
    RequireRefused(EncodingFault::CountOutOfRange, Alone(SampleNode()));
    KeyEvent event = Event(SampleNode());
    event.restsOn.assign(Encoding::RESTS_ON_EVENTS_MAX + 1, Name(1));
    RequireRefused(EncodingFault::CountOutOfRange, event);
    event = Event(SampleNode());
    event.hadSeen.assign(Encoding::HAD_SEEN_EVENTS_MAX + 1, Name(1));
    RequireRefused(EncodingFault::CountOutOfRange, event);

    const Encoding::SuspendDevice suspension{.signer = Signer(), .place = {.number = 1, .previous = {}}, .device = Name(0x42), .cut = {}};
    for (const Encoding::KeyEventBody& body : {Encoding::KeyEventBody(SampleInception()), Encoding::KeyEventBody(suspension)})
    {
      Assert::IsTrue(Encoding::WriteKeyEvent(Alone(body)).has_value());
      RequireRefused(EncodingFault::Contradiction, Event(body));
      RequireRefused(EncodingFault::Contradiction, {.restsOn = {}, .hadSeen = {Name(0x21)}, .body = body});
    }
  }

  TEST_METHOD(APastIsInOneOrderAndNamesNothingTwice)
  {
    RequireRefused(EncodingFault::NotInOrder, {.restsOn = {Name(0x22), Name(0x21)}, .hadSeen = {}, .body = SampleNode()});
    RequireRefused(EncodingFault::NotInOrder, {.restsOn = {Name(0x21), Name(0x21)}, .hadSeen = {}, .body = SampleNode()});
    RequireRefused(EncodingFault::NameMissing, {.restsOn = {Name(0)}, .hadSeen = {}, .body = SampleNode()});
    RequireRefused(EncodingFault::NotInOrder, {.restsOn = {Name(0x21)}, .hadSeen = {Name(0x23), Name(0x22)}, .body = SampleNode()});
    RequireRefused(EncodingFault::Contradiction, {.restsOn = {Name(0x21)}, .hadSeen = Position(), .body = SampleNode()});

    Encoding::LogPosition names{Name(0x22), Name(0x21), Name(0x22)};
    Encoding::SortNames(names);
    Assert::IsTrue(names == Position());
  }

  TEST_METHOD(ALiftNamesEachSignerOnceAndHowFarItReaches)
  {
    Encoding::LiftSuspension lift{.device = Name(0x42), .accepted = Encoding::AcceptNothing{}, .reaches = {}};
    RequireRefused(EncodingFault::CountOutOfRange, Event(lift));
    lift.reaches = {{.signer = Name(0x11), .number = 0}};
    RequireRefused(EncodingFault::BadLink, Event(lift));
    lift.reaches = {{.signer = {}, .number = 1}};
    RequireRefused(EncodingFault::NameMissing, Event(lift));
    lift.reaches = {{.signer = Name(0x11), .number = 1}, {.signer = Name(0x11), .number = 2}};
    RequireRefused(EncodingFault::NotInOrder, Event(lift));
    lift.reaches.assign(Encoding::SUSPENSION_REACHES_MAX + 1, {.signer = Name(0x11), .number = 1});
    RequireRefused(EncodingFault::CountOutOfRange, Event(lift));
    // Work that a removal's cut holds is accepted without a suspension in the way.
    Assert::IsTrue(
      Encoding::WriteKeyEvent(Event(Encoding::AcceptHeldWork{.device = Name(0x42), .last = Link(9, 0x48), .reaches = {}})).has_value());
  }

  TEST_METHOD(ARemovalKeepsFewSuspensionsAndEachOnce)
  {
    Encoding::RemoveDevice removal{.device = Name(0x42), .cut = {}, .heir = {}, .keeps = {Name(0x4A), Name(0x49)}};
    RequireRefused(EncodingFault::NotInOrder, Event(removal));
    removal.keeps.assign(Encoding::KEPT_SUSPENSIONS_MAX + 1, Name(0x49));
    RequireRefused(EncodingFault::CountOutOfRange, Event(removal));
  }

  TEST_METHOD(ASwitchCanNameEveryEventItKeeps)
  {
    // The longest list and eight root keys of the largest sort are one event still.
    const std::vector<std::uint8_t> largest(Encoding::PUBLIC_KEY_BYTES_MAX, 1);
    Encoding::SwitchRootKeys change{.fallbackKey = Fallback(), .rootKeys = {}, .nextFallbackCommitment = Name(0x47)};
    for (std::uint32_t algorithm = 1; algorithm <= Encoding::ROOT_KEYS_MAX * Encoding::KEY_GROUP_KEYS_MAX;
         algorithm += Encoding::KEY_GROUP_KEYS_MAX)
    {
      Encoding::KeyGroup group;
      for (std::uint32_t index = 0; index < Encoding::KEY_GROUP_KEYS_MAX; ++index)
      {
        group.keys.push_back({.algorithm = algorithm + index, .bytes = largest});
      }
      change.rootKeys.push_back(std::move(group));
    }
    std::ranges::sort(change.rootKeys, {}, NameOfGroup);
    KeyEvent event = Event(change);
    for (std::size_t index = 0; index < Encoding::HAD_SEEN_EVENTS_MAX; ++index)
    {
      Crypto::Hash256 name = Name(0x22);
      name[1] = static_cast<std::uint8_t>(index >> 8u);
      name[2] = static_cast<std::uint8_t>(index);
      event.hadSeen.push_back(name);
    }
    Assert::IsTrue(Encoding::WriteKeyEvent(event).has_value());
  }

  TEST_METHOD(RootKeysAreInOneOrder)
  {
    Encoding::Inception inception = SampleInception();
    std::ranges::reverse(inception.rootKeys);
    RequireRefused(EncodingFault::NotInOrder, Alone(inception));
    inception.rootKeys = {RootOne(), RootOne()};
    RequireRefused(EncodingFault::NotInOrder, Alone(inception));
    inception.rootKeys.clear();
    RequireRefused(EncodingFault::CountOutOfRange, Alone(inception));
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
    Encoding::RemoveDevice removal{.device = Name(0x42), .cut = {.number = 3, .hash = {}}, .heir = {}, .keeps = {}};
    RequireRefused(EncodingFault::BadLink, Event(removal));
    removal.cut = {.number = 0, .hash = Name(1)};
    RequireRefused(EncodingFault::BadLink, Event(removal));
    // Up to nothing has a spelling already.
    RequireRefused(EncodingFault::BadLink, Event(Encoding::LiftSuspension{
                                             .device = Name(0x42), .accepted = Encoding::AcceptUpTo{.last = {}}, .reaches = Reaches()}));
    RequireRefused(EncodingFault::BadLink, Event(Encoding::AcceptHeldWork{.device = Name(0x42), .last = {}, .reaches = {}}));
  }

  TEST_METHOD(APlaceOnAChainNamesTheItemBefore)
  {
    Encoding::SuspendDevice suspension{.signer = Signer(), .place = {.number = 1, .previous = {}}, .device = Name(0x42), .cut = {}};
    Assert::IsTrue(Encoding::WriteKeyEvent(Alone(suspension)).has_value());
    suspension.place = {.number = 0, .previous = {}};
    RequireRefused(EncodingFault::BadLink, Alone(suspension));
    suspension.place = {.number = 1, .previous = Name(1)};
    RequireRefused(EncodingFault::BadLink, Alone(suspension));
    suspension.place = {.number = 2, .previous = {}};
    RequireRefused(EncodingFault::BadLink, Alone(suspension));
  }

  TEST_METHOD(AnHeirIsAnotherDeviceAndStartsNoHigherThanTheCut)
  {
    Encoding::RemoveDevice removal{
      .device = Name(0x42), .cut = Link(5, 0x43), .heir = Encoding::Heir{.device = Name(0x45), .start = Link(5, 0x43)}, .keeps = {}};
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
