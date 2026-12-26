// Encoding/KnownMachines.cpp
#include "pch.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/MachineLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KnownMachines>& _machines) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_machines.machines, 0, KNOWN_MACHINES_MAX,
                [&_archive, &previous](auto& _machine)
                {
                  Describe(_archive, _machine.keys);
                  const Crypto::Hash256 name = NameOf(_machine.keys).value_or(Crypto::Hash256{});
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                  DescribeAddress(_archive, _machine.address);
                });
  Crypto::Hash256 previousOutside{};
  _archive.List(_machines.outside, 0, OUTSIDE_MACHINES_MAX,
                [&_archive, &_machines, &previousOutside](auto& _machine)
                {
                  Describe(_archive, _machine);
                  const Crypto::Hash256 name = NameOf(_machine.keys).value_or(Crypto::Hash256{});
                  _archive.Require(previousOutside < name, EncodingFault::NotInOrder);
                  previousOutside = name;
                  // A storage node is none of these: the two are sent different things.
                  _archive.Require(std::ranges::none_of(_machines.machines,
                                                        [&_machine](const KnownMachine& _known) { return _known.keys == _machine.keys; }),
                                   EncodingFault::Contradiction);
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKnownMachines(const KnownMachines& _machines) noexcept
{
  return WriteRecord(_machines, KNOWN_MACHINES_VERSION, KNOWN_MACHINES_BYTES_MAX);
}

std::expected<KnownMachines, EncodingFault> ReadKnownMachines(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<KnownMachines>(_bytes, KNOWN_MACHINES_VERSION, KNOWN_MACHINES_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WithheldDevices>& _devices) noexcept
{
  DescribeName(_archive, _devices.teller);
  DescribeNames(_archive, _devices.devices, 1, WITHHELD_DEVICES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteWithheldDevices(const WithheldDevices& _devices) noexcept
{
  return WriteRecord(_devices, WITHHELD_DEVICES_VERSION, WITHHELD_DEVICES_BYTES_MAX);
}

std::expected<WithheldDevices, EncodingFault> ReadWithheldDevices(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<WithheldDevices>(_bytes, WITHHELD_DEVICES_VERSION, WITHHELD_DEVICES_BYTES_MAX);
}

} // namespace Neuron::Encoding
