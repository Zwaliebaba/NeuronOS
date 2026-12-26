// Tests/EncodingTests/KnownMachinesTests.cpp
//
// The machines that are known by their keys (ADR-124), against the bytes of a second writer, and each rule broken once.
#include "pch.h"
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
};

} // namespace Neuron::EncodingTests
