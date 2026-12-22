// Encoding/AnswerRecord.cpp
#include "pch.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallLayouts.h"

namespace Neuron::Encoding
{
namespace
{

/// An effect as the record has it: 1 for none, 2 for done, 3 for unknown.
[[nodiscard]] std::uint8_t EffectNumber(PCode::Effect _effect) noexcept
{
  switch (_effect)
  {
  case PCode::Effect::None:
    return 1;
  case PCode::Effect::Done:
    return 2;
  case PCode::Effect::Unknown:
    return 3;
  }
  return 0;
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChannelResults>& _results) noexcept
{
  DescribeHandles(_archive, _results.handles);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MachineResults>& _results) noexcept
{
  DescribeCapabilities(_archive, _results.handles);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AnswerRecord>& _answer) noexcept
{
  // Held against the list before it is one byte, so that a larger number is not cut down to an outcome.
  const auto given = static_cast<std::uint32_t>(_answer.outcome);
  _archive.Require(given >= PCode::OUTCOME_FIRST && given <= PCode::OUTCOME_LAST, EncodingFault::UnknownNumber);
  auto outcome = static_cast<std::uint8_t>(given);
  _archive.U8(outcome);
  _archive.Require(outcome >= PCode::OUTCOME_FIRST && outcome <= PCode::OUTCOME_LAST, EncodingFault::UnknownNumber);
  if constexpr (Archive::IS_READER)
  {
    _answer.outcome = static_cast<PCode::Outcome>(outcome);
  }
  const PCode::Effect effect = PCode::EffectOf(_answer.outcome);
  std::uint8_t effectNumber = EffectNumber(effect);
  _archive.U8(effectNumber);
  _archive.Require(effectNumber == EffectNumber(effect), EncodingFault::Contradiction);

  _archive.U32(_answer.detail);
  _archive.Flag(_answer.isWorkOwed);
  _archive.Require(!_answer.isWorkOwed || _answer.outcome == PCode::Outcome::Done, EncodingFault::Contradiction);
  DescribeChoice(_archive, _answer.results);
  _archive.Bytes(_answer.values, 0, ANSWER_RECORD_BYTES_MAX);

  const auto* channel = std::get_if<ChannelResults>(&_answer.results);
  const auto* machine = std::get_if<MachineResults>(&_answer.results);
  const bool hasHandles = (channel != nullptr && !channel->handles.empty()) || (machine != nullptr && !machine->handles.empty());
  const bool isEmpty = _answer.values.empty() && !hasHandles;
  _archive.Require(isEmpty || effect == PCode::Effect::Done, EncodingFault::Contradiction);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAnswerRecord(const AnswerRecord& _answer) noexcept
{
  return WriteRecord(_answer, ANSWER_RECORD_VERSION, ANSWER_RECORD_BYTES_MAX);
}

std::expected<AnswerRecord, EncodingFault> ReadAnswerRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AnswerRecord>(_bytes, ANSWER_RECORD_VERSION, ANSWER_RECORD_BYTES_MAX);
}

} // namespace Neuron::Encoding
