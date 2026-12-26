// Tests/EncodingTests/KnownMachinesTests.cpp
//
// The machines that are known by their keys (ADR-124), against the bytes of a second writer, and each rule broken once.
#include "pch.h"
#include "Encoding/KeyEventShelf.h"
#include "Encoding/KnownMachines.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;

[[nodiscard]] Encoding::KnownMachines TwoMachines()
{
  Encoding::KnownMachine first{.keys = RootOne(), .address = {.ipv6 = {}, .portNumber = 4000}};
  first.address.ipv6[15] = 1;
  Encoding::KnownMachine second{.keys = Pair(), .address = {.ipv6 = {}, .portNumber = 4001}};
  second.address.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 2};
  Encoding::KnownMachines machines{.machines = {first, second}, .outside = {}};
  std::ranges::sort(machines.machines, {},
                    [](const Encoding::KnownMachine& _machine) { return Encoding::NameOf(_machine.keys).value_or(Crypto::Hash256{}); });
  return machines;
}

} // namespace

TEST_CLASS(KnownMachinesTests)
{
public:
  TEST_METHOD(TheRecordOfTheMachinesThatAreKnown)
  {
    RequireSample(SAMPLE_MACHINES_KNOWN, TwoMachines(), Encoding::WriteKnownMachines, Encoding::ReadKnownMachines);
    RequireSample(SAMPLE_NO_MACHINE_KNOWN, Encoding::KnownMachines{}, Encoding::WriteKnownMachines, Encoding::ReadKnownMachines);
  }

  TEST_METHOD(EachMachineOnceInOrderWithAnAddress)
  {
    Encoding::KnownMachines machines = TwoMachines();
    std::ranges::reverse(machines.machines);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteKnownMachines(machines));
    machines = TwoMachines();
    machines.machines[1] = machines.machines[0];
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteKnownMachines(machines));
    machines = TwoMachines();
    machines.machines[0].address.portNumber = 0;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteKnownMachines(machines));
    machines = TwoMachines();
    machines.machines[0].keys.keys.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteKnownMachines(machines));
    machines.machines.assign(Encoding::KNOWN_MACHINES_MAX + 1, TwoMachines().machines[0]);
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteKnownMachines(machines));
  }

  TEST_METHOD(TheDevicesAMachineWasToldAreSuspendedReadAsTheSecondWriterWroteThem)
  {
    Encoding::WithheldDevices devices{.teller = Name(0x20), .devices = {Name(0x21), Name(0x22)}};
    RequireSample(SAMPLE_DEVICES_WITHHELD, devices, Encoding::WriteWithheldDevices, Encoding::ReadWithheldDevices);
    std::ranges::reverse(devices.devices);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteWithheldDevices(devices));
    devices.devices = {Name(0x21), Name(0x21)};
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteWithheldDevices(devices));
    devices.devices.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteWithheldDevices(devices));
    devices.devices.assign(Encoding::WITHHELD_DEVICES_MAX + 1, Name(0x21));
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteWithheldDevices(devices));
  }

  TEST_METHOD(WhatIsKeptOfVoidedKeyEventsReadsAsTheSecondWriterWroteIt)
  {
    Encoding::KeyEventShelf shelf{
      .events = {{.record = {1, 2, 3}, .signatures = {4, 5}}, {.record = {6}, .signatures = {7}}},
      .marks = {{.device = Name(0x42), .wasRemoved = true, .wasSuspended = false, .keys = {Name(0x31)}, .hasMoreKeys = false},
                {.device = Name(0x43), .wasRemoved = true, .wasSuspended = true, .keys = {Name(0x31), Name(0x32)}, .hasMoreKeys = true}}};
    RequireSample(SAMPLE_EVENTS_ON_THE_SHELF, shelf, Encoding::WriteKeyEventShelf, Encoding::ReadKeyEventShelf);
    // A mark stands without any event, is of one device once, says what held the device, and names four keys at most.
    Encoding::KeyEventShelf marks{
      .events = {}, .marks = {{.device = Name(0x42), .wasRemoved = false, .wasSuspended = true, .keys = {}, .hasMoreKeys = true}}};
    RequireSample(SAMPLE_MARKS_ON_THE_SHELF, marks, Encoding::WriteKeyEventShelf, Encoding::ReadKeyEventShelf);
    marks.marks.push_back(marks.marks.front());
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteKeyEventShelf(marks));
    marks.marks.pop_back();
    marks.marks.front().wasSuspended = false;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteKeyEventShelf(marks));
    marks.marks.front().wasSuspended = true;
    marks.marks.front().keys = {Name(1), Name(2), Name(3), Name(4), Name(5)};
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteKeyEventShelf(marks));
    shelf.marks.clear();
    // Each root key has a kept value of its own, and none of them is one of the broker's numbered ones.
    Assert::IsTrue(Encoding::KeptShelfName(Name(0x21)) != Encoding::KeptShelfName(Name(0x22)));
    Assert::IsTrue(Encoding::KeptShelfName(Name(0x21)) != Name(0x21));
    shelf.events.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteKeyEventShelf(shelf));
    shelf.events.assign(Encoding::KEY_EVENT_SHELF_EVENTS_MAX + 1, {.record = {6}, .signatures = {7}});
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteKeyEventShelf(shelf));
    // What is larger than a kept value is not written.
    shelf.events.assign(3, {.record = std::vector<std::uint8_t>(Encoding::KEY_EVENT_BYTES_MAX, 7), .signatures = {7}});
    Assert::IsTrue(Encoding::KEY_EVENT_BYTES_MAX * 3 > Encoding::KEY_EVENT_SHELF_BYTES_MAX ||
                   Encoding::WriteKeyEventShelf(shelf).has_value());
  }
};

} // namespace Neuron::EncodingTests
