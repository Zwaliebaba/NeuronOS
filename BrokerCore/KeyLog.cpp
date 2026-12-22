// BrokerCore/KeyLog.cpp
#include "pch.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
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

/// Fills in what a kind of event says beyond who signed it and what it had seen.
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
    return RecordVerdict::Taken;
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
  if (m_events.size() >= Rules::KEY_EVENT_CEILING)
  {
    return RecordVerdict::NotYet;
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

std::vector<RecordVerdict> KeyLog::TakeEvents(std::span<const Encoding::SignedRecord> _events) noexcept
{
  std::set<Crypto::Hash256> added;
  std::vector<Crypto::Hash256> names;
  std::vector<RecordVerdict> verdicts;
  names.reserve(_events.size());
  verdicts.reserve(_events.size());
  for (const Encoding::SignedRecord& event : _events)
  {
    const std::size_t before = m_events.size();
    names.push_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record));
    verdicts.push_back(TakeEvent(event));
    if (m_events.size() > before)
    {
      added.insert(names.back());
    }
  }
  Judge();

  std::set<Crypto::Hash256> dropped;
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    if (m_judged.standings[index] == Rules::EventStanding::NotAuthorized && added.contains(m_judged.events[index].id))
    {
      dropped.insert(m_judged.events[index].id);
    }
  }
  if (dropped.empty())
  {
    return verdicts;
  }
  // What cites one of them was taken in this same call too, because it could not be taken before what it cites.
  for (std::size_t count = 0; count != dropped.size();)
  {
    count = dropped.size();
    for (const Crypto::Hash256& name : added)
    {
      if (std::ranges::any_of(m_events.at(name).event.seen, [&dropped](const Crypto::Hash256& _seen) { return dropped.contains(_seen); }))
      {
        dropped.insert(name);
      }
    }
  }
  std::erase_if(m_events, [&dropped](const auto& _held) { return dropped.contains(_held.first); });
  // Nor may the keys stay that only they had named.
  m_rootKeys.clear();
  m_deviceKeys.clear();
  for (const auto& [name, held] : m_events)
  {
    Learn(held.event);
  }
  Judge();
  for (std::size_t index = 0; index < names.size(); ++index)
  {
    if (dropped.contains(names[index]))
    {
      verdicts[index] = RecordVerdict::Refused;
    }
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
  if (!HoldsAll(event->seen))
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
  if (suspension == nullptr || Encoding::LinkOf(suspension->signer.device, suspension->place, _name) != _signatures.subject)
  {
    return RecordVerdict::Refused;
  }
  const Encoding::WorkingKeyCertificate* certificate = FindCertificate(suspension->signer.certificate);
  if (certificate == nullptr || !HoldsAll(event->seen))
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

bool KeyLog::HoldsAll(std::span<const Crypto::Hash256> _events) const noexcept
{
  return std::ranges::all_of(_events, [this](const Crypto::Hash256& _name) { return m_events.contains(_name); });
}

void KeyLog::Hold(const Crypto::Hash256& _name, const Crypto::Hash256& _signer, Encoding::KeyEvent&& _event) noexcept
{
  HeldEvent& held = m_events[_name];
  held.event = std::move(_event);
  held.rules.id = _name;
  held.rules.signer = _signer;
  held.rules.seen = held.event.seen;
  WriteBody(held.rules, held.event.body, std::make_index_sequence<std::variant_size_v<Encoding::KeyEventBody>>{});
  Learn(held.event);
  if (const auto* added = std::get_if<Encoding::AddDevice>(&held.event.body))
  {
    // The first that names a group keeps it: a second device with the same key could read what was wrapped for the first
    // anyway, and is never taken for it.
    m_unwrappingDevices.try_emplace(NameOfRead(added->unwrappingKeys), _name);
  }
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

void KeyLog::Know(const Encoding::KeyGroup& _rootKey) noexcept
{
  m_rootKeys[NameOfRead(_rootKey)] = _rootKey;
}

void KeyLog::Judge() noexcept
{
  std::vector<Rules::KeyEvent> events;
  events.reserve(m_events.size());
  m_position.clear();
  for (const auto& [name, held] : m_events)
  {
    events.push_back(held.rules);
    m_position.push_back(name);
  }
  for (const auto& [name, held] : m_events)
  {
    for (const Crypto::Hash256& seen : held.event.seen)
    {
      std::erase(m_position, seen);
    }
  }
  m_judged = Rules::JudgeLog(events, m_identity);
  FindRecoveryKey();

  // The lists of algorithms that count and that no other such event had seen. Of two that did not know each other an
  // algorithm has to be in both: to stop trusting one is the safe side.
  std::vector<std::size_t> statements;
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    const Rules::KeyEventKind kind = m_judged.events[index].kind;
    if (m_judged.standings[index] == Rules::EventStanding::Counts &&
        (kind == Rules::KeyEventKind::Inception || kind == Rules::KeyEventKind::StateAlgorithms))
    {
      statements.push_back(index);
    }
  }
  m_acceptedAlgorithms.clear();
  m_acceptedWrapping.clear();
  for (const std::size_t statement : statements)
  {
    if (std::ranges::any_of(statements, [this, statement](std::size_t _later) { return Rules::HasSeen(m_judged, _later, statement); }))
    {
      continue;
    }
    const Encoding::KeyEventBody& body = m_events.at(m_judged.events[statement].id).event.body;
    const auto* inception = std::get_if<Encoding::Inception>(&body);
    const auto* setting = std::get_if<Encoding::SetAlgorithms>(&body);
    if (inception != nullptr || setting != nullptr)
    {
      m_acceptedAlgorithms.push_back(inception != nullptr ? inception->algorithms.signing : setting->algorithms.signing);
      m_acceptedWrapping.push_back(inception != nullptr ? inception->algorithms.wrapping : setting->algorithms.wrapping);
    }
  }
}

RecordVerdict KeyLog::TakeCertificate(std::span<const std::uint8_t> _item, std::span<const std::uint8_t> _signatures) noexcept
{
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::WorkingKeyCertificate, _item);
  if (m_certificates.contains(name))
  {
    return RecordVerdict::Taken;
  }
  const auto signatures = Encoding::ReadSignatureRecord(_signatures);
  if (!signatures || signatures->subject != name || signatures->groups.size() != 1)
  {
    return RecordVerdict::Refused;
  }
  const Encoding::GroupSignature& signature = signatures->groups[0];
  const auto deviceKeys = m_deviceKeys.find(signature.keyGroup);
  if (deviceKeys == m_deviceKeys.end() || m_certificates.size() >= CERTIFICATES_MAX)
  {
    return RecordVerdict::NotYet;
  }
  const RecordVerdict verdict = ToRecord(CheckGroup(deviceKeys->second, name, signature));
  if (verdict != RecordVerdict::Taken)
  {
    return verdict;
  }
  auto certificate = Encoding::ReadWorkingKeyCertificate(_item);
  if (!certificate)
  {
    return RecordVerdict::Refused;
  }
  const Encoding::AddDevice* device = FindDevice(certificate->device);
  if (device == nullptr || !HoldsAll(certificate->position))
  {
    return RecordVerdict::NotYet;
  }
  const Crypto::Hash256 workingGroup = NameOfRead(certificate->workingKeys);
  const auto known = m_workingKeys.find(workingGroup);
  // A working key belongs to one device: where a signature names the group alone, it must not name two.
  const bool isAnothers =
    known != m_workingKeys.end() &&
    std::ranges::any_of(m_certificates, [&](const auto& _held)
                        { return _held.second.device != certificate->device && _held.second.workingKeys == known->second; });
  if (device->signingKeys != deviceKeys->second || isAnothers)
  {
    return RecordVerdict::Refused;
  }
  m_workingKeys[workingGroup] = certificate->workingKeys;
  m_certificates[name] = std::move(*certificate);
  return RecordVerdict::Taken;
}

const Rules::JudgedLog& KeyLog::Judged() const noexcept
{
  return m_judged;
}

const Encoding::LogPosition& KeyLog::Position() const noexcept
{
  return m_position;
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

bool KeyLog::IsAccepted(const Crypto::Hash256& _device) const noexcept
{
  const Rules::DeviceStanding standing = Rules::StandingOf(m_judged, _device);
  return standing.isYours && !standing.isRemoved && !standing.isSuspended;
}

KeyLog::Membership KeyLog::MembershipAt(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept
{
  const Rules::LogPosition position = Rules::PositionOf(m_judged, _position);
  const std::size_t added = Rules::FindEvent(m_judged, _device);
  if (!position.isKnown || added == Rules::NO_EVENT)
  {
    return Membership::NotHeld;
  }
  if (!Rules::StandingOf(m_judged, _device).isYours || !Rules::Contains(position, added))
  {
    return Membership::NotAMember;
  }
  for (std::size_t index = 0; index < m_judged.events.size(); ++index)
  {
    if (m_judged.events[index].subject == _device && Rules::IsRemovalInForce(m_judged, index) && Rules::Contains(position, index))
    {
      return Membership::NotAMember;
    }
  }
  return Membership::Member;
}

bool KeyLog::IsCertifiedAfterLifts(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept
{
  std::vector<Crypto::Hash256> held;
  std::ranges::copy_if(_position, std::back_inserter(held), [this](const Crypto::Hash256& _name) { return m_events.contains(_name); });
  const Rules::LogPosition position = Rules::PositionOf(m_judged, held);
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
  return found == m_unwrappingDevices.end() ? nullptr : &found->second;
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

} // namespace Neuron::BrokerCore
