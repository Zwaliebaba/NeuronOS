// BrokerCore/IdentityDesk.cpp
#include "pch.h"
#include "BrokerCore/IdentityDesk.h"
#include "BrokerCore/PairingDesk.h"
#include "BrokerCore/SecurityKeyDesk.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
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

// Two places, and the later versions the second rests on.
constexpr std::uint32_t HELD_THROUGH_ANSWER_BYTES_MAX =
  4096 + static_cast<std::uint32_t>(Encoding::HELD_LATER_VERSIONS_MAX * (Encoding::CHANGE_BYTES_MAX + 8));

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

[[nodiscard]] std::vector<Crypto::Hash256> RootKeysOf(const Rules::JudgedLog& _log) noexcept
{
  std::vector<Crypto::Hash256> keys;
  for (const Crypto::Hash256& key : _log.rootKeys)
  {
    if (_log.hasInception && key != Crypto::Hash256{})
    {
      keys.push_back(key);
    }
  }
  std::ranges::sort(keys);
  return keys;
}

/// What a switch would do to the log as it is held here: `_after` is that log judged with the switch.
[[nodiscard]] Encoding::SwitchPrepared WhatChanges(const Rules::JudgedLog& _before, const Rules::JudgedLog& _after) noexcept
{
  Encoding::SwitchPrepared changes;
  changes.endsContest = _before.isContested && !_after.isContested;
  changes.rootKeys = RootKeysOf(_after);
  for (const Crypto::Hash256& key : RootKeysOf(_before))
  {
    if (!std::ranges::binary_search(changes.rootKeys, key))
    {
      changes.rootKeysEnded.push_back(key);
    }
  }
  // The events are in ascending order of their names, and so is each list.
  for (std::size_t index = 0; index < _before.events.size(); ++index)
  {
    const Rules::KeyEvent& event = _before.events[index];
    const bool stood = _before.standings[index] == Rules::EventStanding::Counts || Rules::IsRemovalInForce(_before, index);
    const std::size_t later = Rules::FindEvent(_after, event.id);
    const bool counts = later != Rules::NO_EVENT && _after.standings[later] == Rules::EventStanding::Counts;
    if (stood && !counts && changes.eventsVoided.size() < Encoding::SWITCH_NAMES_MAX)
    {
      changes.eventsVoided.push_back(event.id);
    }
    if (event.kind != Rules::KeyEventKind::AddDevice)
    {
      continue;
    }
    const Rules::DeviceStanding was = Rules::StandingOf(_before, event.id);
    const Rules::DeviceStanding is = Rules::StandingOf(_after, event.id);
    if (was.isYours && !was.isRemoved && !is.isYours && changes.devicesLost.size() < Encoding::KNOWN_DEVICES_MAX)
    {
      changes.devicesLost.push_back(event.id);
    }
    if (was.isYours && was.isRemoved && is.isYours && !is.isRemoved && changes.devicesBack.size() < Encoding::KNOWN_DEVICES_MAX)
    {
      changes.devicesBack.push_back(event.id);
    }
  }
  // And the devices whose additions a root key's event had taken away, which the switch names from what was kept of
  // them (ADR-148). They are not in the log before it.
  for (const Rules::KeyEvent& event : _after.events)
  {
    const Rules::DeviceStanding is = Rules::StandingOf(_after, event.id);
    if (event.kind == Rules::KeyEventKind::AddDevice && Rules::FindEvent(_before, event.id) == Rules::NO_EVENT && is.isYours &&
        !is.isRemoved && changes.devicesBack.size() < Encoding::KNOWN_DEVICES_MAX)
    {
      changes.devicesBack.push_back(event.id);
    }
  }
  std::ranges::sort(changes.devicesBack);
  return changes;
}

/// Whether every algorithm of a group is in a list that is in ascending order.
[[nodiscard]] bool AreAllIn(const Encoding::KeyGroup& _group, const std::vector<std::uint32_t>& _algorithms) noexcept
{
  return !_group.keys.empty() && std::ranges::all_of(_group.keys, [&_algorithms](const Encoding::PublicKey& _key)
                                                     { return std::ranges::binary_search(_algorithms, _key.algorithm); });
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
  else if (auto* change = std::get_if<Encoding::AskSubmitSwitch>(&*request))
  {
    SubmitSwitch(std::move(*change), std::move(_onAnswer));
  }
  else if (const auto* events = std::get_if<Encoding::AskEvents>(&*request))
  {
    ListEvents(*events, _onAnswer);
  }
  else
  {
    ListDevices(_onAnswer);
  }
}

void IdentityDesk::ServeLocked(std::span<const std::uint8_t> _body, OnAnswer&& _onAnswer) noexcept
{
  auto request = Encoding::ReadIdentityRequest(_body);
  auto* submit = request ? std::get_if<Encoding::AskSubmit>(&*request) : nullptr;
  if (submit == nullptr)
  {
    // Preparing an event says what this device has seen, a suspension is signed by it, and the list of devices is for
    // whoever unlocked it.
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceLocked)));
    return;
  }
  Submit(std::move(*submit), std::move(_onAnswer));
}

bool MayBecomeRootKey(const Crypto::Hash256& _rootKey, std::span<const Crypto::Hash256> _standingInThePast, bool _isMadeHere,
                      bool _hasFixtureKeys) noexcept
{
  return _hasFixtureKeys || _isMadeHere || std::ranges::contains(_standingInThePast, _rootKey);
}

// ── An event for a root key to sign ──

void IdentityDesk::Prepare(const Encoding::AskPrepare& _asked, OnAnswer&& _onAnswer) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& judged = identity.log.Judged();
  // A switch is judged by its own past, in which its root key may be one that is none now, and it is what ends a
  // contest (Design/Identity.md, "Concurrent identity events", rules 6 and 7). It is prepared on a device that is no
  // device of yours as well: a forged replacement of the root key that added your devices voids every one of them, and
  // the switch that undoes the forgery has to be made somewhere (ADR-078).
  if (const auto* change = std::get_if<Encoding::SwitchWish>(&_asked.wish))
  {
    PrepareSwitch(_asked.rootKey, *change, _onAnswer);
    return;
  }
  // A device that is no device of yours any more prepares nothing else: whoever sits at it is to learn that first.
  if (!Rules::StandingOf(judged, identity.Self()).isYours)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::DeviceNotYours)));
    return;
  }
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
    if (!MayBecomeRootKey(Encoding::NameOf(replaced->addedKey).value_or(Crypto::Hash256{}), {}, isMadeHere, identity.hasFixtureKeys))
    {
      _onAnswer(BadValue());
      return;
    }
    // One whose signatures the log doesn't accept would sign key events, and then nothing it approves would count, nor
    // would a storage node take its permit (ADR-079). The answer says so, so that the page can.
    if (!identity.log.AreAlgorithmsAccepted(replaced->addedKey))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::AlgorithmsLockOut)));
      return;
    }
    // A second replacement of a key takes the first one's place when its hash is lower, and what the first one's key
    // signed goes with it (ADR-151). So this device writes none for a key that is no root key as it judges. Whoever
    // signs without this desk is not held by that, and the rules decide between the two.
    if (!IsRootKey(identity.log.Judged(), replaced->removedKey))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::KeyIsNoRootKey)));
      return;
    }
    PrepareWith(_asked.rootKey, Encoding::KeyEventBody{*replaced}, _onAnswer);
  }
  else if (const auto* stated = std::get_if<Encoding::SetAlgorithms>(&_asked.wish))
  {
    // To withdraw an algorithm only takes authority away, so nothing could bring back what a list locks out but an event
    // that somebody can still sign.
    if (!LeavesSigners(stated->algorithms))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::AlgorithmsLockOut)));
      return;
    }
    PrepareWith(_asked.rootKey, Encoding::KeyEventBody{*stated}, _onAnswer);
  }
}

bool IdentityDesk::LeavesSigners(const Encoding::AcceptedAlgorithms& _algorithms) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::WorkingKeyCertificate* certificate = identity.log.FindCertificate(identity.signer->Name().certificate);
  const Encoding::AddDevice* self = identity.log.FindDevice(identity.Self());
  // This device signs with its working key, proves which machine it is with its device key, and is handed keys that
  // are wrapped for its unwrapping key.
  if (certificate == nullptr || self == nullptr || !AreAllIn(certificate->workingKeys, _algorithms.signing) ||
      !AreAllIn(self->signingKeys, _algorithms.signing) || !AreAllIn(self->unwrappingKeys, _algorithms.wrapping))
  {
    return false;
  }
  // What a root key approves counts only while its algorithms are accepted, and a storage node takes its permit only
  // then. A root key that the list leaves out would still sign key events and could no longer undo a total loss, so
  // every root key that stands has to be inside the list. Whoever means to drop an algorithm replaces the key first.
  const std::vector<Crypto::Hash256> rootKeys = RootKeysOf(identity.log.Judged());
  return !rootKeys.empty() && std::ranges::all_of(rootKeys,
                                                  [&](const Crypto::Hash256& _key)
                                                  {
                                                    const Encoding::KeyGroup* group = identity.log.FindRootKey(_key);
                                                    return group != nullptr && AreAllIn(*group, _algorithms.signing);
                                                  });
}

// ── A switch, for the fallback key and a root key to sign ──

void IdentityDesk::PrepareSwitch(const Crypto::Hash256& _rootKey, const Encoding::SwitchWish& _wish, const OnAnswer& _onAnswer) noexcept
{
  constexpr std::size_t ROOT_KEYS_JUDGED = 2; // the rules judge two root keys, and the encoding has room for more
  const LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& judged = identity.log.Judged();
  if (_wish.rootKeys.size() != ROOT_KEYS_JUDGED)
  {
    _onAnswer(BadValue());
    return;
  }
  // What is to be left unnamed has to be an event that is held here and that a root key signed. Anything else is a
  // mistake in the list, and a switch is not made from a list with a mistake in it.
  for (const Crypto::Hash256& name : _wish.notYours)
  {
    const std::size_t index = Rules::FindEvent(judged, name);
    if (index == Rules::NO_EVENT && identity.log.IsShelved(name))
    {
      continue; // one that the broker kept, and that this switch would bring back (ADR-148): it is then left where it is
    }
    if (index == Rules::NO_EVENT || judged.events[index].kind == Rules::KeyEventKind::Inception ||
        judged.events[index].kind == Rules::KeyEventKind::Suspend)
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::NotHere)));
      return;
    }
  }
  // A key that was not theirs is a root key that this log knows, and a device that is to come back in spite of what
  // held it is one that is kept and held, with those keys left out.
  if (!std::ranges::all_of(_wish.notYourKeys,
                           [&identity](const Crypto::Hash256& _key) { return identity.log.FindRootKey(_key) != nullptr; }))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::NotHere)));
    return;
  }
  const std::vector<Crypto::Hash256> heldWithout = identity.log.HeldDevices(_wish.notYours, _wish.notYourKeys, {});
  if (!std::ranges::all_of(_wish.broughtBack,
                           [&heldWithout](const Crypto::Hash256& _device) { return std::ranges::binary_search(heldWithout, _device); }))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::NotHere)));
    return;
  }
  // A root key that the switch names is one that stood in the past it names, or one that this broker made on a security
  // key. That the log named it once is not enough: the forgery that a switch undoes named the forger's key, and the
  // fallback key would be spent on keeping it. A key that was made here counts as that while no event of that past made
  // it a root key: one that was a root key and was replaced since may be in a thief's hand, and the book still has it.
  // The past is the one with what the shelf gives back to it (ADR-148): a key that only a kept replacement names stood
  // there, and one that a kept replacement put out did not. It is the past the switch is written from, but where the
  // lists of the event have no room for the kept events and it is written without them.
  const KeyLog::PastRootKeys pastKeys = identity.log.RootKeysOfPast(_wish.notYours, _wish.notYourKeys, _wish.broughtBack);
  for (const Encoding::KeyGroup& rootKey : _wish.rootKeys)
  {
    const Crypto::Hash256 named = Encoding::NameOf(rootKey).value_or(Crypto::Hash256{});
    const bool isMadeHere =
      m_parts.securityKeys != nullptr && m_parts.securityKeys->HasMade(rootKey) && !std::ranges::binary_search(pastKeys.named, named);
    if (!MayBecomeRootKey(named, pastKeys.stood, isMadeHere, identity.hasFixtureKeys))
    {
      _onAnswer(BadValue());
      return;
    }
  }
  // Bringing one back may hold another again, which it had suspended: so this is asked anew with them.
  std::vector<Crypto::Hash256> devicesHeld = identity.log.HeldDevices(_wish.notYours, _wish.notYourKeys, _wish.broughtBack);
  const Encoding::KeyEvent event =
    identity.log.WithLists({.restsOn = {},
                            .hadSeen = {},
                            .body = Encoding::SwitchRootKeys{.fallbackKey = _wish.fallbackKey,
                                                             .rootKeys = _wish.rootKeys,
                                                             .nextFallbackCommitment = _wish.nextFallbackCommitment}},
                           _rootKey, _wish.notYours, _wish.notYourKeys, _wish.broughtBack);
  auto bytes = Encoding::WriteKeyEvent(event);
  if (!bytes)
  {
    _onAnswer(BadValue());
    return;
  }
  // The rules that will judge the switch on every device judge it here first, with the log as this device holds it.
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, *bytes);
  const Rules::JudgedLog after = identity.log.JudgedWith(event, name, _rootKey);
  const std::size_t index = Rules::FindEvent(after, name);
  if (index == Rules::NO_EVENT || after.standings[index] != Rules::EventStanding::Counts)
  {
    // The fallback key is not the one that was committed to, or the root key is none in the past the switch names.
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::SwitchWouldNotCount)));
    return;
  }
  // A root key whose signatures the log doesn't accept would sign key events, and then no approval and no permit. The
  // log that says so is the one with the switch in it: a list of algorithms that the switch leaves out goes with it, and
  // a forged list must not stop the switch that ends it.
  if (!std::ranges::all_of(_wish.rootKeys,
                           [&](const Encoding::KeyGroup& _named) { return identity.log.AreAlgorithmsAcceptedIn(after, _named); }))
  {
    _onAnswer(BadValue());
    return;
  }
  // The root key of the past signs it beside the fallback key, and each root key that it names signs it too (SubmitSwitch).
  m_parts.prepared.Note(Encoding::RootKeySigns::KeyEvent, _rootKey, *bytes);
  for (const Encoding::KeyGroup& rootKey : _wish.rootKeys)
  {
    m_parts.prepared.Note(Encoding::RootKeySigns::KeyEvent, Encoding::NameOf(rootKey).value_or(Crypto::Hash256{}), *bytes);
  }
  Encoding::SwitchPrepared prepared = WhatChanges(judged, after);
  prepared.event = std::move(*bytes);
  // Only those that the switch could have brought back: one that the person left out by its name is not held, it is
  // left out.
  std::erase_if(devicesHeld,
                [&_wish](const Crypto::Hash256& _device) { return std::ranges::find(_wish.notYours, _device) != _wish.notYours.end(); });
  prepared.devicesHeld = std::move(devicesHeld);
  prepared.isViewFresh = identity.IsViewFresh();
  _onAnswer(With(Outcome::Done, 0, prepared));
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
                       auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
                       auto* read = answer && answer->results ? std::get_if<Encoding::HeldThroughRead>(&*answer->results) : nullptr;
                       if (read == nullptr)
                       {
                         onStart(std::nullopt);
                         return;
                       }
                       // It has to be a link of the chain as it is held here too, or the rules could not say what is below it.
                       const auto start = [this, _removedDevice](const Encoding::ItemLink& _through) -> std::optional<Encoding::ItemLink>
                       {
                         const auto held = _through.number != 0 ? m_parts.identity.chains.LinkAt(_removedDevice, _through.number)
                                                                : std::optional<Crypto::Hash256>{};
                         return _through.number != 0 && held != _through.hash ? std::nullopt : std::optional(_through);
                       };
                       if (read->throughWithLater.number <= read->through.number)
                       {
                         onStart(start(read->through));
                         return;
                       }
                       // Versions without content are in the way (ADR-130). The store counts them as held where a later
                       // version of the same object is whole, and can't know whether that one is admitted. So the place
                       // beyond them is taken only if each of those is, and else the place before them.
                       m_parts.checks.Run(
                         [this, start, onStart, held = std::make_shared<Encoding::HeldThroughRead>(std::move(*read))](bool _isLast)
                         {
                           bool isEachAdmitted = true;
                           for (const std::vector<std::uint8_t>& change : held->later)
                           {
                             const auto verdict = m_parts.identity.authority.JudgeChange(change);
                             if (!verdict && verdict.error() == Refusal::CreationMissing && !_isLast)
                             {
                               return CheckStep::NeedsCreations;
                             }
                             isEachAdmitted = isEachAdmitted && verdict && *verdict == Encoding::ChangeVerdict::Admitted;
                           }
                           onStart(start(isEachAdmitted && !held->later.empty() ? held->throughWithLater : held->through));
                           return CheckStep::Done;
                         });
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
  if (std::holds_alternative<Encoding::SwitchRootKeys>(event->body))
  {
    // A switch is handed in with its own request, which asks that its root keys were shown.
    _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::RootKeyNotShown)));
    return;
  }
  // A replacement that was prepared while its key was a root key and is handed in after another replacement of that
  // key arrived would stand against that one, as one prepared now would (ADR-151). So it is not taken at this door.
  // One that the log holds already is the one that replaced the key, handed in again.
  if (const auto* replaced = std::get_if<Encoding::ReplaceRootKey>(&event->body))
  {
    const Rules::JudgedLog& judged = m_parts.identity.log.Judged();
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _asked.event.record);
    if (!IsRootKey(judged, replaced->removedKey) && Rules::FindEvent(judged, name) == Rules::NO_EVENT)
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::KeyIsNoRootKey)));
      return;
    }
  }
  Take(std::move(_asked.event), std::move(_onAnswer));
}

void IdentityDesk::SubmitSwitch(Encoding::AskSubmitSwitch&& _asked, OnAnswer&& _onAnswer) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_asked.event.record);
  const auto* change = event ? std::get_if<Encoding::SwitchRootKeys>(&event->body) : nullptr;
  const auto signatures = Encoding::ReadSignatureRecord(_asked.event.signatures);
  const auto shown = _asked.shown.empty() ? std::expected<Encoding::SignatureRecord, Encoding::EncodingFault>(Encoding::SignatureRecord{})
                                          : Encoding::ReadSignatureRecord(_asked.shown);
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _asked.event.record);
  if (change == nullptr || !signatures || !shown || (!_asked.shown.empty() && shown->subject != name))
  {
    _onAnswer(BadValue());
    return;
  }
  // After a switch only the root keys it names change your identity again. If nobody holds one of them, half of that is
  // gone, and if nobody holds either, all of it. So each has signed this switch: beside the fallback key, or to be shown.
  for (const Encoding::KeyGroup& rootKey : change->rootKeys)
  {
    const Crypto::Hash256 group = Encoding::NameOf(rootKey).value_or(Crypto::Hash256{});
    const auto signs = [&](const Encoding::SignatureRecord& _record)
    {
      return _record.subject == name &&
             std::ranges::any_of(
               _record.groups, [&](const Encoding::GroupSignature& _signature)
               { return _signature.keyGroup == group && CheckGroup(rootKey, name, _signature) == SignatureVerdict::Holds; });
    };
    if (!signs(*signatures) && !signs(*shown))
    {
      _onAnswer(Refused(Outcome::Rejected, DetailOf(ServiceDetail::RootKeyNotShown)));
      return;
    }
  }
  Take(std::move(_asked.event), std::move(_onAnswer));
}

void IdentityDesk::TakeCarried(Encoding::SignedRecord&& _event, std::function<void()>&& _onDone) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event.record);
  if (!event ||
      (!std::holds_alternative<Encoding::SwitchRootKeys>(event->body) && !std::holds_alternative<Encoding::ReplaceRootKey>(event->body)))
  {
    _onDone();
    return;
  }
  Take(std::move(_event), [onDone = std::move(_onDone)](Encoding::OwnerAnswer&&) { onDone(); });
}

void IdentityDesk::Take(Encoding::SignedRecord&& _signed, OnAnswer&& _onAnswer) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _signed.record);
  const std::uint64_t before = identity.log.Revision();
  const std::vector<Encoding::RecordVerdict> verdicts = identity.log.TakeEvents({&_signed, 1});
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
  // A switch may have taken what it rests on back from the shelf (ADR-148). The store holds that first, or it would
  // refuse the switch for resting on what is not there.
  HoldReturnedKeyEvents(
    m_parts,
    [this, counts, event = std::make_shared<Encoding::SignedRecord>(std::move(_signed)),
     onAnswer = std::make_shared<OnAnswer>(std::move(_onAnswer))](bool _isHeld)
    {
      if (!_isHeld)
      {
        m_parts.committer.GiveUp();
        (*onAnswer)(Refused(Outcome::NeedsChecking, 0));
        return;
      }
      m_parts.committer.Commit(
        [event](const Encoding::ChainPlace&)
        {
          CommitPlan plan;
          plan.entries.emplace_back(Encoding::CommitKeyEvent{std::move(event->record)});
          plan.entries.emplace_back(Encoding::CommitSignatures{std::move(event->signatures)});
          return std::optional(std::move(plan));
        },
        [this, counts, onAnswer](CommitEnd&& _end)
        {
          if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
          {
            m_parts.committer.GiveUp();
            (*onAnswer)(Refused(Outcome::NeedsChecking, _end.detail));
            return;
          }
          (*onAnswer)(With(Outcome::Done, 0, Encoding::EventSubmitted{.verdict = Encoding::RecordVerdict::Taken, .counts = counts}));
          DropSpentKeyEvents(m_parts);
        });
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

void IdentityDesk::ListEvents(const Encoding::AskEvents& _asked, const OnAnswer& _onAnswer) const noexcept
{
  const Rules::JudgedLog& judged = m_parts.identity.log.Judged();
  Encoding::EventsKnown known;
  known.isContested = judged.isContested;
  // In ascending order of their names already. The kinds of the rules are in the order of the bodies of an event.
  static_assert(static_cast<std::size_t>(Rules::KeyEventKind::RotateRecoveryKey) + 1 == std::variant_size_v<Encoding::KeyEventBody>);
  for (std::size_t index = 0; index < judged.events.size() && known.events.size() < Encoding::SWITCH_NAMES_MAX; ++index)
  {
    const Rules::KeyEvent& event = judged.events[index];
    known.events.push_back({.event = event.id,
                            .kind = static_cast<std::uint8_t>(static_cast<std::uint8_t>(event.kind) + 1u),
                            .signer = event.signer,
                            .subject = event.kind == Rules::KeyEventKind::AddDevice ? event.id : event.subject,
                            .added = event.kind == Rules::KeyEventKind::ReplaceRootKey ? event.addedKey : Crypto::Hash256{},
                            .counts = judged.standings[index] == Rules::EventStanding::Counts,
                            .isKept = judged.standings[index] == Rules::EventStanding::Kept});
  }
  // And what the broker kept of the events that a root key's event took away (ADR-148). They count for nothing. A
  // switch brings them back, so the person has to be able to say of each that it is not theirs.
  // All of them or none: KeptEvents gives none where they would not all fit, and then a switch is offered none.
  static_assert(SHELF_SHOWN_EVENTS_MAX == Encoding::SWITCH_NAMES_MAX);
  for (const KeyLog::KeptEvent& kept : m_parts.identity.log.KeptEvents(_asked.notYourKeys))
  {
    if (known.events.size() == Encoding::SWITCH_NAMES_MAX)
    {
      break;
    }
    known.events.push_back({.event = kept.id,
                            .kind = static_cast<std::uint8_t>(static_cast<std::uint8_t>(kept.kind) + 1u),
                            .signer = kept.signer,
                            .subject = kept.kind == Rules::KeyEventKind::AddDevice ? kept.id : kept.subject,
                            .added = kept.added,
                            .counts = false,
                            .isKept = false});
  }
  std::ranges::sort(known.events, {}, &Encoding::KnownEvent::event);
  // Every root key this device has heard of, the forger's too: the person says which were not theirs, and names the
  // ones that stay. Whoever holds a root key can make more keys than fit, with names of their choosing. So where the
  // list is cut, it is never cut before a key that counts, a key that the inception or a counting switch named, which
  // no root key alone makes, or a key that is at hand where the person sits. And the answer says how many are left out.
  std::vector<KeyLog::ShownRootKey> shown = m_parts.identity.log.ShownRootKeys();
  const auto rank = [&judged, &_asked](const KeyLog::ShownRootKey& _key)
  { return IsRootKey(judged, _key.name) || _key.isByTheFallbackKey || std::ranges::contains(_asked.keysHere, _key.name) ? 0 : 1; };
  std::ranges::stable_sort(shown, {}, rank);
  if (shown.size() > Encoding::KNOWN_ROOT_KEYS_MAX)
  {
    known.rootKeysLeftOut = static_cast<std::uint32_t>(shown.size() - Encoding::KNOWN_ROOT_KEYS_MAX);
    shown.resize(Encoding::KNOWN_ROOT_KEYS_MAX);
  }
  std::ranges::sort(shown, {}, &KeyLog::ShownRootKey::name);
  for (const KeyLog::ShownRootKey& key : shown)
  {
    known.rootKeys.push_back(
      {.group = *key.group, .counts = IsRootKey(judged, key.name), .namedBy = key.namedBy, .broughtInBy = key.broughtInBy});
  }
  known.fallbackCommitments = m_parts.identity.log.FallbackCommitments(Encoding::FALLBACK_COMMITMENTS_MAX);
  _onAnswer(With(Outcome::Done, 0, known));
}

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
