// BrokerCore/CredentialBook.cpp
#include "pch.h"
#include "BrokerCore/CredentialBook.h"
#include "BrokerCore/ApprovalRules.h"
#include "BrokerCore/SignatureCheck.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <set>
#include <span>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::CredentialKind;
using Encoding::RecordVerdict;

[[nodiscard]] RecordVerdict ToRecord(SignatureVerdict _verdict) noexcept
{
  switch (_verdict)
  {
  case SignatureVerdict::Holds:
    return RecordVerdict::Taken;
  case SignatureVerdict::Unsupported:
    return RecordVerdict::NotYet;
  case SignatureVerdict::Fails:
    break;
  }
  return RecordVerdict::Refused;
}

} // namespace

MatterKey KeyOf(const Encoding::WithdrawnMatter& _matter) noexcept
{
  if (const auto* stopped = std::get_if<Encoding::ObjectIsStopped>(&_matter); stopped != nullptr)
  {
    return {stopped->object, stopped->host};
  }
  const auto* sensitive = std::get_if<Encoding::TaskIsSensitive>(&_matter);
  return {sensitive == nullptr ? Crypto::Hash256{} : sensitive->task, {}};
}

CredentialBook::CredentialBook(KeyLog& _log, const TrustedClock& _clock) noexcept
  : m_log(_log),
    m_clock(_clock)
{
}

CredentialBook::Taken CredentialBook::Take(const Encoding::Credentials& _credentials) noexcept
{
  Taken taken;
  taken.verdicts.assign(_credentials.items.size(), RecordVerdict::NotYet);
  // They stand in the order of their names, so a certificate may come after what was signed under it. Every round but
  // the last settles at least one item, and there are at most CREDENTIALS_MAX of them.
  bool hasMoved = true;
  while (hasMoved)
  {
    hasMoved = false;
    for (std::size_t index = 0; index < _credentials.items.size(); ++index)
    {
      if (taken.verdicts[index] != RecordVerdict::NotYet)
      {
        continue;
      }
      const Encoding::Credential& item = _credentials.items[index];
      const Crypto::Hash256 name = Encoding::NameOf(item);
      const auto isHeld = [this, &name] { return m_items.contains(name) || m_withdrawalNames.contains(name); };
      const bool isNew = !isHeld();
      taken.verdicts[index] = TakeOne(name, item);
      if (taken.verdicts[index] == RecordVerdict::Taken && isNew && isHeld())
      {
        taken.added.items.push_back(item);
      }
      hasMoved = hasMoved || taken.verdicts[index] != RecordVerdict::NotYet;
    }
  }
  std::ranges::sort(taken.added.items, {}, [](const Encoding::Credential& _item) { return Encoding::NameOf(_item); });
  return taken;
}

void CredentialBook::Limit(const Limits& _limits) noexcept
{
  m_limits = _limits;
}

bool CredentialBook::HasRoomFor(const Crypto::Hash256& _device, const Encoding::Credential& _item) const noexcept
{
  const auto found = m_itemRoomTaken.find(_device);
  const Room taken = found == m_itemRoomTaken.end() ? Room{} : found->second;
  return taken.count < m_limits.itemsMax && _item.item.size() + _item.signatures.size() <= CREDENTIAL_BYTES_HELD_MAX - taken.bytes;
}

RecordVerdict CredentialBook::Admit(const Encoding::SigningDevice& _signer, const Encoding::KeyGroup& _workingKeys,
                                    const Encoding::Credential& _item) noexcept
{
  if (const RecordVerdict verdict = JudgeSigner(_signer, _workingKeys); verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  if (!HasRoomFor(_signer.device, _item))
  {
    return RecordVerdict::Spent; // nothing makes room, so nobody is to wait for it
  }
  Room& room = m_itemRoomTaken[_signer.device];
  ++room.count;
  room.bytes += _item.item.size() + _item.signatures.size();
  return RecordVerdict::Taken;
}

RecordVerdict CredentialBook::TakeOne(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept
{
  if (m_items.contains(_name) || m_withdrawalNames.contains(_name))
  {
    return RecordVerdict::Taken;
  }
  if (_item.kind == CredentialKind::Withdrawal)
  {
    return TakeSigned(_name, _item);
  }
  // How many certificates there may be is for the log to say.
  const RecordVerdict verdict =
    _item.kind == CredentialKind::WorkingKeyCertificate ? m_log.TakeCertificate(_item.item, _item.signatures) : TakeSigned(_name, _item);
  if (verdict == RecordVerdict::Taken)
  {
    m_items[_name] = _item;
  }
  return verdict;
}

RecordVerdict CredentialBook::TakeSigned(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept
{
  const auto signatures = Encoding::ReadSignatureRecord(_item.signatures);
  if (!signatures || signatures->subject != _name)
  {
    return RecordVerdict::Refused;
  }
  if (_item.kind == CredentialKind::Approval)
  {
    return TakeApproval(_name, _item, *signatures);
  }
  if (signatures->groups.size() != 1)
  {
    return RecordVerdict::Refused;
  }
  const Encoding::KeyGroup* workingKeys = m_log.FindWorkingKeys(signatures->groups[0].keyGroup);
  if (workingKeys == nullptr)
  {
    return RecordVerdict::NotYet;
  }
  if (const RecordVerdict checked = ToRecord(CheckGroup(*workingKeys, _name, signatures->groups[0])); checked != RecordVerdict::Taken)
  {
    return checked;
  }
  // Who signed it is known, and now it is read. It has to say the same.
  RecordVerdict verdict = RecordVerdict::Refused;
  switch (_item.kind)
  {
  case CredentialKind::Token:
    if (auto token = Encoding::ReadToken(_item.item); token)
    {
      verdict = Admit(token->signer, *workingKeys, _item);
      if (verdict == RecordVerdict::Taken)
      {
        m_tokens[_name] = std::move(*token);
      }
    }
    break;
  case CredentialKind::HostingDecision:
    if (auto decision = Encoding::ReadHostingDecision(_item.item); decision)
    {
      verdict = Admit(decision->signer, *workingKeys, _item);
      if (verdict == RecordVerdict::Taken)
      {
        m_hostingDecisions[_name] = std::move(*decision);
      }
    }
    break;
  case CredentialKind::Withdrawal:
    return TakeWithdrawal(_name, _item, *workingKeys);
  case CredentialKind::WorkingKeyCertificate:
  case CredentialKind::Approval:
    break; // taken elsewhere
  }
  return verdict;
}

RecordVerdict CredentialBook::TakeWithdrawal(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                             const Encoding::KeyGroup& _workingKeys) noexcept
{
  const auto withdrawal = Encoding::ReadApprovalWithdrawal(_item.item);
  if (!withdrawal)
  {
    return RecordVerdict::Refused;
  }
  const Crypto::Hash256& device = withdrawal->signer.device;
  if (const RecordVerdict verdict = JudgeSigner(withdrawal->signer, _workingKeys); verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  if (!MayWithdraw(device))
  {
    // A node may not, and what is not known yet may still turn out to be a device that may.
    return m_log.FindDevice(device) == nullptr ? RecordVerdict::NotYet : RecordVerdict::Refused;
  }
  // Otherwise one that is dated years ahead would end whatever you approve until then.
  if (m_clock.IsTooFarAhead(withdrawal->issuedAtNanoseconds))
  {
    return RecordVerdict::NotYet;
  }
  const Withdrawal latest{
    .issuedAtNanoseconds = withdrawal->issuedAtNanoseconds, .name = _name, .bytes = _item.item.size() + _item.signatures.size()};
  Room& room = m_roomTaken[device];
  if (room.takenCount >= m_limits.withdrawalsTakenPerDeviceMax)
  {
    return RecordVerdict::NotYet;
  }
  std::map<Crypto::Hash256, Withdrawal>& ofMatter = m_withdrawals[KeyOf(withdrawal->matter)];
  const auto held = ofMatter.find(device);
  // Two of the same time are told apart by their names, so that every device holds the same one. An earlier one says
  // nothing that the later one doesn't, and is taken without being held.
  const bool isLatest = held == ofMatter.end() ||
                        std::pair(held->second.issuedAtNanoseconds, held->second.name) < std::pair(latest.issuedAtNanoseconds, latest.name);
  if (isLatest)
  {
    const std::size_t replacedBytes = held == ofMatter.end() ? 0 : held->second.bytes;
    if ((held == ofMatter.end() && room.count >= m_limits.withdrawalsPerDeviceMax) ||
        latest.bytes > WITHDRAWAL_BYTES_PER_DEVICE_MAX - (room.bytes - replacedBytes))
    {
      return RecordVerdict::NotYet;
    }
    room.count += held == ofMatter.end() ? 1 : 0;
    room.bytes += latest.bytes - replacedBytes;
    ofMatter.insert_or_assign(device, latest);
  }
  ++room.takenCount;
  m_withdrawalNames.insert(_name);
  return RecordVerdict::Taken;
}

RecordVerdict CredentialBook::TakeApproval(const Crypto::Hash256& _name, const Encoding::Credential& _item,
                                           const Encoding::SignatureRecord& _signatures) noexcept
{
  // One signature by a root key and one by a working key, in the order of their groups' names. Both are checked before
  // the approval is read.
  if (_signatures.groups.size() != 2)
  {
    return RecordVerdict::Refused;
  }
  const bool isRootFirst = m_log.FindRootKey(_signatures.groups[0].keyGroup) != nullptr;
  const Encoding::GroupSignature& rootSignature = _signatures.groups[isRootFirst ? 0 : 1];
  const Encoding::GroupSignature& workingSignature = _signatures.groups[isRootFirst ? 1 : 0];
  const Encoding::KeyGroup* workingKeys = m_log.FindWorkingKeys(workingSignature.keyGroup);
  if (workingKeys == nullptr)
  {
    return RecordVerdict::NotYet;
  }
  if (const RecordVerdict checked = ToRecord(CheckGroup(*workingKeys, _name, workingSignature)); checked != RecordVerdict::Taken)
  {
    return checked;
  }
  if (const RecordVerdict checked = CheckRootSignature(_name, rootSignature); checked != RecordVerdict::Taken)
  {
    return checked;
  }
  auto approval = Encoding::ReadApproval(_item.item);
  // The approval names its root key, so nobody can have the book hold it under another key's signature.
  if (!approval || approval->approvedBy != rootSignature.keyGroup)
  {
    return RecordVerdict::Refused;
  }
  const RecordVerdict verdict = Admit(approval->signer, *workingKeys, _item);
  if (verdict == RecordVerdict::Taken)
  {
    m_approvals[_name] = std::move(*approval);
  }
  return verdict;
}

RecordVerdict CredentialBook::CheckRootSignature(const Crypto::Hash256& _approval,
                                                 const Encoding::GroupSignature& _signature) const noexcept
{
  const Encoding::KeyGroup* rootKey = m_log.FindRootKey(_signature.keyGroup);
  if (rootKey == nullptr)
  {
    return RecordVerdict::NotYet;
  }
  return ToRecord(CheckApproverSignature(*rootKey, _approval, _signature));
}

RecordVerdict CredentialBook::JudgeSigner(const Encoding::SigningDevice& _signer, const Encoding::KeyGroup& _workingKeys) const noexcept
{
  const Encoding::WorkingKeyCertificate* certificate = m_log.FindCertificate(_signer.certificate);
  if (certificate == nullptr)
  {
    return RecordVerdict::NotYet;
  }
  return certificate->device == _signer.device && certificate->workingKeys == _workingKeys ? RecordVerdict::Taken : RecordVerdict::Refused;
}

bool CredentialBook::MayWithdraw(const Crypto::Hash256& _device) const noexcept
{
  const Encoding::AddDevice* device = m_log.FindDevice(_device);
  return device != nullptr && device->role != Encoding::DeviceRole::Node;
}

const Encoding::Token* CredentialBook::FindToken(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_tokens.find(_name);
  return found == m_tokens.end() ? nullptr : &found->second;
}

const Encoding::HostingDecision* CredentialBook::FindHostingDecision(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_hostingDecisions.find(_name);
  return found == m_hostingDecisions.end() ? nullptr : &found->second;
}

const std::map<Crypto::Hash256, Encoding::Token>& CredentialBook::Tokens() const noexcept
{
  return m_tokens;
}

const std::map<Crypto::Hash256, Encoding::HostingDecision>& CredentialBook::HostingDecisions() const noexcept
{
  return m_hostingDecisions;
}

const Encoding::Approval* CredentialBook::FindApproval(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_approvals.find(_name);
  return found == m_approvals.end() ? nullptr : &found->second;
}

const std::map<Crypto::Hash256, Encoding::Approval>& CredentialBook::Approvals() const noexcept
{
  return m_approvals;
}

bool CredentialBook::IsWithdrawn(const Crypto::Hash256& _name) const noexcept
{
  if (const Encoding::Approval* approval = FindApproval(_name); approval != nullptr)
  {
    return IsEnded(*approval);
  }
  const Encoding::HostingDecision* decision = FindHostingDecision(_name);
  return decision != nullptr && IsEnded(*decision);
}

bool CredentialBook::IsEnded(const Encoding::Approval& _approval) const noexcept
{
  const auto* hosting = std::get_if<Encoding::AllowHosting>(&_approval.body);
  if (hosting == nullptr)
  {
    return IsEnded(MatterKey{_approval.task, {}}, _approval.issuedAtNanoseconds, _approval.after);
  }
  return std::ranges::any_of(hosting->objects, [&](const Crypto::Hash256& _object)
                             { return IsEnded(MatterKey{_object, hosting->host}, _approval.issuedAtNanoseconds, _approval.after); });
}

bool CredentialBook::IsEnded(const Encoding::HostingDecision& _decision) const noexcept
{
  // You decided when the first one was made. A renewal says nothing about what you wanted since.
  const Encoding::HostingDecision* first = _decision.renewalOf ? FindHostingDecision(*_decision.renewalOf) : &_decision;
  return first == nullptr || IsEnded(MatterKey{_decision.object, _decision.host}, first->issuedAtNanoseconds, first->after);
}

bool CredentialBook::IsEnded(const MatterKey& _matter, std::uint64_t _issuedAtNanoseconds,
                             const Encoding::GivenAfter& _after) const noexcept
{
  const auto isKnownToIt = [&_after](const Crypto::Hash256& _name) { return std::ranges::binary_search(_after, _name); };
  const auto found = m_withdrawals.find(_matter);
  if (found == m_withdrawals.end())
  {
    return false;
  }
  for (const auto& [device, latest] : found->second)
  {
    const bool isClearlyLater =
      _issuedAtNanoseconds > latest.issuedAtNanoseconds && _issuedAtNanoseconds - latest.issuedAtNanoseconds > WITHDRAWAL_DOUBT_NANOSECONDS;
    // Asked of the log each time, which may forget an event that never counted.
    if (!isClearlyLater && !isKnownToIt(latest.name) && MayWithdraw(device) && std::ranges::none_of(m_log.RemovalsOf(device), isKnownToIt))
    {
      return true;
    }
  }
  return false;
}

std::optional<Encoding::GivenAfter> CredentialBook::WhatIsKnownToEnd(std::span<const Encoding::WithdrawnMatter> _matters) const noexcept
{
  std::set<Crypto::Hash256> names;
  std::set<Crypto::Hash256> removed;
  // A device that was removed may have signed withdrawals that nobody has seen yet. They end nothing given from here on.
  for (const Crypto::Hash256& device : m_log.DevicesThatWithdraw())
  {
    const std::vector<Crypto::Hash256> removals = m_log.RemovalsOf(device);
    if (!removals.empty())
    {
      removed.insert(device);
      names.insert(removals.begin(), removals.end());
    }
  }
  for (const Encoding::WithdrawnMatter& matter : _matters)
  {
    if (const auto found = m_withdrawals.find(KeyOf(matter)); found != m_withdrawals.end())
    {
      for (const auto& [device, latest] : found->second)
      {
        if (!removed.contains(device))
        {
          names.insert(latest.name);
        }
      }
    }
  }
  return names.size() > Encoding::GIVEN_AFTER_MAX ? std::nullopt : std::optional(Encoding::GivenAfter(names.begin(), names.end()));
}

std::optional<std::uint64_t> CredentialBook::LastWithdrawnNanoseconds(const Encoding::WithdrawnMatter& _matter) const noexcept
{
  const auto found = m_withdrawals.find(KeyOf(_matter));
  std::optional<std::uint64_t> last;
  if (found != m_withdrawals.end())
  {
    for (const auto& [device, latest] : found->second)
    {
      last = std::max(last.value_or(0), latest.issuedAtNanoseconds);
    }
  }
  return last;
}

std::optional<Encoding::Credentials> CredentialBook::Collect(const Crypto::Hash256& _certificate,
                                                             const std::vector<Encoding::Delegation>& _delegations) const noexcept
{
  std::set<Crypto::Hash256> names{_certificate};
  std::vector<Encoding::Delegation> waiting = _delegations;
  while (!waiting.empty())
  {
    const Encoding::Delegation next = waiting.back();
    waiting.pop_back();
    if (names.size() > Encoding::CREDENTIALS_MAX)
    {
      return std::nullopt;
    }
    if (next.hostingDecision)
    {
      const Encoding::HostingDecision* decision = FindHostingDecision(*next.hostingDecision);
      if (decision == nullptr)
      {
        return std::nullopt;
      }
      names.insert(*next.hostingDecision);
      names.insert(decision->signer.certificate);
      if (decision->renewalOf)
      {
        const Encoding::HostingDecision* first = FindHostingDecision(*decision->renewalOf);
        if (first == nullptr)
        {
          return std::nullopt;
        }
        names.insert(*decision->renewalOf);
        names.insert(first->signer.certificate);
      }
      if (decision->approval)
      {
        const Encoding::Approval* approval = FindApproval(*decision->approval);
        if (approval == nullptr)
        {
          return std::nullopt;
        }
        names.insert(*decision->approval);
        names.insert(approval->signer.certificate);
      }
    }
    const Encoding::Token* token = FindToken(next.token);
    if (token == nullptr)
    {
      return std::nullopt;
    }
    if (!names.insert(next.token).second)
    {
      continue; // its own authority is in already
    }
    names.insert(token->signer.certificate);
    if (token->authority)
    {
      waiting.push_back(*token->authority);
    }
  }
  if (names.size() > Encoding::CREDENTIALS_MAX)
  {
    return std::nullopt;
  }
  Encoding::Credentials collected;
  for (const Crypto::Hash256& name : names)
  {
    const auto item = m_items.find(name);
    if (item == m_items.end())
    {
      return std::nullopt;
    }
    collected.items.push_back(item->second);
  }
  return collected;
}

std::optional<std::uint64_t> CredentialBook::NextExpiryNanoseconds(std::uint64_t _nowNanoseconds) const noexcept
{
  std::optional<std::uint64_t> next;
  const auto consider = [&next, _nowNanoseconds](std::uint64_t _expiryNanoseconds)
  {
    if (_expiryNanoseconds > _nowNanoseconds && (!next || _expiryNanoseconds < *next))
    {
      next = _expiryNanoseconds;
    }
  };
  for (const auto& [name, token] : m_tokens)
  {
    consider(token.expiresAtNanoseconds);
  }
  for (const auto& [name, decision] : m_hostingDecisions)
  {
    consider(decision.expiresAtNanoseconds);
  }
  for (const auto& [name, approval] : m_approvals)
  {
    if (const auto* hosting = std::get_if<Encoding::AllowHosting>(&approval.body); hosting != nullptr)
    {
      consider(hosting->expiresAtNanoseconds);
    }
  }
  return next;
}

} // namespace Neuron::BrokerCore
