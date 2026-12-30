// BrokerCore/KeyLog.cpp
#include "pch.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::RecordVerdict;

constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000;

[[nodiscard]] Rules::ChainLink ToRules(const Encoding::ItemLink& _link) noexcept
{
  return {.number = _link.number, .hash = _link.hash};
}

[[nodiscard]] Rules::DeviceRole ToRules(Encoding::DeviceRole _role) noexcept
{
  switch (_role)
  {
  case Encoding::DeviceRole::Home:
    return Rules::DeviceRole::Home;
  case Encoding::DeviceRole::Cache:
    return Rules::DeviceRole::Cache;
  case Encoding::DeviceRole::Node:
    break;
  }
  return Rules::DeviceRole::Node;
}

/// The name of a group that was read from a record, which always has one.
[[nodiscard]] Crypto::Hash256 NameOfRead(const Encoding::KeyGroup& _group) noexcept
{
  return Encoding::NameOf(_group).value_or(Crypto::Hash256{});
}

/// Fills in what a kind of event says beyond who signed it and what it rests on and had seen.
class RulesEventWriter
{
public:
  explicit RulesEventWriter(Rules::KeyEvent& _outEvent) noexcept
    : m_event(_outEvent)
  {
  }

  void operator()(const Encoding::Inception& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::Inception;
    m_event.fallbackCommitment = _body.fallbackCommitment;
    SetRootKeys(_body.rootKeys);
  }
  void operator()(const Encoding::AddDevice& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::AddDevice;
    m_event.role = ToRules(_body.role);
    m_event.isInteractive = _body.isInteractive;
    m_event.isRented = _body.nodePlace == Encoding::NodePlace::Rented;
  }
  void operator()(const Encoding::SuspendDevice& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::Suspend;
    m_event.subject = _body.device;
    m_event.link = ToRules(_body.cut);
    m_event.number = _body.place.number;
  }
  void operator()(const Encoding::LiftSuspension& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::Lift;
    m_event.subject = _body.device;
    if (std::holds_alternative<Encoding::AcceptEverything>(_body.accepted))
    {
      m_event.accepts = Rules::LiftAccepts::Everything;
    }
    else if (const auto* upTo = std::get_if<Encoding::AcceptUpTo>(&_body.accepted))
    {
      m_event.accepts = Rules::LiftAccepts::UpToLink;
      m_event.link = ToRules(upTo->last);
    }
  }
  void operator()(const Encoding::RemoveDevice& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::Remove;
    m_event.subject = _body.device;
    m_event.link = ToRules(_body.cut);
    m_event.keeps = _body.keeps;
    if (_body.heir)
    {
      SetHeir(*_body.heir);
    }
  }
  void operator()(const Encoding::NameHeir& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::NameHeir;
    m_event.subject = _body.removedDevice;
    SetHeir(_body.heir);
  }
  void operator()(const Encoding::ReplaceRootKey& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::ReplaceRootKey;
    m_event.subject = _body.removedKey;
    m_event.addedKey = NameOfRead(_body.addedKey);
  }
  void operator()(const Encoding::SwitchRootKeys& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::Switch;
    m_event.fallbackKey = NameOfRead(_body.fallbackKey);
    m_event.fallbackCommitment = _body.nextFallbackCommitment;
    SetRootKeys(_body.rootKeys);
  }
  void operator()(const Encoding::LowerTimeFloor& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::LowerTimeFloor;
    m_event.timeSeconds = _body.timeNanoseconds / NANOSECONDS_PER_SECOND;
  }
  void operator()(const Encoding::AcceptHeldWork& _body) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::AcceptHeld;
    m_event.subject = _body.device;
    m_event.link = ToRules(_body.last);
  }
  void operator()(const Encoding::SetAlgorithms&) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::StateAlgorithms;
  }
  void operator()(const Encoding::RotateRecoveryKey&) const noexcept
  {
    m_event.kind = Rules::KeyEventKind::RotateRecoveryKey;
  }

private:
  void SetRootKeys(const std::vector<Encoding::KeyGroup>& _keys) const noexcept
  {
    for (std::size_t index = 0; index < m_event.rootKeys.size() && index < _keys.size(); ++index)
    {
      m_event.rootKeys[index] = NameOfRead(_keys[index]);
    }
  }
  void SetHeir(const Encoding::Heir& _heir) const noexcept
  {
    m_event.namesHeir = true;
    m_event.heir = _heir.device;
    m_event.heirStart = ToRules(_heir.start);
  }

  Rules::KeyEvent& m_event;
};

/// Writes the body whatever its kind is. std::visit may throw, and nothing here does.
template <std::size_t... Kinds>
void WriteBody(Rules::KeyEvent& _outEvent, const Encoding::KeyEventBody& _body, std::index_sequence<Kinds...> /*_kinds*/) noexcept
{
  const auto write = [&_outEvent](const auto* _kind)
  {
    if (_kind != nullptr)
    {
      RulesEventWriter{_outEvent}(*_kind);
    }
  };
  (write(std::get_if<Kinds>(&_body)), ...);
}

[[nodiscard]] RecordVerdict ToRecord(SignatureVerdict _verdict) noexcept
{
  switch (_verdict)
  {
  case SignatureVerdict::Holds:
    return RecordVerdict::Taken;
  case SignatureVerdict::Unsupported:
    // A later build can check it, so it is not thrown away.
    return RecordVerdict::NotYet;
  case SignatureVerdict::Fails:
    break;
  }
  return RecordVerdict::Refused;
}

/// The two root keys the rules judge. The encoding has room for more (Encoding/KeyEvent.h).
[[nodiscard]] bool HasTwoRootKeys(const Encoding::KeyEventBody& _body) noexcept
{
  constexpr std::size_t ROOT_KEYS_JUDGED = 2;
  if (const auto* inception = std::get_if<Encoding::Inception>(&_body))
  {
    return inception->rootKeys.size() == ROOT_KEYS_JUDGED;
  }
  const auto* change = std::get_if<Encoding::SwitchRootKeys>(&_body);
  return change == nullptr || change->rootKeys.size() == ROOT_KEYS_JUDGED;
}

} // namespace

KeyLog::KeyLog(const Crypto::Hash256& _identity) noexcept
  : m_identity(_identity)
{
}

RecordVerdict KeyLog::TakeEvent(const Encoding::SignedRecord& _event) noexcept
{
  if (_event.record.size() > Encoding::KEY_EVENT_BYTES_MAX)
  {
    return RecordVerdict::Refused;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
  if (m_events.contains(name))
  {
    return CheckHeld(name, _event);
  }
  if (_event.signatures.empty())
  {
    // That says nothing against the event, and a refusal is for good. Another holder may still have its signature.
    return RecordVerdict::NotYet;
  }
  const auto signatures = Encoding::ReadSignatureRecord(_event.signatures);
  if (!signatures)
  {
    return RecordVerdict::Refused;
  }
  if (name == m_identity)
  {
    return TakeInception(name, _event, *signatures);
  }
  if (signatures->subject == name)
  {
    return TakeRootSigned(name, _event, *signatures);
  }
  return TakeSuspension(name, _event, *signatures);
}

RecordVerdict KeyLog::CheckHeld(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event) const noexcept
{
  const auto signatures = Encoding::ReadSignatureRecord(_event.signatures);
  if (!signatures)
  {
    return RecordVerdict::Refused;
  }
  // The event was read and judged when it was taken, so what has to sign it is known: the key it is held under, and
  // beside it what the event itself names.
  const HeldEvent& held = m_events.at(_name);
  const auto* suspension = std::get_if<Encoding::SuspendDevice>(&held.event.body);
  const auto* change = std::get_if<Encoding::SwitchRootKeys>(&held.event.body);
  const Crypto::Hash256 subject =
    suspension != nullptr ? Encoding::LinkOf(suspension->signer.device, suspension->place, Encoding::LinkKind::KeyEvent, _name) : _name;
  if (signatures->subject != subject || signatures->groups.size() != (change != nullptr ? 2u : 1u))
  {
    return RecordVerdict::Refused;
  }
  const Encoding::WorkingKeyCertificate* certificate = suspension != nullptr ? FindCertificate(suspension->signer.certificate) : nullptr;
  std::size_t signerCount = 0;
  for (const Encoding::GroupSignature& group : signatures->groups)
  {
    const Encoding::KeyGroup* key = nullptr;
    if (suspension != nullptr)
    {
      key = certificate != nullptr && certificate->device == held.rules.signer && NameOfRead(certificate->workingKeys) == group.keyGroup
              ? &certificate->workingKeys
              : nullptr;
      signerCount += key != nullptr ? 1 : 0;
    }
    else if (group.keyGroup == held.rules.signer)
    {
      key = FindRootKey(group.keyGroup);
      signerCount += key != nullptr ? 1 : 0;
    }
    else if (change != nullptr && NameOfRead(change->fallbackKey) == group.keyGroup)
    {
      key = &change->fallbackKey;
    }
    if (key == nullptr)
    {
      return RecordVerdict::Refused;
    }
    if (const RecordVerdict verdict = ToRecord(CheckGroup(*key, subject, group)); verdict != RecordVerdict::Taken)
    {
      return verdict;
    }
  }
  return signerCount == 1 ? RecordVerdict::Taken : RecordVerdict::Refused;
}

std::vector<RecordVerdict> KeyLog::TakeEvents(std::span<const Encoding::SignedRecord> _events) noexcept
{
  m_added.clear();
  m_refused.clear();
  m_isTakingFromOutside = true;
  // An event that comes and goes within this call leaves the log as it was, and so does a whole flood of them.
  std::vector<Crypto::Hash256> before;
  before.reserve(m_events.size());
  std::ranges::copy(m_events | std::views::keys, std::back_inserter(before));
  std::vector<Crypto::Hash256> names;
  std::vector<RecordVerdict> verdicts;
  names.reserve(_events.size());
  verdicts.reserve(_events.size());
  for (const Encoding::SignedRecord& event : _events)
  {
    names.push_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record));
    verdicts.push_back(TakeEvent(event));
  }
  // What voided an event can itself be made void by a switch or by the replacement of a root key, and by nothing else a
  // root key signs. So when one of those was taken, what was kept of such events is offered again (ADR-148).
  const bool mayBringBack =
    std::ranges::any_of(names,
                        [&](const Crypto::Hash256& _name)
                        {
                          const auto held = m_events.find(_name);
                          return held != m_events.end() && m_added.contains(_name) && !held->second.record.record.empty() &&
                                 Rules::LayerOf(held->second.rules.kind) <= Rules::LayerOf(Rules::KeyEventKind::ReplaceRootKey);
                        });
  if (mayBringBack || !m_pulled.empty())
  {
    OfferShelf();
  }
  Judge();
  // Only the person lifts a mark: by a switch that names the device, which nobody without the fallback key makes, and
  // which this log would not have written without being told to bring the device back. An addition that comes back
  // by any other event keeps its mark.
  for (const Crypto::Hash256& name : names)
  {
    const auto held = m_events.find(name);
    const std::size_t index = Rules::FindEvent(m_judged, name);
    if (held == m_events.end() || !m_added.contains(name) || held->second.rules.kind != Rules::KeyEventKind::Switch ||
        index == Rules::NO_EVENT || m_judged.standings[index] != Rules::EventStanding::Counts)
    {
      continue;
    }
    std::erase_if(m_marks,
                  [&](const auto& _mark)
                  {
                    const bool isNamed = std::ranges::binary_search(held->second.event.hadSeen, _mark.first) ||
                                         std::ranges::binary_search(held->second.event.restsOn, _mark.first);
                    if (isNamed)
                    {
                      m_changedShelves.insert(_mark.second.room);
                    }
                    return isNamed;
                  });
  }
  for (std::size_t index = 0; index < names.size(); ++index)
  {
    if (verdicts[index] != RecordVerdict::Taken || m_events.contains(names[index]))
    {
      continue;
    }
    // It was held and judged, and is left out. What never had authority never will, and the rest may count again.
    verdicts[index] = m_refused.contains(names[index]) ? RecordVerdict::Refused : RecordVerdict::Spent;
  }
  m_added.clear();
  m_refused.clear();
  m_isTakingFromOutside = false;
  if (!std::ranges::equal(m_events | std::views::keys, before))
  {
    ++m_revision;
  }
  return verdicts;
}

RecordVerdict KeyLog::TakeInception(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                    const Encoding::SignatureRecord& _signatures) noexcept
{
  // Its bytes are the ones this device was told to trust, whatever the signature says. That a root key signed them is
  // asked all the same, so that nobody can found an identity on keys that are not theirs to use.
  auto event = Encoding::ReadKeyEvent(_event.record);
  const auto* inception = event ? std::get_if<Encoding::Inception>(&event->body) : nullptr;
  if (inception == nullptr || !HasTwoRootKeys(event->body) || _signatures.subject != _name || _signatures.groups.size() != 1)
  {
    return RecordVerdict::Refused;
  }
  const auto& rootKeys = inception->rootKeys;
  const auto signer = std::ranges::find(rootKeys, _signatures.groups[0].keyGroup, NameOfRead);
  if (signer == rootKeys.end())
  {
    return RecordVerdict::Refused;
  }
  const RecordVerdict verdict = ToRecord(CheckGroup(*signer, _name, _signatures.groups[0]));
  if (verdict == RecordVerdict::Taken)
  {
    Hold(_name, _signatures.groups[0].keyGroup, std::move(*event));
  }
  return verdict;
}

bool KeyLog::IsByTheFallbackKey(const Encoding::SignedRecord& _event, std::span<const Crypto::Hash256> _alsoCommitted) const noexcept
{
  if (_event.record.size() > Encoding::KEY_EVENT_BYTES_MAX || _event.signatures.empty())
  {
    return false;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
  const auto event = Encoding::ReadKeyEvent(_event.record);
  const auto signatures = Encoding::ReadSignatureRecord(_event.signatures);
  const auto* change = event ? std::get_if<Encoding::SwitchRootKeys>(&event->body) : nullptr;
  if (change == nullptr || !signatures || signatures->subject != name)
  {
    return false;
  }
  const Crypto::Hash256 fallbackKey = NameOfRead(change->fallbackKey);
  const bool isCommitted =
    std::ranges::find(_alsoCommitted, fallbackKey) != _alsoCommitted.end() ||
    std::ranges::any_of(m_events,
                        [&fallbackKey](const auto& _held)
                        {
                          const Rules::KeyEvent& rules = _held.second.rules;
                          return (rules.kind == Rules::KeyEventKind::Inception || rules.kind == Rules::KeyEventKind::Switch) &&
                                 rules.fallbackCommitment == fallbackKey;
                        });
  const auto signature = std::ranges::find(signatures->groups, fallbackKey, &Encoding::GroupSignature::keyGroup);
  return isCommitted && signature != signatures->groups.end() &&
         CheckGroup(change->fallbackKey, name, *signature) == SignatureVerdict::Holds;
}

RecordVerdict KeyLog::TakeRootSigned(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                     const Encoding::SignatureRecord& _signatures) noexcept
{
  // One root key signs, and a switch takes the fallback key beside it, which only the event itself shows.
  const Encoding::GroupSignature* fallbackSignature = nullptr;
  const Encoding::GroupSignature* rootSignature = nullptr;
  for (const Encoding::GroupSignature& group : _signatures.groups)
  {
    (FindSigningKey(group.keyGroup) != nullptr ? rootSignature : fallbackSignature) = &group;
  }
  if (rootSignature == nullptr)
  {
    // The event that named the key may still be on its way.
    return RecordVerdict::NotYet;
  }
  if (_signatures.groups.size() != (fallbackSignature == nullptr ? 1u : 2u))
  {
    return RecordVerdict::Refused;
  }
  RecordVerdict verdict = ToRecord(CheckGroup(*FindSigningKey(rootSignature->keyGroup), _name, *rootSignature));
  if (verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  // An event does not say who signed it: the signatures lie beside it. One that is kept is the kept key's, and comes
  // back from the shelf under that key or not at all (ADR-148). Otherwise whoever holds another root key signs it too,
  // and moves it into the room of that key, where they decide what makes way.
  if (const auto shelved = m_shelf.find(_name); shelved != m_shelf.end() && shelved->second.author != rootSignature->keyGroup)
  {
    return RecordVerdict::Spent;
  }

  auto event = Encoding::ReadKeyEvent(_event.record);
  if (!event || std::holds_alternative<Encoding::Inception>(event->body) || std::holds_alternative<Encoding::SuspendDevice>(event->body) ||
      !HasTwoRootKeys(event->body))
  {
    return RecordVerdict::Refused;
  }
  const auto* change = std::get_if<Encoding::SwitchRootKeys>(&event->body);
  if ((change != nullptr) != (fallbackSignature != nullptr))
  {
    return RecordVerdict::Refused;
  }
  if (change != nullptr)
  {
    if (NameOfRead(change->fallbackKey) != fallbackSignature->keyGroup)
    {
      return RecordVerdict::Refused;
    }
    verdict = ToRecord(CheckGroup(change->fallbackKey, _name, *fallbackSignature));
    if (verdict != RecordVerdict::Taken)
    {
      return verdict;
    }
  }
  Rules::KeyEvent described;
  WriteBody(described, event->body, std::make_index_sequence<std::variant_size_v<Encoding::KeyEventBody>>{});
  if (change != nullptr && !m_isOffering && !HoldsAll(event->restsOn) && IsByTheFallbackKey(_event))
  {
    // A switch may rest on an event that was made void and is kept. Since ADR-151 that is a replacement which another
    // switch left out, so this one is a rival of that switch: it counts for nothing, and it contests the identity. It
    // has to be taken all the same, or this device would not see a contest that a device which heard of the two in
    // another order does see. The kept event is held again with it, and the rules say what both are worth. Only for a
    // switch by a fallback key that was committed to: whoever holds a root key alone makes no broker do this work.
    PullFromShelf(event->restsOn, 0);
  }
  if (!HoldsAll(event->restsOn) || !HasRoomFor(described.kind))
  {
    return RecordVerdict::NotYet;
  }
  Hold(_name, rootSignature->keyGroup, std::move(*event), &_event);
  return RecordVerdict::Taken;
}

RecordVerdict KeyLog::TakeSuspension(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                     const Encoding::SignatureRecord& _signatures) noexcept
{
  if (_signatures.groups.size() != 1)
  {
    return RecordVerdict::Refused;
  }
  // Read before any signature is checked, only to see whether there is a point in waiting: the room of its signer is
  // full and the certificate it names is not in it, so that certificate can't come any more. It is left aside, and
  // holds up no round (ADR-076). Nothing else is done with what was read here.
  if (const auto unchecked = Encoding::ReadKeyEvent(_event.record))
  {
    const auto* named = std::get_if<Encoding::SuspendDevice>(&unchecked->body);
    if (named != nullptr && !CanCertificateCome(named->signer.device, named->signer.certificate))
    {
      return RecordVerdict::Spent;
    }
  }
  const Encoding::KeyGroup* workingKeys = FindWorkingKeys(_signatures.groups[0].keyGroup);
  if (workingKeys == nullptr)
  {
    return RecordVerdict::NotYet;
  }
  // That the link was signed by a device of yours is known before anything is read. That the event is that link's item
  // is known only after it.
  const RecordVerdict verdict = ToRecord(CheckGroup(*workingKeys, _signatures.subject, _signatures.groups[0]));
  if (verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  auto event = Encoding::ReadKeyEvent(_event.record);
  const auto* suspension = event ? std::get_if<Encoding::SuspendDevice>(&event->body) : nullptr;
  if (suspension == nullptr ||
      Encoding::LinkOf(suspension->signer.device, suspension->place, Encoding::LinkKind::KeyEvent, _name) != _signatures.subject)
  {
    return RecordVerdict::Refused;
  }
  const Encoding::WorkingKeyCertificate* certificate = FindCertificate(suspension->signer.certificate);
  // It rests on the events that added its signer and the device it suspends.
  if (certificate == nullptr || !HoldsAll(Encoding::WhatItRestsOn(*event)) || !HasRoomFor(Rules::KeyEventKind::Suspend))
  {
    return RecordVerdict::NotYet;
  }
  if (certificate->device != suspension->signer.device || certificate->workingKeys != *workingKeys)
  {
    return RecordVerdict::Refused;
  }
  const Crypto::Hash256 signer = suspension->signer.device;
  Hold(_name, signer, std::move(*event), &_event);
  return RecordVerdict::Taken;
}

bool KeyLog::IsCertificateRoomFull(const Crypto::Hash256& _device) const noexcept
{
  const Encoding::AddDevice* device = FindDevice(_device);
  if (device == nullptr)
  {
    return false;
  }
  const auto count = m_certificateCounts.find(NameOfRead(device->signingKeys));
  return count != m_certificateCounts.end() && count->second >= CERTIFICATES_PER_DEVICE_MAX;
}

bool KeyLog::CanCertificateCome(const Crypto::Hash256& _device, const Crypto::Hash256& _certificate) const noexcept
{
  if (m_certificates.contains(_certificate))
  {
    return true;
  }
  // A device that is not known may still come, and its room with it.
  return !IsCertificateRoomFull(_device);
}

bool KeyLog::HoldsAll(std::span<const Crypto::Hash256> _events) const noexcept
{
  return std::ranges::all_of(_events, [this](const Crypto::Hash256& _name) { return m_events.contains(_name); });
}

void KeyLog::Describe(HeldEvent& _outHeld, const Crypto::Hash256& _name, const Crypto::Hash256& _signer,
                      Encoding::KeyEvent&& _event) noexcept
{
  HeldEvent& held = _outHeld;
  held.event = std::move(_event);
  held.rules.id = _name;
  held.rules.signer = _signer;
  held.rules.restsOn = held.event.restsOn;
  held.rules.hadSeen = held.event.hadSeen;
  WriteBody(held.rules, held.event.body, std::make_index_sequence<std::variant_size_v<Encoding::KeyEventBody>>{});
  const auto* lift = std::get_if<Encoding::LiftSuspension>(&held.event.body);
  const auto* acceptance = std::get_if<Encoding::AcceptHeldWork>(&held.event.body);
  if (lift != nullptr || acceptance != nullptr)
  {
    for (const Encoding::SuspensionReach& reach : lift != nullptr ? lift->reaches : acceptance->reaches)
    {
      held.reaches.push_back({.signer = reach.signer, .number = reach.number});
    }
    held.rules.reaches = held.reaches;
  }
}

void KeyLog::Hold(const Crypto::Hash256& _name, const Crypto::Hash256& _signer, Encoding::KeyEvent&& _event,
                  const Encoding::SignedRecord* _record) noexcept
{
  // It is held again, so the store is not to drop it unless the rules leave it out again.
  const bool isInStore = m_spent.erase(_name) != 0;
  HeldEvent& held = m_events[_name];
  Describe(held, _name, _signer, std::move(_event));
  if (_record != nullptr)
  {
    held.record = *_record;
  }
  // The store holds only what this log held. So what a start reads from it is kept if the rules now leave it out, as
  // it would have been had the power not gone before the shelf was written.
  held.hasCounted = m_isReadingStore || m_shelf.contains(_name); // what is kept counted here once
  Learn(held.event);
  LearnUnwrapping(_name, held.event);
  if (m_isOffering)
  {
    // The store does not hold what comes from the shelf, so it is not asked to drop it if the rules leave it out again.
    // Unless it was about to drop it: then it holds it still.
    if (isInStore)
    {
      m_offeredFromStore.insert(_name);
    }
    else
    {
      m_added.insert(_name);
    }
  }
  else if (m_isTakingFromOutside)
  {
    // What is read from the store at a start is there already.
    m_added.insert(_name);
    m_takenSince.insert(_name);
  }
  m_isJudged = false;
  m_revision += m_isTakingFromOutside ? 0u : 1u;
}

void KeyLog::Learn(const Encoding::KeyEvent& _event) noexcept
{
  if (const auto* inception = std::get_if<Encoding::Inception>(&_event.body))
  {
    std::ranges::for_each(inception->rootKeys, [this](const Encoding::KeyGroup& _key) { Know(_key); });
  }
  else if (const auto* change = std::get_if<Encoding::SwitchRootKeys>(&_event.body))
  {
    std::ranges::for_each(change->rootKeys, [this](const Encoding::KeyGroup& _key) { Know(_key); });
  }
  else if (const auto* replacement = std::get_if<Encoding::ReplaceRootKey>(&_event.body))
  {
    Know(replacement->addedKey);
  }
  else if (const auto* added = std::get_if<Encoding::AddDevice>(&_event.body))
  {
    m_deviceKeys[NameOfRead(added->signingKeys)] = added->signingKeys;
  }
}

void KeyLog::LearnUnwrapping(const Crypto::Hash256& _name, const Encoding::KeyEvent& _event) noexcept
{
  const auto* added = std::get_if<Encoding::AddDevice>(&_event.body);
  if (added == nullptr)
  {
    return;
  }
  // Every device that names the group is kept, in the order of their names, and FindUnwrappingDevice chooses.
  const auto [held, isNew] = m_unwrappingDevices.try_emplace(NameOfRead(added->unwrappingKeys), std::vector{_name});
  if (!isNew && !std::ranges::binary_search(held->second, _name))
  {
    held->second.insert(std::ranges::upper_bound(held->second, _name), _name);
  }
}

void KeyLog::Know(const Encoding::KeyGroup& _rootKey) noexcept
{
  m_rootKeys[NameOfRead(_rootKey)] = _rootKey;
}

bool KeyLog::HasRoomFor(Rules::KeyEventKind _kind) noexcept
{
  const std::size_t layer = Rules::LayerOf(_kind);
  const auto isFull = [this, layer]
  {
    const auto count =
      std::ranges::count_if(m_events, [layer](const auto& _held) { return Rules::LayerOf(_held.second.rules.kind) == layer; });
    return static_cast<std::size_t>(count) >= Rules::KEY_EVENT_LAYER_CEILINGS[layer];
  };
  if (!isFull())
  {
    return true;
  }
  if (m_isJudged)
  {
    return false;
  }
  // What was taken since may be spent already, as most of a flood is.
  Judge();
  return !isFull();
}

void KeyLog::JudgeOnce() noexcept
{
  std::vector<Rules::KeyEvent> events;
  events.reserve(m_events.size());
  for (const auto& [name, held] : m_events)
  {
    events.push_back(held.rules);
  }
  m_judged = Rules::JudgeLog(events, m_identity);
}

void KeyLog::Judge() noexcept
{
  // Leaving one event out may leave another without what it stood on, so this goes round until nothing more goes. Every
  // device that does so ends with the same events (ADR-033).
  for (;;)
  {
    JudgeOnce();
    std::vector<Crypto::Hash256> left;
    std::map<Crypto::Hash256, Rules::EventStanding> standings;
    for (std::size_t index = 0; index < m_judged.events.size(); ++index)
    {
      if (m_judged.isSpent[index] == 0)
      {
        continue;
      }
      const Crypto::Hash256& name = m_judged.events[index].id;
      left.push_back(name);
      standings[name] = m_judged.standings[index];
      if (m_judged.standings[index] == Rules::EventStanding::NotAuthorized)
      {
        m_refused.insert(name);
      }
    }
    if (left.empty())
    {
      break;
    }
    for (const Crypto::Hash256& name : left)
    {
      // The store holds only what was answered Taken in an earlier call.
      if (!m_added.contains(name))
      {
        m_spent.insert(name);
      }
      m_takenSince.erase(name);
      const auto held = m_events.find(name);
      PutOnShelf(name, held->second, standings.at(name));
      m_events.erase(held);
    }
    m_revision += m_isTakingFromOutside ? 0u : 1u;
    // Nor may the keys stay that only they had named.
    m_rootKeys.clear();
    m_deviceKeys.clear();
    m_unwrappingDevices.clear();
    for (const auto& [name, held] : m_events)
    {
      Learn(held.event);
      LearnUnwrapping(name, held.event);
    }
  }
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    if (m_judged.standings[index] == Rules::EventStanding::Counts || m_judged.standings[index] == Rules::EventStanding::Kept)
    {
      m_events.at(m_judged.events[index].id).hasCounted = true;
    }
  }
  DropShelvesWithoutKey();
  // Last, because it points into the events that are left.
  FindRecoveryKey();
  m_isJudged = true;

  // Of two lists that did not know each other an algorithm has to be in both: to stop trusting one is the safe side.
  m_acceptedAlgorithms.clear();
  m_acceptedWrapping.clear();
  for (const Encoding::AcceptedAlgorithms* list : ListsInForce(m_judged))
  {
    m_acceptedAlgorithms.push_back(list->signing);
    m_acceptedWrapping.push_back(list->wrapping);
  }
}

std::vector<const Encoding::AcceptedAlgorithms*> KeyLog::ListsInForce(const Rules::JudgedLog& _judged) const noexcept
{
  std::vector<std::size_t> statements;
  for (std::size_t index = 0; index < _judged.events.size(); ++index)
  {
    const Rules::KeyEventKind kind = _judged.events[index].kind;
    if (_judged.standings[index] == Rules::EventStanding::Counts &&
        (kind == Rules::KeyEventKind::Inception || kind == Rules::KeyEventKind::StateAlgorithms))
    {
      statements.push_back(index);
    }
  }
  std::vector<const Encoding::AcceptedAlgorithms*> lists;
  for (const std::size_t statement : statements)
  {
    if (std::ranges::any_of(statements, [&_judged, statement](std::size_t _later) { return Rules::HasSeen(_judged, _later, statement); }))
    {
      continue;
    }
    // An event that is judged and not held is one that was only tried, and a list is none of those.
    const auto held = m_events.find(_judged.events[statement].id);
    if (held == m_events.end())
    {
      continue;
    }
    const auto* inception = std::get_if<Encoding::Inception>(&held->second.event.body);
    const auto* setting = std::get_if<Encoding::SetAlgorithms>(&held->second.event.body);
    if (inception != nullptr || setting != nullptr)
    {
      lists.push_back(inception != nullptr ? &inception->algorithms : &setting->algorithms);
    }
  }
  return lists;
}

RecordVerdict KeyLog::TakeCertificate(std::span<const std::uint8_t> _item, std::span<const std::uint8_t> _signatures) noexcept
{
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::WorkingKeyCertificate, _item);
  const auto signatures = Encoding::ReadSignatureRecord(_signatures);
  if (!signatures || signatures->subject != name || signatures->groups.size() != 1)
  {
    return RecordVerdict::Refused;
  }
  if (const auto held = m_certificates.find(name); held != m_certificates.end())
  {
    // Whoever is told that it was taken may keep it as it is shown, so the signature shown has to hold as well: by the
    // key of the device that the certificate names, as when it was taken.
    const Encoding::AddDevice* device = FindDevice(held->second.device);
    if (device == nullptr)
    {
      // Held for a device whose addition is kept (ADR-148), as it was taken at a start.
      device = FindShelvedDevice(held->second.device);
    }
    if (device == nullptr)
    {
      return RecordVerdict::Spent;
    }
    return NameOfRead(device->signingKeys) != signatures->groups[0].keyGroup
             ? RecordVerdict::Refused
             : ToRecord(CheckGroup(device->signingKeys, name, signatures->groups[0]));
  }
  const Encoding::GroupSignature& signature = signatures->groups[0];
  const auto knownKeys = m_deviceKeys.find(signature.keyGroup);
  const Encoding::KeyGroup* deviceKeys = knownKeys == m_deviceKeys.end() ? nullptr : &knownKeys->second;
  // At a start the store may hold the certificates of devices whose additions are on the shelf (ADR-148): this log took
  // them when those counted. They are held again, as they are in a broker that did not start anew, so that a device
  // that a switch brings back has its certificate. They give a device that is not yours nothing.
  const Encoding::AddDevice* shelvedDevice = nullptr;
  if (deviceKeys == nullptr && m_isReadingStore)
  {
    for (const auto& kept : ShelvedDevices())
    {
      if (NameOfRead(kept.second.signingKeys) == signature.keyGroup)
      {
        shelvedDevice = &kept.second;
        deviceKeys = &kept.second.signingKeys;
        break;
      }
    }
  }
  if (deviceKeys == nullptr)
  {
    // No device of the log has this key. A round of sync reads the key events first, so the device is one the log
    // has no use for as it stands, such as one a replaced root key added. Nobody waits for it, and it is shown again
    // when the log has gained an event (ADR-076).
    return RecordVerdict::Spent;
  }
  auto certificate = Encoding::ReadWorkingKeyCertificate(_item);
  if (!certificate)
  {
    return RecordVerdict::Refused;
  }
  // Each device key has room of its own, so that one device's certificates leave room for every other's. The first
  // ones taken stay and none makes way: a later certificate must not undo what was signed under an earlier one. One
  // that finds no place is set aside unverified, and nothing waits for it (ADR-076).
  std::size_t& count = m_certificateCounts[signature.keyGroup];
  if (count >= CERTIFICATES_PER_DEVICE_MAX)
  {
    return RecordVerdict::Spent;
  }
  const RecordVerdict verdict = ToRecord(CheckGroup(*deviceKeys, name, signature));
  if (verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  // The position may name events that are not held, or never will be: a lift that became void is dropped (ADR-033),
  // and the device that named it has no other certificate. A name that is not held is a name that does not count.
  const Encoding::AddDevice* device = FindDevice(certificate->device);
  if (device == nullptr && shelvedDevice != nullptr)
  {
    // Two kept additions can name one device key: the certificate says which device it is for.
    const Encoding::AddDevice* named = FindShelvedDevice(certificate->device);
    device = named != nullptr && named->signingKeys == *deviceKeys ? named : nullptr;
  }
  if (device == nullptr)
  {
    return RecordVerdict::Spent; // as above: the device it names is not in the log
  }
  if (device->signingKeys != *deviceKeys)
  {
    return RecordVerdict::Refused;
  }
  // Two devices may certify the same working key, and only the one that holds it can sign with it. Whatever is signed
  // names its signer or is a link of its signer's chain, and is checked against that device's own certificates
  // (CertificatesOf), so a device that certifies another's key gains nothing and bars nobody (ADR-076).
  const Crypto::Hash256 workingGroup = NameOfRead(certificate->workingKeys);
  m_workingKeys[workingGroup] = certificate->workingKeys;
  ++m_certificateCounts[signature.keyGroup];
  m_certificates[name] = std::move(*certificate);
  return RecordVerdict::Taken;
}

const Rules::JudgedLog& KeyLog::Judged() const noexcept
{
  return m_judged;
}

// ── What a root key's event took away (ADR-148) ──

void KeyLog::PutOnShelf(const Crypto::Hash256& _name, const HeldEvent& _held, Rules::EventStanding _standing) noexcept
{
  const std::size_t sizeBytes = _held.record.record.size() + _held.record.signatures.size() + SHELF_RECORD_OVERHEAD_BYTES;
  if (!m_hasShelf || !_held.hasCounted)
  {
    return;
  }
  // What held a device and was made void leaves a mark with the device. One that was used up, as a suspension is by
  // the lift that ends it, leaves none: the device was no longer held by it.
  const bool isSuspension = _held.rules.kind == Rules::KeyEventKind::Suspend;
  if ((isSuspension || _held.rules.kind == Rules::KeyEventKind::Remove) && _standing != Rules::EventStanding::Counts)
  {
    LeaveMark(_held);
  }
  // A root key's event is kept in the room of that key, and nothing else is: a room is filled by its own key alone.
  if (isSuspension || _held.record.record.empty() || sizeBytes > SHELF_BYTES_MAX)
  {
    return;
  }
  const Crypto::Hash256& room = _held.rules.signer;
  m_shelf[_name] = ShelvedEvent{.signer = room,
                                .author = _held.rules.signer,
                                .kind = _held.rules.kind,
                                .subject = _held.rules.subject,
                                .record = _held.record,
                                .order = ++m_shelfOrder};
  m_areShelvedDevicesRead = false;
  m_changedShelves.insert(room);
  // When the room is full the record that was kept first goes. The marks stay: they are small, and all that a room
  // can hold of them leave room for events.
  const std::size_t markBytes =
    static_cast<std::size_t>(std::ranges::count(m_marks, room, [](const auto& _mark) { return _mark.second.room; })) * SHELF_MARK_BYTES;
  for (;;)
  {
    std::size_t heldBytes = markBytes;
    auto first = m_shelf.end();
    for (auto shelved = m_shelf.begin(); shelved != m_shelf.end(); ++shelved)
    {
      if (shelved->second.signer != room)
      {
        continue;
      }
      heldBytes += shelved->second.record.record.size() + shelved->second.record.signatures.size() + SHELF_RECORD_OVERHEAD_BYTES;
      if (first == m_shelf.end() || shelved->second.order < first->second.order)
      {
        first = shelved;
      }
    }
    if (heldBytes <= SHELF_BYTES_MAX || first == m_shelf.end())
    {
      return;
    }
    m_shelf.erase(first);
  }
}

void KeyLog::LeaveMark(const HeldEvent& _held) noexcept
{
  // With the device: in the room of the key that added it, whether that addition is held or kept. Whoever signed what
  // held the device adds one small mark to that room and no more, however large and however many their events are.
  const auto roomOf = [this](const Crypto::Hash256& _device) -> std::optional<Crypto::Hash256>
  {
    if (const auto held = m_events.find(_device); held != m_events.end() && held->second.rules.kind == Rules::KeyEventKind::AddDevice)
    {
      return held->second.rules.signer;
    }
    if (const auto kept = m_shelf.find(_device); kept != m_shelf.end() && kept->second.kind == Rules::KeyEventKind::AddDevice)
    {
      return kept->second.signer;
    }
    return std::nullopt;
  };
  const Crypto::Hash256& device = _held.rules.subject;
  const std::optional<Crypto::Hash256> room = roomOf(device);
  if (!room)
  {
    return;
  }
  auto found = m_marks.find(device);
  if (found == m_marks.end())
  {
    const auto count = std::ranges::count(m_marks, *room, [](const auto& _mark) { return _mark.second.room; });
    if (static_cast<std::size_t>(count) >= Encoding::KEY_EVENT_SHELF_MARKS_MAX)
    {
      return; // a room that is full of marks holds every device in it (IsHeldByAMark)
    }
    found = m_marks.emplace(device, Mark{.room = *room, .mark = {.device = device}}).first;
  }
  Encoding::ShelfMark& mark = found->second.mark;
  const Encoding::ShelfMark before = mark;
  // The root key behind it: who signed a removal, and for a suspension who added the device that suspended.
  const bool isSuspension = _held.rules.kind == Rules::KeyEventKind::Suspend;
  (isSuspension ? mark.wasSuspended : mark.wasRemoved) = true;
  const std::optional<Crypto::Hash256> key = isSuspension ? roomOf(_held.rules.signer) : std::optional(_held.rules.signer);
  if (!key)
  {
    mark.hasMoreKeys = true;
  }
  else if (std::ranges::find(mark.keys, *key) == mark.keys.end())
  {
    if (mark.keys.size() < Encoding::SHELF_MARK_KEYS_MAX)
    {
      mark.keys.insert(std::ranges::lower_bound(mark.keys, *key), *key);
    }
    else
    {
      mark.hasMoreKeys = true;
    }
  }
  if (mark != before)
  {
    m_changedShelves.insert(*room);
  }
}

void KeyLog::PullFromShelf(std::span<const Crypto::Hash256> _names, std::size_t _depth) noexcept
{
  for (const Crypto::Hash256& name : _names)
  {
    const auto shelved = m_shelf.find(name);
    if (shelved == m_shelf.end() || m_events.contains(name))
    {
      continue;
    }
    // A copy: the shelf may change while the log takes it.
    const Encoding::SignedRecord record = shelved->second.record;
    if (const auto event = Encoding::ReadKeyEvent(record.record); event && _depth < SHELF_PULL_DEPTH_MAX)
    {
      PullFromShelf(event->restsOn, _depth + 1);
    }
    m_isOffering = true;
    const RecordVerdict verdict = TakeEvent(record);
    m_isOffering = false;
    if (verdict == RecordVerdict::Taken && m_events.contains(name))
    {
      m_pulled.insert(name);
    }
  }
}

const Encoding::KeyGroup* KeyLog::FindSigningKey(const Crypto::Hash256& _name) const noexcept
{
  if (const auto found = m_rootKeys.find(_name); found != m_rootKeys.end())
  {
    return &found->second;
  }
  const auto kept = m_keptKeys.find(_name);
  return kept == m_keptKeys.end() ? nullptr : &kept->second;
}

void KeyLog::FindKeptKeys() noexcept
{
  m_keptKeys.clear();
  std::vector<const ShelvedEvent*> naming;
  for (const auto& [name, shelved] : m_shelf)
  {
    if (shelved.kind == Rules::KeyEventKind::ReplaceRootKey && m_rootKeys.contains(shelved.signer))
    {
      naming.push_back(&shelved);
    }
  }
  // The first that were kept, so that what comes later takes no room from them.
  std::ranges::sort(naming, {}, &ShelvedEvent::order);
  for (const ShelvedEvent* shelved : naming)
  {
    const auto event = Encoding::ReadKeyEvent(shelved->record.record);
    const auto* replacement = event ? std::get_if<Encoding::ReplaceRootKey>(&event->body) : nullptr;
    if (replacement == nullptr || m_keptKeys.size() >= SHELF_KEPT_KEYS_MAX)
    {
      continue;
    }
    if (const Crypto::Hash256 key = NameOfRead(replacement->addedKey); !m_rootKeys.contains(key))
    {
      m_keptKeys.emplace(key, replacement->addedKey);
    }
  }
}

void KeyLog::DropShelvesWithoutKey() noexcept
{
  FindKeptKeys();
  for (auto shelved = m_shelf.begin(); shelved != m_shelf.end();)
  {
    if (FindSigningKey(shelved->second.signer) != nullptr)
    {
      ++shelved;
      continue;
    }
    m_changedShelves.insert(shelved->second.signer);
    m_areShelvedDevicesRead = false;
    shelved = m_shelf.erase(shelved);
  }
  std::erase_if(m_marks,
                [this](const auto& _mark)
                {
                  const bool isGone = FindSigningKey(_mark.second.room) == nullptr;
                  if (isGone)
                  {
                    m_changedShelves.insert(_mark.second.room);
                  }
                  return isGone;
                });
}

void KeyLog::TakeShelf(const Crypto::Hash256& _rootKey, Encoding::KeyEventShelf&& _shelf) noexcept
{
  if (_shelf.events.empty() && _shelf.marks.empty())
  {
    // The store keeps something under the shelf's name that holds nothing: it is told to forget it.
    m_changedShelves.insert(_rootKey);
  }
  const Encoding::KeyGroup* rootKey = FindSigningKey(_rootKey);
  if (!m_hasShelf || rootKey == nullptr)
  {
    m_changedShelves.insert(_rootKey);
    return;
  }
  // A mark is not signed. A store that drops one lets a device come back that was held, and one that adds one has the
  // person asked about a device: the store is this machine's own, and is trusted with the shelf's being there at all.
  for (Encoding::ShelfMark& mark : _shelf.marks)
  {
    const Crypto::Hash256 device = mark.device;
    m_marks.try_emplace(device, Mark{.room = _rootKey, .mark = std::move(mark)});
  }
  std::size_t heldBytes = _shelf.marks.size() * SHELF_MARK_BYTES;
  for (Encoding::SignedRecord& record : _shelf.events)
  {
    heldBytes += record.record.size() + record.signatures.size() + SHELF_RECORD_OVERHEAD_BYTES;
    // Each record is one that this key signed, so that a room holds its key's events whoever wrote the store.
    const auto signatures = Encoding::ReadSignatureRecord(record.signatures);
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, record.record);
    HeldEvent described;
    auto event = Encoding::ReadKeyEvent(record.record);
    if (!event || std::holds_alternative<Encoding::Inception>(event->body) || std::holds_alternative<Encoding::SuspendDevice>(event->body))
    {
      m_changedShelves.insert(_rootKey);
      break;
    }
    Describe(described, name, _rootKey, std::move(*event));
    const bool isSigned =
      signatures && signatures->subject == name &&
      std::ranges::any_of(signatures->groups, [&](const Encoding::GroupSignature& _signature)
                          { return _signature.keyGroup == _rootKey && CheckGroup(*rootKey, name, _signature) == SignatureVerdict::Holds; });
    if (!isSigned || record.record.empty() || record.record.size() > Encoding::KEY_EVENT_BYTES_MAX || heldBytes > SHELF_BYTES_MAX)
    {
      // Not what this log wrote. The store is told the shelf as it is taken here.
      m_changedShelves.insert(_rootKey);
      break;
    }
    m_shelf[name] = ShelvedEvent{.signer = _rootKey,
                                 .author = described.rules.signer,
                                 .kind = described.rules.kind,
                                 .subject = described.rules.subject,
                                 .record = std::move(record),
                                 .order = ++m_shelfOrder};
    m_areShelvedDevicesRead = false;
  }
  // What was taken may name a key that has a room of its own.
  FindKeptKeys();
}

void KeyLog::OfferShelf() noexcept
{
  if (m_shelf.empty())
  {
    m_pulled.clear();
    return;
  }
  // After a power cut an event can be in the log and on the shelf. It is the log's. Not so what was taken from the
  // shelf a moment ago for a switch that rests on it: that is settled below with what is offered now.
  for (auto shelved = m_shelf.begin(); shelved != m_shelf.end();)
  {
    if (!m_events.contains(shelved->first) || m_pulled.contains(shelved->first))
    {
      ++shelved;
      continue;
    }
    m_changedShelves.insert(shelved->second.signer);
    m_areShelvedDevicesRead = false;
    shelved = m_shelf.erase(shelved);
  }
  // An event is taken only once what it rests on is held, so this goes round until a round takes nothing more.
  std::vector<Crypto::Hash256> offered; // in the order in which the log took them, so each after what it rests on
  for (const Crypto::Hash256& name : m_pulled)
  {
    if (m_events.contains(name) && m_shelf.contains(name))
    {
      offered.push_back(name);
    }
  }
  m_pulled.clear();
  // Taking an event may judge, and judging may put something on the shelf: so the names are listed first.
  std::vector<Crypto::Hash256> names;
  names.reserve(m_shelf.size());
  for (const auto& [name, shelved] : m_shelf)
  {
    names.push_back(name);
  }
  m_isOffering = true;
  for (bool hasTaken = true; hasTaken;)
  {
    hasTaken = false;
    for (const Crypto::Hash256& name : names)
    {
      const auto shelved = m_shelf.find(name);
      if (shelved == m_shelf.end() || m_events.contains(name))
      {
        continue;
      }
      // A copy: the shelf may change while the log takes it.
      const Encoding::SignedRecord record = shelved->second.record;
      if (TakeEvent(record) == RecordVerdict::Taken && m_events.contains(name))
      {
        offered.push_back(name);
        hasTaken = true;
      }
    }
  }
  m_isOffering = false;
  if (offered.empty())
  {
    return;
  }
  Judge();
  for (const Crypto::Hash256& name : offered)
  {
    const auto shelved = m_shelf.find(name);
    if (shelved == m_shelf.end())
    {
      continue;
    }
    if (m_events.contains(name))
    {
      if (!m_offeredFromStore.contains(name))
      {
        m_returned.push_back(std::move(shelved->second.record));
      }
      m_changedShelves.insert(shelved->second.signer);
      m_areShelvedDevicesRead = false;
      m_shelf.erase(shelved);
    }
    // Left out again. It stays on the shelf: no event that is held can say that it is gone for good, since a switch
    // that does not name it can itself be made void by a later one.
  }
  for (const Crypto::Hash256& name : offered)
  {
    m_added.erase(name);
  }
  m_offeredFromStore.clear();
}

const Encoding::AddDevice* KeyLog::FindShelvedDevice(const Crypto::Hash256& _device) const noexcept
{
  const auto& devices = ShelvedDevices();
  const auto found = devices.find(_device);
  return found == devices.end() ? nullptr : &found->second;
}

const Crypto::Hash256* KeyLog::FindShelvedDeviceOf(const Crypto::Hash256& _signingKeys) const noexcept
{
  for (const auto& [device, added] : ShelvedDevices())
  {
    if (NameOfRead(added.signingKeys) == _signingKeys)
    {
      return &device;
    }
  }
  return nullptr;
}

std::vector<Crypto::Hash256> KeyLog::ShelvedDeviceNames(std::size_t _countMax) const noexcept
{
  std::vector<Crypto::Hash256> names;
  for (const auto& [device, added] : ShelvedDevices())
  {
    if (names.size() == _countMax)
    {
      break;
    }
    names.push_back(device);
  }
  return names;
}

const std::map<Crypto::Hash256, Encoding::AddDevice>& KeyLog::ShelvedDevices() const noexcept
{
  if (!m_areShelvedDevicesRead)
  {
    m_shelvedDevices.clear();
    for (const auto& [name, shelved] : m_shelf)
    {
      auto event = Encoding::ReadKeyEvent(shelved.record.record);
      if (!event)
      {
        continue;
      }
      if (Encoding::AddDevice* added = std::get_if<Encoding::AddDevice>(&event->body))
      {
        m_shelvedDevices.emplace(name, std::move(*added));
      }
    }
    m_areShelvedDevicesRead = true;
  }
  return m_shelvedDevices;
}

std::set<Crypto::Hash256> KeyLog::KeysNotYours(std::span<const Crypto::Hash256> _named, std::span<const HeldEvent> _shelved) const noexcept
{
  std::set<Crypto::Hash256> keys(_named.begin(), _named.end());
  const auto follow = [&keys](const Rules::KeyEvent& _event)
  { return _event.kind == Rules::KeyEventKind::ReplaceRootKey && keys.contains(_event.signer) && keys.insert(_event.addedKey).second; };
  for (bool hasGrown = !keys.empty(); hasGrown;)
  {
    hasGrown = false;
    for (const auto& [name, held] : m_events)
    {
      hasGrown = follow(held.rules) || hasGrown;
    }
    for (const HeldEvent& held : _shelved)
    {
      hasGrown = follow(held.rules) || hasGrown;
    }
  }
  return keys;
}

bool KeyLog::IsHeldByAMark(const Crypto::Hash256& _device, const Crypto::Hash256& _room) const noexcept
{
  // Whoever signed what held it: a key that was stolen is also the key with which the owner removed a device before
  // the theft, and nothing tells the two apart. So a mark holds, and only the person lifts it, device by device.
  if (m_marks.contains(_device))
  {
    return true;
  }
  // A room that can take no more marks may lack this device's.
  const auto count = std::ranges::count(m_marks, _room, [](const auto& _mark) { return _mark.second.room; });
  return static_cast<std::size_t>(count) >= Encoding::KEY_EVENT_SHELF_MARKS_MAX;
}

void KeyLog::DescribeOffered(std::vector<HeldEvent>& _outHeld, std::vector<Crypto::Hash256>& _outHeldDevices,
                             std::span<const Crypto::Hash256> _notYourKeys) const noexcept
{
  _outHeldDevices.clear();
  std::vector<HeldEvent> all;
  DescribeShelf(all);
  const std::set<Crypto::Hash256> notYourKeys = KeysNotYours(_notYourKeys, all);
  // HeldEvent's rules point into itself, so the chosen ones are described anew and not moved.
  _outHeld.clear();
  _outHeld.reserve(all.size());
  for (const HeldEvent& held : all)
  {
    if (!notYourKeys.contains(held.rules.signer))
    {
      Describe(_outHeld.emplace_back(), held.rules.id, held.rules.signer, Encoding::KeyEvent{held.event});
    }
  }
  // All or none: what can't be listed for the person to point at is not offered.
  if (m_events.size() + _outHeld.size() > SHELF_SHOWN_EVENTS_MAX)
  {
    _outHeld.clear();
    return;
  }
  for (const HeldEvent& held : _outHeld)
  {
    if (held.rules.kind == Rules::KeyEventKind::AddDevice && IsHeldByAMark(held.rules.id, held.rules.signer))
    {
      _outHeldDevices.push_back(held.rules.id);
    }
  }
  std::ranges::sort(_outHeldDevices);
}

std::vector<KeyLog::KeptEvent> KeyLog::KeptEvents(std::span<const Crypto::Hash256> _notYourKeys) const noexcept
{
  std::vector<HeldEvent> shelved;
  std::vector<Crypto::Hash256> heldDevices;
  DescribeOffered(shelved, heldDevices, _notYourKeys);
  std::vector<KeptEvent> kept;
  kept.reserve(shelved.size());
  for (const HeldEvent& held : shelved)
  {
    kept.push_back({.id = held.rules.id,
                    .kind = held.rules.kind,
                    .signer = held.rules.signer,
                    .subject = held.rules.subject,
                    .added = held.rules.kind == Rules::KeyEventKind::ReplaceRootKey ? held.rules.addedKey : Crypto::Hash256{}});
  }
  return kept;
}

std::vector<Crypto::Hash256> KeyLog::FallbackCommitments(std::size_t _countMax) const noexcept
{
  std::set<Crypto::Hash256> found;
  for (const auto& [name, held] : m_events)
  {
    const Rules::KeyEvent& rules = held.rules;
    if ((rules.kind == Rules::KeyEventKind::Inception || rules.kind == Rules::KeyEventKind::Switch) &&
        rules.fallbackCommitment != Crypto::Hash256{})
    {
      found.insert(rules.fallbackCommitment);
    }
  }
  std::vector<Crypto::Hash256> commitments;
  if (_countMax == 0)
  {
    return commitments;
  }
  if (found.contains(m_judged.fallbackCommitment))
  {
    commitments.push_back(m_judged.fallbackCommitment);
  }
  for (const Crypto::Hash256& commitment : found)
  {
    if (commitments.size() == _countMax)
    {
      break;
    }
    if (commitment != m_judged.fallbackCommitment)
    {
      commitments.push_back(commitment);
    }
  }
  std::ranges::sort(commitments);
  return commitments;
}

std::vector<KeyLog::ShownRootKey> KeyLog::ShownRootKeys() const noexcept
{
  std::vector<HeldEvent> shelved;
  std::vector<Crypto::Hash256> heldDevices;
  DescribeOffered(shelved, heldDevices, {});
  // By the key that a replacement named: the replacement with the lowest name, and who signed it.
  std::map<Crypto::Hash256, std::pair<Crypto::Hash256, Crypto::Hash256>> broughtIn;
  const auto note = [&broughtIn](const Rules::KeyEvent& _event)
  {
    if (_event.kind != Rules::KeyEventKind::ReplaceRootKey)
    {
      return;
    }
    const auto [found, isNew] = broughtIn.try_emplace(_event.addedKey, _event.id, _event.signer);
    if (!isNew && _event.id < found->second.first)
    {
      found->second = {_event.id, _event.signer};
    }
  };
  for (const auto& [name, held] : m_events)
  {
    note(held.rules);
  }
  for (const HeldEvent& held : shelved)
  {
    note(held.rules);
  }
  // The keys of the inception and of every switch that counts.
  std::set<Crypto::Hash256> fromTheStart;
  const auto noteAll = [&fromTheStart](const std::vector<Encoding::KeyGroup>& _groups)
  {
    for (const Encoding::KeyGroup& group : _groups)
    {
      if (const auto name = Encoding::NameOf(group))
      {
        fromTheStart.insert(*name);
      }
    }
  };
  for (const auto& [name, held] : m_events)
  {
    if (const auto* inception = std::get_if<Encoding::Inception>(&held.event.body))
    {
      noteAll(inception->rootKeys);
    }
    else if (const auto* change = std::get_if<Encoding::SwitchRootKeys>(&held.event.body))
    {
      const std::size_t index = Rules::FindEvent(m_judged, name);
      if (index != Rules::NO_EVENT && m_judged.standings[index] == Rules::EventStanding::Counts)
      {
        noteAll(change->rootKeys);
      }
    }
  }
  std::vector<ShownRootKey> shown;
  shown.reserve(m_rootKeys.size() + m_keptKeys.size());
  const auto add = [&shown, &broughtIn, &fromTheStart](const Crypto::Hash256& _name, const Encoding::KeyGroup& _group)
  {
    const auto by = broughtIn.find(_name);
    shown.push_back({.name = _name,
                     .group = &_group,
                     .namedBy = by == broughtIn.end() ? Crypto::Hash256{} : by->second.first,
                     .broughtInBy = by == broughtIn.end() ? Crypto::Hash256{} : by->second.second,
                     .isByTheFallbackKey = fromTheStart.contains(_name)});
  };
  for (const auto& [name, group] : m_rootKeys)
  {
    add(name, group);
  }
  for (const auto& [name, group] : m_keptKeys)
  {
    if (!m_rootKeys.contains(name))
    {
      add(name, group);
    }
  }
  std::ranges::sort(shown, {}, &ShownRootKey::name);
  return shown;
}

std::vector<Crypto::Hash256> KeyLog::HeldDevices(std::span<const Crypto::Hash256> _notYours, std::span<const Crypto::Hash256> _notYourKeys,
                                                 std::span<const Crypto::Hash256> _broughtBack) const noexcept
{
  std::vector<HeldEvent> shelved;
  std::vector<Crypto::Hash256> heldDevices;
  static_cast<void>(PastWith(_notYours, _notYourKeys, _broughtBack, shelved, heldDevices));
  return heldDevices;
}

Rules::JudgedLog KeyLog::PastWith(std::span<const Crypto::Hash256> _notYours, std::span<const Crypto::Hash256> _notYourKeys,
                                  std::span<const Crypto::Hash256> _broughtBack, std::vector<HeldEvent>& _outShelved,
                                  std::vector<Crypto::Hash256>& _outHeldDevices) const noexcept
{
  // What was kept of the events that a root key's event took away (ADR-148): in that past they may count, and then
  // the switch names them and they are back. Not what a key signed that was not theirs.
  std::vector<Crypto::Hash256> marked;
  DescribeOffered(_outShelved, marked, _notYourKeys);
  // A device that has a mark, whether its addition is kept or held. What held it was lost, and the log as it is does
  // not say whose a hold is that stands now. So it is asked of the past that the person says was theirs: where the
  // device is held there as the mark says, it is a part of that past, and comes back as held as it is there. Where it
  // is not, it is left out, unless the person says that it is to come back.
  for (const auto& [device, mark] : m_marks)
  {
    const auto held = m_events.find(device);
    if (held != m_events.end() && held->second.rules.kind == Rules::KeyEventKind::AddDevice)
    {
      marked.push_back(device);
    }
  }
  std::erase_if(marked, [&](const Crypto::Hash256& _device) { return std::ranges::find(_broughtBack, _device) != _broughtBack.end(); });
  std::ranges::sort(marked);
  marked.erase(std::ranges::unique(marked).begin(), marked.end());

  _outHeldDevices.clear();
  const auto isLeftOut = [&](const Crypto::Hash256& _name)
  { return std::ranges::find(_notYours, _name) != _notYours.end() || std::ranges::binary_search(_outHeldDevices, _name); };
  Rules::JudgedLog past;
  // The devices that are held in that past before any is left out for its mark, and whether removed. Such a hold is
  // lost when the device that signed it is left out, which no mark foresaw: then its device is left out as well.
  std::map<Crypto::Hash256, bool> heldAtFirst;
  // Leaving one device out may take the hold from another, which it signed: so this goes round until none is added.
  // Not for ever: after so many rounds every device that is still asked about is left out, and that is the past.
  for (std::size_t round = 0;; ++round)
  {
    std::vector<Rules::KeyEvent> events;
    events.reserve(m_events.size() + _outShelved.size());
    for (const auto& [name, held] : m_events)
    {
      if (!isLeftOut(name))
      {
        events.push_back(held.rules);
      }
    }
    for (const HeldEvent& held : _outShelved)
    {
      if (!isLeftOut(held.rules.id))
      {
        events.push_back(held.rules);
      }
    }
    // A kept event that the rules leave out there, or that waits for something that is not in that past, is not named.
    for (;;)
    {
      past = Rules::JudgeLog(events, m_identity);
      const std::size_t before = events.size();
      std::erase_if(events,
                    [&](const Rules::KeyEvent& _held)
                    {
                      const std::size_t index = Rules::FindEvent(past, _held.id);
                      return m_shelf.contains(_held.id) && (index == Rules::NO_EVENT || past.isSpent[index] != 0 ||
                                                            past.standings[index] == Rules::EventStanding::Incomplete);
                    });
      if (events.size() == before)
      {
        break;
      }
    }
    if (round == 0)
    {
      for (const Rules::KeyEvent& event : events)
      {
        const Rules::DeviceStanding standing = Rules::StandingOf(past, event.id);
        if (event.kind == Rules::KeyEventKind::AddDevice && standing.isYours && (standing.isRemoved || standing.isSuspended) &&
            std::ranges::find(_broughtBack, event.id) == _broughtBack.end() && !std::ranges::binary_search(marked, event.id))
        {
          heldAtFirst.emplace(event.id, standing.isRemoved);
          marked.insert(std::ranges::upper_bound(marked, event.id), event.id);
        }
      }
    }
    const std::size_t before = _outHeldDevices.size();
    for (const Crypto::Hash256& device : marked)
    {
      if (std::ranges::binary_search(_outHeldDevices, device))
      {
        continue;
      }
      const Rules::DeviceStanding standing = Rules::StandingOf(past, device);
      const auto mark = m_marks.find(device);
      const auto first = heldAtFirst.find(device);
      const bool wasRemoved = first != heldAtFirst.end() ? first->second : (mark != m_marks.end() && mark->second.mark.wasRemoved);
      const bool isHeldThere = standing.isRemoved || (!wasRemoved && standing.isSuspended);
      // One that is no device of yours in that past is not named by the switch anyway, and nothing is said of it.
      if (standing.isYours && (!isHeldThere || round > PAST_ROUNDS_MAX))
      {
        _outHeldDevices.insert(std::ranges::upper_bound(_outHeldDevices, device), device);
      }
    }
    if (_outHeldDevices.size() == before)
    {
      return past;
    }
  }
}

void KeyLog::KeepShelf() noexcept
{
  m_hasShelf = true;
}

void KeyLog::ReadStore(bool _isReading) noexcept
{
  m_isReadingStore = _isReading;
}

std::vector<Crypto::Hash256> KeyLog::RootKeyNames() const noexcept
{
  std::vector<Crypto::Hash256> names;
  names.reserve(m_rootKeys.size());
  for (const auto& [name, key] : m_rootKeys)
  {
    names.push_back(name);
  }
  for (const auto& [name, key] : m_keptKeys)
  {
    names.push_back(name);
  }
  return names;
}

std::vector<KeyLog::Shelf> KeyLog::TakeChangedShelves() noexcept
{
  std::vector<Shelf> shelves;
  for (const Crypto::Hash256& rootKey : m_changedShelves)
  {
    Shelf shelf{.rootKey = rootKey, .records = {}};
    std::vector<const ShelvedEvent*> kept;
    for (const auto& [name, shelved] : m_shelf)
    {
      if (shelved.signer == rootKey)
      {
        kept.push_back(&shelved);
      }
    }
    std::ranges::sort(kept, {}, &ShelvedEvent::order);
    for (const ShelvedEvent* shelved : kept)
    {
      shelf.records.push_back(shelved->record);
    }
    for (const auto& [device, mark] : m_marks)
    {
      if (mark.room == rootKey)
      {
        shelf.marks.push_back(mark.mark);
      }
    }
    shelves.push_back(std::move(shelf));
  }
  m_changedShelves.clear();
  return shelves;
}

void KeyLog::ReturnChangedShelves(std::span<const Shelf> _shelves) noexcept
{
  for (const Shelf& shelf : _shelves)
  {
    m_changedShelves.insert(shelf.rootKey);
  }
}

std::vector<Encoding::SignedRecord> KeyLog::TakeReturnedEvents() noexcept
{
  return std::exchange(m_returned, {});
}

void KeyLog::ReturnReturnedEvents(std::vector<Encoding::SignedRecord>&& _events) noexcept
{
  // In front, so that the order stays the one in which the log took them.
  m_returned.insert(m_returned.begin(), std::make_move_iterator(_events.begin()), std::make_move_iterator(_events.end()));
}

bool KeyLog::HasReturnedEvents() const noexcept
{
  return !m_returned.empty();
}

bool KeyLog::HasShelfWork() const noexcept
{
  return !m_changedShelves.empty() || !m_returned.empty();
}

std::size_t KeyLog::ShelvedCount() const noexcept
{
  return m_shelf.size();
}

bool KeyLog::IsShelved(const Crypto::Hash256& _name) const noexcept
{
  return m_shelf.contains(_name);
}

void KeyLog::DescribeShelf(std::vector<HeldEvent>& _outHeld) const noexcept
{
  _outHeld.clear();
  _outHeld.reserve(m_shelf.size()); // so that nothing moves: the rules' events point into it
  for (const auto& [name, shelved] : m_shelf)
  {
    auto event = Encoding::ReadKeyEvent(shelved.record.record);
    if (!event || m_events.contains(name))
    {
      continue;
    }
    Describe(_outHeld.emplace_back(), name, shelved.author, std::move(*event));
  }
}

KeyLog::SpentEvents KeyLog::TakeSpentEvents(std::size_t _namesMax) noexcept
{
  SpentEvents events;
  if (m_spent.empty())
  {
    return events;
  }
  const auto take = [_namesMax](std::set<Crypto::Hash256>& _from, std::vector<Crypto::Hash256>& _outNames)
  {
    while (!_from.empty() && _outNames.size() < _namesMax)
    {
      _outNames.push_back(*_from.begin());
      _from.erase(_from.begin());
    }
  };
  take(m_takenSince, events.after);
  if (m_takenSince.empty())
  {
    take(m_spent, events.names);
  }
  return events;
}

void KeyLog::ReturnSpentEvents(SpentEvents&& _events) noexcept
{
  for (const Crypto::Hash256& name : _events.after)
  {
    if (m_events.contains(name))
    {
      m_takenSince.insert(name);
    }
  }
  m_spent.insert(_events.names.begin(), _events.names.end());
}

void KeyLog::GiveUp(const Crypto::Hash256& _name) noexcept
{
  m_spent.insert(_name);
}

bool KeyLog::HasSpentEvents() const noexcept
{
  return !m_spent.empty();
}

std::uint64_t KeyLog::Revision() const noexcept
{
  return m_revision;
}

Encoding::LogPosition KeyLog::PositionOf(const Crypto::Hash256& _device) const noexcept
{
  Encoding::LogPosition position;
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = m_judged.events[index];
    if (event.namesHeir && event.heir == _device && m_judged.standings[index] == Rules::EventStanding::Counts &&
        position.size() < Encoding::LOG_POSITION_EVENTS_MAX)
    {
      position.push_back(event.id);
    }
  }
  std::ranges::sort(position);
  return position;
}

Encoding::KeyEvent KeyLog::WithLists(Encoding::KeyEvent _event, const Crypto::Hash256& _rootKey, std::span<const Crypto::Hash256> _notYours,
                                     std::span<const Crypto::Hash256> _notYourKeys,
                                     std::span<const Crypto::Hash256> _broughtBack) const noexcept
{
  Rules::KeyEvent described;
  described.signer = _rootKey;
  WriteBody(described, _event.body, std::make_index_sequence<std::variant_size_v<Encoding::KeyEventBody>>{});
  Rules::JudgedLog past;
  std::vector<HeldEvent> shelved;
  // The log as it was before the events that are not yours: what rested on one of them is not judged there, and so is
  // not named either. A switch asks it also where devices have marks, which it may have to leave out.
  const bool isOfAPast = !_notYours.empty() || !_notYourKeys.empty() || !_broughtBack.empty() ||
                         (described.kind == Rules::KeyEventKind::Switch && !m_marks.empty());
  std::vector<Crypto::Hash256> heldDevices;
  if (isOfAPast)
  {
    past = PastWith(_notYours, _notYourKeys, _broughtBack, shelved, heldDevices);
  }
  Rules::KeyEventLists lists = Rules::ListsFor(isOfAPast ? past : m_judged, described);
  // A switch names so many events and no more. Where that is too few, nothing comes from the shelf: a part of it
  // could be an addition without the removal or the suspension that held its device.
  if (lists.hadSeen.size() > Rules::HAD_SEEN_CEILING)
  {
    for (const HeldEvent& held : shelved)
    {
      std::erase(lists.hadSeen, held.rules.id);
    }
  }
  std::ranges::sort(lists.restsOn);
  std::ranges::sort(lists.hadSeen);
  _event.restsOn = std::move(lists.restsOn);
  _event.hadSeen = std::move(lists.hadSeen);

  auto* lift = std::get_if<Encoding::LiftSuspension>(&_event.body);
  auto* acceptance = std::get_if<Encoding::AcceptHeldWork>(&_event.body);
  if (lift != nullptr || acceptance != nullptr)
  {
    std::vector<Encoding::SuspensionReach>& reaches = lift != nullptr ? lift->reaches : acceptance->reaches;
    if (reaches.empty())
    {
      std::ranges::sort(lists.reaches, {}, &Rules::SuspensionReach::signer);
      for (const Rules::SuspensionReach& reach : lists.reaches)
      {
        reaches.push_back({.signer = reach.signer, .number = reach.number});
      }
    }
  }
  return _event;
}

Rules::JudgedLog KeyLog::JudgedWith(const Encoding::KeyEvent& _event, const Crypto::Hash256& _name,
                                    const Crypto::Hash256& _rootKey) const noexcept
{
  HeldEvent added;
  Describe(added, _name, _rootKey, Encoding::KeyEvent{_event});
  std::vector<Rules::KeyEvent> events;
  events.reserve(m_events.size() + 1);
  for (const auto& [name, held] : m_events)
  {
    if (name != _name)
    {
      events.push_back(held.rules);
    }
  }
  events.push_back(added.rules);
  // What the event names of the shelf comes back with it, if the rules then keep it (ADR-148).
  std::vector<HeldEvent> shelved;
  DescribeShelf(shelved);
  for (const HeldEvent& held : shelved)
  {
    if (std::ranges::find(_event.hadSeen, held.rules.id) != _event.hadSeen.end() ||
        std::ranges::find(_event.restsOn, held.rules.id) != _event.restsOn.end())
    {
      events.push_back(held.rules);
    }
  }
  // As Judge does: what the rules leave out goes, and the rest is judged again until nothing more goes.
  for (;;)
  {
    Rules::JudgedLog judged = Rules::JudgeLog(events, m_identity);
    const std::size_t before = events.size();
    std::erase_if(events,
                  [&judged](const Rules::KeyEvent& _held)
                  {
                    const std::size_t index = Rules::FindEvent(judged, _held.id);
                    return index != Rules::NO_EVENT && judged.isSpent[index] != 0;
                  });
    if (events.size() == before)
    {
      return judged;
    }
  }
}

Rules::JudgedLog KeyLog::JudgedWithout(std::span<const Crypto::Hash256> _notYours) const noexcept
{
  std::vector<Rules::KeyEvent> events;
  events.reserve(m_events.size());
  for (const auto& [name, held] : m_events)
  {
    if (std::ranges::find(_notYours, name) == _notYours.end())
    {
      events.push_back(held.rules);
    }
  }
  return Rules::JudgeLog(events, m_identity);
}

KeyLog::PastRootKeys KeyLog::RootKeysOfPast(std::span<const Crypto::Hash256> _notYours, std::span<const Crypto::Hash256> _notYourKeys,
                                            std::span<const Crypto::Hash256> _broughtBack) const noexcept
{
  std::vector<HeldEvent> shelved;
  std::vector<Crypto::Hash256> heldDevices;
  const Rules::JudgedLog past = PastWith(_notYours, _notYourKeys, _broughtBack, shelved, heldDevices);
  PastRootKeys keys;
  for (const Crypto::Hash256& key : past.rootKeys)
  {
    if (past.hasInception && key != Crypto::Hash256{})
    {
      keys.stood.push_back(key);
    }
  }
  const auto name = [&keys](const Encoding::KeyGroup& _group)
  {
    if (const auto named = Encoding::NameOf(_group))
    {
      keys.named.push_back(*named);
    }
  };
  for (std::size_t index = 0; index < past.events.size(); ++index)
  {
    if (past.standings[index] != Rules::EventStanding::Counts)
    {
      continue;
    }
    const Crypto::Hash256& id = past.events[index].id;
    const Encoding::KeyEvent* event = nullptr;
    if (const auto held = m_events.find(id); held != m_events.end())
    {
      event = &held->second.event;
    }
    else if (const auto kept = std::ranges::find(shelved, id, [](const HeldEvent& _held) { return _held.rules.id; }); kept != shelved.end())
    {
      event = &kept->event;
    }
    if (event == nullptr)
    {
      continue;
    }
    if (const auto* inception = std::get_if<Encoding::Inception>(&event->body))
    {
      std::ranges::for_each(inception->rootKeys, name);
    }
    else if (const auto* replaced = std::get_if<Encoding::ReplaceRootKey>(&event->body))
    {
      name(replaced->addedKey);
    }
    else if (const auto* change = std::get_if<Encoding::SwitchRootKeys>(&event->body))
    {
      std::ranges::for_each(change->rootKeys, name);
    }
  }
  std::ranges::sort(keys.stood);
  std::ranges::sort(keys.named);
  keys.named.erase(std::ranges::unique(keys.named).begin(), keys.named.end());
  return keys;
}

const Encoding::KeyGroup* KeyLog::FindRootKey(const Crypto::Hash256& _group) const noexcept
{
  const auto found = m_rootKeys.find(_group);
  return found == m_rootKeys.end() ? nullptr : &found->second;
}

const std::map<Crypto::Hash256, Encoding::KeyGroup>& KeyLog::KnownRootKeys() const noexcept
{
  return m_rootKeys;
}

const Encoding::AddDevice* KeyLog::FindDevice(const Crypto::Hash256& _device) const noexcept
{
  const auto found = m_events.find(_device);
  return found == m_events.end() ? nullptr : std::get_if<Encoding::AddDevice>(&found->second.event.body);
}

bool KeyLog::IsSuspensionEndedByRemoval(const Crypto::Hash256& _suspension, const Crypto::Hash256& _signer) const noexcept
{
  for (std::size_t index = 0; index != m_judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = m_judged.events[index];
    if (event.kind != Rules::KeyEventKind::Remove || event.subject != _signer || !Rules::IsRemovalInForce(m_judged, index))
    {
      continue;
    }
    // The judged copy has no lists: what the removal keeps is in the event as it is held.
    const auto held = m_events.find(event.id);
    const auto* removal = held != m_events.end() ? std::get_if<Encoding::RemoveDevice>(&held->second.event.body) : nullptr;
    if (removal != nullptr && !std::ranges::contains(removal->keeps, _suspension))
    {
      return true;
    }
  }
  return false;
}

bool KeyLog::IsVoidWith(const Crypto::Hash256& _name, const std::map<Crypto::Hash256, Encoding::SignedRecord>& _offered) const noexcept
{
  if (m_events.contains(_name))
  {
    return false;
  }
  // The event and what it rests on that is not held, each described as the rules read it. A deque, because the rules'
  // events point into what is described.
  std::deque<HeldEvent> described;
  std::vector<Crypto::Hash256> wanted{_name};
  for (std::size_t next = 0; next != wanted.size(); ++next)
  {
    const auto offered = _offered.find(wanted[next]);
    if (offered == _offered.end() || wanted.size() > Rules::KEY_EVENT_CEILING ||
        offered->second.record.size() > Encoding::KEY_EVENT_BYTES_MAX)
    {
      return false;
    }
    auto event = Encoding::ReadKeyEvent(offered->second.record);
    if (!event || std::holds_alternative<Encoding::Inception>(event->body))
    {
      return false;
    }
    Crypto::Hash256 signer{};
    if (const auto* suspension = std::get_if<Encoding::SuspendDevice>(&event->body))
    {
      signer = suspension->signer.device;
    }
    else
    {
      // As TakeRootSigned reads them: one root key signs, and a switch has its fallback key beside it.
      const auto signatures = Encoding::ReadSignatureRecord(offered->second.signatures);
      const auto* change = std::get_if<Encoding::SwitchRootKeys>(&event->body);
      if (!signatures || signatures->subject != wanted[next] || !HasTwoRootKeys(event->body) ||
          signatures->groups.size() != (change != nullptr ? 2u : 1u))
      {
        return false;
      }
      signer = signatures->groups[0].keyGroup;
      if (change != nullptr)
      {
        const Crypto::Hash256 fallbackKey = NameOfRead(change->fallbackKey);
        const bool isFirstTheFallback = signatures->groups[0].keyGroup == fallbackKey;
        if (!isFirstTheFallback && signatures->groups[1].keyGroup != fallbackKey)
        {
          return false;
        }
        signer = signatures->groups[isFirstTheFallback ? 1 : 0].keyGroup;
      }
    }
    for (const Crypto::Hash256& rested : Encoding::WhatItRestsOn(*event))
    {
      if (!m_events.contains(rested) && !std::ranges::contains(wanted, rested))
      {
        wanted.push_back(rested);
      }
    }
    Describe(described.emplace_back(), wanted[next], signer, std::move(*event));
  }
  std::vector<Rules::KeyEvent> events;
  events.reserve(m_events.size() + described.size());
  for (const auto& [name, held] : m_events)
  {
    events.push_back(held.rules);
  }
  for (const HeldEvent& held : described)
  {
    events.push_back(held.rules);
  }
  // One judging says it. Nothing held rests on the event, so if the rules leave it out they do so at once, and if they
  // do not, the answer is no: what stays is asked for.
  const Rules::JudgedLog judged = Rules::JudgeLog(events, m_identity);
  const std::size_t index = Rules::FindEvent(judged, _name);
  return index != Rules::NO_EVENT && judged.standings[index] == Rules::EventStanding::Void && judged.isSpent[index] != 0;
}

std::vector<Crypto::Hash256> KeyLog::Members() const noexcept
{
  std::vector<Crypto::Hash256> members;
  for (const Rules::KeyEvent& event : m_judged.events)
  {
    const Rules::DeviceStanding standing = Rules::StandingOf(m_judged, event.id);
    if (standing.isYours && !standing.isRemoved)
    {
      members.push_back(event.id);
    }
  }
  return members;
}

std::vector<Crypto::Hash256> KeyLog::NewsOf(const Crypto::Hash256& _device) const noexcept
{
  std::vector<Crypto::Hash256> news;
  const Rules::DeviceStanding standing = Rules::StandingOf(m_judged, _device);
  if (!standing.isYours || (!standing.isRemoved && !standing.isSuspended))
  {
    return news;
  }
  for (std::size_t index = 0; index < m_judged.events.size() && news.size() < NEWS_EVENTS_MAX; ++index)
  {
    const Rules::KeyEvent& event = m_judged.events[index];
    if (event.subject != _device)
    {
      continue;
    }
    // A removal says all there is to say. Of the suspensions, those a lift has ended may be among them: whoever is
    // told judges what it was sent as it judges everything.
    const bool isNews = standing.isRemoved ? event.kind == Rules::KeyEventKind::Remove && Rules::IsRemovalInForce(m_judged, index)
                                           : event.kind == Rules::KeyEventKind::Suspend &&
                                               m_judged.standings[index] == Rules::EventStanding::Counts && m_judged.isSpent[index] == 0;
    if (isNews)
    {
      news.push_back(event.id);
    }
  }
  return news; // the judged events are in the order of their names
}

std::vector<Crypto::Hash256> KeyLog::DevicesWithNews() const noexcept
{
  std::vector<Crypto::Hash256> devices;
  for (const Rules::KeyEvent& event : m_judged.events)
  {
    if (event.kind == Rules::KeyEventKind::AddDevice && !NewsOf(event.id).empty())
    {
      devices.push_back(event.id);
    }
  }
  return devices;
}

bool KeyLog::IsAccepted(const Crypto::Hash256& _device) const noexcept
{
  const Rules::DeviceStanding standing = Rules::StandingOf(m_judged, _device);
  return standing.isYours && !standing.isRemoved && !standing.isSuspended && std::ranges::find(m_withheld, _device) == m_withheld.end();
}

void KeyLog::Withhold(std::vector<Crypto::Hash256> _devices, const Crypto::Hash256& _teller) noexcept
{
  m_withheldBy = _teller;
  if (m_withheld != _devices)
  {
    m_withheld = std::move(_devices);
    ++m_revision; // whoever goes by the devices that are accepted looks again
  }
}

const Crypto::Hash256& KeyLog::WithheldBy() const noexcept
{
  return m_withheldBy;
}

const std::vector<Crypto::Hash256>& KeyLog::Withheld() const noexcept
{
  return m_withheld;
}

KeyLog::Membership KeyLog::MembershipAt(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept
{
  if (Rules::FindEvent(m_judged, _device) == Rules::NO_EVENT)
  {
    return Membership::NotHeld;
  }
  if (!Rules::StandingOf(m_judged, _device).isYours)
  {
    return Membership::NotAMember;
  }
  // A device that names its own removal signed after it, and no longer for you.
  const Rules::LogPosition position = Rules::PositionOf(m_judged, _position);
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    if (m_judged.events[index].subject == _device && Rules::IsRemovalInForce(m_judged, index) && Rules::Contains(position, index))
    {
      return Membership::NotAMember;
    }
  }
  return Membership::Member;
}

std::vector<Crypto::Hash256> KeyLog::RemovalsOf(const Crypto::Hash256& _device) const noexcept
{
  std::vector<Crypto::Hash256> removals;
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    if (m_judged.events[index].subject == _device && Rules::IsRemovalInForce(m_judged, index))
    {
      removals.push_back(m_judged.events[index].id);
    }
  }
  return removals;
}

std::vector<Crypto::Hash256> KeyLog::DevicesThatWithdraw() const noexcept
{
  std::vector<Crypto::Hash256> devices;
  for (const auto& [name, held] : m_events)
  {
    const auto* added = std::get_if<Encoding::AddDevice>(&held.event.body);
    if (added != nullptr && added->role != Encoding::DeviceRole::Node)
    {
      devices.push_back(name);
    }
  }
  return devices;
}

bool KeyLog::IsCertifiedAfterLifts(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept
{
  const Rules::LogPosition position = Rules::PositionOf(m_judged, _position);
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = m_judged.events[index];
    if (event.kind == Rules::KeyEventKind::Lift && event.subject == _device && event.accepts != Rules::LiftAccepts::Everything &&
        m_judged.standings[index] == Rules::EventStanding::Counts && !Rules::Contains(position, index))
    {
      return false;
    }
  }
  return true;
}

Encoding::LogPosition KeyLog::LiftsToCite(const Crypto::Hash256& _device) const noexcept
{
  Encoding::LogPosition position;
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = m_judged.events[index];
    if (event.kind == Rules::KeyEventKind::Lift && event.subject == _device && event.accepts != Rules::LiftAccepts::Everything &&
        m_judged.standings[index] == Rules::EventStanding::Counts && position.size() < Encoding::LOG_POSITION_EVENTS_MAX)
    {
      position.push_back(event.id);
    }
  }
  std::ranges::sort(position);
  return position;
}

const Encoding::WorkingKeyCertificate* KeyLog::FindCertificate(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_certificates.find(_name);
  return found == m_certificates.end() ? nullptr : &found->second;
}

const Encoding::KeyGroup* KeyLog::FindWorkingKeys(const Crypto::Hash256& _group) const noexcept
{
  const auto found = m_workingKeys.find(_group);
  return found == m_workingKeys.end() ? nullptr : &found->second;
}

const Encoding::KeyGroup* KeyLog::FindDeviceKeys(const Crypto::Hash256& _group) const noexcept
{
  const auto found = m_deviceKeys.find(_group);
  return found == m_deviceKeys.end() ? nullptr : &found->second;
}

std::vector<Crypto::Hash256> KeyLog::CertificatesOf(const Crypto::Hash256& _device, const Encoding::KeyGroup& _workingKeys) const noexcept
{
  std::vector<Crypto::Hash256> names;
  for (const auto& [name, certificate] : m_certificates)
  {
    if (certificate.device == _device && certificate.workingKeys == _workingKeys)
    {
      names.push_back(name);
    }
  }
  return names;
}

const Crypto::Hash256* KeyLog::FindUnwrappingDevice(const Crypto::Hash256& _group) const noexcept
{
  const auto found = m_unwrappingDevices.find(_group);
  if (found == m_unwrappingDevices.end())
  {
    return nullptr;
  }
  // Of the devices that name one group, the one with the lowest name that is yours and not removed, in whatever order
  // they came: a device that was removed and added again with its keys is the one that is yours now. A second device
  // with the same key could read what was wrapped for the first anyway, and is never taken for it.
  for (const Crypto::Hash256& device : found->second)
  {
    const Rules::DeviceStanding standing = Rules::StandingOf(m_judged, device);
    if (standing.isYours && !standing.isRemoved)
    {
      return &device;
    }
  }
  return &found->second.front();
}

const Encoding::KeyGroup* KeyLog::RecoveryKey() const noexcept
{
  return m_recoveryKey;
}

void KeyLog::FindRecoveryKey() noexcept
{
  m_recoveryKey = nullptr;
  if (const auto inception = m_events.find(m_identity); inception != m_events.end() && m_judged.hasInception)
  {
    if (const auto* body = std::get_if<Encoding::Inception>(&inception->second.event.body))
    {
      m_recoveryKey = &body->recoveryKey;
    }
  }
  // The events are in ascending order of their names, so the first rotation that no other had seen is the lowest.
  const auto counts = [this](std::size_t _index)
  {
    return m_judged.events[_index].kind == Rules::KeyEventKind::RotateRecoveryKey &&
           m_judged.standings[_index] == Rules::EventStanding::Counts;
  };
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    if (!counts(index))
    {
      continue;
    }
    bool isLast = true;
    for (std::size_t later = 0; later < m_judged.events.size() && isLast; ++later)
    {
      isLast = !(counts(later) && later != index && Rules::HasSeen(m_judged, later, index));
    }
    const auto held = m_events.find(m_judged.events[index].id);
    const auto* body = isLast && held != m_events.end() ? std::get_if<Encoding::RotateRecoveryKey>(&held->second.event.body) : nullptr;
    if (body != nullptr)
    {
      m_recoveryKey = &body->recoveryKey;
      return;
    }
  }
}

bool KeyLog::IsAlgorithmAccepted(std::uint32_t _algorithm) const noexcept
{
  return !m_acceptedAlgorithms.empty() && std::ranges::all_of(m_acceptedAlgorithms, [_algorithm](const std::vector<std::uint32_t>& _list)
                                                              { return std::ranges::contains(_list, _algorithm); });
}

bool KeyLog::IsWrappingAccepted(std::uint32_t _algorithm) const noexcept
{
  return !m_acceptedWrapping.empty() && std::ranges::all_of(m_acceptedWrapping, [_algorithm](const std::vector<std::uint32_t>& _list)
                                                            { return std::ranges::contains(_list, _algorithm); });
}

bool KeyLog::AreAlgorithmsAccepted(const Encoding::KeyGroup& _group) const noexcept
{
  return std::ranges::all_of(_group.keys, [this](const Encoding::PublicKey& _key) { return IsAlgorithmAccepted(_key.algorithm); });
}

bool KeyLog::AreAlgorithmsAcceptedIn(const Rules::JudgedLog& _judged, const Encoding::KeyGroup& _group) const noexcept
{
  const std::vector<const Encoding::AcceptedAlgorithms*> lists = ListsInForce(_judged);
  return !lists.empty() &&
         std::ranges::all_of(_group.keys,
                             [&lists](const Encoding::PublicKey& _key)
                             {
                               return std::ranges::all_of(lists, [&_key](const Encoding::AcceptedAlgorithms* _list)
                                                          { return std::ranges::contains(_list->signing, _key.algorithm); });
                             });
}

bool KeyLog::IsAlgorithmInAnyList(std::uint32_t _algorithm) const noexcept
{
  return std::ranges::any_of(m_events,
                             [_algorithm](const auto& _held)
                             {
                               const auto* inception = std::get_if<Encoding::Inception>(&_held.second.event.body);
                               const auto* setting = std::get_if<Encoding::SetAlgorithms>(&_held.second.event.body);
                               return (inception != nullptr && std::ranges::contains(inception->algorithms.signing, _algorithm)) ||
                                      (setting != nullptr && std::ranges::contains(setting->algorithms.signing, _algorithm));
                             });
}

} // namespace Neuron::BrokerCore
