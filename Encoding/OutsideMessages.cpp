// Encoding/OutsideMessages.cpp
#include "pch.h"
#include "Encoding/OutsideMessages.h"
#include "Crypto/HashKind.h"
#include "Encoding/OutsideLayouts.h"

#include <algorithm>
#include <string_view>

namespace Neuron::Encoding
{

namespace
{

constexpr std::string_view RUN_INTERFACE_TEXT = "NeuronCore untrusted compute 1";

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideIntent>& _intent) noexcept
{
  DescribeName(_archive, _intent.name);
  DescribeTime(_archive, _intent.endsAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideOrder>& _order) noexcept
{
  _archive.Optional(_order.intent, [&_archive](auto& _intent) { Describe(_archive, _intent); });
  _archive.U32(_order.operation);
  _archive.U64(_order.costMicrocentsMax);
  _archive.Require(_order.intent.has_value() || _order.costMicrocentsMax == 0, EncodingFault::Contradiction);
  DescribeOrderFields(_archive, _order.fields);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideLookUp>& _lookUp) noexcept
{
  Describe(_archive, _lookUp.intent);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideQuestion>& _question) noexcept
{
  DescribeName(_archive, _question.destination);
  for (auto& octet : _question.random)
  {
    _archive.U8(octet);
  }
  DescribeName(_archive, _question.interfaceHash);
  DescribeChoice(_archive, _question.asked);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OutsideStatement>& _statement) noexcept
{
  DescribeName(_archive, _statement.machine);
  DescribeName(_archive, _statement.question);
  DescribeRegion(_archive, _statement.region);
  DescribeTime(_archive, _statement.saidAtNanoseconds);
  DescribeOutcome(_archive, _statement.outcome);
  _archive.U32(_statement.detail);
  _archive.U64(_statement.spentMicrocents);
  _archive.Optional(_statement.component, [&_archive](auto& _component) { DescribeName(_archive, _component); });
  _archive.Bytes(_statement.result, 0, RECEIPT_BYTES_MAX);
  _archive.List(_statement.answers, 0, RECORDED_ANSWERS_MAX, [&_archive](auto& _answer) { Describe(_archive, _answer); });
  _archive.Require(_statement.component.has_value() || _statement.answers.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RunTerms>& _terms) noexcept
{
  DescribeName(_archive, _terms.interfaceHash);
  _archive.U32(_terms.operation);
  DescribeNames(_archive, _terms.answeredThere, 0, ANSWERED_INTERFACES_MAX);
  DescribeShape(_archive, _terms.shape);
}

Crypto::Hash256 RunInterface() noexcept
{
  std::array<std::uint8_t, RUN_INTERFACE_TEXT.size()> bytes{};
  std::ranges::copy(RUN_INTERFACE_TEXT, bytes.begin());
  return Crypto::HashOf(Crypto::HashKind::Interface, bytes);
}

Crypto::Hash256 OutsideQuestionName(std::span<const std::uint8_t> _question) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::OutsideQuestion, _question);
}

Crypto::Hash256 OutsideStatementName(std::span<const std::uint8_t> _statement) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::OutsideStatement, _statement);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideQuestion(const OutsideQuestion& _question) noexcept
{
  return WriteRecord(_question, OUTSIDE_QUESTION_VERSION, OUTSIDE_QUESTION_BYTES_MAX);
}

std::expected<OutsideQuestion, EncodingFault> ReadOutsideQuestion(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OutsideQuestion>(_bytes, OUTSIDE_QUESTION_VERSION, OUTSIDE_QUESTION_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideStatement(const OutsideStatement& _statement) noexcept
{
  return WriteRecord(_statement, OUTSIDE_STATEMENT_VERSION, OUTSIDE_STATEMENT_BYTES_MAX);
}

std::expected<OutsideStatement, EncodingFault> ReadOutsideStatement(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OutsideStatement>(_bytes, OUTSIDE_STATEMENT_VERSION, OUTSIDE_STATEMENT_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRunTerms(const RunTerms& _terms) noexcept
{
  return WriteRecord(_terms, RUN_TERMS_VERSION, RUN_TERMS_BYTES_MAX);
}

std::expected<RunTerms, EncodingFault> ReadRunTerms(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<RunTerms>(_bytes, RUN_TERMS_VERSION, RUN_TERMS_BYTES_MAX);
}

} // namespace Neuron::Encoding
