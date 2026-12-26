// Encoding/TaskRequests.cpp
#include "pch.h"
#include "Encoding/TaskRequests.h"
#include "Encoding/AgentLayouts.h"
#include "Encoding/ApprovalLayouts.h"
#include "Encoding/Keys.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

template <> struct LastNumber<AgentStanding>
{
  static constexpr AgentStanding VALUE = AgentStanding::Stopped;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DraftApproval>& _draft) noexcept
{
  DescribeName(_archive, _draft.task);
  DescribeName(_archive, _draft.rootKey);
  DescribeChoice(_archive, _draft.body);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<GiveApproval>& _given) noexcept
{
  _archive.Bytes(_given.approval, 1, APPROVAL_BYTES_MAX);
  _archive.Bytes(_given.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostObject>& _hosted) noexcept
{
  DescribeName(_archive, _hosted.object);
  DescribeName(_archive, _hosted.host);
  DescribeLifetime(_archive, _hosted.issuedAtNanoseconds, _hosted.expiresAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StopHosting>& _stopped) noexcept
{
  DescribeName(_archive, _stopped.object);
  DescribeName(_archive, _stopped.host);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MarkSensitive>& _marked) noexcept
{
  DescribeName(_archive, _marked.task);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskTasks>& _asked) noexcept
{
  DescribeNames(_archive, _asked.tasks, 1, ASKED_TASKS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DelegateToAgent>& _asked) noexcept
{
  DescribeName(_archive, _asked.agent);
  Describe(_archive, _asked.scope);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StopAgent>& _stopped) noexcept
{
  DescribeName(_archive, _stopped.agent);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KnownAgent>& _agent) noexcept
{
  DescribeName(_archive, _agent.agent);
  DescribeName(_archive, _agent.task);
  _archive.Enumerated(_agent.standing);
  DescribeTime(_archive, _agent.expiresAtNanoseconds);
  Describe(_archive, _agent.scope);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KnownTask>& _task) noexcept
{
  DescribeName(_archive, _task.task);
  _archive.Flag(_task.isSensitive);
  _archive.Flag(_task.isDecidedHere);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KnownHosting>& _hosting) noexcept
{
  DescribeName(_archive, _hosting.decision);
  DescribeName(_archive, _hosting.task);
  DescribeName(_archive, _hosting.object);
  DescribeName(_archive, _hosting.host);
  _archive.Optional(_hosting.approval, [&_archive](auto& _approval) { DescribeName(_archive, _approval); });
  DescribeTime(_archive, _hosting.expiresAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TasksKnown>& _known) noexcept
{
  _archive.List(_known.tasks, 0, ASKED_TASKS_MAX, [&_archive](auto& _task) { Describe(_archive, _task); });
  _archive.List(_known.hostings, 0, KNOWN_HOSTINGS_MAX, [&_archive](auto& _hosting) { Describe(_archive, _hosting); });
  _archive.List(_known.agents, 0, KNOWN_AGENTS_MAX, [&_archive](auto& _agent) { Describe(_archive, _agent); });
  const auto isOutOfOrder = [](const Crypto::Hash256& _one, const Crypto::Hash256& _next) { return _one >= _next; };
  _archive.Require(std::ranges::adjacent_find(_known.tasks, isOutOfOrder, &KnownTask::task) == _known.tasks.end(),
                   EncodingFault::NotInOrder);
  _archive.Require(std::ranges::adjacent_find(_known.hostings, isOutOfOrder, &KnownHosting::decision) == _known.hostings.end(),
                   EncodingFault::NotInOrder);
  _archive.Require(std::ranges::adjacent_find(_known.agents, isOutOfOrder, &KnownAgent::agent) == _known.agents.end(),
                   EncodingFault::NotInOrder);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskWhatRestsOn>& _asked) noexcept
{
  _archive.Optional(_asked.rootKey, [&_archive](auto& _key) { DescribeName(_archive, _key); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RestingApproval>& _resting) noexcept
{
  DescribeName(_archive, _resting.approval);
  DescribeName(_archive, _resting.task);
  DescribeChoice(_archive, _resting.body);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WhatRestsOn>& _resting) noexcept
{
  _archive.List(_resting.approvals, 0, RESTING_APPROVALS_MAX, [&_archive](auto& _approval) { Describe(_archive, _approval); });
  _archive.U32(_resting.approvalCount);
  _archive.List(_resting.hostings, 0, RESTING_HOSTINGS_MAX, [&_archive](auto& _hosting) { Describe(_archive, _hosting); });
  _archive.U32(_resting.hostingCount);
  const auto isOutOfOrder = [](const Crypto::Hash256& _one, const Crypto::Hash256& _next) { return _one >= _next; };
  _archive.Require(std::ranges::adjacent_find(_resting.approvals, isOutOfOrder, &RestingApproval::approval) == _resting.approvals.end() &&
                     std::ranges::adjacent_find(_resting.hostings, isOutOfOrder, &KnownHosting::decision) == _resting.hostings.end(),
                   EncodingFault::NotInOrder);
  _archive.Require(_resting.approvalCount >= _resting.approvals.size() && _resting.hostingCount >= _resting.hostings.size(),
                   EncodingFault::CountOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ApprovalDrafted>& _drafted) noexcept
{
  _archive.Bytes(_drafted.approval, 1, APPROVAL_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ApprovalGiven>& _given) noexcept
{
  DescribeName(_archive, _given.approval);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ObjectHosted>& _hosted) noexcept
{
  DescribeName(_archive, _hosted.decision);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostingStopped>& _stopped) noexcept
{
  DescribeNames(_archive, _stopped.objects, 0, HOSTING_STOPPED_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AgentDelegated>& _delegated) noexcept
{
  DescribeName(_archive, _delegated.delegation);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TaskRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TaskAnswer>& _answer) noexcept
{
  DescribeChoice(_archive, _answer);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTaskRequest(const TaskRequest& _request) noexcept
{
  return WriteRecord(_request, TASK_REQUEST_VERSION, TASK_REQUEST_BYTES_MAX);
}

std::expected<TaskRequest, EncodingFault> ReadTaskRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<TaskRequest>(_bytes, TASK_REQUEST_VERSION, TASK_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTaskAnswer(const TaskAnswer& _answer) noexcept
{
  return WriteRecord(_answer, TASK_REQUEST_VERSION, TASK_REQUEST_BYTES_MAX);
}

std::expected<TaskAnswer, EncodingFault> ReadTaskAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<TaskAnswer>(_bytes, TASK_REQUEST_VERSION, TASK_REQUEST_BYTES_MAX);
}

} // namespace Neuron::Encoding
