// BrokerCore/VersionCommits.cpp
#include "pch.h"
#include "BrokerCore/VersionCommits.h"

#include "BrokerCore/AuditLog.h"
#include "BrokerCore/EpochKeys.h"
#include "Crypto/HashKind.h"
#include "Encoding/Manifest.h"
#include "Encoding/SigningChain.h"

#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{

namespace
{

constexpr std::uint32_t STATED_ANSWER_BYTES_MAX = 4096;

} // namespace

VersionCommits::VersionCommits(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void VersionCommits::Say(const Version& _version, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept
{
  Answer(m_parts.runtime, _version.call, _answer);
}

void VersionCommits::Reject(const Version& _version, std::uint32_t _detail) noexcept
{
  Say(_version, {.outcome = PCode::Outcome::Rejected, .detail = _detail, .results = {}});
}

std::optional<std::expected<void, std::uint32_t>> VersionCommits::Judge(const Encoding::CommitVersion& _version, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& self = identity.Self();
  const auto refuse = [](std::uint32_t _detail) { return std::expected<void, std::uint32_t>(std::unexpected(_detail)); };

  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return refuse(DetailOf(signer.error()));
  }
  const Encoding::CreateObject* object = identity.creations.Find(_version.object);
  if (object == nullptr)
  {
    return _isLast ? std::optional(refuse(DetailOf(Encoding::ServiceDetail::NotHere))) : std::nullopt;
  }
  // The audit log is the broker's own, so that no program of this device can say something else in it (ADR-091).
  if (object->objectType != _version.objectType || object->objectType == Encoding::AUDIT_LOG_OBJECT_TYPE)
  {
    return refuse(DetailOf(PCode::Detail::BadValue));
  }
  if (!identity.authority.MayDecide(*object, self))
  {
    return refuse(DetailOf(Encoding::ServiceDetail::NotDecidedHere));
  }

  // Whoever writes needs the right to: an active object by the token it holds, an agent by its delegation, and this
  // device by its own authority, which on a node covers what is hosted there and nothing else.
  Encoding::Principal writer{.kind = Encoding::PrincipalKind::Device, .name = self};
  if (_version.delegation)
  {
    const auto holder = identity.authority.HolderOf(*_version.delegation);
    if (!holder)
    {
      return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
    }
    writer = *holder;
  }
  const auto granted = identity.authority.FindGrant(writer, self, {.object = _version.object, .delegation = _version.delegation});
  if (!granted)
  {
    if (granted.error() == Refusal::CreationMissing && !_isLast)
    {
      return std::nullopt;
    }
    return refuse(DetailOf(granted.error()));
  }
  if ((granted->rights & Encoding::RIGHT_WRITE) == 0)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }
  // Every chunk is under an epoch that may be written under now. One that was found before a removal came in is not,
  // and the runtime finds one again and seals again.
  if (!m_parts.epochs->MayWriteUnder(_version.object, _version.chunks))
  {
    return refuse(DetailOf(Encoding::ServiceDetail::EpochEnded));
  }
  return std::expected<void, std::uint32_t>{};
}

VersionCommits::OrderStep VersionCommits::FollowOrder(Version& _version, bool _isLast) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& name = _version.asked.object;
  const Encoding::CreateObject* object = identity.creations.Find(name);
  _version.inheritedHead.reset();
  if (object == nullptr || !identity.authority.IsInherited(*object))
  {
    return OrderStep::Follows;
  }
  const auto moved = [this, &_version](std::vector<Crypto::Hash256> _heads)
  {
    Say(_version,
        {.outcome = PCode::Outcome::Conflict,
         .detail = DetailOf(Encoding::ServiceDetail::HeadsMoved),
         .results = Encoding::VersionCommitted{.change = {}, .refusal = {.heads = std::move(_heads), .knownIntent = {}, .chainEnd = {}}}});
    return OrderStep::Answered;
  };
  const auto head = identity.authority.OrderHeadOf(name, *object);
  if (!head && head.error() == Refusal::CreationMissing)
  {
    // At the last, the writes are not as they were read: this device has written since. Whoever asked reads again.
    return _isLast ? moved({}) : OrderStep::NeedsWrites;
  }
  if (!head)
  {
    Reject(_version, DetailOf(head.error()));
    return OrderStep::Answered;
  }
  HeldOrder* order = identity.orders.Find(name);
  const bool isFollowed = _version.asked.follows.size() == 1 && _version.asked.follows.front() == *head;
  if (order != nullptr && (order->statedHead != *head || !isFollowed))
  {
    // Whoever reads the object from the store is to find this head. It is said again whenever a version missed it,
    // because a store that was started again knows nothing of it.
    order->statedHead = *head;
    auto record = Encoding::WriteBrokerToStore(Encoding::StateOrderHead{.object = name, .head = *head});
    m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), STATED_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                       [](CallResult&&) {});
  }
  if (!isFollowed)
  {
    return moved({*head});
  }
  _version.inheritedHead = *head;
  return OrderStep::Follows;
}

void VersionCommits::Serve(Ipc::IncomingCallId _call, Encoding::CommitVersion&& _version, std::uint64_t _deadlineNanoseconds) noexcept
{
  auto version = std::make_shared<Version>(
    Version{.call = _call, .asked = std::move(_version), .deadlineNanoseconds = _deadlineNanoseconds, .change = {}, .inheritedHead = {}});
  Begin(version);
}

void VersionCommits::Begin(const std::shared_ptr<Version>& _version) noexcept
{
  const Encoding::Principal writer = m_parts.identity.authority.CallerOf(_version->asked.delegation, m_parts.identity.Self());
  BeginUse(m_parts, writer,
           [this, version = _version, writer](bool _isBegun)
           {
             if (_isBegun)
             {
               CheckAndCommit(version, writer);
             }
             else
             {
               Reject(*version, DetailOf(Encoding::ServiceDetail::TrailNotKept));
             }
           });
}

void VersionCommits::CheckAndCommit(const std::shared_ptr<Version>& _version, const Encoding::Principal& _writer) noexcept
{
  m_parts.checks.Run(
    [this, version = _version, _writer, isNoted = false](bool _isLast) mutable
    {
      if (_writer.kind != Encoding::PrincipalKind::Agent &&
          m_parts.identity.authority.CallerOf(version->asked.delegation, m_parts.identity.Self()).kind == Encoding::PrincipalKind::Agent)
      {
        Begin(version); // the delegation came in since, and an agent's use is begun as one
        return CheckStep::Done;
      }
      const auto judged = Judge(version->asked, _isLast);
      if (!judged)
      {
        return CheckStep::NeedsCreations;
      }
      if (!std::exchange(isNoted, true)) // the order of its writes may take more than one round
      {
        NoteUse(m_parts, _writer,
                {.agent = {},
                 .kind = Encoding::AuditUseKind::Write,
                 .object = version->asked.object,
                 .interfaceHash = {},
                 .operation = 0,
                 .detail = *judged ? 0 : judged->error()});
      }
      if (!*judged)
      {
        Reject(*version, judged->error());
        return CheckStep::Done;
      }
      switch (FollowOrder(*version, _isLast))
      {
      case OrderStep::NeedsWrites:
        return CheckStep::NeedsCreations;
      case OrderStep::Answered:
        return CheckStep::Done;
      case OrderStep::Follows:
        break;
      }
      m_parts.committer.Commit([this, version](const Encoding::ChainPlace& _place) { return Build(*version, _place); },
                               [this, version](CommitEnd&& _end)
                               {
                                 const bool isDone = PCode::EffectOf(_end.outcome) == PCode::Effect::Done;
                                 Encoding::VersionCommitted committed{.change = {}, .refusal = std::move(_end.refusal)};
                                 if (isDone)
                                 {
                                   committed.change = version->change;
                                 }
                                 if (version->inheritedHead)
                                 {
                                   // Done or not, what is held here of the object's writes is short of the store's.
                                   m_parts.identity.orders.Outdate(version->asked.object);
                                 }
                                 Say(*version, {.outcome = _end.outcome, .detail = _end.detail, .results = std::move(committed)});
                               });
      return CheckStep::Done;
    });
}

std::optional<CommitPlan> VersionCommits::Build(Version& _version, const Encoding::ChainPlace& _place) noexcept
{
  if (_version.deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
  {
    m_parts.runtime.Refuse(_version.call); // it must not be started any more (Ipc/CallEvent.h)
    return std::nullopt;
  }
  // It may have waited behind other commits, and a suspension may have come in meanwhile.
  if (const auto judged = Judge(_version.asked, true); !judged || !*judged)
  {
    Reject(_version, judged ? judged->error() : DetailOf(Refusal::CreationMissing));
    return std::nullopt;
  }
  m_parts.identity.orders.BeginPass();
  if (FollowOrder(_version, true) != OrderStep::Follows)
  {
    return std::nullopt;
  }

  LocalIdentity& identity = m_parts.identity;
  Encoding::CommitVersion& asked = _version.asked;
  auto manifest = Encoding::WriteManifest({.object = asked.object,
                                           .device = identity.Self(),
                                           .number = _place.number,
                                           .objectType = asked.objectType,
                                           .contentVersion = asked.contentVersion,
                                           .chunks = std::move(asked.chunks)});
  if (!manifest)
  {
    Reject(_version, DetailOf(PCode::Detail::BadValue));
    return std::nullopt;
  }
  auto change = Encoding::WriteChange({.signer = identity.signer->Name(),
                                       .place = _place,
                                       .position = identity.log.PositionOf(identity.Self()),
                                       .delegation = asked.delegation,
                                       .intent = asked.intent,
                                       .body = Encoding::WriteObject{.object = asked.object,
                                                                     .follows = std::move(asked.follows),
                                                                     .manifest = Crypto::HashOf(Crypto::HashKind::Manifest, *manifest)}});
  if (!change)
  {
    Reject(_version, DetailOf(PCode::Detail::BadValue));
    return std::nullopt;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, *change);
  _version.change = {.number = _place.number, .hash = name};

  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Change, .name = name}};
  plan.entries.emplace_back(
    Encoding::CommitChange{.change = std::move(*change), .manifest = std::move(*manifest), .inheritedHead = _version.inheritedHead});
  plan.entries.emplace_back(
    Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(identity.Self(), _place, Encoding::LinkKind::Change, name))});
  if (asked.served)
  {
    plan.entries.emplace_back(Encoding::CommitServedIntent{std::move(*asked.served)});
  }
  for (Encoding::KeptValue& value : asked.kept)
  {
    plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Runtime, .value = std::move(value)});
  }
  return plan;
}

} // namespace Neuron::BrokerCore
