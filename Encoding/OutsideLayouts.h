// Encoding/OutsideLayouts.h
//
// The layouts of Encoding/OutsideMessages.h that another record has too. Like Encoding/Layout.h, this header is for the
// .cpp files of Encoding.
#pragma once

#include "Encoding/OutsideMessages.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecordedAnswer>& _answer) noexcept
{
  DescribeName(_archive, _answer.interfaceHash);
  _archive.U32(_answer.operation);
  _archive.Bytes(_answer.values, 0, RECORDED_BYTES_MAX);
  DescribeOutcome(_archive, _answer.outcome);
  _archive.U32(_answer.detail);
  _archive.Bytes(_answer.results, 0, RECORDED_BYTES_MAX);
  _archive.Require(PCode::EffectOf(_answer.outcome) == PCode::Effect::Done || _answer.results.empty(), EncodingFault::Contradiction);
}

} // namespace Neuron::Encoding
