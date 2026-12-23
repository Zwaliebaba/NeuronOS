// Encoding/TaskRequests.cpp
#include "pch.h"
#include "Encoding/TaskRequests.h"
#include "Encoding/ApprovalLayouts.h"
#include "Encoding/Keys.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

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
