// BrokerCore/OutsideMachines.cpp
#include "pch.h"
#include "BrokerCore/OutsideMachines.h"
#include "BrokerCore/ServingParts.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Encoding/Keys.h"
#include "Encoding/PeerMessages.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::ServiceDetail;
using PCode::Outcome;

/// A detail as the machine said it, or none where it is one of NeuronCore's own: no machine puts those in its mouth.
[[nodiscard]] std::uint32_t DetailSaid(std::uint32_t _detail) noexcept
{
  return _detail >= PCode::DETAIL_FIRST_OF_AN_INTERFACE ? _detail : 0;
}

/// What a machine may say became of an order. Everything else is NeuronCore's to say, and leaves what happened unknown.
[[nodiscard]] Outcome OutcomeOf(Outcome _stated) noexcept
{
  switch (_stated)
  {
  case Outcome::Done:
  case Outcome::NotConfirmed:
  case Outcome::NeedsChecking:
  case Outcome::Rejected:
  case Outcome::Busy:
  case Outcome::NotCommitted:
  case Outcome::Conflict:
  case Outcome::UnsupportedVersion:
    return _stated;
  default:
    return Outcome::NeedsChecking;
  }
}

[[nodiscard]] OutsideAnswer AnswerOfTheWay(Outcome _outcome, std::uint32_t _detail = 0) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .spentMicrocents = 0, .receipt = {}, .evidence = {}};
}

/// What the run that these fields ask for has to give, or nothing where they ask for none.
[[nodiscard]] std::optional<StatementExpected> ExpectedOfARun(const std::vector<Encoding::OrderField>& _fields) noexcept
{
  if (_fields.size() != Encoding::RUN_FIELD_COUNT || _fields[0].number != Encoding::RUN_COMPONENT_FIELD ||
      _fields[1].number != Encoding::RUN_TERMS_FIELD || _fields[2].number != Encoding::RUN_VALUES_FIELD)
  {
    return std::nullopt;
  }
  auto terms = Encoding::ReadRunTerms(_fields[1].bytes);
  if (!terms || _fields[0].bytes.empty())
  {
    return std::nullopt;
  }
  return StatementExpected{.question = {},
                           .component = Crypto::HashOf(Crypto::HashKind::Component, _fields[0].bytes),
                           .answeredThere = std::move(terms->answeredThere)};
}

} // namespace

std::optional<Encoding::OutsideStatement> CheckStatement(const Encoding::OutsideMachine& _machine, const StatementExpected& _expected,
                                                         std::span<const std::uint8_t> _statement,
                                                         std::span<const std::uint8_t> _signatures) noexcept
{
  const auto machine = Encoding::NameOf(_machine.keys);
  const auto signatures = Encoding::ReadSignatureRecord(_signatures);
  const Crypto::Hash256 name = Encoding::OutsideStatementName(_statement);
  if (!machine || !signatures || signatures->subject != name || signatures->groups.size() != 1 ||
      signatures->groups[0].keyGroup != *machine || CheckGroup(_machine.keys, name, signatures->groups[0]) != SignatureVerdict::Holds)
  {
    return std::nullopt;
  }
  auto statement = Encoding::ReadOutsideStatement(_statement);
  if (!statement || statement->machine != *machine || statement->question != _expected.question ||
      statement->region != _machine.statedRegion)
  {
    return std::nullopt;
  }
  // A component runs only where one was sent, and a result of a run says which it was. A machine that refused to run it
  // names none.
  if (statement->component ? statement->component != _expected.component
                           : _expected.component && PCode::EffectOf(statement->outcome) == PCode::Effect::Done)
  {
    return std::nullopt;
  }
  if (std::ranges::any_of(statement->answers, [&_expected](const Encoding::RecordedAnswer& _answer)
                          { return !std::ranges::binary_search(_expected.answeredThere, _answer.interfaceHash); }))
  {
    return std::nullopt;
  }
  return std::move(*statement);
}

OutsideMachines::OutsideMachines(Platform::Port& _port, PeerSessions& _sessions) noexcept
  : m_port(_port),
    m_sessions(_sessions)
{
}

void OutsideMachines::Set(std::span<const Encoding::OutsideMachine> _machines) noexcept
{
  m_machines.clear();
  for (const Encoding::OutsideMachine& machine : _machines.first(std::min(_machines.size(), Encoding::OUTSIDE_MACHINES_MAX)))
  {
    if (const auto name = Encoding::NameOf(machine.keys))
    {
      m_machines[*name] = machine;
    }
  }
  m_sessions.SetOutside(_machines);
}

const Encoding::OutsideMachine* OutsideMachines::FindMachine(const Crypto::Hash256& _name) const noexcept
{
  const auto machine = m_machines.find(_name);
  return machine == m_machines.end() ? nullptr : &machine->second;
}

std::optional<Encoding::RegionName> OutsideMachines::RegionOf(const Crypto::Hash256& _destination, const Crypto::Hash256& _interfaceHash,
                                                              Encoding::EffectKind _kind) const noexcept
{
  const Encoding::OutsideMachine* machine = FindMachine(_destination);
  if (machine == nullptr || machine->interfaceHash != _interfaceHash ||
      (_kind != Encoding::EffectKind::SendData && machine->use != Encoding::OutsideUse::System))
  {
    return std::nullopt;
  }
  return machine->statedRegion;
}

bool OutsideMachines::HonorsIntentKey(const Crypto::Hash256& _destination) const noexcept
{
  const Encoding::OutsideMachine* machine = FindMachine(_destination);
  return machine != nullptr && machine->honorsIntentKey;
}

Encoding::LookUpPromise OutsideMachines::LookUpOf(const Crypto::Hash256& _destination) const noexcept
{
  const Encoding::OutsideMachine* machine = FindMachine(_destination);
  return machine == nullptr ? Encoding::LookUpPromise::None : machine->lookUp;
}

bool OutsideMachines::Ask(const Encoding::OutsideQuestion& _question, StatementExpected&& _expected, std::uint64_t _deadlineNanoseconds,
                          OnStated&& _onStated) noexcept
{
  const Encoding::OutsideMachine* machine = FindMachine(_question.destination);
  auto question = Encoding::WriteOutsideQuestion(_question);
  if (machine == nullptr || !question)
  {
    return false;
  }
  _expected.question = Encoding::OutsideQuestionName(*question);
  const bool isLookUp = std::holds_alternative<Encoding::OutsideLookUp>(_question.asked);
  Encoding::PeerRequest asked;
  if (isLookUp)
  {
    asked = Encoding::OutsideFind{.question = std::move(*question)};
  }
  else
  {
    asked = Encoding::OutsideDo{.question = std::move(*question)};
  }
  auto request = Encoding::WritePeerRequest(asked);
  if (!request)
  {
    return false;
  }
  // The entry goes along as it was when the question was sent: what was written down later says nothing about this answer.
  return m_sessions.AskOutside(_question.destination, std::move(*request), _deadlineNanoseconds,
                               [isLookUp, machine = *machine, expected = std::move(_expected),
                                onStated = std::move(_onStated)](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
                               {
                                 if (_outcome != Session::RequestOutcome::Answered)
                                 {
                                   onStated(_outcome, std::nullopt);
                                   return;
                                 }
                                 const auto answer = Encoding::ReadPeerAnswer(_bytes);
                                 const auto* done = answer && !isLookUp ? std::get_if<Encoding::OutsideDone>(&*answer) : nullptr;
                                 const auto* found = answer && isLookUp ? std::get_if<Encoding::OutsideFound>(&*answer) : nullptr;
                                 onStated(_outcome, done != nullptr ? CheckStatement(machine, expected, done->statement, done->signatures)
                                                    : found != nullptr
                                                      ? CheckStatement(machine, expected, found->statement, found->signatures)
                                                      : std::nullopt);
                               });
}

void OutsideMachines::Send(OutsideSend&& _send, OnAnswer&& _onAnswer) noexcept
{
  const bool isEffect = _send.intent.has_value();
  const Encoding::OutsideMachine* machine = FindMachine(_send.destination);
  if (machine == nullptr || machine->interfaceHash != _send.interfaceHash || (isEffect && machine->use != Encoding::OutsideUse::System))
  {
    _onAnswer(AnswerOfTheWay(Outcome::Rejected, DetailOf(ServiceDetail::NoWayOut)));
    return;
  }
  StatementExpected expected;
  if (_send.interfaceHash == Encoding::RunInterface())
  {
    auto run = isEffect || _send.operation != Encoding::RUN_OPERATION ? std::nullopt : ExpectedOfARun(_send.fields);
    if (!run)
    {
      _onAnswer(AnswerOfTheWay(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
      return;
    }
    expected = std::move(*run);
  }
  Encoding::OutsideQuestion question{.destination = _send.destination,
                                     .random = {},
                                     .interfaceHash = _send.interfaceHash,
                                     .asked = Encoding::OutsideOrder{.intent = _send.intent,
                                                                     .operation = _send.operation,
                                                                     .costMicrocentsMax = _send.costMicrocentsMax,
                                                                     .fields = std::move(_send.fields)}};
  // Without a random number of its own a question could be answered with an old statement, so it is not asked.
  const auto onAnswer = std::make_shared<OnAnswer>(std::move(_onAnswer));
  const bool isAsked =
    m_port.FillRandom(question.random).has_value() &&
    Ask(question, std::move(expected), _send.deadlineNanoseconds,
        [isEffect, onAnswer](Session::RequestOutcome _outcome, std::optional<Encoding::OutsideStatement>&& _statement)
        {
          if (_outcome != Session::RequestOutcome::Answered)
          {
            (*onAnswer)(AnswerOfTheWay(_outcome == Session::RequestOutcome::Unreachable ? Outcome::Unreachable : Outcome::TimedOut));
            return;
          }
          if (!_statement)
          {
            // A signature that fails undoes no booking, so of an effect nothing is known. What was only sent is done.
            (*onAnswer)(AnswerOfTheWay(isEffect ? Outcome::NeedsChecking : Outcome::NotTrusted, DetailOf(ServiceDetail::EvidenceFails)));
            return;
          }
          const Outcome outcome = OutcomeOf(_statement->outcome);
          (*onAnswer)({.outcome = outcome,
                       .detail = outcome == _statement->outcome ? DetailSaid(_statement->detail) : 0,
                       .spentMicrocents = isEffect ? _statement->spentMicrocents : 0,
                       .receipt = std::move(_statement->result),
                       .evidence = OutsideEvidence{.component = _statement->component, .answers = std::move(_statement->answers)}});
        });
  if (!isAsked)
  {
    (*onAnswer)(AnswerOfTheWay(Outcome::Busy)); // nothing of it was sent
  }
}

void OutsideMachines::Find(OutsideFind&& _find, OnAnswer&& _onAnswer) noexcept
{
  const auto unknown = [] { return AnswerOfTheWay(Outcome::NeedsChecking, DetailOf(PCode::Detail::StillUnknown)); };
  const Encoding::OutsideMachine* machine = FindMachine(_find.destination);
  if (machine == nullptr || machine->interfaceHash != _find.interfaceHash || machine->lookUp == Encoding::LookUpPromise::None)
  {
    _onAnswer(unknown());
    return;
  }
  const bool isClosing = machine->lookUp == Encoding::LookUpPromise::FindsOrCloses;
  Encoding::OutsideQuestion question{
    .destination = _find.destination, .random = {}, .interfaceHash = _find.interfaceHash, .asked = Encoding::OutsideLookUp{_find.intent}};
  const auto onAnswer = std::make_shared<OnAnswer>(std::move(_onAnswer));
  const bool isAsked =
    m_port.FillRandom(question.random).has_value() &&
    Ask(question, {}, _find.deadlineNanoseconds,
        [isClosing, unknown, onAnswer](Session::RequestOutcome /*_outcome*/, std::optional<Encoding::OutsideStatement>&& _statement)
        {
          const std::uint32_t never = DetailOf(PCode::Detail::NeverHappened);
          if (_statement && _statement->outcome == Outcome::Done)
          {
            (*onAnswer)({.outcome = Outcome::Done,
                         .detail = DetailSaid(_statement->detail),
                         .spentMicrocents = _statement->spentMicrocents,
                         .receipt = std::move(_statement->result),
                         .evidence = OutsideEvidence{}});
          }
          else if (_statement && isClosing && _statement->outcome == Outcome::NotCommitted && _statement->detail == never)
          {
            (*onAnswer)(
              {.outcome = Outcome::NotCommitted, .detail = never, .spentMicrocents = 0, .receipt = {}, .evidence = OutsideEvidence{}});
          }
          else
          {
            (*onAnswer)(unknown());
          }
        });
  if (!isAsked)
  {
    (*onAnswer)(unknown());
  }
}

} // namespace Neuron::BrokerCore
