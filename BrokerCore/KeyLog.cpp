// BrokerCore/KeyLog.cpp
#include "pch.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <cstddef>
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
  Judge();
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

RecordVerdict KeyLog::TakeRootSigned(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                     const Encoding::SignatureRecord& _signatures) noexcept
{
  // One root key signs, and a switch takes the fallback key beside it, which only the event itself shows.
  const Encoding::GroupSignature* fallbackSignature = nullptr;
  const Encoding::GroupSignature* rootSignature = nullptr;
  for (const Encoding::GroupSignature& group : _signatures.groups)
  {
    (m_rootKeys.contains(group.keyGroup) ? rootSignature : fallbackSignature) = &group;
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
  RecordVerdict verdict = ToRecord(CheckGroup(m_rootKeys.at(rootSignature->keyGroup), _name, *rootSignature));
  if (verdict != RecordVerdict::Taken)
  {
    return verdict;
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
  if (!HoldsAll(event->restsOn) || !HasRoomFor(described.kind))
  {
    return RecordVerdict::NotYet;
  }
  Hold(_name, rootSignature->keyGroup, std::move(*event));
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
  Hold(_name, signer, std::move(*event));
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

void KeyLog::Hold(const Crypto::Hash256& _name, const Crypto::Hash256& _signer, Encoding::KeyEvent&& _event) noexcept
{
  m_spent.erase(_name); // it is held again, so the store is not to drop it unless the rules leave it out again
  HeldEvent& held = m_events[_name];
  Describe(held, _name, _signer, std::move(_event));
  Learn(held.event);
  LearnUnwrapping(_name, held.event);
  if (m_isTakingFromOutside)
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
    for (std::size_t index = 0; index < m_judged.events.size(); ++index)
    {
      if (m_judged.isSpent[index] == 0)
      {
        continue;
      }
      const Crypto::Hash256& name = m_judged.events[index].id;
      left.push_back(name);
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
      m_events.erase(name);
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
      return RecordVerdict::Spent;
    }
    return NameOfRead(device->signingKeys) != signatures->groups[0].keyGroup
             ? RecordVerdict::Refused
             : ToRecord(CheckGroup(device->signingKeys, name, signatures->groups[0]));
  }
  const Encoding::GroupSignature& signature = signatures->groups[0];
  const auto deviceKeys = m_deviceKeys.find(signature.keyGroup);
  if (deviceKeys == m_deviceKeys.end())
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
  const RecordVerdict verdict = ToRecord(CheckGroup(deviceKeys->second, name, signature));
  if (verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  // The position may name events that are not held, or never will be: a lift that became void is dropped (ADR-033),
  // and the device that named it has no other certificate. A name that is not held is a name that does not count.
  const Encoding::AddDevice* device = FindDevice(certificate->device);
  if (device == nullptr)
  {
    return RecordVerdict::Spent; // as above: the device it names is not in the log
  }
  if (device->signingKeys != deviceKeys->second)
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

Encoding::KeyEvent KeyLog::WithLists(Encoding::KeyEvent _event, const Crypto::Hash256& _rootKey,
                                     std::span<const Crypto::Hash256> _notYours) const noexcept
{
  Rules::KeyEvent described;
  described.signer = _rootKey;
  WriteBody(described, _event.body, std::make_index_sequence<std::variant_size_v<Encoding::KeyEventBody>>{});
  // The log as it was before the events that are not yours: what rested on one of them is not judged there, and so is
  // not named either.
  Rules::JudgedLog past;
  if (!_notYours.empty())
  {
    past = JudgedWithout(_notYours);
  }
  Rules::KeyEventLists lists = Rules::ListsFor(_notYours.empty() ? m_judged : past, described);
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

bool KeyLog::IsRootKeyNamedIn(const Rules::JudgedLog& _judged, const Crypto::Hash256& _rootKey) const noexcept
{
  const auto is = [&_rootKey](const Encoding::KeyGroup& _group) { return Encoding::NameOf(_group) == _rootKey; };
  for (std::size_t index = 0; index < _judged.events.size(); ++index)
  {
    const auto held = m_events.find(_judged.events[index].id);
    if (_judged.standings[index] != Rules::EventStanding::Counts || held == m_events.end())
    {
      continue;
    }
    const Encoding::KeyEventBody& body = held->second.event.body;
    const auto* inception = std::get_if<Encoding::Inception>(&body);
    const auto* replaced = std::get_if<Encoding::ReplaceRootKey>(&body);
    const auto* change = std::get_if<Encoding::SwitchRootKeys>(&body);
    if ((inception != nullptr && std::ranges::any_of(inception->rootKeys, is)) || (replaced != nullptr && is(replaced->addedKey)) ||
        (change != nullptr && std::ranges::any_of(change->rootKeys, is)))
    {
      return true;
    }
  }
  return false;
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
