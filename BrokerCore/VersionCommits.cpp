// BrokerCore/VersionCommits.cpp
#include "pch.h"
#include "BrokerCore/VersionCommits.h"

#include "BrokerCore/EpochKeys.h"
#include "Crypto/HashKind.h"
#include "Encoding/Manifest.h"
#include "Encoding/SigningChain.h"

#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{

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
  if (object->objectType != _version.objectType)
  {
    return refuse(DetailOf(PCode::Detail::BadValue));
  }
  if (!identity.authority.MayDecide(*object, self))
  {
    return refuse(DetailOf(Encoding::ServiceDetail::NotDecidedHere));
  }

  // Whoever writes needs the right to: an active object by the token it holds, and this device by its own authority,
  // which on a node covers what is hosted there and nothing else.
  Encoding::Principal writer{.kind = Encoding::PrincipalKind::Device, .name = self};
  if (_version.delegation)
  {
    const Encoding::Token* token = identity.credentials.FindToken(_version.delegation->token);
    if (token == nullptr)
    {
      return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
    }
    writer = token->holder;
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

void VersionCommits::Serve(Ipc::IncomingCallId _call, Encoding::CommitVersion&& _version, std::uint64_t _deadlineNanoseconds) noexcept
{
  auto version = std::make_shared<Version>(
    Version{.call = _call, .asked = std::move(_version), .deadlineNanoseconds = _deadlineNanoseconds, .change = {}});
  m_parts.checks.Run(
    [this, version](bool _isLast)
    {
      const auto judged = Judge(version->asked, _isLast);
      if (!judged)
      {
        return CheckStep::NeedsCreations;
      }
      if (!*judged)
      {
        Reject(*version, judged->error());
        return CheckStep::Done;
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

  CommitPlan plan{.entries = {}, .item = name};
  plan.entries.emplace_back(Encoding::CommitChange{.change = std::move(*change), .manifest = std::move(*manifest)});
  plan.entries.emplace_back(Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(identity.Self(), _place, name))});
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
