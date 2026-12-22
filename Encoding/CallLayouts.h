// Encoding/CallLayouts.h
//
// What a call and its answer have in common: the handles that travel beside the values. Like Encoding/Layout.h, this
// header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/CallRecord.h"
#include "Encoding/SharedLayouts.h"

#include <cstdint>
#include <vector>

namespace Neuron::Encoding
{

template <class Archive> void DescribeHandle(Archive& _archive, typename Archive::template Field<std::uint64_t>& _handle) noexcept
{
  _archive.U64(_handle);
  _archive.Require(_handle != 0, EncodingFault::NameMissing);
}

template <class Archive>
void DescribeHandles(Archive& _archive, typename Archive::template Field<std::vector<std::uint64_t>>& _handles) noexcept
{
  _archive.List(_handles, 0, CALL_HANDLES_MAX, [&_archive](auto& _handle) { DescribeHandle(_archive, _handle); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RemoteCapability>& _capability) noexcept
{
  DescribeName(_archive, _capability.object);
  _archive.Optional(_capability.delegation, [&_archive](auto& _delegation) { Describe(_archive, _delegation); });
}

template <class Archive>
void DescribeCapabilities(Archive& _archive, typename Archive::template Field<std::vector<RemoteCapability>>& _capabilities) noexcept
{
  _archive.List(_capabilities, 0, CALL_HANDLES_MAX, [&_archive](auto& _capability) { Describe(_archive, _capability); });
}

} // namespace Neuron::Encoding
