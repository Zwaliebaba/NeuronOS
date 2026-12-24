// Encoding/ApprovalLayouts.h
//
// The layout of what an approval allows, which the approval and the request for one share. Like Encoding/Layout.h, this
// header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/Approval.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AllowHosting>& _allowed) noexcept
{
  DescribeName(_archive, _allowed.host);
  DescribeNames(_archive, _allowed.objects, 1, APPROVED_OBJECTS_MAX);
  DescribeTime(_archive, _allowed.expiresAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AllowSpending>& _allowed) noexcept
{
  Describe(_archive, _allowed.who);
  _archive.U8(_allowed.kind);
  // 2 to 4 are a booking, a message and a payment (Encoding/Effect.h).
  _archive.Require(_allowed.kind >= 2 && _allowed.kind <= 4, EncodingFault::UnknownNumber);
  DescribeName(_archive, _allowed.destination);
  _archive.U64(_allowed.costMicrocentsMax);
  _archive.Require(_allowed.costMicrocentsMax != 0, EncodingFault::Contradiction);
  DescribeTime(_archive, _allowed.expiresAtNanoseconds);
}

} // namespace Neuron::Encoding
