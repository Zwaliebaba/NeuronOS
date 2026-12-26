// Encoding/OutsideDesk.cpp
#include "pch.h"
#include "Encoding/OutsideDesk.h"
#include "Encoding/MachineLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskKnowMachine>& _asked) noexcept
{
  Describe(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskForgetMachine>& _asked) noexcept
{
  DescribeName(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskMachines>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskLimitRegions>& _asked) noexcept
{
  DescribeName(_archive, _asked.task);
  DescribeRegions(_archive, _asked.regions, 0);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskTaskRegions>& _asked) noexcept
{
  DescribeName(_archive, _asked.task);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MachineIsKnown>& _known) noexcept
{
  DescribeName(_archive, _known.machine);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<MachineIsForgotten>& /*_forgotten*/) noexcept
{
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MachinesAre>& _machines) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_machines.machines, 0, OUTSIDE_MACHINES_MAX,
                [&_archive, &previous](auto& _machine)
                {
                  Describe(_archive, _machine);
                  const Crypto::Hash256 name = NameOf(_machine.keys).value_or(Crypto::Hash256{});
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TaskRegionsAre>& _regions) noexcept
{
  Describe(_archive, _regions.limit);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideRequest(const OutsideRequest& _request) noexcept
{
  return WriteRecord(_request, OUTSIDE_REQUEST_VERSION, OUTSIDE_REQUEST_BYTES_MAX);
}

std::expected<OutsideRequest, EncodingFault> ReadOutsideRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OutsideRequest>(_bytes, OUTSIDE_REQUEST_VERSION, OUTSIDE_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideResult(const OutsideResult& _result) noexcept
{
  return WriteRecord(_result, OUTSIDE_RESULT_VERSION, OUTSIDE_RESULT_BYTES_MAX);
}

std::expected<OutsideResult, EncodingFault> ReadOutsideResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OutsideResult>(_bytes, OUTSIDE_RESULT_VERSION, OUTSIDE_RESULT_BYTES_MAX);
}

} // namespace Neuron::Encoding
