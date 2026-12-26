// Tests/EncodingTests/ApprovalTests.cpp: what a root key approves, what takes it back, and what is asked about a task.
#include "pch.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/Effect.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/TaskRequests.h"
#include "Encoding/Token.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::Approval;
using Encoding::EncodingFault;

[[nodiscard]] Crypto::Hash256 RootKey()
{
  return *Encoding::NameOf(Encoding::KeyGroup{.keys = {{.algorithm = 1, .bytes = std::vector<std::uint8_t>(32, 0x31)}}});
}

[[nodiscard]] Encoding::AllowHosting SampleHosting()
{
  return {.host = Name(0x92), .objects = {Name(0x91), Name(0x94)}, .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
}

[[nodiscard]] Encoding::AllowSpending SampleSpending()
{
  return {.who = {.kind = Encoding::PrincipalKind::Agent, .name = Name(0x98)},
          .kind = static_cast<std::uint8_t>(Encoding::EffectKind::Payment),
          .destination = Name(0x99),
          .costMicrocentsMax = 5'000'000,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
}

[[nodiscard]] Approval SampleApproval(Encoding::ApprovalBody&& _body, Encoding::GivenAfter&& _after = {})
{
  return {.task = Name(0x93),
          .approvedBy = RootKey(),
          .signer = Signer(),
          .position = Position(),
          .issuedAtNanoseconds = START_NANOSECONDS,
          .after = std::move(_after),
          .body = std::move(_body)};
}

[[nodiscard]] Encoding::ApprovalWithdrawal SampleWithdrawal(const Encoding::WithdrawnMatter& _matter,
                                                            std::vector<Crypto::Hash256>&& _replaces = {})
{
  return {.signer = Signer(), .salt = Name(0x98), .matter = _matter, .replaces = std::move(_replaces)};
}

[[nodiscard]] std::vector<Crypto::Hash256> Names(std::size_t _count)
{
  std::vector<Crypto::Hash256> names(_count);
  for (std::size_t index = 0; index < _count; ++index)
  {
    names[index][0] = static_cast<std::uint8_t>(index / 256);
    names[index][1] = static_cast<std::uint8_t>(index % 256);
    names[index][2] = 1;
  }
  return names;
}

void RequireRequest(std::string_view _hex, const Encoding::TaskRequest& _request)
{
  RequireSample(_hex, _request, Encoding::WriteTaskRequest, Encoding::ReadTaskRequest);
}

void RequireAnswer(std::string_view _hex, const Encoding::TaskAnswer& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteTaskAnswer, Encoding::ReadTaskAnswer);
}

[[nodiscard]] Encoding::AgentScope SampleScope()
{
  return {.runsOn = {Name(0x11), Name(0x92)},
          .grants = {{.object = Name(0x91), .rights = Encoding::RIGHT_READ}, {.object = Name(0x94), .rights = Encoding::RIGHTS_ALL}},
          .budget = {.costMicrocentsMax = 5'000'000, .callsMax = 100},
          .untilNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
}

[[nodiscard]] Encoding::AgentDelegation SampleDelegation()
{
  return {.agent = Name(0x98),
          .task = Name(0x93),
          .scope = SampleScope(),
          .signer = Signer(),
          .position = Position(),
          .issuedAtNanoseconds = START_NANOSECONDS,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
          .after = {Name(0x95)}};
}

[[nodiscard]] Encoding::TasksKnown SampleTasks()
{
  return {.tasks = {{.task = Name(0x93), .isSensitive = false, .isDecidedHere = true},
                    {.task = Name(0x98), .isSensitive = true, .isDecidedHere = false}},
          .hostings = {{.decision = Name(0x97),
                        .task = Name(0x93),
                        .object = Name(0x91),
                        .host = Name(0x92),
                        .approval = Name(0x95),
                        .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS},
                       {.decision = Name(0x99),
                        .task = Name(0x98),
                        .object = Name(0x94),
                        .host = Name(0x11),
                        .approval = {},
                        .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS}},
          .agents = {{.agent = Name(0x98),
                      .task = Name(0x93),
                      .standing = Encoding::AgentStanding::Paused,
                      .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
                      .scope = SampleScope()}}};
}

[[nodiscard]] Encoding::WhatRestsOn SampleResting()
{
  return {.approvals = {{.approval = Name(0x95), .task = Name(0x93), .body = SampleHosting()},
                        {.approval = Name(0x96), .task = Name(0x98), .body = Encoding::MarkNotSensitive{}},
                        {.approval = Name(0x97), .task = Name(0x98), .body = SampleSpending()}},
          .approvalCount = 5,
          .hostings = {SampleTasks().hostings.front()},
          .hostingCount = 1};
}

} // namespace

TEST_CLASS(ApprovalTests)
{
public:
  TEST_METHOD(ApprovalsAndAWithdrawal)
  {
    RequireSample(SAMPLE_ALLOW_HOSTING, SAMPLE_ALLOW_HOSTING_HASH, Crypto::HashKind::Approval, SampleApproval(SampleHosting()),
                  Encoding::WriteApproval, Encoding::ReadApproval);
    RequireSample(SAMPLE_MARK_NOT_SENSITIVE, SAMPLE_MARK_NOT_SENSITIVE_HASH, Crypto::HashKind::Approval,
                  SampleApproval(Encoding::MarkNotSensitive{}, {Name(0x95), Name(0x96)}), Encoding::WriteApproval, Encoding::ReadApproval);
    RequireSample(SAMPLE_ALLOW_SPENDING, SAMPLE_ALLOW_SPENDING_HASH, Crypto::HashKind::Approval, SampleApproval(SampleSpending()),
                  Encoding::WriteApproval, Encoding::ReadApproval);
    RequireSample(SAMPLE_TASK_IS_SENSITIVE, SAMPLE_TASK_IS_SENSITIVE_HASH, Crypto::HashKind::Withdrawal,
                  SampleWithdrawal(Encoding::TaskIsSensitive{Name(0x93)}, {Name(0x95), Name(0x96)}), Encoding::WriteApprovalWithdrawal,
                  Encoding::ReadApprovalWithdrawal);
    RequireSample(SAMPLE_OBJECT_IS_STOPPED, SAMPLE_OBJECT_IS_STOPPED_HASH, Crypto::HashKind::Withdrawal,
                  SampleWithdrawal(Encoding::ObjectIsStopped{.object = Name(0x91), .host = Name(0x92)}), Encoding::WriteApprovalWithdrawal,
                  Encoding::ReadApprovalWithdrawal);
  }

  TEST_METHOD(AnApprovalEndsAfterItBegan)
  {
    Encoding::AllowHosting hosting = SampleHosting();
    hosting.expiresAtNanoseconds = START_NANOSECONDS;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteApproval(SampleApproval(std::move(hosting))));
  }

  TEST_METHOD(SpendingIsForAnEffectThatSpendsAndAnAmount)
  {
    Encoding::AllowSpending spending = SampleSpending();
    for (const std::uint8_t kind : {std::uint8_t{0}, static_cast<std::uint8_t>(Encoding::EffectKind::SendData), std::uint8_t{5}})
    {
      spending.kind = kind;
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteApproval(SampleApproval(Encoding::AllowSpending(spending))));
    }
    spending = SampleSpending();
    spending.costMicrocentsMax = 0;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteApproval(SampleApproval(Encoding::AllowSpending(spending))));
    spending = SampleSpending();
    spending.expiresAtNanoseconds = START_NANOSECONDS;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteApproval(SampleApproval(spending)));
  }

  TEST_METHOD(WhatIsNamedIsInOrderAndNotTooMuch)
  {
    Encoding::AllowHosting hosting = SampleHosting();
    std::swap(hosting.objects[0], hosting.objects[1]);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteApproval(SampleApproval(Encoding::AllowHosting(hosting))));
    hosting.objects = Names(Encoding::APPROVED_OBJECTS_MAX);
    Assert::IsTrue(Encoding::WriteApproval(SampleApproval(Encoding::AllowHosting(hosting))).has_value());
    hosting.objects = Names(Encoding::APPROVED_OBJECTS_MAX + 1);
    Assert::IsFalse(Encoding::WriteApproval(SampleApproval(Encoding::AllowHosting(hosting))).has_value());
    hosting.objects.clear();
    Assert::IsFalse(Encoding::WriteApproval(SampleApproval(std::move(hosting))).has_value());

    const auto isWritten = [](std::size_t _count)
    { return Encoding::WriteApproval(SampleApproval(Encoding::MarkNotSensitive{}, Names(_count))).has_value(); };
    Assert::IsTrue(isWritten(Encoding::GIVEN_AFTER_MAX));
    Assert::IsFalse(isWritten(Encoding::GIVEN_AFTER_MAX + 1));
    RequireFault(EncodingFault::NotInOrder,
                 Encoding::WriteApproval(SampleApproval(Encoding::MarkNotSensitive{}, {Name(0x96), Name(0x95)})));
  }

  // Every list at its longest, so that nothing that may be asked for turns out not to fit.
  TEST_METHOD(TheLongestApprovalIsWritten)
  {
    Encoding::AllowHosting hosting = SampleHosting();
    hosting.objects = Names(Encoding::APPROVED_OBJECTS_MAX);
    Approval approval = SampleApproval(std::move(hosting), Names(Encoding::GIVEN_AFTER_MAX));
    approval.position = Names(Encoding::LOG_POSITION_EVENTS_MAX);
    Assert::IsTrue(Encoding::WriteApproval(approval).has_value());
  }

  TEST_METHOD(RequestsAboutATask)
  {
    RequireRequest(SAMPLE_DRAFT_HOSTING, Encoding::DraftApproval{.task = Name(0x93), .rootKey = RootKey(), .body = SampleHosting()});
    RequireRequest(SAMPLE_DRAFT_NOT_SENSITIVE,
                   Encoding::DraftApproval{.task = Name(0x93), .rootKey = RootKey(), .body = Encoding::MarkNotSensitive{}});
    RequireRequest(SAMPLE_GIVE_APPROVAL, Encoding::GiveApproval{.approval = {1, 2, 3}, .signatures = {4, 5}});
    RequireRequest(SAMPLE_HOST_OBJECT, Encoding::HostObject{.object = Name(0x91),
                                                            .host = Name(0x92),
                                                            .issuedAtNanoseconds = START_NANOSECONDS,
                                                            .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS});
    RequireRequest(SAMPLE_STOP_HOSTING, Encoding::StopHosting{.object = Name(0x91), .host = Name(0x92)});
    RequireRequest(SAMPLE_MARK_SENSITIVE, Encoding::MarkSensitive{.task = Name(0x93)});
    RequireRequest(SAMPLE_ASK_TASKS, Encoding::AskTasks{.tasks = {Name(0x93), Name(0x98)}});
    RequireRequest(SAMPLE_DELEGATE_TO_AGENT, Encoding::DelegateToAgent{.agent = Name(0x98), .scope = SampleScope()});
    RequireRequest(SAMPLE_STOP_AGENT, Encoding::StopAgent{.agent = Name(0x98)});
    RequireRequest(SAMPLE_ASK_WHAT_RESTS_ON_A_KEY, Encoding::AskWhatRestsOn{.rootKey = RootKey()});
    RequireRequest(SAMPLE_ASK_WHAT_RESTS_ON_NONE, Encoding::AskWhatRestsOn{});
  }

  TEST_METHOD(AnswersAboutATask)
  {
    RequireAnswer(SAMPLE_APPROVAL_DRAFTED, Encoding::ApprovalDrafted{.approval = {1, 2, 3}});
    RequireAnswer(SAMPLE_APPROVAL_GIVEN, Encoding::ApprovalGiven{.approval = Name(0x95)});
    RequireAnswer(SAMPLE_OBJECT_HOSTED, Encoding::ObjectHosted{.decision = Name(0x97)});
    RequireAnswer(SAMPLE_HOSTING_STOPPED, Encoding::HostingStopped{.objects = {Name(0x91), Name(0x94)}});
    RequireAnswer(SAMPLE_TASK_MARKED_SENSITIVE, Encoding::TaskMarkedSensitive{});
    RequireAnswer(SAMPLE_TASKS_KNOWN, SampleTasks());
    RequireAnswer(SAMPLE_AGENT_DELEGATED, Encoding::AgentDelegated{.delegation = Name(0x97)});
    RequireAnswer(SAMPLE_AGENT_STOPPED, Encoding::AgentStopped{});
    RequireAnswer(SAMPLE_WHAT_RESTS_ON, SampleResting());
  }

  TEST_METHOD(ADelegationToAnAgent)
  {
    RequireSample(SAMPLE_AGENT_DELEGATION, SAMPLE_AGENT_DELEGATION_HASH, Crypto::HashKind::AgentDelegation, SampleDelegation(),
                  Encoding::WriteAgentDelegation, Encoding::ReadAgentDelegation);
    RequireSample(SAMPLE_AGENT_IS_STOPPED, SAMPLE_AGENT_IS_STOPPED_HASH, Crypto::HashKind::Withdrawal,
                  SampleWithdrawal(Encoding::AgentIsStopped{Name(0x98)}), Encoding::WriteApprovalWithdrawal,
                  Encoding::ReadApprovalWithdrawal);
    Assert::AreEqual(Encoding::RIGHTS_ALL, Encoding::RightsOver(SampleScope(), Name(0x94)));
    Assert::AreEqual(std::uint32_t{0}, Encoding::RightsOver(SampleScope(), Name(0x92)));

    const auto refused = [](EncodingFault _fault, const auto& _change)
    {
      Encoding::AgentDelegation delegation = SampleDelegation();
      _change(delegation);
      RequireFault(_fault, Encoding::WriteAgentDelegation(delegation));
    };
    refused(EncodingFault::TimeOutOfRange, [](auto& _delegation) { --_delegation.scope.untilNanoseconds; }); // it outlives its scope
    refused(EncodingFault::CountOutOfRange, [](auto& _delegation) { _delegation.scope.runsOn.clear(); });
    refused(EncodingFault::CountOutOfRange, [](auto& _delegation) { _delegation.scope.grants.clear(); });
    refused(EncodingFault::UnknownNumber, [](auto& _delegation) { _delegation.scope.grants[0].rights = 0; });
    refused(EncodingFault::UnknownNumber, [](auto& _delegation) { _delegation.scope.grants[0].rights = Encoding::RIGHTS_ALL + 1; });
    refused(EncodingFault::NotInOrder, [](auto& _delegation) { _delegation.scope.grants[1].object = Name(0x91); });

    Encoding::AgentDelegation longest = SampleDelegation();
    longest.scope.runsOn = Names(Encoding::AGENT_DEVICES_MAX);
    longest.scope.grants.clear();
    for (const Crypto::Hash256& object : Names(Encoding::AGENT_GRANTS_MAX))
    {
      longest.scope.grants.push_back({.object = object, .rights = Encoding::RIGHT_READ});
    }
    longest.position = Names(Encoding::LOG_POSITION_EVENTS_MAX);
    longest.after = Names(Encoding::GIVEN_AFTER_MAX);
    const auto written = Encoding::WriteAgentDelegation(longest);
    Assert::IsTrue(written.has_value());
    // And a store takes it, which holds every kind of credential to one length.
    const Encoding::StoreCommit commit{
      .entries = {Encoding::CredentialEntry{.kind = Encoding::CredentialKind::AgentDelegation, .credential = *written}}};
    Assert::IsTrue(Encoding::WriteStoreRecord(commit).has_value());
  }

  TEST_METHOD(WhatIsKnownOfTasksIsInOrder)
  {
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteTaskRequest(Encoding::AskTasks{}));
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteTaskRequest(Encoding::AskTasks{.tasks = {Name(2), Name(1)}}));
    Encoding::TasksKnown known = SampleTasks();
    std::swap(known.tasks[0], known.tasks[1]);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteTaskAnswer(known));
    known = SampleTasks();
    known.hostings[1].decision = known.hostings[0].decision;
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteTaskAnswer(known));
  }

  TEST_METHOD(WhatRestsOnAKeyIsInOrderAndCountedWhole)
  {
    Encoding::WhatRestsOn resting = SampleResting();
    std::swap(resting.approvals[0], resting.approvals[1]);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteTaskAnswer(resting));
    resting = SampleResting();
    resting.approvalCount = 2;
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteTaskAnswer(resting));
    resting = SampleResting();
    resting.hostingCount = 0;
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteTaskAnswer(resting));
    resting = SampleResting();
    resting.approvals.resize(Encoding::RESTING_APPROVALS_MAX + 1);
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteTaskAnswer(resting));
  }
};

} // namespace Neuron::EncodingTests
