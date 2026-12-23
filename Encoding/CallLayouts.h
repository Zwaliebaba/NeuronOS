// Encoding/CallLayouts.h
//
// What a call has in common with its answer, and with the calls between NeuronCore's own processes that carry one: the
// purpose, and the handles that travel beside the values. Like Encoding/Layout.h, this header is for the .cpp files of
// Encoding.
#pragma once

#include "Encoding/CallRecord.h"
#include "Encoding/SharedLayouts.h"

#include <cstdint>
#include <vector>

namespace Neuron::Encoding
{

template <> struct LastNumber<EvidencePolicy>
{
  static constexpr EvidencePolicy VALUE = EvidencePolicy::Signed;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FirstSend>& _purpose) noexcept
{
  DescribeName(_archive, _purpose.intent);
  DescribeTime(_archive, _purpose.endsAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Retry>& _purpose) noexcept
{
  DescribeName(_archive, _purpose.intent);
  DescribeTime(_archive, _purpose.endsAtNanoseconds);
  DescribeName(_archive, _purpose.boundTo);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LookUp>& _purpose) noexcept
{
  DescribeName(_archive, _purpose.intent);
  DescribeTime(_archive, _purpose.endsAtNanoseconds);
  DescribeName(_archive, _purpose.boundTo);
}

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
