// Encoding/Change.cpp
#include "pch.h"
#include "Encoding/Change.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DecidedByOneDevice>& _mode) noexcept
{
  DescribeName(_archive, _mode.device);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SingleWriter>& _mode) noexcept
{
  DescribeName(_archive, _mode.device);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ActiveBinding>& _binding) noexcept
{
  DescribeName(_archive, _binding.app);
  DescribeName(_archive, _binding.component);
  DescribeName(_archive, _binding.exportedInterface);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CreateObject>& _creation) noexcept
{
  DescribeChoice(_archive, _creation.mode);
  _archive.U32(_creation.objectType);
  _archive.Require(_creation.objectType != 0, EncodingFault::UnknownNumber);
  _archive.Optional(_creation.owningTask, [&_archive](auto& _task) { DescribeName(_archive, _task); });
  _archive.Optional(_creation.binding, [&_archive](auto& _binding) { Describe(_archive, _binding); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WriteObject>& _write) noexcept
{
  DescribeName(_archive, _write.object);
  DescribeNames(_archive, _write.follows, 1, FOLLOWED_CHANGES_MAX);
  DescribeName(_archive, _write.manifest);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Change>& _change) noexcept
{
  Describe(_archive, _change.signer);
  Describe(_archive, _change.place);
  DescribeLogPosition(_archive, _change.position, _change.signer.device);
  _archive.Optional(_change.delegation, [&_archive](auto& _delegation) { Describe(_archive, _delegation); });
  _archive.Optional(_change.intent, [&_archive](auto& _intent) { DescribeName(_archive, _intent); });
  DescribeChoice(_archive, _change.body);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteChange(const Change& _change) noexcept
{
  return WriteRecord(_change, CHANGE_VERSION, CHANGE_BYTES_MAX);
}

std::expected<Change, EncodingFault> ReadChange(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Change>(_bytes, CHANGE_VERSION, CHANGE_BYTES_MAX);
}

} // namespace Neuron::Encoding
