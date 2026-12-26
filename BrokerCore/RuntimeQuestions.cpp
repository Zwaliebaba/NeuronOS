// BrokerCore/RuntimeQuestions.cpp
#include "pch.h"
#include "BrokerCore/RuntimeQuestions.h"
#include "BrokerCore/EffectsJournal.h"
#include "BrokerCore/RegionLimits.h"
#include "Rules/DecidedOrder.h"

#include <set>
#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{

using Encoding::PrincipalKind;

RuntimeQuestions::RuntimeQuestions(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void RuntimeQuestions::Say(Ipc::IncomingCallId _call, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept
{
  Answer(m_parts.runtime, _call, _answer);
}

void RuntimeQuestions::Reject(Ipc::IncomingCallId _call, std::uint32_t _detail) noexcept
{
  Say(_call, {.outcome = PCode::Outcome::Rejected, .detail = _detail, .results = {}});
}

std::optional<std::uint64_t> RuntimeQuestions::LatencyTo(const Crypto::Hash256& _device) const noexcept
{
  const auto roundTrip = m_parts.sessions.SmoothedRoundTripNanoseconds(_device); // none for this device, which has no session
  return roundTrip ? std::optional(*roundTrip / 1000) : std::nullopt;
}

void RuntimeQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::FindHosts& _question) noexcept
{
  m_parts.checks.Run(
    [this, _call, object = _question.object](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      // In ascending order of the devices' names, which is the order of the hosting set.
      std::set<Crypto::Hash256> candidates;
      for (const auto& [name, decision] : identity.credentials.HostingDecisions())
      {
        if (decision.object == object)
        {
          candidates.insert(decision.host);
        }
      }
      Encoding::HostsFound found;
      // How sensitive the object's task is, for whoever plans where work runs. It is a help to the plan and no
      // protection: what may leave is checked when it is sent (AGENTS.md R23).
      const Encoding::CreateObject* creation = identity.creations.Find(object);
      if (creation == nullptr && !_isLast && !identity.creations.IsAbsent(object))
      {
        return CheckStep::NeedsCreations;
      }
      const std::optional<Crypto::Hash256> task = creation == nullptr       ? std::nullopt
                                                  : IsTaskObject(*creation) ? std::optional(object)
                                                                            : creation->owningTask;
      if (task)
      {
        const auto sensitive = identity.authority.IsSensitive(*task);
        if (!sensitive && sensitive.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        // What can't be told is taken for sensitive.
        found.sensitivity = sensitive && !*sensitive ? Encoding::TaskSensitivity::NotSensitive : Encoding::TaskSensitivity::Sensitive;
        found.limit = LimitOf(identity, *task);
      }
      if (creation != nullptr && IsTaskObject(*creation))
      {
        // The object of a task is hosted nowhere: the device that decides the task serves its calls (ADR-088).
        const Crypto::Hash256* decider = DeciderOf(*creation);
        bool isFrozen = false;
        const Crypto::Hash256 deciding =
          decider != nullptr ? Rules::DecidingDevice(identity.log.Judged(), *decider, isFrozen) : Crypto::Hash256{};
        candidates.clear();
        const Encoding::AddDevice* added = decider != nullptr && !isFrozen ? identity.log.FindDevice(deciding) : nullptr;
        if (added != nullptr)
        {
          const bool isSelf = deciding == identity.Self();
          const bool isThere = isSelf || m_parts.sessions.WasThere(deciding);
          if (!isThere)
          {
            m_parts.watch.Look(deciding);
          }
          found.hosts.push_back({.device = deciding,
                                 .role = added->role,
                                 .nodePlace = added->nodePlace,
                                 .isThisDevice = isSelf,
                                 .isReachable = isThere,
                                 .latencyMicroseconds = LatencyTo(deciding)});
        }
      }
      for (const Crypto::Hash256& device : candidates)
      {
        const auto hosting = identity.authority.FindHosting(object, device);
        if (!hosting && hosting.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        const Encoding::AddDevice* added = identity.log.FindDevice(device);
        if (!hosting || added == nullptr || found.hosts.size() == Encoding::HOSTS_MAX)
        {
          continue;
        }
        const bool isSelf = device == identity.Self();
        const bool isThere = isSelf || m_parts.sessions.WasThere(device);
        if (!isThere)
        {
          m_parts.watch.Look(device);
        }
        found.hosts.push_back({.device = device,
                               .role = added->role,
                               .nodePlace = added->nodePlace,
                               .isThisDevice = isSelf,
                               .isReachable = isThere,
                               .latencyMicroseconds = LatencyTo(device)});
      }
      Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(found)});
      return CheckStep::Done;
    });
}

void RuntimeQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::FindCapabilities& _question) noexcept
{
  m_parts.checks.Run(
    [this, _call, holder = _question.holder](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      Encoding::CapabilitiesFound found{.view = m_parts.view.Number(), .capabilities = {}};
      const bool isObject = holder.kind == PrincipalKind::ActiveObject;
      const auto hosting = isObject ? identity.authority.FindHosting(holder.name, identity.Self())
                                    : std::expected<Crypto::Hash256, Refusal>(Crypto::Hash256{});
      if (!hosting && hosting.error() == Refusal::CreationMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      bool isMissing = false;
      for (const auto& [name, token] : identity.credentials.Tokens())
      {
        if (!hosting || token.holder != holder || token.target.kind != Encoding::TargetKind::Object)
        {
          continue;
        }
        Encoding::Delegation delegation{.token = name, .hostingDecision = {}};
        if (isObject)
        {
          delegation.hostingDecision = *hosting;
        }
        auto granted = identity.authority.FindGrant(holder, identity.Self(), {.object = token.target.name, .delegation = delegation});
        if (!granted && granted.error() == Refusal::CreationMissing)
        {
          isMissing = true;
        }
        if (granted && found.capabilities.size() < Encoding::SERVICE_LIST_MAX)
        {
          found.capabilities.push_back(*granted);
        }
      }
      if (isMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(found)});
      return CheckStep::Done;
    });
}

void RuntimeQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::CheckCapability& _question) noexcept
{
  m_parts.checks.Run(
    [this, _call, question = _question](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      auto granted = identity.authority.FindGrant(question.holder, identity.Self(), question.capability);
      if (granted)
      {
        Say(_call, {.outcome = PCode::Outcome::Done,
                    .detail = 0,
                    .results = Encoding::CapabilityChecked{.view = m_parts.view.Number(), .granted = *granted}});
        return CheckStep::Done;
      }
      if (granted.error() == Refusal::CreationMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      // The runtime holds only what this broker gave it, so something that is not here never was a capability.
      const bool isWorn = granted.error() == Refusal::Expired || granted.error() == Refusal::Revoked;
      Reject(_call, isWorn ? DetailOf(granted.error()) : DetailOf(PCode::Detail::CapabilityInvalid));
      return CheckStep::Done;
    });
}

void RuntimeQuestions::Serve(Ipc::IncomingCallId _call, Encoding::JudgeChanges&& _question) noexcept
{
  m_parts.checks.Run(
    [this, _call, changes = std::move(_question.changes)](bool _isLast)
    {
      Encoding::ChangesJudged judged{.view = m_parts.view.Number(), .verdicts = {}};
      bool isMissing = false;
      for (const std::vector<std::uint8_t>& change : changes)
      {
        // All of them are looked at before anything is fetched, so that one round fetches for all.
        const auto verdict = m_parts.identity.authority.JudgeChange(change);
        isMissing = isMissing || !verdict;
        judged.verdicts.push_back(verdict.value_or(Encoding::ChangeVerdict::NotYet));
      }
      if (isMissing && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(judged)});
      return CheckStep::Done;
    });
}

void RuntimeQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::AwaitDevice& _question, std::uint64_t _deadlineNanoseconds) noexcept
{
  const Crypto::Hash256& device = _question.device;
  if (device == m_parts.identity.Self())
  {
    Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::DeviceReached{}});
    return;
  }
  if (_deadlineNanoseconds == Ipc::NO_DEADLINE)
  {
    Reject(_call, DetailOf(PCode::Detail::BadValue)); // it would be tried for ever (AGENTS.md R20)
    return;
  }
  if (!m_parts.identity.log.IsAccepted(device) || !m_parts.sessions.HasAddress())
  {
    Reject(_call, DetailOf(Encoding::ServiceDetail::DeviceUnknown));
    return;
  }
  if (m_parts.sessions.IsLockedThere(device))
  {
    // It is there, locked. Nobody waits out a deadline to learn that (ADR-144). The device itself is looked for
    // meanwhile, so that a copy of its standing key does not stand in its way for long.
    m_parts.sessions.LookFor(device);
    Say(_call, {.outcome = PCode::Outcome::Unreachable, .detail = DetailOf(Encoding::ServiceDetail::DeviceLocked), .results = {}});
    return;
  }
  m_parts.watch.Await(device, _deadlineNanoseconds,
                      [this, _call, device](bool _isReached)
                      {
                        if (_isReached)
                        {
                          Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::DeviceReached{}});
                        }
                        else
                        {
                          // Whoever waited for a device that is here locked is told so (ADR-144): the way opens when
                          // somebody unlocks it, and not when the network comes back.
                          const bool isLocked = m_parts.sessions.IsLockedThere(device);
                          Say(_call, {.outcome = PCode::Outcome::Unreachable,
                                      .detail = isLocked ? DetailOf(Encoding::ServiceDetail::DeviceLocked) : 0,
                                      .results = {}});
                        }
                      });
}

} // namespace Neuron::BrokerCore
