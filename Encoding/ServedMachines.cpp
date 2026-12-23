// Encoding/ServedMachines.cpp
#include "pch.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/BackupLayouts.h"

namespace Neuron::Encoding
{

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServedMachines(const ServedMachines& _list) noexcept
{
  return WriteRecord(_list, SERVED_MACHINES_VERSION, SERVED_MACHINES_BYTES_MAX);
}

std::expected<ServedMachines, EncodingFault> ReadServedMachines(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ServedMachines>(_bytes, SERVED_MACHINES_VERSION, SERVED_MACHINES_BYTES_MAX);
}

} // namespace Neuron::Encoding
