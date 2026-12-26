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

/// The signer an item names, read before anything is checked. It is used only to leave the item aside.
[[nodiscard]] std::optional<Encoding::SigningDevice> NamedSigner(const Encoding::Credential& _item) noexcept
{
  switch (_item.kind)
  {
  case CredentialKind::Token:
    if (const auto token = Encoding::ReadToken(_item.item))
    {
      return token->signer;
    }
    break;
  case CredentialKind::HostingDecision:
    if (const auto decision = Encoding::ReadHostingDecision(_item.item))
    {
      return decision->signer;
    }
    break;
  case CredentialKind::Withdrawal:
    if (const auto withdrawal = Encoding::ReadApprovalWithdrawal(_item.item))
    {
      return withdrawal->signer;
    }
    break;
  case CredentialKind::Approval:
    if (const auto approval = Encoding::ReadApproval(_item.item))
    {
      return approval->signer;
    }
    break;
  case CredentialKind::AgentDelegation:
    if (const auto delegation = Encoding::ReadAgentDelegation(_item.item))
    {
      return delegation->signer;
    }
    break;
  case CredentialKind::TaskRegions:
    if (const auto limit = Encoding::ReadTaskRegions(_item.item))
    {
      return limit->signer;
    }
    break;
  case CredentialKind::WorkingKeyCertificate:
    break;
  }
  return std::nullopt;
}

} // namespace

MatterKey KeyOf(const Encoding::WithdrawnMatter& _matter) noexcept
{
  if (const auto* stopped = std::get_if<Encoding::ObjectIsStopped>(&_matter); stopped != nullptr)
  {
    return {stopped->object, stopped->host};
  }
  if (const auto* agent = std::get_if<Encoding::AgentIsStopped>(&_matter); agent != nullptr)
  {
    return {agent->agent, Crypto::Hash256{1}};
  }
  const auto* sensitive = std::get_if<Encoding::TaskIsSensitive>(&_matter);
  return {sensitive == nullptr ? Crypto::Hash256{} : sensitive->task, {}};
}

CredentialBook::CredentialBook(KeyLog& _log) noexcept
  : m_log(_log)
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
  // Whoever is told that it was taken may keep it as it is shown. So what is held is taken again only under signatures
  // that hold: a certificate and a withdrawal are checked anew, and anything else has to bear the ones it was taken with.
  if (const auto held = m_items.find(_name); held != m_items.end())
  {
    if (held->second.signatures == _item.signatures)
    {
      return RecordVerdict::Taken;
    }
    return _item.kind == CredentialKind::WorkingKeyCertificate ? m_log.TakeCertificate(_item.item, _item.signatures)
                                                               : RecordVerdict::Refused;
  }
  if (m_withdrawalNames.contains(_name))
  {
    return CheckHeldWithdrawal(_name, _item);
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

RecordVerdict CredentialBook::CheckHeldWithdrawal(const Crypto::Hash256& _name, const Encoding::Credential& _item) const noexcept
{
  const auto signatures = Encoding::ReadSignatureRecord(_item.signatures);
  const auto withdrawal = Encoding::ReadApprovalWithdrawal(_item.item);
  if (_item.kind != CredentialKind::Withdrawal || !signatures || !withdrawal || signatures->subject != _name ||
      signatures->groups.size() != 1)
  {
    return RecordVerdict::Refused;
  }
  const Encoding::KeyGroup* workingKeys = m_log.FindWorkingKeys(signatures->groups[0].keyGroup);
  if (workingKeys == nullptr || JudgeSigner(withdrawal->signer, *workingKeys) != RecordVerdict::Taken)
  {
    return RecordVerdict::Refused;
  }
  return ToRecord(CheckGroup(*workingKeys, _name, signatures->groups[0]));
}

RecordVerdict CredentialBook::TakeSigned(const Crypto::Hash256& _name, const Encoding::Credential& _item) noexcept
{
  const auto signatures = Encoding::ReadSignatureRecord(_item.signatures);
  if (!signatures || signatures->subject != _name)
  {
    return RecordVerdict::Refused;
  }
  // Its signer's room for certificates is full and the certificate it names is not there, so that one can't come any
  // more and the item can never be checked. It is left aside and nobody waits for it: what waits keeps a round from
  // counting as a sync (ADR-076). A withdrawal that is lost this way ends what it was to end all the same, since a
  // device whose room is full ends everything it may (IsEnded).
  // The same where the log does not know the device at all: a round of sync reads the key events first, so it is a
  // device the log has no use for as it stands, such as one that a replaced root key added. It is shown again when
  // the log has gained an event.
  if (const auto signer = NamedSigner(_item);
      signer && (m_log.FindDevice(signer->device) == nullptr || !m_log.CanCertificateCome(signer->device, signer->certificate)))
  {
    return RecordVerdict::Spent;
  }
  if (_item.kind == CredentialKind::Approval)
  {
    // The root key it names is asked for here and not by the place of its signature, which stands first or second by
    // the names of the two keys.
    const auto approval = Encoding::ReadApproval(_item.item);
    if (approval && m_log.FindRootKey(approval->approvedBy) == nullptr)
    {
      return RecordVerdict::Spent;
    }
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
  case CredentialKind::AgentDelegation:
    if (auto delegation = Encoding::ReadAgentDelegation(_item.item); delegation)
    {
      verdict = Admit(delegation->signer, *workingKeys, _item);
      if (verdict == RecordVerdict::Taken)
      {
        m_agentDelegations[_name] = std::move(*delegation);
      }
    }
    break;
  case CredentialKind::Withdrawal:
    return TakeWithdrawal(_name, _item, *workingKeys);
  case CredentialKind::TaskRegions:
    if (auto limit = Encoding::ReadTaskRegions(_item.item); limit)
    {
      verdict = Admit(limit->signer, *workingKeys, _item);
      if (verdict == RecordVerdict::Taken)
      {
        m_taskRegions[limit->task][_name] = std::move(*limit);
      }
    }
    break;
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
  // No clock is asked, and a withdrawal bears no date: nothing waits for a time to come, at a start or later.
  Room& room = m_roomTaken[device];
  if (IsFull(room))
  {
    // Not to be kept, and not waited for: everything this device may end is ended from here on, this included.
    return RecordVerdict::Spent;
  }
  Withdrawals& ofDevice = m_withdrawals[KeyOf(withdrawal->matter)][device];
  // What it replaces is its own device's, about the same matter: the names are looked for nowhere else. They are noted
  // also when this one has itself been replaced, so that the same withdrawals leave the same ones standing in every order
  // of arrival.
  for (const Crypto::Hash256& replaced : withdrawal->replaces)
  {
    ofDevice.standing.erase(replaced);
    ofDevice.replaced.insert(replaced);
  }
  if (!ofDevice.replaced.contains(_name))
  {
    ofDevice.standing.insert(_name);
  }
  // The one that reaches the limit is taken, so a room is full after the same withdrawals whatever order they came in.
  ++room.count;
  room.bytes += _item.item.size() + _item.signatures.size();
  m_withdrawalNames.insert(_name);
  return RecordVerdict::Taken;
}

bool CredentialBook::IsFull(const Room& _room) const noexcept
{
  return _room.count >= m_limits.withdrawalsPerDeviceMax || _room.bytes >= WITHDRAWAL_BYTES_PER_DEVICE_MAX;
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
    // A root key the log does not hold, or holds no longer. The key events are read first, so nobody waits for it.
    return RecordVerdict::Spent;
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

const Encoding::AgentDelegation* CredentialBook::FindAgentDelegation(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_agentDelegations.find(_name);
  return found == m_agentDelegations.end() ? nullptr : &found->second;
}

const std::map<Crypto::Hash256, Encoding::AgentDelegation>& CredentialBook::AgentDelegations() const noexcept
{
  return m_agentDelegations;
}

bool CredentialBook::IsAgentStopped(const Crypto::Hash256& _agent) const noexcept
{
  const auto found = m_withdrawals.find(KeyOf(Encoding::AgentIsStopped{_agent}));
  // Also one by a device that was removed since. The log is asked each time, since it may forget an event that never counted.
  return found != m_withdrawals.end() &&
         std::ranges::any_of(found->second, [this](const auto& _ofDevice) { return MayWithdraw(_ofDevice.first); });
}

const std::map<Crypto::Hash256, Encoding::TaskRegions>* CredentialBook::FindTaskRegions(const Crypto::Hash256& _task) const noexcept
{
  const auto found = m_taskRegions.find(_task);
  return found == m_taskRegions.end() ? nullptr : &found->second;
}

bool CredentialBook::IsWithdrawn(const Crypto::Hash256& _name) const noexcept
{
  if (const Encoding::Approval* approval = FindApproval(_name); approval != nullptr)
  {
    return IsEnded(*approval);
  }
  if (const Encoding::AgentDelegation* delegation = FindAgentDelegation(_name); delegation != nullptr)
  {
    return IsEnded(*delegation);
  }
  const Encoding::HostingDecision* decision = FindHostingDecision(_name);
  return decision != nullptr && IsEnded(*decision);
}

bool CredentialBook::IsEnded(const Encoding::AgentDelegation& _delegation) const noexcept
{
  return IsAgentStopped(_delegation.agent) || IsEnded(KeyOf(Encoding::AgentIsStopped{_delegation.agent}), _delegation.after);
}

bool CredentialBook::IsEnded(const Encoding::Approval& _approval) const noexcept
{
  // What an agent was allowed to spend ends with the agent.
  const auto* spending = std::get_if<Encoding::AllowSpending>(&_approval.body);
  if (spending != nullptr && spending->who.kind == Encoding::PrincipalKind::Agent && IsAgentStopped(spending->who.name))
  {
    return true;
  }
  const auto* hosting = std::get_if<Encoding::AllowHosting>(&_approval.body);
  if (hosting == nullptr)
  {
    return IsEnded(MatterKey{_approval.task, {}}, _approval.after);
  }
  return std::ranges::any_of(hosting->objects,
                             [&](const Crypto::Hash256& _object) { return IsEnded(MatterKey{_object, hosting->host}, _approval.after); });
}

bool CredentialBook::IsEnded(const Encoding::HostingDecision& _decision) const noexcept
{
  // You decided when the first one was made. A renewal says nothing about what you wanted since.
  const Encoding::HostingDecision* first = _decision.renewalOf ? FindHostingDecision(*_decision.renewalOf) : &_decision;
  return first == nullptr || IsEnded(MatterKey{_decision.object, _decision.host}, first->after);
}

bool CredentialBook::CanEnd(const Crypto::Hash256& _device, const Encoding::GivenAfter& _after) const noexcept
{
  const auto isKnownToIt = [&_after](const Crypto::Hash256& _name) { return std::ranges::binary_search(_after, _name); };
  // The log is asked each time, since it may forget an event that never counted.
  return MayWithdraw(_device) && std::ranges::none_of(m_log.RemovalsOf(_device), isKnownToIt);
}

bool CredentialBook::IsEnded(const MatterKey& _matter, const Encoding::GivenAfter& _after) const noexcept
{
  // What a device signs from here on finds no room, and may be about this matter. In doubt it is.
  for (const auto& [device, room] : m_roomTaken)
  {
    if (IsFull(room) && CanEnd(device, _after))
    {
      return true;
    }
  }
  // The same for a device whose room for certificates is full: a withdrawal it signs under its next one is set aside.
  for (const Crypto::Hash256& device : m_log.DevicesThatWithdraw())
  {
    if (m_log.IsCertificateRoomFull(device) && CanEnd(device, _after))
    {
      return true;
    }
  }
  const auto found = m_withdrawals.find(_matter);
  if (found == m_withdrawals.end())
  {
    return false;
  }
  for (const auto& [device, ofDevice] : found->second)
  {
    // The one rule (ADR-086): what does not name a withdrawal that stands was not given in knowledge of it, and is ended.
    // No date is looked at, since neither side bears one that counts.
    const bool isAllKnown = std::ranges::all_of(ofDevice.standing, [&_after](const Crypto::Hash256& _standing)
                                                { return std::ranges::binary_search(_after, _standing); });
    if (!isAllKnown && CanEnd(device, _after))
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
    else if (m_log.IsCertificateRoomFull(device) && MayWithdraw(device))
    {
      return std::nullopt; // its withdrawals from here on are set aside, so nothing can name them
    }
  }
  for (const auto& [device, room] : m_roomTaken)
  {
    if (IsFull(room) && !removed.contains(device) && MayWithdraw(device))
    {
      return std::nullopt; // nothing can name what this book will not hold
    }
  }
  for (const Encoding::WithdrawnMatter& matter : _matters)
  {
    if (const auto found = m_withdrawals.find(KeyOf(matter)); found != m_withdrawals.end())
    {
      for (const auto& [device, ofDevice] : found->second)
      {
        if (!removed.contains(device))
        {
          names.insert(ofDevice.standing.begin(), ofDevice.standing.end());
        }
      }
    }
  }
  return names.size() > Encoding::GIVEN_AFTER_MAX ? std::nullopt : std::optional(Encoding::GivenAfter(names.begin(), names.end()));
}

std::vector<Crypto::Hash256> CredentialBook::WhatReplaces(const Crypto::Hash256& _device,
                                                          const Encoding::WithdrawnMatter& _matter) const noexcept
{
  std::vector<Crypto::Hash256> names;
  if (const auto found = m_withdrawals.find(KeyOf(_matter)); found != m_withdrawals.end())
  {
    if (const auto ofDevice = found->second.find(_device); ofDevice != found->second.end())
    {
      for (const Crypto::Hash256& name : ofDevice->second.standing)
      {
        if (names.size() < Encoding::WITHDRAWAL_REPLACES_MAX)
        {
          names.push_back(name);
        }
      }
    }
  }
  return names;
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
    if (const Encoding::AgentDelegation* agent = FindAgentDelegation(next.token); agent != nullptr)
    {
      // It says all there is to say: nothing it was made from travels with it.
      names.insert(next.token);
      names.insert(agent->signer.certificate);
      continue;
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
  for (const auto& [name, delegation] : m_agentDelegations)
  {
    consider(delegation.expiresAtNanoseconds);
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
