// Encoding/Approval.cpp
#include "pch.h"
#include "Encoding/Approval.h"
#include "Encoding/ApprovalLayouts.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Approval>& _approval) noexcept
{
  DescribeName(_archive, _approval.task);
  DescribeName(_archive, _approval.approvedBy);
  Describe(_archive, _approval.signer);
  DescribeLogPosition(_archive, _approval.position, _approval.signer.device);
  DescribeTime(_archive, _approval.issuedAtNanoseconds);
  DescribeNames(_archive, _approval.after, 0, GIVEN_AFTER_MAX);
  DescribeChoice(_archive, _approval.body);
  const auto* allowed = std::get_if<AllowHosting>(&_approval.body);
  _archive.Require(allowed == nullptr || _approval.issuedAtNanoseconds < allowed->expiresAtNanoseconds, EncodingFault::TimeOutOfRange);
  const auto* spending = std::get_if<AllowSpending>(&_approval.body);
  _archive.Require(spending == nullptr || _approval.issuedAtNanoseconds < spending->expiresAtNanoseconds, EncodingFault::TimeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TaskIsSensitive>& _matter) noexcept
{
  DescribeName(_archive, _matter.task);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ObjectIsStopped>& _matter) noexcept
{
  DescribeName(_archive, _matter.object);
  DescribeName(_archive, _matter.host);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AgentIsStopped>& _matter) noexcept
{
  DescribeName(_archive, _matter.agent);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ApprovalWithdrawal>& _withdrawal) noexcept
{
  Describe(_archive, _withdrawal.signer);
  _archive.Hash(_withdrawal.salt);
  DescribeChoice(_archive, _withdrawal.matter);
  DescribeNames(_archive, _withdrawal.replaces, 0, WITHDRAWAL_REPLACES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteApproval(const Approval& _approval) noexcept
{
  return WriteRecord(_approval, APPROVAL_VERSION, APPROVAL_BYTES_MAX);
}

std::expected<Approval, EncodingFault> ReadApproval(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Approval>(_bytes, APPROVAL_VERSION, APPROVAL_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteApprovalWithdrawal(const ApprovalWithdrawal& _withdrawal) noexcept
{
  return WriteRecord(_withdrawal, WITHDRAWAL_VERSION, WITHDRAWAL_BYTES_MAX);
}

std::expected<ApprovalWithdrawal, EncodingFault> ReadApprovalWithdrawal(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ApprovalWithdrawal>(_bytes, WITHDRAWAL_VERSION, WITHDRAWAL_BYTES_MAX);
}

} // namespace Neuron::Encoding
