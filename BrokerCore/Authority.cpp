// BrokerCore/Authority.cpp
#include "pch.h"
#include "BrokerCore/Authority.h"
#include "BrokerCore/ApprovalRules.h"
#include "Crypto/HashKind.h"
#include "Encoding/AppManifest.h"
#include "Rules/Admission.h"
#include "Rules/DecidedOrder.h"
#include "Rules/Freshness.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::ChangeVerdict;
using Encoding::DeviceRole;
using Encoding::PrincipalKind;

[[nodiscard]] std::unexpected<Refusal> Refuse(Refusal _refusal) noexcept
{
  return std::unexpected(_refusal);
}

} // namespace

const Crypto::Hash256* DeciderOf(const Encoding::CreateObject& _creation) noexcept
{
  if (const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&_creation.mode))
  {
    return &decided->device;
  }
  const auto* written = std::get_if<Encoding::SingleWriter>(&_creation.mode);
  return written == nullptr ? nullptr : &written->device;
}

Authority::Authority(const KeyLog& _log, const CredentialBook& _credentials, Creations& _creations, const ChainBook& _chains,
                     const TrustedClock& _clock, Orders& _orders) noexcept
  : m_log(_log),
    m_credentials(_credentials),
    m_creations(_creations),
    m_chains(_chains),
    m_clock(_clock),
    m_orders(_orders)
{
  m_orders.SetLine([this](const Crypto::Hash256& _object) { return LineOf(_object); });
}

std::vector<LineMember> Authority::LineOf(const Crypto::Hash256& _object) const noexcept
{
  std::vector<LineMember> line;
  const Encoding::CreateObject* creation = m_creations.Find(_object);
  const Crypto::Hash256* decider = creation != nullptr ? DeciderOf(*creation) : nullptr;
  if (decider == nullptr)
  {
    return line;
  }
  // The device the creation names, and each heir after it. No device is in a line twice, so it ends.
  Crypto::Hash256 device = *decider;
  while (line.size() < LINE_MEMBERS_MAX && std::ranges::find(line, device, &LineMember::device) == line.end())
  {
    const Rules::Heir heir = Rules::HeirOf(m_log.Judged(), device);
    if (!heir.isNamed)
    {
      line.push_back({.device = device, .countsThrough = std::numeric_limits<std::uint64_t>::max()});
      break;
    }
    line.push_back({.device = device, .countsThrough = heir.start.number});
    device = heir.device;
  }
  return line;
}

std::expected<Encoding::GrantedCapability, Refusal> Authority::FindGrant(const Encoding::Principal& _holder, const Crypto::Hash256& _device,
                                                                         const Encoding::RemoteCapability& _capability) const noexcept
{
  if (!m_log.IsAccepted(_device))
  {
    return Refuse(Refusal::Revoked);
  }
  if (_capability.delegation && _holder.kind == PrincipalKind::Agent)
  {
    const Encoding::AgentDelegation* delegation = m_credentials.FindAgentDelegation(_capability.delegation->token);
    if (delegation == nullptr)
    {
      return Refuse(Refusal::NotHeld);
    }
    if (delegation->agent != _holder.name || _capability.delegation->hostingDecision || !MayRunAgent(*delegation, _device))
    {
      return Refuse(Refusal::Invalid);
    }
    if (const auto judged = JudgeAgentDelegation(*delegation, Basis::Now); !judged)
    {
      return Refuse(judged.error());
    }
    const auto rights = AgentRightsOver(*delegation, _capability.object);
    if (!rights || *rights == 0)
    {
      return Refuse(rights ? Refusal::Invalid : rights.error());
    }
    return Encoding::GrantedCapability{
      .capability = _capability, .rights = *rights, .expiresAtNanoseconds = delegation->expiresAtNanoseconds};
  }
  if (_capability.delegation)
  {
    const auto token = CheckDelegation(_holder, _device, *_capability.delegation, Basis::Now);
    if (!token)
    {
      return Refuse(token.error());
    }
    if ((*token)->target != Encoding::TokenTarget{Encoding::TargetKind::Object, _capability.object})
    {
      return Refuse(Refusal::Invalid);
    }
    // Nobody publishes an app for you, so a token on one never gives the right to write it.
    const auto rights = WithoutPublishing(_capability.object, (*token)->rights);
    if (!rights)
    {
      return Refuse(rights.error());
    }
    return Encoding::GrantedCapability{
      .capability = _capability, .rights = *rights, .expiresAtNanoseconds = (*token)->expiresAtNanoseconds};
  }

  // A device's own authority is its membership, and nobody but the device has it.
  if (_holder.kind != PrincipalKind::Device || _holder.name != _device)
  {
    return Refuse(Refusal::Invalid);
  }
  Encoding::GrantedCapability own{.capability = _capability, .rights = Encoding::RIGHTS_ALL, .expiresAtNanoseconds = {}};
  if (m_log.FindDevice(_device)->role == DeviceRole::Node)
  {
    // A node is cleared for what is placed on it and for nothing else (Design/ActiveObjects.md, "Nodes"). To call
    // something it takes a token, as an agent does.
    const auto hosting = FindHosting(_capability.object, _device);
    if (!hosting)
    {
      return Refuse(hosting.error() == Refusal::CreationMissing ? Refusal::CreationMissing : Refusal::Invalid);
    }
    own.rights = Encoding::RIGHT_READ | Encoding::RIGHT_WRITE;
    own.expiresAtNanoseconds = m_credentials.FindHostingDecision(*hosting)->expiresAtNanoseconds;
  }
  if (!MayPublish(_device))
  {
    const auto rights = WithoutPublishing(_capability.object, own.rights);
    if (!rights)
    {
      return Refuse(rights.error());
    }
    own.rights = *rights;
  }
  return own;
}

std::expected<Encoding::GrantedCapability, Refusal> Authority::FindPassedGrant(const Encoding::Principal& _receiver,
                                                                               const Crypto::Hash256& _device,
                                                                               const Encoding::RemoteCapability& _capability,
                                                                               const Crypto::Hash256& _callee) const noexcept
{
  const Encoding::CreateObject* passed = m_creations.Find(_capability.object);
  const Encoding::CreateObject* callee = m_creations.Find(_callee);
  if (passed == nullptr || callee == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  if (!passed->owningTask || passed->owningTask != callee->owningTask)
  {
    return Refuse(Refusal::Invalid);
  }
  Encoding::RemoteCapability held = _capability;
  if (held.delegation && _receiver.kind == PrincipalKind::ActiveObject)
  {
    if (held.delegation->hostingDecision)
    {
      return Refuse(Refusal::Invalid); // whoever hands it on can't say which machine it will be used on
    }
    const auto hosting = FindHosting(_receiver.name, _device);
    if (!hosting)
    {
      return Refuse(hosting.error());
    }
    held.delegation->hostingDecision = *hosting;
  }
  return FindGrant(_receiver, _device, held);
}

std::expected<std::vector<Encoding::GrantedCapability>, Refusal>
Authority::FindPassedGrants(const Encoding::Principal& _receiver, const Crypto::Hash256& _device,
                            std::span<const Encoding::RemoteCapability> _capabilities, const Crypto::Hash256& _callee) const noexcept
{
  std::vector<Encoding::GrantedCapability> granted;
  bool isMissing = false;
  for (const Encoding::RemoteCapability& capability : _capabilities)
  {
    const auto one = FindPassedGrant(_receiver, _device, capability, _callee);
    if (one)
    {
      granted.push_back(*one);
    }
    else if (one.error() == Refusal::CreationMissing)
    {
      isMissing = true;
    }
    else
    {
      return Refuse(one.error());
    }
  }
  if (isMissing)
  {
    return Refuse(Refusal::CreationMissing);
  }
  return granted;
}

std::expected<const Encoding::Token*, Refusal> Authority::CheckDelegation(const Encoding::Principal& _holder,
                                                                          const Crypto::Hash256& _device,
                                                                          const Encoding::Delegation& _delegation,
                                                                          Basis _basis) const noexcept
{
  const Encoding::Token* token = m_credentials.FindToken(_delegation.token);
  if (token == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  if (token->holder != _holder)
  {
    return Refuse(Refusal::Invalid);
  }
  switch (_holder.kind)
  {
  case PrincipalKind::Device:
    if (_holder.name != _device || _delegation.hostingDecision)
    {
      return Refuse(Refusal::Invalid);
    }
    break;
  case PrincipalKind::ActiveObject:
  {
    if (!_delegation.hostingDecision)
    {
      return Refuse(Refusal::Invalid);
    }
    const Encoding::HostingDecision* decision = m_credentials.FindHostingDecision(*_delegation.hostingDecision);
    if (decision == nullptr)
    {
      return Refuse(Refusal::NotHeld);
    }
    if (decision->object != _holder.name || decision->host != _device)
    {
      return Refuse(Refusal::Invalid);
    }
    if (const auto checked = CheckHosting(*_delegation.hostingDecision, _basis); !checked)
    {
      return Refuse(checked.error());
    }
    break;
  }
  case PrincipalKind::Agent:
    // An agent holds no token: a token does not say on which device its holder runs, so any device could speak for it.
    return Refuse(Refusal::Invalid);
  }
  if (const auto held = CheckToken(*token, _basis); !held)
  {
    return Refuse(held.error());
  }
  return token;
}

std::optional<Encoding::Principal> Authority::HolderOf(const Encoding::Delegation& _delegation) const noexcept
{
  if (const Encoding::Token* token = m_credentials.FindToken(_delegation.token); token != nullptr)
  {
    return token->holder;
  }
  const Encoding::AgentDelegation* agent = m_credentials.FindAgentDelegation(_delegation.token);
  return agent != nullptr ? std::optional(Encoding::Principal{.kind = PrincipalKind::Agent, .name = agent->agent}) : std::nullopt;
}

Encoding::Principal Authority::CallerOf(const std::optional<Encoding::Delegation>& _delegation,
                                        const Crypto::Hash256& _device) const noexcept
{
  const Encoding::Principal device{.kind = PrincipalKind::Device, .name = _device};
  if (!_delegation)
  {
    return device;
  }
  if (const Encoding::AgentDelegation* agent = m_credentials.FindAgentDelegation(_delegation->token); agent != nullptr)
  {
    // One that can't be judged yet passes for given: who is written down is looked at once more by then.
    const auto wasGiven = WasGiven(*agent);
    const bool isAgent = MayRunAgent(*agent, _device) && (wasGiven || wasGiven.error() == Refusal::CreationMissing);
    return isAgent ? Encoding::Principal{.kind = PrincipalKind::Agent, .name = agent->agent} : device;
  }
  return HolderOf(*_delegation).value_or(device);
}

bool Authority::MayAskAsAgent(const Crypto::Hash256& _agent, const Crypto::Hash256& _device) const noexcept
{
  return std::ranges::any_of(m_credentials.AgentDelegations(),
                             [&](const auto& _held)
                             {
                               const Encoding::AgentDelegation& delegation = _held.second;
                               if (delegation.agent != _agent || !MayRunAgent(delegation, _device))
                               {
                                 return false;
                               }
                               const auto wasGiven = WasGiven(delegation);
                               return wasGiven || wasGiven.error() == Refusal::CreationMissing;
                             });
}

bool Authority::MayRunAgent(const Encoding::AgentDelegation& _delegation, const Crypto::Hash256& _device) const noexcept
{
  // A node runs no agent, whatever a delegation says. The role is what the log added the device with, which never changes.
  const Encoding::AddDevice* device = m_log.FindDevice(_device);
  return device != nullptr && device->role != DeviceRole::Node && std::ranges::binary_search(_delegation.scope.runsOn, _device);
}

std::expected<Crypto::Hash256, Refusal> Authority::FindAgentDelegation(const Crypto::Hash256& _agent,
                                                                       const Crypto::Hash256& _device) const noexcept
{
  if (m_creations.Find(_agent) == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  Refusal refusal = Refusal::NotHeld;
  std::optional<Crypto::Hash256> longest;
  std::uint64_t longestNanoseconds = 0;
  std::uint64_t refusedNanoseconds = 0;
  for (const auto& [name, delegation] : m_credentials.AgentDelegations())
  {
    if (delegation.agent != _agent || !MayRunAgent(delegation, _device))
    {
      continue;
    }
    const auto judged = JudgeAgentDelegation(delegation, Basis::Now);
    if (judged && delegation.expiresAtNanoseconds > longestNanoseconds)
    {
      longest = name;
      longestNanoseconds = delegation.expiresAtNanoseconds;
    }
    if (!judged && (judged.error() == Refusal::CreationMissing ||
                    (refusal != Refusal::CreationMissing && delegation.expiresAtNanoseconds > refusedNanoseconds)))
    {
      refusal = judged.error();
      refusedNanoseconds = delegation.expiresAtNanoseconds;
    }
  }
  return longest ? std::expected<Crypto::Hash256, Refusal>(*longest) : Refuse(refusal);
}

std::expected<void, Refusal> Authority::CheckAgentOf(const Crypto::Hash256& _agent, const Crypto::Hash256& _task,
                                                     const Crypto::Hash256& _device) const noexcept
{
  const auto found = FindAgentDelegation(_agent, _device);
  if (!found)
  {
    return Refuse(found.error());
  }
  return m_credentials.FindAgentDelegation(*found)->task == _task ? std::expected<void, Refusal>{} : Refuse(Refusal::Invalid);
}

std::expected<void, Refusal> Authority::CheckAgentDelegation(const Encoding::AgentDelegation& _delegation) const noexcept
{
  return JudgeAgentDelegation(_delegation, Basis::Now);
}

std::expected<void, Refusal> Authority::JudgeAgentDelegation(const Encoding::AgentDelegation& _delegation, Basis _basis) const noexcept
{
  // A stop is for now alone, as the clock is: whether a change counts is judged alike on every device whatever it has
  // heard since.
  if (_basis == Basis::Now && m_credentials.IsEnded(_delegation))
  {
    return Refuse(Refusal::Revoked);
  }
  if (_delegation.expiresAtNanoseconds - _delegation.issuedAtNanoseconds > AGENT_DELEGATION_NANOSECONDS_MAX)
  {
    return Refuse(Refusal::Invalid);
  }
  if (_basis == Basis::Now)
  {
    // Not by the log alone: whether a change counts has to come out alike on a node, which can't look.
    if (const auto isOfTask = CheckAgentsTask(_delegation); !isOfTask)
    {
      return isOfTask;
    }
  }
  if (const auto issued =
        CheckIssued(_delegation.signer, _delegation.position, _delegation.issuedAtNanoseconds, _delegation.expiresAtNanoseconds, _basis);
      !issued)
  {
    return issued;
  }
  // The device that decides the task speaks for it.
  const Encoding::CreateObject* task = m_creations.Find(_delegation.task);
  if (task == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&task->mode);
  if (decided == nullptr || !IsTaskObject(*task) || !Decides(decided->device, _delegation.signer.device, _basis))
  {
    return Refuse(Refusal::Invalid);
  }
  return {};
}

std::expected<void, Refusal> Authority::WasGiven(const Encoding::AgentDelegation& _delegation) const noexcept
{
  // The agent's task first: a delegation can name one that nobody ever made, whose creation stays missing for good.
  if (const auto isOfTask = CheckAgentsTask(_delegation); !isOfTask)
  {
    return isOfTask;
  }
  return JudgeAgentDelegation(_delegation, Basis::LogAlone);
}

std::expected<void, Refusal> Authority::CheckAgentsTask(const Encoding::AgentDelegation& _delegation) const noexcept
{
  // Whoever decides another task can sign a delegation that names this agent.
  const Encoding::CreateObject* agent = m_creations.Find(_delegation.agent);
  if (agent == nullptr)
  {
    return m_creations.IsAbsent(_delegation.agent) ? std::expected<void, Refusal>{} : Refuse(Refusal::CreationMissing);
  }
  return agent->objectType == Encoding::AGENT_OBJECT_TYPE && agent->owningTask == _delegation.task ? std::expected<void, Refusal>{}
                                                                                                   : Refuse(Refusal::Invalid);
}

std::expected<std::uint32_t, Refusal> Authority::AgentRightsOver(const Encoding::AgentDelegation& _delegation,
                                                                 const Crypto::Hash256& _object) const noexcept
{
  const std::uint32_t rights = Encoding::RightsOver(_delegation.scope, _object);
  if (rights == 0)
  {
    return 0;
  }
  const Encoding::CreateObject* creation = m_creations.Find(_object);
  if (creation == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  // Looked at each time, whatever the delegation says: the task is where an agent's reach ends.
  if (creation->owningTask != _delegation.task || creation->objectType == Encoding::TASK_OBJECT_TYPE ||
      creation->objectType == Encoding::AGENT_OBJECT_TYPE || creation->objectType == Encoding::AUDIT_LOG_OBJECT_TYPE)
  {
    return 0;
  }
  return creation->objectType == Encoding::APP_OBJECT_TYPE ? rights & ~Encoding::RIGHT_WRITE : rights;
}

bool Authority::Decides(const Crypto::Hash256& _firstDecider, const Crypto::Hash256& _device, Basis _basis) const noexcept
{
  bool isFrozen = false;
  return _basis == Basis::LogAlone ? IsInDecidingLine(_firstDecider, _device)
                                   : Rules::DecidingDevice(m_log.Judged(), _firstDecider, isFrozen) == _device && !isFrozen;
}

std::expected<void, Refusal> Authority::CheckToken(const Encoding::Token& _token, Basis _basis) const noexcept
{
  // From the token back to the device whose own authority it is. A token names what it was made from by hash, so there is
  // no way round in a circle, and the depth is bounded all the same.
  const Encoding::Token* token = &_token;
  for (std::size_t depth = 0; depth < DELEGATION_DEPTH_MAX; ++depth)
  {
    if (!token->caveats.empty())
    {
      return Refuse(Refusal::Invalid);
    }
    if (const auto issued = CheckIssued(token->signer, {}, token->issuedAtNanoseconds, token->expiresAtNanoseconds, _basis); !issued)
    {
      return issued;
    }
    const Crypto::Hash256& signer = token->signer.device;
    if (!token->authority)
    {
      // Handed on by a device by its own authority. A node has none that it could hand on.
      const bool isOwn = token->issuer == Encoding::Principal{PrincipalKind::Device, signer};
      const bool isNode = m_log.FindDevice(signer) == nullptr || m_log.FindDevice(signer)->role == DeviceRole::Node;
      return isOwn && !isNode ? std::expected<void, Refusal>{} : Refuse(Refusal::Invalid);
    }

    const Encoding::Token* parent = m_credentials.FindToken(token->authority->token);
    if (parent == nullptr)
    {
      return Refuse(Refusal::NotHeld);
    }
    // Only ever narrower (Design/Identity.md, "Capabilities").
    if (parent->target != token->target || (token->rights & ~parent->rights) != 0 ||
        token->expiresAtNanoseconds > parent->expiresAtNanoseconds || token->issuedAtNanoseconds < parent->issuedAtNanoseconds ||
        parent->holder != token->issuer)
    {
      return Refuse(Refusal::Invalid);
    }
    const bool isDevice = token->issuer.kind == PrincipalKind::Device;
    if (isDevice ? token->issuer.name != signer || token->authority->hostingDecision.has_value()
                 : token->issuer.kind != PrincipalKind::ActiveObject || !token->authority->hostingDecision.has_value())
    {
      return Refuse(Refusal::Invalid);
    }
    if (const auto& hosting = token->authority->hostingDecision; hosting)
    {
      const Encoding::HostingDecision* decision = m_credentials.FindHostingDecision(*hosting);
      if (decision == nullptr)
      {
        return Refuse(Refusal::NotHeld);
      }
      if (decision->object != token->issuer.name || decision->host != signer)
      {
        return Refuse(Refusal::Invalid);
      }
      if (const auto checked = CheckHosting(*hosting, _basis); !checked)
      {
        return checked;
      }
    }
    token = parent;
  }
  return Refuse(Refusal::Invalid);
}

std::expected<void, Refusal> Authority::CheckIssued(const Encoding::SigningDevice& _signer, std::span<const Crypto::Hash256> _position,
                                                    std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds,
                                                    Basis _basis) const noexcept
{
  const Encoding::WorkingKeyCertificate* certificate = m_log.FindCertificate(_signer.certificate);
  if (certificate == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  if (certificate->device != _signer.device || _issuedAtNanoseconds < certificate->issuedAtNanoseconds ||
      _issuedAtNanoseconds >= certificate->expiresAtNanoseconds)
  {
    return Refuse(Refusal::Invalid);
  }
  for (const std::span<const Crypto::Hash256> position : {_position, std::span<const Crypto::Hash256>(certificate->position)})
  {
    switch (m_log.MembershipAt(_signer.device, position))
    {
    case KeyLog::Membership::Member:
      break;
    case KeyLog::Membership::NotAMember:
      return Refuse(Refusal::Invalid);
    case KeyLog::Membership::NotHeld:
      return Refuse(Refusal::NotHeld);
    }
  }
  if (_basis == Basis::LogAlone)
  {
    return {};
  }
  // Nothing tells a token that a thief made with a copied key from one made before, so after a lift it is given anew.
  if (!m_log.IsAccepted(_signer.device) || !m_log.AreAlgorithmsAccepted(certificate->workingKeys) ||
      !m_log.IsCertifiedAfterLifts(_signer.device, certificate->position))
  {
    return Refuse(Refusal::Revoked);
  }
  if (m_clock.IsTooFarAhead(_issuedAtNanoseconds))
  {
    return Refuse(Refusal::Invalid);
  }
  if (m_clock.HasPassed(_expiresAtNanoseconds))
  {
    return Refuse(Refusal::Expired);
  }
  return {};
}

std::expected<void, Refusal> Authority::CheckHosting(const Crypto::Hash256& _decision, Basis _basis) const noexcept
{
  const Encoding::HostingDecision* held = m_credentials.FindHostingDecision(_decision);
  if (held == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  return JudgeHosting(*held, _basis);
}

std::expected<void, Refusal> Authority::CheckHosting(const Encoding::HostingDecision& _decision) const noexcept
{
  return JudgeHosting(_decision, Basis::Now);
}

std::expected<void, Refusal> Authority::JudgeHosting(const Encoding::HostingDecision& _decision, Basis _basis) const noexcept
{
  // What an approval allows, and what was withdrawn, is for now alone. Whether a change counts is judged alike on every
  // device whatever it has learned since, so there neither is looked at.
  if (_basis != Basis::LogAlone && _decision.renewalOf)
  {
    // The first one says when you decided it, and so which withdrawals end it.
    const Encoding::HostingDecision* first = m_credentials.FindHostingDecision(*_decision.renewalOf);
    if (first == nullptr)
    {
      return Refuse(Refusal::NotHeld);
    }
    if (first->object != _decision.object || first->host != _decision.host || first->renewalOf)
    {
      return Refuse(Refusal::Invalid);
    }
  }
  if (_basis != Basis::LogAlone && m_credentials.IsEnded(_decision))
  {
    return Refuse(Refusal::Revoked);
  }
  if (const auto issued =
        CheckIssued(_decision.signer, _decision.position, _decision.issuedAtNanoseconds, _decision.expiresAtNanoseconds, _basis);
      !issued)
  {
    return issued;
  }
  if (_basis != Basis::LogAlone && !m_log.IsAccepted(_decision.host))
  {
    return Refuse(Refusal::Revoked);
  }
  // Whose decision it is to make: the object names its task, and the task names the device that decides it.
  const Encoding::CreateObject* object = m_creations.Find(_decision.object);
  const Encoding::CreateObject* task = m_creations.Find(_decision.task);
  if (object == nullptr || task == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&task->mode);
  if (object->owningTask != _decision.task || decided == nullptr)
  {
    return Refuse(Refusal::Invalid);
  }
  // An object that one device decides has one place, and that is there.
  const Crypto::Hash256* onePlace = DeciderOf(*object);
  if (!Decides(decided->device, _decision.signer.device, _basis) || (onePlace != nullptr && !Decides(*onePlace, _decision.host, _basis)))
  {
    return Refuse(Refusal::Invalid);
  }
  return _basis != Basis::LogAlone ? CheckWhatItRestsOn(_decision, _basis) : std::expected<void, Refusal>{};
}

std::expected<void, Refusal> Authority::CheckWhatItRestsOn(const Encoding::HostingDecision& _decision, Basis _basis) const noexcept
{
  // Which of your machines hosts is known from the events a root key signed, and not from anything the decision says.
  const Encoding::AddDevice* host = m_log.FindDevice(_decision.host);
  if (host == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  if (host->role != DeviceRole::Node)
  {
    return _decision.approval ? Refuse(Refusal::Invalid) : std::expected<void, Refusal>{};
  }
  if (!_decision.approval)
  {
    return Refuse(Refusal::NotApproved);
  }
  const Encoding::Approval* approval = m_credentials.FindApproval(*_decision.approval);
  if (approval == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  if (approval->task != _decision.task)
  {
    return Refuse(Refusal::NotApproved);
  }
  if (const auto* hosting = std::get_if<Encoding::AllowHosting>(&approval->body); hosting != nullptr)
  {
    // The task is sensitive as far as this decision goes, so a machine that somebody else can open is out of the
    // question whatever was signed.
    if (host->nodePlace != Encoding::NodePlace::OnPremises || hosting->host != _decision.host ||
        !std::ranges::binary_search(hosting->objects, _decision.object) || _decision.expiresAtNanoseconds > hosting->expiresAtNanoseconds)
    {
      return Refuse(Refusal::NotApproved);
    }
  }
  else if (!std::holds_alternative<Encoding::MarkNotSensitive>(approval->body))
  {
    // An approval of something else, such as spending, lets nothing be hosted.
    return Refuse(Refusal::NotApproved);
  }
  return JudgeApproval(*approval, _basis);
}

std::expected<void, Refusal> Authority::CheckApproval(const Crypto::Hash256& _approval) const noexcept
{
  const Encoding::Approval* approval = m_credentials.FindApproval(_approval);
  if (approval == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  return CheckApproval(*approval);
}

std::expected<void, Refusal> Authority::CheckApproval(const Encoding::Approval& _approval) const noexcept
{
  return JudgeApproval(_approval, Basis::Now);
}

std::expected<void, Refusal> Authority::CountsButForItsKey(const Encoding::Approval& _approval) const noexcept
{
  return JudgeApproval(_approval, Basis::NowByAnyRootKey);
}

std::expected<void, Refusal> Authority::CountsButForItsKey(const Encoding::HostingDecision& _decision) const noexcept
{
  return JudgeHosting(_decision, Basis::NowByAnyRootKey);
}

std::expected<void, Refusal> Authority::JudgeApproval(const Encoding::Approval& _approval, Basis _basis) const noexcept
{
  if (m_credentials.IsEnded(_approval))
  {
    return Refuse(Refusal::Revoked);
  }
  const auto* hosting = std::get_if<Encoding::AllowHosting>(&_approval.body);
  const auto* spending = std::get_if<Encoding::AllowSpending>(&_approval.body);
  const std::uint64_t endNanoseconds = hosting != nullptr    ? hosting->expiresAtNanoseconds
                                       : spending != nullptr ? spending->expiresAtNanoseconds
                                                             : std::numeric_limits<std::uint64_t>::max();
  // The reader saw to it that an end does not lie before the start.
  if ((hosting != nullptr || spending != nullptr) && endNanoseconds - _approval.issuedAtNanoseconds > HOSTING_APPROVAL_NANOSECONDS_MAX)
  {
    return Refuse(Refusal::Invalid);
  }
  if (const auto issued = CheckIssued(_approval.signer, _approval.position, _approval.issuedAtNanoseconds, endNanoseconds, _basis); !issued)
  {
    return issued;
  }
  const Encoding::KeyGroup* rootKey = m_log.FindRootKey(_approval.approvedBy);
  if (rootKey == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  if (_basis != Basis::NowByAnyRootKey &&
      (!IsApproverInForce(m_log.Judged(), _approval.approvedBy) || !m_log.AreAlgorithmsAccepted(*rootKey)))
  {
    return Refuse(Refusal::Revoked);
  }
  const Encoding::CreateObject* task = m_creations.Find(_approval.task);
  if (task == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  if (!std::holds_alternative<Encoding::DecidedByOneDevice>(task->mode) || !MayDecide(*task, _approval.signer.device))
  {
    return Refuse(Refusal::Invalid);
  }
  return {};
}

std::expected<Crypto::Hash256, Refusal> Authority::FindHostingApproval(const Crypto::Hash256& _task, const Crypto::Hash256& _object,
                                                                       const Crypto::Hash256& _node) const noexcept
{
  const Encoding::AddDevice* node = m_log.FindDevice(_node);
  const bool mayHostSensitive = node != nullptr && node->nodePlace == Encoding::NodePlace::OnPremises;
  Refusal refusal = Refusal::NotApproved;
  std::optional<Crypto::Hash256> longest;
  std::uint64_t longestNanoseconds = 0;
  std::uint64_t issuedNanoseconds = 0;
  for (const auto& [name, approval] : m_credentials.Approvals())
  {
    const auto* hosting = std::get_if<Encoding::AllowHosting>(&approval.body);
    const std::uint64_t endNanoseconds = hosting != nullptr ? hosting->expiresAtNanoseconds : std::numeric_limits<std::uint64_t>::max();
    // What lets money be spent lets nothing be hosted.
    // Of two that last as long, the one given last: a root key that is to be replaced has its place taken that way.
    const bool isBetter =
      endNanoseconds > longestNanoseconds || (endNanoseconds == longestNanoseconds && approval.issuedAtNanoseconds > issuedNanoseconds);
    if (approval.task != _task || !isBetter || std::holds_alternative<Encoding::AllowSpending>(approval.body) ||
        (hosting != nullptr && (!mayHostSensitive || hosting->host != _node || !std::ranges::binary_search(hosting->objects, _object))))
    {
      continue;
    }
    if (const auto checked = CheckApproval(name); checked)
    {
      longest = name;
      longestNanoseconds = endNanoseconds;
      issuedNanoseconds = approval.issuedAtNanoseconds;
    }
    else if (checked.error() == Refusal::CreationMissing)
    {
      refusal = Refusal::CreationMissing;
    }
  }
  return longest ? std::expected<Crypto::Hash256, Refusal>(*longest) : Refuse(refusal);
}

std::expected<bool, Refusal> Authority::IsSensitive(const Crypto::Hash256& _task) const noexcept
{
  bool isMissing = false;
  for (const auto& [name, approval] : m_credentials.Approvals())
  {
    if (approval.task != _task || !std::holds_alternative<Encoding::MarkNotSensitive>(approval.body))
    {
      continue;
    }
    const auto checked = CheckApproval(name);
    if (checked)
    {
      return false;
    }
    isMissing = isMissing || checked.error() == Refusal::CreationMissing;
  }
  return isMissing ? std::expected<bool, Refusal>(Refuse(Refusal::CreationMissing)) : std::expected<bool, Refusal>(true);
}

std::expected<Crypto::Hash256, Refusal> Authority::FindHosting(const Crypto::Hash256& _object,
                                                               const Crypto::Hash256& _device) const noexcept
{
  Refusal refusal = Refusal::NotAHost;
  std::optional<Crypto::Hash256> longest;
  std::uint64_t longestNanoseconds = 0;
  for (const auto& [name, decision] : m_credentials.HostingDecisions())
  {
    if (decision.object != _object || decision.host != _device)
    {
      continue;
    }
    const auto checked = CheckHosting(name, Basis::Now);
    if (checked && decision.expiresAtNanoseconds > longestNanoseconds)
    {
      longest = name;
      longestNanoseconds = decision.expiresAtNanoseconds;
    }
    if (!checked && checked.error() == Refusal::CreationMissing)
    {
      refusal = Refusal::CreationMissing;
    }
  }
  return longest ? std::expected<Crypto::Hash256, Refusal>(*longest) : Refuse(refusal);
}

std::expected<Encoding::ScopeReach, Refusal> Authority::ReachOf(const Crypto::Hash256& _decision) const noexcept
{
  if (CheckHosting(_decision, Basis::Now))
  {
    return Encoding::ScopeReach::Content;
  }
  if (const auto given = CheckHosting(_decision, Basis::LogAlone); !given)
  {
    return Refuse(given.error());
  }
  return Encoding::ScopeReach::Withheld;
}

std::expected<void, Refusal> Authority::WasGiven(const Encoding::Token& _token) const noexcept
{
  return CheckToken(_token, Basis::LogAlone);
}

std::expected<void, Refusal> Authority::CheckSigner(const Encoding::SigningDevice& _signer) const noexcept
{
  if (!Rules::IsCallerAccepted(m_log.Judged(), _signer.device, Rules::CallKind::Ordinary, false))
  {
    return Refuse(Refusal::Revoked);
  }
  const Encoding::WorkingKeyCertificate* certificate = m_log.FindCertificate(_signer.certificate);
  if (certificate == nullptr)
  {
    return Refuse(Refusal::NotHeld);
  }
  if (certificate->device != _signer.device || !m_log.AreAlgorithmsAccepted(certificate->workingKeys) ||
      m_log.MembershipAt(_signer.device, certificate->position) != KeyLog::Membership::Member ||
      m_clock.IsTooFarAhead(certificate->issuedAtNanoseconds))
  {
    return Refuse(Refusal::Invalid);
  }
  if (!m_log.IsCertifiedAfterLifts(_signer.device, certificate->position))
  {
    return Refuse(Refusal::Revoked);
  }
  if (m_clock.HasPassed(certificate->expiresAtNanoseconds))
  {
    return Refuse(Refusal::Expired);
  }
  return {};
}

std::expected<std::uint32_t, Refusal> Authority::WithoutPublishing(const Crypto::Hash256& _object, std::uint32_t _rights) const noexcept
{
  if ((_rights & Encoding::RIGHT_WRITE) == 0)
  {
    return _rights;
  }
  const Encoding::CreateObject* creation = m_creations.Find(_object);
  if (creation == nullptr && !m_creations.IsAbsent(_object))
  {
    return Refuse(Refusal::CreationMissing);
  }
  // One that is not on this device can't be written here. What else the holder may do with it stands: call it, say.
  const bool mayBeWritten = creation != nullptr && creation->objectType != Encoding::APP_OBJECT_TYPE;
  return mayBeWritten ? _rights : _rights & ~Encoding::RIGHT_WRITE;
}

bool Authority::MayPublish(const Crypto::Hash256& _device) const noexcept
{
  const Encoding::AddDevice* device = m_log.FindDevice(_device);
  return device != nullptr && device->role == DeviceRole::Home && device->isInteractive;
}

bool Authority::MayDecide(const Encoding::CreateObject& _creation, const Crypto::Hash256& _device) const noexcept
{
  const Crypto::Hash256* decider = DeciderOf(_creation);
  bool isFrozen = false;
  return decider == nullptr || (Rules::DecidingDevice(m_log.Judged(), *decider, isFrozen) == _device && !isFrozen);
}

bool Authority::IsInDecidingLine(const Crypto::Hash256& _firstDecider, const Crypto::Hash256& _device) const noexcept
{
  // Heirs follow each other at most once each, and the log has at most this many events that could name one.
  Crypto::Hash256 device = _firstDecider;
  for (std::size_t step = 0; step <= Rules::KEY_EVENT_CEILING; ++step)
  {
    if (device == _device)
    {
      return true;
    }
    const Rules::Heir heir = Rules::HeirOf(m_log.Judged(), device);
    if (!heir.isNamed)
    {
      return false;
    }
    device = heir.device;
  }
  return false;
}

bool Authority::IsInherited(const Encoding::CreateObject& _creation) const noexcept
{
  const Crypto::Hash256* decider = DeciderOf(_creation);
  return decider != nullptr && Rules::HeirOf(m_log.Judged(), *decider).isNamed;
}

HeldOrder* Authority::JudgedOrderOf(const Crypto::Hash256& _object, const Crypto::Hash256& _firstDecider) const noexcept
{
  HeldOrder* order = m_orders.Find(_object);
  if (order == nullptr || order->judgedInPass == m_orders.Pass())
  {
    return order;
  }
  // Each write as the rules read it. One whose certificate is not here is left out: it is not judged yet, and neither
  // is what follows it.
  std::vector<Rules::OrderEntry> entries;
  std::vector<const OrderWrite*> judged;
  std::map<Crypto::Hash256, std::vector<Rules::ChainItem>> chainsHeld;
  order->standings.clear();
  for (const OrderWrite& write : order->writes)
  {
    const Encoding::WorkingKeyCertificate* certificate = m_log.FindCertificate(write.signer.certificate);
    if (certificate == nullptr)
    {
      continue;
    }
    if (certificate->device != write.signer.device || !write.follows)
    {
      order->standings[write.name] = Rules::EntryStanding::Refused;
      continue;
    }
    const Crypto::Hash256& device = write.signer.device;
    if (!chainsHeld.contains(device))
    {
      chainsHeld.emplace(device, m_chains.ItemsOf(device));
    }
    entries.push_back({.id = write.name,
                       .follows = *write.follows,
                       .item = {.device = device,
                                .link = {.number = write.place.number,
                                         .hash = Encoding::LinkOf(device, write.place, Encoding::LinkKind::Change, write.name)},
                                .cites = write.position,
                                .keyCertifiedAt = certificate->position}});
    judged.push_back(&write);
  }
  std::vector<Rules::DeviceChain> chains;
  chains.reserve(chainsHeld.size());
  for (const auto& [device, items] : chainsHeld)
  {
    chains.push_back({.device = device, .items = items});
  }
  // What was passed over is no decision: of a device outside the line it is refused, and of a removed device above
  // its heir's start it is held for the person to look at.
  for (const auto& [name, passed] : order->passedOver)
  {
    order->standings[name] = passed.isOfLine ? Rules::EntryStanding::Held : Rules::EntryStanding::Refused;
  }
  order->judgment = Rules::JudgeOrder(m_log.Judged(), _firstDecider, chains, entries);
  for (std::size_t index = 0; index < judged.size(); ++index)
  {
    // A name that is there twice is one change that the store took twice, which it does not.
    order->standings.try_emplace(judged[index]->name, order->judgment.standings[index]);
  }
  order->judgedInPass = m_orders.Pass();
  return order;
}

std::expected<Crypto::Hash256, Refusal> Authority::OrderHeadOf(const Crypto::Hash256& _object,
                                                               const Encoding::CreateObject& _creation) const noexcept
{
  const Crypto::Hash256* decider = DeciderOf(_creation);
  const HeldOrder* order = decider != nullptr ? JudgedOrderOf(_object, *decider) : nullptr;
  if (order == nullptr || order->readAt == 0)
  {
    return Refuse(Refusal::CreationMissing);
  }
  if (order->isTooLong)
  {
    return Refuse(Refusal::NotHeld);
  }
  return order->judgment.hasHead ? order->judgment.head : _object;
}

ChangeVerdict Authority::JudgeChainItem(const Encoding::SigningDevice& _signer, const Encoding::ChainPlace& _place,
                                        std::span<const Crypto::Hash256> _position, const Encoding::LinkedItem& _item) const noexcept
{
  // The same steps as the first half of JudgeChange, for an item that names no object's authority.
  const Crypto::Hash256& device = _signer.device;
  const std::optional<Crypto::Hash256> held = m_chains.LinkAt(device, _place.number);
  if (!held)
  {
    return ChangeVerdict::NotYet;
  }
  if (*held != Encoding::LinkOf(device, _place, _item.kind, _item.name))
  {
    return ChangeVerdict::Refused;
  }
  switch (AdmissionOf(_signer, {.number = _place.number, .hash = *held}, _position))
  {
  case Rules::Admission::Admitted:
    return ChangeVerdict::Admitted;
  case Rules::Admission::Held:
    return ChangeVerdict::Held;
  case Rules::Admission::Refused:
    return ChangeVerdict::Refused;
  case Rules::Admission::Undecided:
    break;
  }
  return ChangeVerdict::NotYet;
}

std::expected<ChangeVerdict, Refusal> Authority::JudgeDelegatedWrite(const Encoding::Delegation& _delegation,
                                                                     const Crypto::Hash256& _device,
                                                                     const Crypto::Hash256& _object) const noexcept
{
  // By the log alone, and so not by the clock nor by what was withdrawn: two devices that heard of a stop at different
  // times still show the same (AGENTS.md R25).
  const Encoding::Token* token = m_credentials.FindToken(_delegation.token);
  const Encoding::AgentDelegation* agent = m_credentials.FindAgentDelegation(_delegation.token);
  if (token == nullptr && agent == nullptr)
  {
    return ChangeVerdict::NotYet;
  }
  std::expected<std::uint32_t, Refusal> rights = 0;
  if (agent != nullptr)
  {
    const auto judged = JudgeAgentDelegation(*agent, Basis::LogAlone);
    rights = judged ? AgentRightsOver(*agent, _object) : Refuse(judged.error());
    if (_delegation.hostingDecision || !MayRunAgent(*agent, _device))
    {
      return ChangeVerdict::Refused;
    }
  }
  else
  {
    const auto held = CheckDelegation(token->holder, _device, _delegation, Basis::LogAlone);
    const bool isOfObject = token->target == Encoding::TokenTarget{Encoding::TargetKind::Object, _object};
    rights = held ? std::expected<std::uint32_t, Refusal>(isOfObject ? token->rights : 0) : Refuse(held.error());
  }
  if (!rights && rights.error() == Refusal::CreationMissing)
  {
    return Refuse(Refusal::CreationMissing);
  }
  if (!rights && rights.error() == Refusal::NotHeld)
  {
    return ChangeVerdict::NotYet;
  }
  return rights && (*rights & Encoding::RIGHT_WRITE) != 0 ? ChangeVerdict::Admitted : ChangeVerdict::Refused;
}

Rules::Admission Authority::AdmissionOf(const Encoding::SigningDevice& _signer, const Rules::ChainLink& _link,
                                        std::span<const Crypto::Hash256> _position) const noexcept
{
  const Crypto::Hash256& device = _signer.device;
  const Encoding::WorkingKeyCertificate* certificate = m_log.FindCertificate(_signer.certificate);
  if (certificate != nullptr && certificate->device != device)
  {
    return Rules::Admission::Refused;
  }
  const Rules::JudgedLog& log = m_log.Judged();
  const std::vector<Rules::ChainItem> chain = m_chains.ItemsOf(device);
  // A signature covers the links behind it that were made under the same working key (Design/Identity.md, "What a
  // signature covers"), so another key's later signature does not vouch for this one's.
  if (certificate != nullptr && m_chains.SignedUpTo(device, _signer.certificate) >= _link.number)
  {
    return Rules::Admit(log, chain, {.device = device, .link = _link, .cites = _position, .keyCertifiedAt = certificate->position});
  }
  // Which working key made it is not known, and may never be: a device that was taken over can name a certificate that
  // nobody made, or one of its own that never signed this far. Its true key signed the chain above, or the link would
  // not be held, so the item is the device's. The rules read a working key for one thing, which is whether it was
  // certified after a lift. So the item is judged as if its key had been certified after every lift of the device,
  // which is the most any key can bring. Held or refused then is so whatever the key is, and anything better waits
  // for the key (ADR-050, "A change above a cut is held whatever working key it names").
  std::vector<Crypto::Hash256> lifts;
  for (const Rules::KeyEvent& event : log.events)
  {
    if (event.kind == Rules::KeyEventKind::Lift && event.subject == device)
    {
      lifts.push_back(event.id);
    }
  }
  const Rules::Admission atMost = Rules::Admit(log, chain, {.device = device, .link = _link, .cites = _position, .keyCertifiedAt = lifts});
  return atMost == Rules::Admission::Held || atMost == Rules::Admission::Refused ? atMost : Rules::Admission::Undecided;
}

std::expected<ChangeVerdict, Refusal> Authority::JudgeChange(std::span<const std::uint8_t> _change) const noexcept
{
  // The bytes came from this device's own store, by way of the runtime, and were signed before they got there. They
  // are read first here, because only they say on which chain to look.
  const auto change = _change.size() <= Encoding::CHANGE_BYTES_MAX
                        ? Encoding::ReadChange(_change)
                        : std::expected<Encoding::Change, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::TooLarge));
  if (!change)
  {
    return ChangeVerdict::Refused;
  }
  const Crypto::Hash256& device = change->signer.device;
  const auto* write = std::get_if<Encoding::WriteObject>(&change->body);
  const Encoding::CreateObject* object = write != nullptr ? m_creations.Find(write->object) : nullptr;
  if (write != nullptr && object == nullptr)
  {
    return Refuse(Refusal::CreationMissing);
  }
  // Who may publish an app goes by how the device was added, which never changes, and nobody can hand it on. So it is
  // looked at before all that a device may not have yet, to say the same everywhere, and before anything that grows
  // with the signer's chain, because whoever hosts an app can make as many of these as the store takes.
  if (object != nullptr && object->objectType == Encoding::AUDIT_LOG_OBJECT_TYPE && change->delegation)
  {
    return ChangeVerdict::Refused; // a device's broker writes its own log, for nobody else (ADR-091)
  }
  if (object != nullptr && object->objectType == Encoding::APP_OBJECT_TYPE)
  {
    if (change->delegation)
    {
      return ChangeVerdict::Refused;
    }
    if (m_log.FindDevice(device) == nullptr)
    {
      return ChangeVerdict::NotYet;
    }
    if (!MayPublish(device))
    {
      return ChangeVerdict::Refused;
    }
  }
  const std::optional<Crypto::Hash256> held = m_chains.LinkAt(device, change->place.number);
  if (!held)
  {
    return ChangeVerdict::NotYet;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, _change);
  if (*held != Encoding::LinkOf(device, change->place, Encoding::LinkKind::Change, name))
  {
    return ChangeVerdict::Refused;
  }
  const Rules::Admission admission = AdmissionOf(change->signer, {.number = change->place.number, .hash = *held}, change->position);
  if (admission == Rules::Admission::Refused)
  {
    return ChangeVerdict::Refused;
  }
  if (admission == Rules::Admission::Undecided)
  {
    return ChangeVerdict::NotYet;
  }

  // What is written, and by whose authority. An object is created by a device alone, for now.
  bool isHeldInOrder = false;
  if (write != nullptr && IsInherited(*object))
  {
    // An heir decides after another device, so a write counts by where it stands among all the others (ADR-077).
    const HeldOrder* order = JudgedOrderOf(write->object, *DeciderOf(*object));
    if (order == nullptr)
    {
      return Refuse(Refusal::CreationMissing);
    }
    const auto found = order->standings.find(name);
    const Rules::EntryStanding standing = found != order->standings.end() ? found->second : Rules::EntryStanding::Undecided;
    if (order->isTooLong || standing == Rules::EntryStanding::Undecided)
    {
      return ChangeVerdict::NotYet;
    }
    if (standing == Rules::EntryStanding::Refused)
    {
      return ChangeVerdict::Refused;
    }
    isHeldInOrder = standing == Rules::EntryStanding::Held;
  }
  else if (write != nullptr && DeciderOf(*object) != nullptr && !IsInDecidingLine(*DeciderOf(*object), device))
  {
    return ChangeVerdict::Refused;
  }
  if (change->delegation)
  {
    if (write == nullptr)
    {
      return ChangeVerdict::NotYet;
    }
    const auto allowed = JudgeDelegatedWrite(*change->delegation, device, write->object);
    if (!allowed || *allowed != ChangeVerdict::Admitted)
    {
      return allowed;
    }
  }
  return admission == Rules::Admission::Held || isHeldInOrder ? ChangeVerdict::Held : ChangeVerdict::Admitted;
}

} // namespace Neuron::BrokerCore
