// Encoding/ServedMachines.cpp
#include "pch.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<MachineRight>
{
  static constexpr MachineRight VALUE = MachineRight::Read;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedMachines>& _list) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_list.machines, 0, SERVED_MACHINES_MAX,
                [&_archive, &previous](auto& _entry)
                {
                  Describe(_archive, _entry.keys);
                  const Crypto::Hash256 name = NameOf(_entry.keys).value_or(Crypto::Hash256{});
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                  DescribeName(_archive, _entry.holding);
                  _archive.Enumerated(_entry.right);
                  _archive.U64(_entry.roomBytes);
                  _archive.U64(_entry.untilNanoseconds);
                  const bool isReader = _entry.right == MachineRight::Read;
                  _archive.Require(isReader ? _entry.roomBytes == 0 : _entry.untilNanoseconds == 0, EncodingFault::Contradiction);
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServedMachines(const ServedMachines& _list) noexcept
{
  return WriteRecord(_list, SERVED_MACHINES_VERSION, SERVED_MACHINES_BYTES_MAX);
}

std::expected<ServedMachines, EncodingFault> ReadServedMachines(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ServedMachines>(_bytes, SERVED_MACHINES_VERSION, SERVED_MACHINES_BYTES_MAX);
}

} // namespace Neuron::Encoding
