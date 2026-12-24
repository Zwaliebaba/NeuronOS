// Encoding/Change.cpp
#include "pch.h"
#include "Encoding/Change.h"
#include "Encoding/ChangeLayouts.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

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
