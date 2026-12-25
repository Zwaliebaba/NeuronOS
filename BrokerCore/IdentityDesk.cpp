// BrokerCore/IdentityDesk.cpp
#include "pch.h"
#include "BrokerCore/IdentityDesk.h"
#include "BrokerCore/PairingDesk.h"
#include "BrokerCore/SecurityKeyDesk.h"
#include "Crypto/HashKind.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/SigningChain.h"
#include "Rules/DecidedOrder.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint32_t HELD_THROUGH_ANSWER_BYTES_MAX = 4096;

using Encoding::OwnerAnswer;
using Encoding::ServiceDetail;
using PCode::Outcome;

[[nodiscard]] OwnerAnswer Refused(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .body = {}};
}

[[nodiscard]] OwnerAnswer BadValue() noexcept
{
  return Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
}

/// An answer with the desk's result. One that can't be written says that it needs checking where something was done.
[[nodiscard]] OwnerAnswer With(Outcome _outcome, std::uint32_t _detail, const Encoding::IdentityResult& _result) noexcept
{
  auto body = Encoding::WriteIdentityResult(_result);
  if (!body)
  {
    const bool hasNoEffect = PCode::EffectOf(_outcome) == PCode::Effect::None;
    return Refused(hasNoEffect ? Outcome::Rejected : Outcome::NeedsChecking, DetailOf(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = _outcome, .detail = _detail, .body = std::move(*body)};
}

[[nodiscard]] Encoding::ItemLink LinkOf(const Rules::ChainLink& _link) noexcept
{
  return {.number = _link.number, .hash = _link.hash};
}

/// Whether a lift that counts has ended this suspension (rule 5: a lift ends the suspensions it reaches).
[[nodiscard]] bool IsLifted(const Rules::JudgedLog& _log, std::size_t _suspension) noexcept
{
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    const Rules::KeyEvent& event = _log.events[index];
    if (event.kind == Rules::KeyEventKind::Lift && event.subject == _log.events[_suspension].subject &&
        _log.standings[index] == Rules::EventStanding::Counts && Rules::HasSeen(_log, index, _suspension))
    {
      return true;
    }
  }
  return false;
}

/// This device's own suspension of a device, if one stands. Another device's suspension of it is not this device's
/// word: that one falls when its signer is removed, and the person who suspended here was told that it is done.
[[nodiscard]] std::optional<Crypto::Hash256> FindOwnSuspension(const Rules::JudgedLog& _log, const Crypto::Hash256& _self,
                                                               const Crypto::Hash256& _device) noexcept
{
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    const Rules::KeyEvent& event = _log.events[index];
    if (event.kind == Rules::KeyEventKind::Suspend && event.signer == _self && event.subject == _device &&
        _log.standings[index] == Rules::EventStanding::Counts && !IsLifted(_log, index))
    {
      return event.id;
    }
  }
  return std::nullopt;
}

[[nodiscard]] bool IsRootKey(const Rules::JudgedLog& _log, const Crypto::Hash256& _key) noexcept
{
  return _key != Crypto::Hash256{} && std::ranges::find(_log.rootKeys, _key) != _log.rootKeys.end();
}

} // namespace

IdentityDesk::IdentityDesk(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void IdentityDesk::Serve(std::span<const std::uint8_t> _body, std::uint64_t /*_deadlineNanoseconds*/, OnAnswer&& _onAnswer) noexcept
{
  auto request = Encoding::ReadIdentityRequest(_body);
  if (!request)
  {
    _onAnswer(request.error() == Encoding::EncodingFault::UnsupportedVersion ? Refused(Outcome::UnsupportedVersion, 0) : BadValue());
    return;
  }
  if (const auto* prepare = std::get_if<Encoding::AskPrepare>(&*request))
  {
    Prepare(*prepare, std::move(_onAnswer));
  }
  else if (auto* submit = std::get_if<Encoding::AskSubmit>(&*request))
  {
    Submit(std::move(*submit), std::move(_onAnswer));
  }
  else if (const auto* suspend = std::get_if<Encoding::AskSuspend>(&*request))
  {
    Suspend(*suspend, std::move(_onAnswer));
  }
  else
  {
    ListDevices(_onAnswer);
  }
}

// ── An event for a root key to sign ──

void IdentityDesk::Prepare(const Encoding::AskPrepare& _asked, OnAnswer&& _onAnswer) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& judged = identity.log.Judged();
  // An event of a key that is no root key here would count for nothing, and whoever signs it should learn so now.
  if (!IsRootKey(judged, _asked.rootKey))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::CapabilityInvalid)));
    return;
  }
  // While the identity is contested nothing that rests on root authority counts, so no root key is asked to sign for
  // nothing. A removal is the exception: it stays in force for what it voids (Design/Identity.md, "Root keys").
  if (judged.isContested && !std::holds_alternative<Encoding::RemoveWish>(_asked.wish))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::IdentityContested)));
    return;
  }
  const auto isKnown = [&judged](const Crypto::Hash256& _device) { return Rules::StandingOf(judged, _device).isYours; };

  if (const auto* added = std::get_if<Encoding::AddDevice>(&_asked.wish))
  {
    // Keys that a device has or had are no new machine's, however that device stands. Signed for again they would be
    // a second device with the same keys. For a suspended device the suspension would end without the lift that says
    // which of its work counts, and for a removed one the removal would be undone for whoever holds a copy of the
    // keys. And of two accepted devices with the same keys, removing one would leave the machine in as the other: a
    // machine says itself which device its certificate is for. A suspension ends by a lift, and the machine of a
    // removed device comes back with new keys (the pairing desk's AskNewKeys).
    if (const std::optional<KeysOwner> owner = OwnerOfKeys(identity.log, added->signingKeys, added->unwrappingKeys))
    {
      const ServiceDetail detail = owner->standing == Encoding::KeysStanding::Removed     ? ServiceDetail::DeviceWasRemoved
                                   : owner->standing == Encoding::KeysStanding::Suspended ? ServiceDetail::DeviceIsSuspended
                                                                                          : ServiceDetail::DeviceHasTheseKeys;
      _onAnswer(Refused(Outcome::Rejected, DetailOf(detail)));
      return;
    }
    PrepareWith(_asked.rootKey, Encoding::KeyEventBody{*added}, _onAnswer);
  }
  else if (const auto* lift = std::get_if<Encoding::LiftWish>(&_asked.wish))
  {
    if (!isKnown(lift->device))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceUnknown)));
      return;
    }
    PrepareWith(_asked.rootKey, Encoding::LiftSuspension{.device = lift->device, .accepted = lift->accepted, .reaches = {}}, _onAnswer);
  }
  else if (const auto* removal = std::get_if<Encoding::RemoveWish>(&_asked.wish))
  {
    if (!isKnown(removal->device))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceUnknown)));
      return;
    }
    // What stays of the removed device's own suspensions is named by whoever asks, and has to be that.
    for (const Crypto::Hash256& kept : removal->keeps)
    {
      const std::size_t index = Rules::FindEvent(judged, kept);
      if (index == Rules::NO_EVENT || judged.events[index].kind != Rules::KeyEventKind::Suspend ||
          judged.events[index].signer != removal->device)
      {
        _onAnswer(BadValue());
        return;
      }
    }
    Encoding::RemoveDevice body{
      .device = removal->device, .cut = identity.chains.EndOf(removal->device), .heir = {}, .keeps = removal->keeps};
    std::ranges::sort(body.keeps);
    if (!removal->isInherited)
    {
      PrepareWith(_asked.rootKey, std::move(body), _onAnswer);
      return;
    }
    if (removal->device == identity.Self())
    {
      _onAnswer(BadValue()); // a device does not inherit from itself
      return;
    }
    const Encoding::ItemLink cut = body.cut;
    FindHeirStart(removal->device, cut,
                  [this, rootKey = _asked.rootKey, body = std::move(body),
                   onAnswer = std::move(_onAnswer)](std::optional<Encoding::ItemLink>&& _start) mutable
                  {
                    if (!_start)
                    {
                      onAnswer(Refused(Outcome::Busy, 0));
                      return;
                    }
                    body.heir = Encoding::Heir{.device = m_parts.identity.Self(), .start = *_start};
                    PrepareWith(rootKey, std::move(body), onAnswer);
                  });
  }
  else if (const auto* heir = std::get_if<Encoding::HeirWish>(&_asked.wish))
  {
    const Rules::DeviceStanding removed = Rules::StandingOf(judged, heir->removedDevice);
    if (!removed.isYours || !removed.isRemoved || heir->removedDevice == identity.Self())
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceUnknown)));
      return;
    }
    // Never above the cut of the removal that stands, which is what its signer had seen.
    Encoding::ItemLink cut = identity.chains.EndOf(heir->removedDevice);
    for (std::size_t index = 0; index < judged.events.size(); ++index)
    {
      const Rules::KeyEvent& event = judged.events[index];
      if (event.kind == Rules::KeyEventKind::Remove && event.subject == heir->removedDevice && Rules::IsRemovalInForce(judged, index) &&
          event.link.number < cut.number)
      {
        cut = LinkOf(event.link);
      }
    }
    FindHeirStart(heir->removedDevice, cut,
                  [this, rootKey = _asked.rootKey, removedDevice = heir->removedDevice,
                   onAnswer = std::move(_onAnswer)](std::optional<Encoding::ItemLink>&& _start)
                  {
                    if (!_start)
                    {
                      onAnswer(Refused(Outcome::Busy, 0));
                      return;
                    }
                    PrepareWith(
                      rootKey,
                      Encoding::NameHeir{.removedDevice = removedDevice, .heir = {.device = m_parts.identity.Self(), .start = *_start}},
                      onAnswer);
                  });
  }
  else if (const auto* accepted = std::get_if<Encoding::AcceptWish>(&_asked.wish))
  {
    if (!isKnown(accepted->device))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceUnknown)));
      return;
    }
    // The link has to be one of the device's chain as it is held here: a link that nobody holds would accept nothing,
    // and one of another branch would accept what the person never saw.
    const auto held = identity.chains.LinkAt(accepted->device, accepted->last.number);
    if (!held || *held != accepted->last.hash)
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::NotHere)));
      return;
    }
    PrepareWith(_asked.rootKey, Encoding::AcceptHeldWork{.device = accepted->device, .last = accepted->last, .reaches = {}}, _onAnswer);
  }
  else if (const auto* lowered = std::get_if<Encoding::LowerTimeFloor>(&_asked.wish))
  {
    PrepareWith(_asked.rootKey, Encoding::KeyEventBody{*lowered}, _onAnswer);
  }
  else if (const auto* replaced = std::get_if<Encoding::ReplaceRootKey>(&_asked.wish))
  {
    // A new root key is one that this broker made on a security key, or a fixture's. Another one's public half looks no
    // different on a page, and whoever holds it would be this identity.
    const bool isMadeHere = m_parts.securityKeys != nullptr && m_parts.securityKeys->IsMadeHere(replaced->addedKey);
    // One whose signatures the log doesn't accept would sign key events, and then no approval and no permit for a backup.
    if ((!isMadeHere && !identity.hasFixtureKeys) || !identity.log.AreAlgorithmsAccepted(replaced->addedKey))
    {
      _onAnswer(BadValue());
      return;
    }
    PrepareWith(_asked.rootKey, Encoding::KeyEventBody{*replaced}, _onAnswer);
  }
}

void IdentityDesk::PrepareWith(const Crypto::Hash256& _rootKey, Encoding::KeyEventBody&& _body, const OnAnswer& _onAnswer) noexcept
{
  const Encoding::KeyEvent event = m_parts.identity.log.WithLists({.restsOn = {}, .hadSeen = {}, .body = std::move(_body)}, _rootKey);
  auto bytes = Encoding::WriteKeyEvent(event);
  if (!bytes)
  {
    _onAnswer(BadValue()); // the wish does not make an event: a key group that is none, or more than an event holds
    return;
  }
  m_parts.prepared.Note(Encoding::RootKeySigns::KeyEvent, _rootKey, *bytes);
  _onAnswer(With(Outcome::Done, 0, Encoding::EventPrepared{std::move(*bytes)}));
}

void IdentityDesk::FindHeirStart(const Crypto::Hash256& _removedDevice, const Encoding::ItemLink& _cut, OnHeirStart&& _onStart) noexcept
{
  // The store says how far it holds what the removed device made, because that is where this device can go on from:
  // an order continues after what its new decider has seen (ADR-077).
  auto record = Encoding::WriteBrokerToStore(Encoding::ReadHeldThrough{.device = _removedDevice, .upTo = _cut.number});
  m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), HELD_THROUGH_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                     [this, _removedDevice, onStart = std::move(_onStart)](CallResult&& _result)
                     {
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       if (bytes == nullptr)
                       {
                         return; // the store is gone, and with it whoever would be answered
                       }
                       const auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
                       const auto* read = answer && answer->results ? std::get_if<Encoding::HeldThroughRead>(&*answer->results) : nullptr;
                       // It has to be a link of the chain as it is held here too, or the rules could not say what is below it.
                       const auto held = read != nullptr && read->through.number != 0
                                           ? m_parts.identity.chains.LinkAt(_removedDevice, read->through.number)
                                           : std::optional<Crypto::Hash256>{};
                       if (read == nullptr || (read->through.number != 0 && held != read->through.hash))
                       {
                         onStart(std::nullopt);
                         return;
                       }
                       onStart(read->through);
                     });
}

// ── An event with its signatures ──

void IdentityDesk::Submit(Encoding::AskSubmit&& _asked, OnAnswer&& _onAnswer) noexcept
{
  // A suspension is its signer's own and has a place on its chain, which only that device gives. It arrives by sync.
  const auto event = Encoding::ReadKeyEvent(_asked.event.record);
  if (!event || std::holds_alternative<Encoding::SuspendDevice>(event->body) || std::holds_alternative<Encoding::Inception>(event->body))
  {
    _onAnswer(BadValue());
    return;
  }
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _asked.event.record);
  const std::uint64_t before = identity.log.Revision();
  const std::vector<Encoding::RecordVerdict> verdicts = identity.log.TakeEvents({&_asked.event, 1});
  const Encoding::RecordVerdict verdict = verdicts.empty() ? Encoding::RecordVerdict::Refused : verdicts.front();
  if (identity.log.Revision() != before)
  {
    OnKeyLogChanged(m_parts);
  }
  if (verdict != Encoding::RecordVerdict::Taken)
  {
    std::uint32_t detail = DetailOf(PCode::Detail::BadValue);
    if (verdict == Encoding::RecordVerdict::NotYet)
    {
      detail = DetailOf(ServiceDetail::TooFarBehind);
    }
    else if (verdict == Encoding::RecordVerdict::Spent)
    {
      detail = DetailOf(ServiceDetail::EventSpent);
    }
    _onAnswer(With(Outcome::Rejected, detail, Encoding::EventSubmitted{.verdict = verdict, .counts = false}));
    return;
  }
  const Rules::JudgedLog& judged = identity.log.Judged();
  const std::size_t index = Rules::FindEvent(judged, name);
  const bool counts = index != Rules::NO_EVENT && judged.standings[index] == Rules::EventStanding::Counts;

  // The log acts on the event from here on, as it does on one that another device sent. So it has to become durable: a
  // store that will not keep it leaves this broker knowing what its next start would not, and it ends instead.
  m_parts.committer.Commit(
    [event = std::make_shared<Encoding::SignedRecord>(std::move(_asked.event))](const Encoding::ChainPlace&)
    {
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeyEvent{std::move(event->record)});
      plan.entries.emplace_back(Encoding::CommitSignatures{std::move(event->signatures)});
      return std::optional(std::move(plan));
    },
    [this, counts, onAnswer = std::move(_onAnswer)](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        m_parts.committer.GiveUp();
        onAnswer(Refused(Outcome::NeedsChecking, _end.detail));
        return;
      }
      onAnswer(With(Outcome::Done, 0, Encoding::EventSubmitted{.verdict = Encoding::RecordVerdict::Taken, .counts = counts}));
      DropSpentKeyEvents(m_parts);
    });
}

// ── A suspension, which this device signs itself ──

void IdentityDesk::Suspend(const Encoding::AskSuspend& _asked, OnAnswer&& _onAnswer) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& judged = identity.log.Judged();
  const Rules::DeviceStanding self = Rules::StandingOf(judged, identity.Self());
  if (!self.isYours || self.isRemoved || !self.isInteractive)
  {
    // A node or a device in a cupboard that is taken over could otherwise suspend every device you sit at.
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::NobodySitsHere)));
    return;
  }
  const Rules::DeviceStanding other = Rules::StandingOf(judged, _asked.device);
  if (_asked.device == identity.Self() || !other.isYours || other.isRemoved)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceUnknown)));
    return;
  }
  if (const auto standing = FindOwnSuspension(judged, identity.Self(), _asked.device))
  {
    _onAnswer(With(Outcome::Done, 0, Encoding::DeviceSuspended{*standing}));
    return;
  }

  // The suspension is the one item of its commit, so it is the last link the store holds of this chain when it is
  // durable, and its signature vouches for all before it.
  struct Made
  {
    Encoding::SignedRecord event;
    Crypto::Hash256 name{};
  };
  auto made = std::make_shared<Made>();
  auto onAnswer = std::make_shared<OnAnswer>(std::move(_onAnswer));
  m_parts.committer.Commit(
    [this, device = _asked.device, made, onAnswer](const Encoding::ChainPlace& _place) -> std::optional<CommitPlan>
    {
      const LocalIdentity& local = m_parts.identity;
      // Asked twice before the first was durable: the second finds the first.
      if (const auto standing = FindOwnSuspension(local.log.Judged(), local.Self(), device))
      {
        (*onAnswer)(With(Outcome::Done, 0, Encoding::DeviceSuspended{*standing}));
        return std::nullopt;
      }
      const Encoding::KeyEvent event{
        .restsOn = {},
        .hadSeen = {},
        .body =
          Encoding::SuspendDevice{.signer = local.signer->Name(), .place = _place, .device = device, .cut = local.chains.EndOf(device)}};
      auto bytes = Encoding::WriteKeyEvent(event);
      if (!bytes)
      {
        (*onAnswer)(BadValue());
        return std::nullopt;
      }
      made->name = Crypto::HashOf(Crypto::HashKind::KeyEvent, *bytes);
      made->event.record = std::move(*bytes);
      made->event.signatures = local.signer->Sign(Encoding::LinkOf(local.Self(), _place, Encoding::LinkKind::KeyEvent, made->name));
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeyEvent{made->event.record});
      plan.entries.emplace_back(Encoding::CommitSignatures{made->event.signatures});
      plan.item = Encoding::LinkedItem{.kind = Encoding::LinkKind::KeyEvent, .name = made->name};
      return plan;
    },
    [this, made, onAnswer](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        (*onAnswer)(Refused(_end.outcome, _end.detail));
        return;
      }
      // Durable, and so in force here before anything else is served.
      LocalIdentity& local = m_parts.identity;
      const std::uint64_t before = local.log.Revision();
      const std::vector<Encoding::RecordVerdict> verdicts = local.log.TakeEvents({&made->event, 1});
      if (local.log.Revision() != before)
      {
        OnKeyLogChanged(m_parts);
      }
      if (verdicts.empty() || verdicts.front() != Encoding::RecordVerdict::Taken)
      {
        // The store holds a suspension this log does not take, which its next start would judge anew.
        m_parts.committer.GiveUp();
        (*onAnswer)(Refused(Outcome::NeedsChecking, 0));
        return;
      }
      (*onAnswer)(With(Outcome::Done, 0, Encoding::DeviceSuspended{made->name}));
      DropSpentKeyEvents(m_parts);
    });
}

// ── What this device knows ──

void IdentityDesk::ListDevices(const OnAnswer& _onAnswer) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& judged = identity.log.Judged();
  Encoding::DevicesKnown known;
  known.isContested = judged.isContested;
  for (const Crypto::Hash256& key : judged.rootKeys)
  {
    if (key != Crypto::Hash256{})
    {
      known.rootKeys.push_back(key);
    }
  }
  std::ranges::sort(known.rootKeys);
  for (const Rules::KeyEvent& event : judged.events)
  {
    const Rules::DeviceStanding standing = Rules::StandingOf(judged, event.id);
    const Encoding::AddDevice* added = standing.isYours ? identity.log.FindDevice(event.id) : nullptr;
    if (added == nullptr || known.devices.size() == Encoding::KNOWN_DEVICES_MAX)
    {
      continue;
    }
    Encoding::KnownDevice device{.device = event.id,
                                 .role = added->role,
                                 .isInteractive = added->isInteractive,
                                 .isThisDevice = event.id == identity.Self(),
                                 .isRemoved = standing.isRemoved,
                                 .isSuspended = standing.isSuspended,
                                 .chainEnd = identity.chains.EndOf(event.id),
                                 .heir = {},
                                 .decidesNothing = false};
    if (standing.isRemoved)
    {
      const Rules::Heir heir = Rules::HeirOf(judged, event.id);
      if (heir.isNamed)
      {
        device.heir = heir.device;
      }
      bool isFrozen = false;
      static_cast<void>(Rules::DecidingDevice(judged, event.id, isFrozen));
      device.decidesNothing = isFrozen;
    }
    known.devices.push_back(device);
  }
  std::ranges::sort(known.devices, {}, &Encoding::KnownDevice::device);
  _onAnswer(With(Outcome::Done, 0, known));
}

} // namespace Neuron::BrokerCore
