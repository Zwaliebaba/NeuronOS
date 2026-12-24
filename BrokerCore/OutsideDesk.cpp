// BrokerCore/OutsideDesk.cpp
#include "pch.h"
#include "BrokerCore/OutsideDesk.h"
#include "BrokerCore/RegionLimits.h"
#include "BrokerCore/Restoring.h"
#include "Encoding/Credentials.h"
#include "Encoding/Keys.h"
#include "Encoding/TaskRegions.h"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::ServiceDetail;
using PCode::Outcome;

/// Said of an attempt that lacks a creation, which is fetched before the next one.
constexpr std::uint32_t CREATION_MISSING = 0;

void Refuse(const OutsideDesk::OnAnswer& _onAnswer, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected) noexcept
{
  _onAnswer({.outcome = _outcome, .detail = _detail, .body = {}});
}

void Say(const OutsideDesk::OnAnswer& _onAnswer, const Encoding::OutsideResult& _result) noexcept
{
  auto body = Encoding::WriteOutsideResult(_result);
  if (!body)
  {
    Refuse(_onAnswer, DetailOf(PCode::Detail::ResultTooLarge), Outcome::NeedsChecking);
    return;
  }
  _onAnswer({.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)});
}

} // namespace

OutsideDesk::OutsideDesk(ServingParts& _parts, OutsideMachines& _machines) noexcept
  : m_parts(_parts),
    m_machines(_machines)
{
}

void OutsideDesk::Start(const Encoding::KnownMachines& _kept) noexcept
{
  m_known = _kept;
  m_machines.Set(m_known.outside);
}

void OutsideDesk::Serve(std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept
{
  const auto asked = std::make_shared<Asked>(Asked{.deadlineNanoseconds = _deadlineNanoseconds, .onAnswer = std::move(_onAnswer)});
  const auto request = Encoding::ReadOutsideRequest(_body);
  if (!request)
  {
    Refuse(asked->onAnswer, DetailOf(PCode::Detail::BadValue));
    return;
  }
  if (std::holds_alternative<Encoding::AskMachines>(*request))
  {
    Say(asked->onAnswer, Encoding::MachinesAre{m_known.outside});
    return;
  }
  if (const auto* told = std::get_if<Encoding::AskTaskRegions>(&*request))
  {
    Tell(asked, told->task);
    return;
  }
  // A device that came back from a backup changes nothing until the backup is judged (BrokerCore/Restoring.h).
  if (m_parts.restoring != nullptr && m_parts.restoring->IsReading())
  {
    Refuse(asked->onAnswer, DetailOf(ServiceDetail::EgressRefused));
    return;
  }
  if (const auto* known = std::get_if<Encoding::AskKnowMachine>(&*request))
  {
    Know(asked, known->machine);
  }
  else if (const auto* forgotten = std::get_if<Encoding::AskForgetMachine>(&*request))
  {
    Forget(asked, forgotten->machine);
  }
  else if (const auto* limited = std::get_if<Encoding::AskLimitRegions>(&*request))
  {
    Limit(asked, *limited);
  }
}

// ── The machines ──

void OutsideDesk::Know(const AskedPtr& _asked, const Encoding::OutsideMachine& _machine) noexcept
{
  const auto name = Encoding::NameOf(_machine.keys);
  // Keys that are a device's, a root key's or a storage node's are nobody else's: such a machine would be your device in
  // one place and a stranger in another.
  if (!name || !m_parts.identity.log.AreAlgorithmsAccepted(_machine.keys) || !m_parts.sessions.MayBeOutside(*name) ||
      m_parts.identity.log.FindWorkingKeys(*name) != nullptr || m_parts.identity.log.FindRootKey(*name) != nullptr ||
      std::ranges::any_of(m_known.machines, [&](const Encoding::KnownMachine& _node) { return _node.keys == _machine.keys; }))
  {
    Refuse(_asked->onAnswer, DetailOf(PCode::Detail::BadValue));
    return;
  }
  Encoding::KnownMachines known = m_known;
  std::erase_if(known.outside, [&](const Encoding::OutsideMachine& _held) { return _held.keys == _machine.keys; });
  if (known.outside.size() >= Encoding::OUTSIDE_MACHINES_MAX)
  {
    Refuse(_asked->onAnswer, DetailOf(ServiceDetail::NoRoom));
    return;
  }
  known.outside.push_back(_machine);
  std::ranges::sort(known.outside, {},
                    [](const Encoding::OutsideMachine& _held) { return Encoding::NameOf(_held.keys).value_or(Crypto::Hash256{}); });
  Keep(_asked, std::move(known), Encoding::MachineIsKnown{*name});
}

void OutsideDesk::Forget(const AskedPtr& _asked, const Crypto::Hash256& _machine) noexcept
{
  Encoding::KnownMachines known = m_known;
  std::erase_if(known.outside, [&](const Encoding::OutsideMachine& _held) { return Encoding::NameOf(_held.keys) == _machine; });
  Keep(_asked, std::move(known), Encoding::MachineIsForgotten{});
}

void OutsideDesk::Keep(const AskedPtr& _asked, Encoding::KnownMachines&& _known, const Encoding::OutsideResult& _result) noexcept
{
  if (m_isKeeping)
  {
    Refuse(_asked->onAnswer, 0, Outcome::Busy); // the list under way would be lost
    return;
  }
  if (_known == m_known)
  {
    Say(_asked->onAnswer, _result);
    return;
  }
  auto bytes = Encoding::WriteKnownMachines(_known);
  if (!bytes)
  {
    Refuse(_asked->onAnswer, DetailOf(PCode::Detail::BadValue));
    return;
  }
  m_isKeeping = true;
  m_parts.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_KNOWN_MACHINES, .bytes = std::move(bytes)}});
      return plan;
    },
    [this, _asked, known = std::move(_known), _result](CommitEnd&& _end) mutable
    {
      m_isKeeping = false;
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        Refuse(_asked->onAnswer, _end.detail, _end.outcome);
        return;
      }
      // Only what is durable is gone by: a machine that you added is there after a power cut, and one you took off is not.
      m_known = std::move(known);
      m_machines.Set(m_known.outside);
      Say(_asked->onAnswer, _result);
    });
}

// ── The regions of a task ──

void OutsideDesk::SayLimit(const AskedPtr& _asked, const Crypto::Hash256& _task) noexcept
{
  Say(_asked->onAnswer, Encoding::TaskRegionsAre{LimitOf(m_parts.identity, _task)});
}

void OutsideDesk::Tell(const AskedPtr& _asked, const Crypto::Hash256& _task) noexcept
{
  m_parts.checks.Run(
    [this, _asked, _task](bool _isLast)
    {
      Creations& creations = m_parts.identity.creations;
      if (const Encoding::CreateObject* task = creations.Find(_task); task == nullptr)
      {
        if (!_isLast && !creations.IsAbsent(_task))
        {
          return CheckStep::NeedsCreations;
        }
        Refuse(_asked->onAnswer, DetailOf(ServiceDetail::NotHere));
        return CheckStep::Done;
      }
      SayLimit(_asked, _task);
      return CheckStep::Done;
    });
}

std::expected<std::optional<Encoding::Credential>, std::uint32_t> OutsideDesk::JudgeLimit(const Encoding::AskLimitRegions& _limited,
                                                                                          const Crypto::Hash256& _salt) const noexcept
{
  LocalIdentity& identity = m_parts.identity;
  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return std::unexpected(signer.error() == Refusal::CreationMissing ? CREATION_MISSING : DetailOf(signer.error()));
  }
  const Encoding::CreateObject* task = identity.creations.Find(_limited.task);
  if (task == nullptr)
  {
    return std::unexpected(CREATION_MISSING);
  }
  if (DeciderOf(*task) == nullptr)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  if (!identity.authority.MayDecide(*task, identity.Self()))
  {
    return std::unexpected(DetailOf(ServiceDetail::NotDecidedHere));
  }
  const Encoding::RegionLimit now = LimitOf(identity, _limited.task);
  const Encoding::RegionLimit wanted{.isLimited = !_limited.regions.empty(), .regions = _limited.regions};
  if (now == wanted)
  {
    return std::nullopt;
  }
  // To take regions away is never held up. To add one is, as giving anything is (ADR-077).
  if (IsWider(now, wanted) && !identity.IsViewFresh())
  {
    return std::unexpected(DetailOf(ServiceDetail::ViewNotFresh));
  }
  Encoding::TaskRegions limit{.task = _limited.task,
                              .signer = identity.signer->Name(),
                              .salt = _salt,
                              .isLimited = wanted.isLimited,
                              .regions = wanted.regions,
                              .replaces = StandingLimitsOf(identity, _limited.task)};
  // Where more stand than one names, the rest goes on counting, the answer says so, and asking again takes the next.
  limit.replaces.resize(std::min(limit.replaces.size(), Encoding::TASK_REGIONS_REPLACES_MAX));
  auto bytes = Encoding::WriteTaskRegions(limit);
  if (!bytes)
  {
    return std::unexpected(DetailOf(PCode::Detail::BadValue));
  }
  Encoding::Credential item{.kind = Encoding::CredentialKind::TaskRegions, .item = std::move(*bytes), .signatures = {}};
  item.signatures = identity.signer->Sign(Encoding::NameOf(item));
  if (!identity.credentials.HasRoomFor(identity.Self(), item))
  {
    return std::unexpected(DetailOf(ServiceDetail::NoRoom));
  }
  return item;
}

void OutsideDesk::Limit(const AskedPtr& _asked, const Encoding::AskLimitRegions& _limited) noexcept
{
  Crypto::Hash256 salt{};
  if (!m_parts.port.FillRandom(salt).has_value())
  {
    Refuse(_asked->onAnswer, 0, Outcome::NotCommitted);
    return;
  }
  const auto refuse = [_asked](std::uint32_t _detail)
  { Refuse(_asked->onAnswer, _detail == CREATION_MISSING ? DetailOf(ServiceDetail::NotHere) : _detail); };
  m_parts.checks.Run(
    [this, _asked, _limited, salt, refuse](bool _isLast)
    {
      if (const auto judged = JudgeLimit(_limited, salt); !judged)
      {
        if (judged.error() == CREATION_MISSING && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        refuse(judged.error());
        return CheckStep::Done;
      }
      const auto made = std::make_shared<Encoding::Credential>();
      m_parts.committer.Commit(
        [this, _asked, _limited, salt, refuse, made](const Encoding::ChainPlace&) -> std::optional<CommitPlan>
        {
          // Once more: a limit or a removal may have come in while this waited behind other commits.
          auto again = JudgeLimit(_limited, salt);
          if (!again)
          {
            refuse(again.error());
            return std::nullopt;
          }
          if (!*again)
          {
            SayLimit(_asked, _limited.task);
            return std::nullopt;
          }
          if (_asked->deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
          {
            Refuse(_asked->onAnswer, 0, Outcome::NotCommitted);
            return std::nullopt;
          }
          *made = std::move(**again);
          auto record = Encoding::WriteCredentials({.items = {*made}});
          if (!record)
          {
            refuse(DetailOf(PCode::Detail::BadValue));
            return std::nullopt;
          }
          CommitPlan plan{.entries = {}, .item = std::nullopt};
          plan.entries.emplace_back(Encoding::CommitCredentials{std::move(*record)});
          return plan;
        },
        [this, _asked, task = _limited.task, made](CommitEnd&& _end)
        {
          if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
          {
            Refuse(_asked->onAnswer, _end.detail, _end.outcome);
            return;
          }
          static_cast<void>(m_parts.identity.credentials.Take({.items = {*made}}));
          m_parts.view.Bump();
          SayLimit(_asked, task);
        });
      return CheckStep::Done;
    });
}

} // namespace Neuron::BrokerCore
