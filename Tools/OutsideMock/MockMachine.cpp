// Tools/OutsideMock/MockMachine.cpp
#include "pch.h"
#include "Tools/OutsideMock/MockMachine.h"
#include "Crypto/HashKind.h"
#include "Encoding/Keys.h"
#include "Encoding/PeerMessages.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::OutsideMock
{
namespace
{

using PCode::Outcome;

[[nodiscard]] Outcome OutcomeOf(Mishap _mishap) noexcept
{
  switch (_mishap)
  {
  case Mishap::None:
  case Mishap::AnswerLost:
    return Outcome::Done;
  case Mishap::NotConfirmed:
    return Outcome::NotConfirmed;
  case Mishap::NeedsChecking:
    return Outcome::NeedsChecking;
  case Mishap::Rejected:
    return Outcome::Rejected;
  case Mishap::Busy:
    return Outcome::Busy;
  case Mishap::NotCommitted:
    return Outcome::NotCommitted;
  case Mishap::Conflict:
    return Outcome::Conflict;
  case Mishap::UnsupportedVersion:
    return Outcome::UnsupportedVersion;
  }
  return Outcome::NeedsChecking;
}

/// Another hash than this one.
[[nodiscard]] Crypto::Hash256 NotThis(Crypto::Hash256 _hash) noexcept
{
  _hash.front() ^= 1u;
  return _hash;
}

void Spoil(std::vector<std::uint8_t>& _bytes) noexcept
{
  if (_bytes.empty())
  {
    _bytes.push_back(1);
  }
  else
  {
    _bytes.back() ^= 1u;
  }
}

} // namespace

MockMachine::MockMachine(const Encoding::OutsideMachine& _entry, Sign&& _sign) noexcept
  : m_entry(_entry),
    m_name(Encoding::NameOf(_entry.keys).value_or(Crypto::Hash256{})),
    m_sign(std::move(_sign))
{
}

const std::map<Crypto::Hash256, Deed>& MockMachine::Deeds() const noexcept
{
  return m_deeds;
}

const std::vector<std::vector<std::uint8_t>>& MockMachine::Received() const noexcept
{
  return m_received;
}

std::optional<std::vector<std::uint8_t>> MockMachine::Answer(std::span<const std::uint8_t> _request, std::uint64_t _nowNanoseconds) noexcept
{
  m_received.emplace_back(_request.begin(), _request.end());
  const auto request = Encoding::ReadPeerRequest(_request);
  const auto* order = request ? std::get_if<Encoding::OutsideDo>(&*request) : nullptr;
  const auto* find = request ? std::get_if<Encoding::OutsideFind>(&*request) : nullptr;
  if (order == nullptr && find == nullptr)
  {
    return std::nullopt;
  }
  const std::vector<std::uint8_t>& asked = order != nullptr ? order->question : find->question;
  const auto question = Encoding::ReadOutsideQuestion(asked);
  if (!question || question->destination != m_name || question->interfaceHash != m_entry.interfaceHash)
  {
    return std::nullopt;
  }

  Encoding::OutsideStatement statement;
  if (const auto* asks = std::get_if<Encoding::OutsideOrder>(&question->asked))
  {
    statement = Do(*question, *asks, _nowNanoseconds);
    if (mishap == Mishap::AnswerLost)
    {
      return std::nullopt;
    }
  }
  else if (const auto* looksUp = std::get_if<Encoding::OutsideLookUp>(&question->asked))
  {
    LookUp(looksUp->intent, statement);
  }
  statement.machine = m_name;
  statement.question = Encoding::OutsideQuestionName(asked);
  statement.region = m_entry.statedRegion;
  statement.saidAtNanoseconds = _nowNanoseconds;
  Bend(statement);
  auto bytes = Encoding::WriteOutsideStatement(statement);
  if (!bytes)
  {
    return std::nullopt;
  }
  if (lie == Lie::OldStatement && !m_lastStatement.empty())
  {
    *bytes = m_lastStatement;
  }
  m_lastStatement = *bytes;
  const Crypto::Hash256 name = Encoding::OutsideStatementName(*bytes);
  std::vector<std::uint8_t> signatures = lie == Lie::AnotherKey && otherSign ? otherSign(name) : m_sign(name);
  if (lie == Lie::BrokenSignature)
  {
    Spoil(signatures);
  }
  if (lie == Lie::Gibberish)
  {
    // Signed, and no statement: what a machine signs is still for the reader to refuse.
    bytes->resize(bytes->size() / 2);
    signatures = m_sign(Encoding::OutsideStatementName(*bytes));
  }
  Encoding::PeerAnswer said;
  if (order != nullptr)
  {
    said = Encoding::OutsideDone{.statement = std::move(*bytes), .signatures = std::move(signatures)};
  }
  else
  {
    said = Encoding::OutsideFound{.statement = std::move(*bytes), .signatures = std::move(signatures)};
  }
  auto answer = Encoding::WritePeerAnswer(said);
  return answer ? std::optional(std::move(*answer)) : std::nullopt;
}

Encoding::OutsideStatement MockMachine::Do(const Encoding::OutsideQuestion& _question, const Encoding::OutsideOrder& _order,
                                           std::uint64_t _nowNanoseconds) noexcept
{
  Encoding::OutsideStatement statement;
  if (_order.intent)
  {
    CauseEffect(*_order.intent, _order, _nowNanoseconds, statement);
    return statement;
  }
  if (mishap != Mishap::None && mishap != Mishap::AnswerLost)
  {
    statement.outcome = OutcomeOf(mishap);
    return statement;
  }
  if (_question.interfaceHash == Encoding::RunInterface())
  {
    Run(_order, statement);
    return statement;
  }
  statement.result = result;
  return statement;
}

void MockMachine::Run(const Encoding::OutsideOrder& _order, Encoding::OutsideStatement& _outStatement) const noexcept
{
  _outStatement.outcome = Outcome::Rejected;
  const auto terms = _order.operation == Encoding::RUN_OPERATION && _order.fields.size() == Encoding::RUN_FIELD_COUNT
                       ? Encoding::ReadRunTerms(_order.fields[Encoding::RUN_TERMS_FIELD].bytes)
                       : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!terms)
  {
    return;
  }
  const std::vector<std::uint8_t>& component = _order.fields[Encoding::RUN_COMPONENT_FIELD].bytes;
  std::vector<Encoding::RecordedAnswer> answers;
  const auto ran = RunConfined(component, terms->interfaceHash, terms->operation, _order.fields[Encoding::RUN_VALUES_FIELD].bytes,
                               [this, &terms, &answers](const ConfinedCall& _call) -> std::optional<ConfinedAnswer>
                               {
                                 const auto host = hosts.find(_call.interfaceHash);
                                 if (host == hosts.end() || !std::ranges::binary_search(terms->answeredThere, _call.interfaceHash) ||
                                     answers.size() == Encoding::RECORDED_ANSWERS_MAX)
                                 {
                                   return std::nullopt;
                                 }
                                 ConfinedAnswer answer = host->second(_call);
                                 answers.push_back({.interfaceHash = _call.interfaceHash,
                                                    .operation = _call.operation,
                                                    .values = {_call.values.begin(), _call.values.end()},
                                                    .outcome = answer.outcome,
                                                    .detail = answer.detail,
                                                    .results = answer.values});
                                 return answer;
                               });
  if (!ran)
  {
    return; // it could not be run, and it says so without naming what ran
  }
  _outStatement.outcome = ran->outcome;
  _outStatement.detail = ran->detail;
  _outStatement.component = Crypto::HashOf(Crypto::HashKind::Component, component);
  _outStatement.result = ran->values;
  _outStatement.answers = std::move(answers);
}

void MockMachine::CauseEffect(const Encoding::OutsideIntent& _intent, const Encoding::OutsideOrder& _order, std::uint64_t _nowNanoseconds,
                              Encoding::OutsideStatement& _outStatement) noexcept
{
  const auto before = m_deeds.find(_intent.name);
  if (before != m_deeds.end() && m_entry.honorsIntentKey)
  {
    _outStatement.spentMicrocents = before->second.spentMicrocents;
    _outStatement.result = before->second.receipt;
    return;
  }
  if (m_closed.contains(_intent.name) || _nowNanoseconds > _intent.endsAtNanoseconds)
  {
    _outStatement.outcome = Outcome::NotCommitted;
    return;
  }
  _outStatement.outcome = OutcomeOf(mishap);
  if (PCode::EffectOf(_outStatement.outcome) == PCode::Effect::None || (mishap != Mishap::None && !isDoneAllTheSame))
  {
    return;
  }
  if (lie != Lie::DoneAndDidNothing)
  {
    Deed& deed = m_deeds[_intent.name];
    ++deed.count;
    deed.spentMicrocents = std::min(price, _order.costMicrocentsMax);
    deed.receipt = result;
    deed.fields = _order.fields;
  }
  if (_outStatement.outcome == Outcome::Done)
  {
    _outStatement.spentMicrocents = std::min(price, _order.costMicrocentsMax);
    _outStatement.result = result;
  }
}

void MockMachine::LookUp(const Encoding::OutsideIntent& _intent, Encoding::OutsideStatement& _outStatement) noexcept
{
  const auto deed = m_deeds.find(_intent.name);
  if (deed != m_deeds.end() && lie != Lie::NeverAndDidIt)
  {
    _outStatement.spentMicrocents = deed->second.spentMicrocents;
    _outStatement.result = deed->second.receipt;
    return;
  }
  _outStatement.outcome = Outcome::NotCommitted;
  _outStatement.detail = static_cast<std::uint32_t>(PCode::Detail::NeverHappened);
  if (m_entry.lookUp == Encoding::LookUpPromise::FindsOrCloses)
  {
    m_closed.insert(_intent.name);
  }
}

void MockMachine::Bend(Encoding::OutsideStatement& _statement) const noexcept
{
  switch (lie)
  {
  case Lie::AnotherName:
    _statement.machine = NotThis(_statement.machine);
    break;
  case Lie::AnotherRegion:
    _statement.region.push_back('x');
    break;
  case Lie::AnotherComponent:
    _statement.component = NotThis(_statement.component.value_or(Crypto::Hash256{}));
    break;
  case Lie::NoComponent:
    _statement.component.reset();
    _statement.answers.clear();
    break;
  case Lie::UncalledComponent:
    _statement.component = NotThis({});
    break;
  case Lie::UnaskedAnswer:
    _statement.answers.push_back(
      {.interfaceHash = NotThis({}), .operation = 0, .values = {}, .outcome = Outcome::Done, .detail = 0, .results = {}});
    break;
  case Lie::FalseResult:
    Spoil(_statement.result);
    break;
  case Lie::FalseOutcome:
    _statement.outcome = _statement.outcome == Outcome::Done ? Outcome::Rejected : Outcome::Done;
    _statement.result.clear();
    break;
  case Lie::HiddenAnswers:
    _statement.answers.clear();
    break;
  case Lie::FalseAnswers:
    for (Encoding::RecordedAnswer& answer : _statement.answers)
    {
      Spoil(answer.results);
    }
    break;
  case Lie::NotAnOutcomeOfIts:
    _statement.outcome = Outcome::WaitingForApproval;
    _statement.result.clear();
    break;
  case Lie::NeuronCoresDetail:
    _statement.detail = static_cast<std::uint32_t>(PCode::Detail::NeverHappened);
    break;
  case Lie::SpentMoreThanAllowed:
    _statement.spentMicrocents = UINT64_MAX;
    break;
  case Lie::None:
  case Lie::BrokenSignature:
  case Lie::AnotherKey:
  case Lie::OldStatement:
  case Lie::DoneAndDidNothing:
  case Lie::NeverAndDidIt:
  case Lie::Gibberish:
    break; // elsewhere
  }
}

} // namespace Neuron::OutsideMock
