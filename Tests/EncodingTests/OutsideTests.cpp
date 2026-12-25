// Tests/EncodingTests/OutsideTests.cpp
//
// What is said to machines that are not yours and about them (ADR-092, ADR-093), against the bytes of a second writer, and
// each rule broken once.
#include "pch.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OutsideDesk.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/TaskRegions.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::LookUpPromise;
using Encoding::OutsideMachine;
using Encoding::OutsideQuestion;
using Encoding::OutsideStatement;
using Encoding::OutsideUse;

[[nodiscard]] std::vector<OutsideMachine> TwoMachines()
{
  OutsideMachine compute{.keys = RootOne(),
                         .address = {.ipv6 = {}, .portNumber = 4300},
                         .use = OutsideUse::Compute,
                         .interfaceHash = Name(0x71),
                         .statedRegion = Region("us-east"),
                         .honorsIntentKey = false,
                         .lookUp = LookUpPromise::None};
  compute.address.ipv6[15] = 1;
  OutsideMachine system{.keys = Pair(),
                        .address = {.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 2}, .portNumber = 4301},
                        .use = OutsideUse::System,
                        .interfaceHash = Name(0x79),
                        .statedRegion = Region("eu-west"),
                        .honorsIntentKey = true,
                        .lookUp = LookUpPromise::FindsOrCloses};
  std::vector<OutsideMachine> machines{compute, system};
  std::ranges::sort(machines, {},
                    [](const OutsideMachine& _machine) { return Encoding::NameOf(_machine.keys).value_or(Crypto::Hash256{}); });
  return machines;
}

[[nodiscard]] Encoding::OutsideIntent Intent()
{
  return {.name = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
}

[[nodiscard]] Encoding::OutsideOrder DataOrder()
{
  return {.intent = {}, .operation = 3, .costMicrocentsMax = 0, .fields = {{.number = 1, .bytes = {}}, {.number = 2, .bytes = {4, 5}}}};
}

[[nodiscard]] OutsideQuestion Asking(std::variant<Encoding::OutsideOrder, Encoding::OutsideLookUp> _asked)
{
  return {.destination = Name(0xD1), .random = Name(0xD5), .interfaceHash = Name(0x71), .asked = std::move(_asked)};
}

[[nodiscard]] OutsideStatement StatementOfARun()
{
  return {
    .machine = Name(0xD1),
    .question = Name(0xD6),
    .region = Region("eu-west"),
    .saidAtNanoseconds = START_NANOSECONDS,
    .outcome = PCode::Outcome::Done,
    .detail = 0,
    .spentMicrocents = 0,
    .component = Name(0x63),
    .result = {6, 7},
    .answers = {
      {.interfaceHash = Name(0x74), .operation = 6, .values = {1}, .outcome = PCode::Outcome::Done, .detail = 0, .results = {2, 3}},
      {.interfaceHash = Name(0x74), .operation = 7, .values = {}, .outcome = PCode::Outcome::Rejected, .detail = 256, .results = {}}}};
}

[[nodiscard]] Encoding::TaskRegions Limit()
{
  return {.task = Name(0x93),
          .signer = Signer(),
          .salt = Name(0x9A),
          .isLimited = true,
          .regions = {Region("eu-north"), Region("eu-west")},
          .replaces = {}};
}

} // namespace

TEST_CLASS(OutsideTests)
{
public:
  TEST_METHOD(TheQuestionsAreTheKnownBytes)
  {
    const auto require = [](std::string_view _hex, std::string_view _name, const OutsideQuestion& _question)
    {
      RequireSample(_hex, _name, Crypto::HashKind::OutsideQuestion, _question, Encoding::WriteOutsideQuestion,
                    Encoding::ReadOutsideQuestion);
      RequireSameName(_name, Encoding::OutsideQuestionName(BytesOf(_hex)));
    };
    require(SAMPLE_QUESTION_OF_DATA, SAMPLE_QUESTION_OF_DATA_HASH, Asking(DataOrder()));
    require(SAMPLE_QUESTION_OF_AN_EFFECT, SAMPLE_QUESTION_OF_AN_EFFECT_HASH,
            Asking(Encoding::OutsideOrder{.intent = Intent(), .operation = 4, .costMicrocentsMax = 250'000, .fields = {}}));
    require(SAMPLE_QUESTION_OF_A_LOOK_UP, SAMPLE_QUESTION_OF_A_LOOK_UP_HASH, Asking(Encoding::OutsideLookUp{Intent()}));
  }

  TEST_METHOD(WithoutAnIntentNothingMayBeSpent)
  {
    Encoding::OutsideOrder order = DataOrder();
    order.costMicrocentsMax = 1;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteOutsideQuestion(Asking(order)));
    order = DataOrder();
    std::ranges::reverse(order.fields);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteOutsideQuestion(Asking(order)));
  }

  TEST_METHOD(TheStatementsAreTheKnownBytes)
  {
    RequireSample(SAMPLE_STATEMENT_OF_A_RUN, SAMPLE_STATEMENT_OF_A_RUN_HASH, Crypto::HashKind::OutsideStatement, StatementOfARun(),
                  Encoding::WriteOutsideStatement, Encoding::ReadOutsideStatement);
    RequireSameName(SAMPLE_STATEMENT_OF_A_RUN_HASH, Encoding::OutsideStatementName(BytesOf(SAMPLE_STATEMENT_OF_A_RUN)));
    OutsideStatement effect = StatementOfARun();
    effect.outcome = PCode::Outcome::Rejected;
    effect.detail = 256;
    effect.spentMicrocents = 200'000;
    effect.component.reset();
    effect.result.clear();
    effect.answers.clear();
    RequireSample(SAMPLE_STATEMENT_OF_AN_EFFECT, SAMPLE_STATEMENT_OF_AN_EFFECT_HASH, Crypto::HashKind::OutsideStatement, effect,
                  Encoding::WriteOutsideStatement, Encoding::ReadOutsideStatement);
  }

  TEST_METHOD(AStatementSaysWhatFitsTogether)
  {
    OutsideStatement statement = StatementOfARun();
    statement.component.reset();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteOutsideStatement(statement));
    statement = StatementOfARun();
    statement.answers[1].results = {1};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteOutsideStatement(statement));
    statement = StatementOfARun();
    statement.region = Region("EU");
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteOutsideStatement(statement));
    statement = StatementOfARun();
    statement.answers.assign(Encoding::RECORDED_ANSWERS_MAX + 1, Encoding::RecordedAnswer(statement.answers[0]));
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteOutsideStatement(statement));
    statement = StatementOfARun();
    statement.answers[0].values.assign(Encoding::RECORDED_BYTES_MAX + 1, 0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteOutsideStatement(statement));
  }

  TEST_METHOD(TheLargestStatementFits)
  {
    OutsideStatement statement = StatementOfARun();
    statement.result.assign(Encoding::RECEIPT_BYTES_MAX, 1);
    statement.answers[0].values.assign(Encoding::RECORDED_BYTES_MAX, 2);
    statement.answers[0].results.assign(Encoding::RECORDED_BYTES_MAX, 3);
    statement.answers.assign(Encoding::RECORDED_ANSWERS_MAX, Encoding::RecordedAnswer(statement.answers[0]));
    const auto written = Encoding::WriteOutsideStatement(statement);
    Assert::IsTrue(written.has_value());
    Assert::IsTrue(Encoding::ReadOutsideStatement(*written) == statement);
  }

  TEST_METHOD(TheTermsOfARunAreTheKnownBytes)
  {
    Encoding::RunTerms terms{
      .interfaceHash = Name(0x71), .operation = 5, .answeredThere = {Name(0x74), Name(0x75)}, .shape = SampleShape()};
    RequireSample(SAMPLE_RUN_TERMS, terms, Encoding::WriteRunTerms, Encoding::ReadRunTerms);
    std::ranges::reverse(terms.answeredThere);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteRunTerms(terms));
    // The largest shape there is has room, beside the most interfaces that a machine may answer.
    terms.answeredThere.clear();
    for (std::uint8_t fill = 1; fill <= Encoding::ANSWERED_INTERFACES_MAX; ++fill)
    {
      terms.answeredThere.push_back(Name(fill));
    }
    const PCode::InterfaceShape largest{.role = PCode::InterfaceRole::Imported,
                                        .hash = Name(0x73),
                                        .linkKind = PCode::LinkKind::Fused,
                                        .operations = std::vector(PCode::SHAPE_OPERATIONS_MAX, PCode::OperationKind::Write)};
    terms.shape.interfaces.assign(PCode::SHAPE_INTERFACES_MAX, largest);
    const auto written = Encoding::WriteRunTerms(terms);
    Assert::IsTrue(written.has_value());
    Assert::IsTrue(Encoding::ReadRunTerms(*written) == terms);
    Assert::IsTrue(Encoding::RunInterface() != Crypto::Hash256{});
  }

  TEST_METHOD(TheMachinesThatAreNotYoursAreKeptBesideTheOthers)
  {
    Encoding::KnownMachines machines{.machines = {}, .outside = TwoMachines()};
    RequireSample(SAMPLE_MACHINES_OUTSIDE, machines, Encoding::WriteKnownMachines, Encoding::ReadKnownMachines);
    std::ranges::reverse(machines.outside);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteKnownMachines(machines));
    machines.outside = TwoMachines();
    machines.machines = {{.keys = machines.outside[0].keys, .address = machines.outside[0].address}};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteKnownMachines(machines));
    // What is only sent data has no intents to promise anything about.
    machines = {.machines = {}, .outside = TwoMachines()};
    for (OutsideMachine& machine : machines.outside)
    {
      machine.use = OutsideUse::Compute;
    }
    RequireFault(EncodingFault::Contradiction, Encoding::WriteKnownMachines(machines));
    machines.outside.assign(Encoding::OUTSIDE_MACHINES_MAX + 1, TwoMachines()[0]);
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteKnownMachines(machines));
  }

  TEST_METHOD(WhatThePersonAsksIsTheKnownBytes)
  {
    const auto require = [](std::string_view _hex, const Encoding::OutsideRequest& _request)
    { RequireSample(_hex, _request, Encoding::WriteOutsideRequest, Encoding::ReadOutsideRequest); };
    require(SAMPLE_KNOW_MACHINE, Encoding::AskKnowMachine{TwoMachines()[0]});
    require(SAMPLE_FORGET_MACHINE, Encoding::AskForgetMachine{Name(0xD1)});
    require(SAMPLE_ASK_MACHINES, Encoding::AskMachines{});
    require(SAMPLE_LIMIT_REGIONS, Encoding::AskLimitRegions{.task = Name(0x93), .regions = {Region("eu-north"), Region("eu-west")}});
    require(SAMPLE_ASK_TASK_REGIONS, Encoding::AskTaskRegions{Name(0x93)});
  }

  TEST_METHOD(WhatThePersonIsAnsweredIsTheKnownBytes)
  {
    const auto require = [](std::string_view _hex, const Encoding::OutsideResult& _result)
    { RequireSample(_hex, _result, Encoding::WriteOutsideResult, Encoding::ReadOutsideResult); };
    require(SAMPLE_MACHINE_IS_KNOWN, Encoding::MachineIsKnown{Name(0xD1)});
    require(SAMPLE_MACHINE_IS_FORGOTTEN, Encoding::MachineIsForgotten{});
    require(SAMPLE_MACHINES_ARE, Encoding::MachinesAre{TwoMachines()});
    require(SAMPLE_TASK_REGIONS_ARE, Encoding::TaskRegionsAre{{.isLimited = true, .regions = {Region("eu-north"), Region("eu-west")}}});
    // Two limits with no region in common.
    require(SAMPLE_TASK_GOES_NOWHERE, Encoding::TaskRegionsAre{{.isLimited = true, .regions = {}}});
    RequireFault(EncodingFault::Contradiction,
                 Encoding::WriteOutsideResult(Encoding::TaskRegionsAre{{.isLimited = false, .regions = {Region("eu-west")}}}));
  }

  TEST_METHOD(ALimitToRegionsIsTheKnownBytes)
  {
    RequireSample(SAMPLE_TASK_REGIONS, SAMPLE_TASK_REGIONS_HASH, Crypto::HashKind::TaskRegions, Limit(), Encoding::WriteTaskRegions,
                  Encoding::ReadTaskRegions);
    Encoding::TaskRegions none = Limit();
    none.salt = Name(0x9B);
    none.isLimited = false;
    none.regions.clear();
    none.replaces = {Name(0x9C), Name(0x9D)};
    RequireSample(SAMPLE_TASK_REGIONS_NO_MORE, SAMPLE_TASK_REGIONS_NO_MORE_HASH, Crypto::HashKind::TaskRegions, none,
                  Encoding::WriteTaskRegions, Encoding::ReadTaskRegions);
    std::ranges::reverse(none.replaces);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteTaskRegions(none));
    Encoding::TaskRegions limit = Limit();
    limit.regions.clear();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteTaskRegions(limit));
    limit = Limit();
    limit.isLimited = false;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteTaskRegions(limit));
  }

  TEST_METHOD(ALimitAllowsWhatItNamesAndNoLimitAllowsEverything)
  {
    const Encoding::RegionLimit limit{.isLimited = true, .regions = {Region("eu-north"), Region("eu-west")}};
    Assert::IsTrue(Encoding::Allows(limit, Region("eu-west")));
    Assert::IsFalse(Encoding::Allows(limit, Region("eu-wes")));
    Assert::IsFalse(Encoding::Allows(limit, Region("us-east")));
    Assert::IsFalse(Encoding::Allows({.isLimited = true, .regions = {}}, Region("eu-west")));
    Assert::IsTrue(Encoding::Allows({}, Region("us-east")));
  }

  TEST_METHOD(BetweenTwoMachinesBothAreCarriedUnread)
  {
    RequireSample(SAMPLE_OUTSIDE_DO, Encoding::PeerRequest{Encoding::OutsideDo{{0x81, 0x82}}}, Encoding::WritePeerRequest,
                  Encoding::ReadPeerRequest);
    RequireSample(SAMPLE_OUTSIDE_FIND, Encoding::PeerRequest{Encoding::OutsideFind{{0x83}}}, Encoding::WritePeerRequest,
                  Encoding::ReadPeerRequest);
    RequireSample(SAMPLE_OUTSIDE_DONE, Encoding::PeerAnswer{Encoding::OutsideDone{{0x84, 0x85}, {0x86}}}, Encoding::WritePeerAnswer,
                  Encoding::ReadPeerAnswer);
    RequireSample(SAMPLE_OUTSIDE_FOUND, Encoding::PeerAnswer{Encoding::OutsideFound{{0x87}, {0x88}}}, Encoding::WritePeerAnswer,
                  Encoding::ReadPeerAnswer);
  }
};

} // namespace Neuron::EncodingTests
