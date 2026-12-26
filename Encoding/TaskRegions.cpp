// Encoding/TaskRegions.cpp
#include "pch.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TaskRegions>& _limit) noexcept
{
  DescribeName(_archive, _limit.task);
  Describe(_archive, _limit.signer);
  _archive.Hash(_limit.salt);
  _archive.Flag(_limit.isLimited);
  DescribeRegions(_archive, _limit.regions, 0);
  // A limit to no region at all would be a task whose data goes nowhere, which marking it sensitive says better.
  _archive.Require(_limit.isLimited == !_limit.regions.empty(), EncodingFault::Contradiction);
  DescribeNames(_archive, _limit.replaces, 0, TASK_REGIONS_REPLACES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTaskRegions(const TaskRegions& _limit) noexcept
{
  return WriteRecord(_limit, TASK_REGIONS_VERSION, TASK_REGIONS_BYTES_MAX);
}

std::expected<TaskRegions, EncodingFault> ReadTaskRegions(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<TaskRegions>(_bytes, TASK_REGIONS_VERSION, TASK_REGIONS_BYTES_MAX);
}

} // namespace Neuron::Encoding
