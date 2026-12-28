// ObjectStoreCore/CommitJudge.cpp
#include "pch.h"
#include "ObjectStoreCore/CommitJudge.h"

#include "Crypto/HashKind.h"
#include "Encoding/Approval.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Change.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "ObjectStoreCore/Choice.h"
#include "ObjectStoreCore/DeciderDays.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>

namespace Neuron::ObjectStoreCore
{
namespace
{

using Encoding::EncodingFault;
using Verdict = std::expected<void, Refusal>;

constexpr std::uint64_t NANOSECONDS_IN_A_SECOND = 1'000'000'000;

[[nodiscard]] std::unexpected<Refusal> Refuse(StoreFault _fault) noexcept
{
  return std::unexpected(Refusal{.fault = _fault, .present = {}});
}

[[nodiscard]] std::unexpected<Refusal> RefuseRecord(EncodingFault _fault) noexcept
{
  return Refuse(_fault == EncodingFault::UnsupportedVersion ? StoreFault::UnsupportedVersion : StoreFault::Unreadable);
}

/// Why a credential can't be read, or none.
[[nodiscard]] EncodingFault FaultOf(const Encoding::CredentialEntry& _entry) noexcept
{
  switch (_entry.kind)
  {
  case Encoding::CredentialKind::Token:
    return Encoding::ReadToken(_entry.credential).error_or(EncodingFault::None);
  case Encoding::CredentialKind::HostingDecision:
    return Encoding::ReadHostingDecision(_entry.credential).error_or(EncodingFault::None);
  case Encoding::CredentialKind::Approval:
    return Encoding::ReadApproval(_entry.credential).error_or(EncodingFault::None);
  case Encoding::CredentialKind::Withdrawal:
    return Encoding::ReadApprovalWithdrawal(_entry.credential).error_or(EncodingFault::None);
  case Encoding::CredentialKind::AgentDelegation:
    return Encoding::ReadAgentDelegation(_entry.credential).error_or(EncodingFault::None);
  case Encoding::CredentialKind::TaskRegions:
    return Encoding::ReadTaskRegions(_entry.credential).error_or(EncodingFault::None);
  case Encoding::CredentialKind::WorkingKeyCertificate:
    break;
  }
  return Encoding::ReadWorkingKeyCertificate(_entry.credential).error_or(EncodingFault::None);
}

/// The one device that may write an object, where there is one.
/// One commit being judged: what the index holds, and the parts judged so far as if they were taken.
class CommitJudge
{
public:
  CommitJudge(const StoreIndex& _index, CommitOrigin _origin, const ManifestsByName& _manifests, const InheritedHeads& _inheritedHeads,
              std::uint64_t _periodDays, const std::optional<Crypto::Hash256>& _self) noexcept
    : m_index(_index),
      m_manifests(_manifests),
      m_inheritedHeads(_inheritedHeads),
      m_origin(_origin),
      m_periodDays(_periodDays),
      m_self(_self)
  {
  }

  [[nodiscard]] Verdict Judge(const Encoding::ChangeEntry& _entry) noexcept
  {
    auto change = Encoding::ReadChange(_entry.change);
    if (!change)
    {
      return RefuseRecord(change.error());
    }
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, _entry.change);
    if (m_origin == CommitOrigin::Settled && ObjectOf(name))
    {
      return {};
    }
    const Verdict place = JudgePlace(change->signer.device, change->place);
    if (!place)
    {
      return place;
    }
    if (const auto* write = std::get_if<Encoding::WriteObject>(&change->body))
    {
      const Verdict verdict = JudgeWrite(name, *change, *write);
      if (!verdict)
      {
        return verdict;
      }
    }
    m_judged.parts.emplace_back(NewChange{.name = name, .change = std::move(*change), .bytes = _entry.change});
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::KeyEventEntry& _entry) noexcept
  {
    const auto event = Encoding::ReadKeyEvent(_entry.event);
    if (!event)
    {
      return RefuseRecord(event.error());
    }
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, _entry.event);
    if (HoldsRecord(name))
    {
      return {};
    }
    // What an event rests on has to be here before it, and stays as long as it does (ADR-033). What else it says it
    // had seen may be anywhere. A suspension names what it rests on in its body: the events that added its signer and
    // the device it suspends, which are those devices' names.
    std::vector<Crypto::Hash256> restsOn = Encoding::WhatItRestsOn(*event);
    if (!std::ranges::all_of(restsOn, [this](const Crypto::Hash256& _rested) { return HoldsRecord(_rested); }))
    {
      return Refuse(StoreFault::KeyEventMissing);
    }
    NewKeyEvent part{.event = {.name = name, .subject = name, .restsOn = std::move(restsOn), .bytes = _entry.event}, .link = {}};
    if (const auto* suspension = std::get_if<Encoding::SuspendDevice>(&event->body))
    {
      part.link = {
        .device = suspension->signer.device,
        .link = {
          .number = suspension->place.number, .kind = Encoding::LinkKind::KeyEvent, .item = name, .previous = suspension->place.previous}};
      part.event.subject = LinkOf(part.link->device, part.link->link);
      // Its link may be here before it: the chain went on over it while it was spent, dropped or yet to come. Then it goes to
      // the place it has. It still needs its own signature, since the broker checks every event again at its next start.
      if (!IsEntryHeld(*part.link))
      {
        const Verdict place = JudgePlace(suspension->signer.device, suspension->place);
        if (!place)
        {
          return place;
        }
      }
    }
    m_toBeSigned.push_back(part.event.subject);
    m_judged.parts.emplace_back(std::move(part));
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::CredentialEntry& _entry) noexcept
  {
    const EncodingFault fault = FaultOf(_entry);
    if (fault != EncodingFault::None)
    {
      return RefuseRecord(fault);
    }
    const Crypto::Hash256 name = Encoding::NameOf(Encoding::Credential{.kind = _entry.kind, .item = _entry.credential, .signatures = {}});
    if (!HoldsRecord(name))
    {
      m_judged.parts.emplace_back(HeldCredential{.kind = _entry.kind, .name = name, .bytes = _entry.credential});
      m_toBeSigned.push_back(name);
    }
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::SignatureEntry& _entry) noexcept
  {
    const auto record = Encoding::ReadSignatureRecord(_entry.signatures);
    if (!record)
    {
      return RefuseRecord(record.error());
    }
    if (!IsSubjectHere(record->subject))
    {
      return Refuse(StoreFault::SubjectMissing);
    }
    NewSignatures part{.subject = record->subject, .keyGroups = {}, .bytes = _entry.signatures};
    for (const Encoding::GroupSignature& group : record->groups)
    {
      part.keyGroups.push_back(group.keyGroup);
    }
    std::erase(m_toBeSigned, record->subject);
    m_judged.parts.emplace_back(std::move(part));
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::ChainLinkEntry& _entry) noexcept
  {
    const Verdict place = JudgePlace(_entry.device, {.number = _entry.link.number, .previous = _entry.link.previous});
    if (!place)
    {
      return place;
    }
    if (!IsEntryHeld(_entry))
    {
      m_judged.parts.emplace_back(_entry);
    }
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::ServedIntentEntry& _entry) noexcept
  {
    // What was settled stands: the store may have forgotten the intent since, and then taken its name again.
    if (m_origin == CommitOrigin::Own)
    {
      const Encoding::ServedIntent* known = m_index.FindIntent(_entry.served.intent);
      for (const CommitPart& part : m_judged.parts)
      {
        const auto* served = std::get_if<Encoding::ServedIntent>(&part);
        known = served != nullptr && served->intent == _entry.served.intent ? served : known;
      }
      if (known != nullptr)
      {
        Refusal refusal{.fault = StoreFault::IntentKnown, .present = {}};
        refusal.present.knownIntent = *known;
        return std::unexpected(std::move(refusal));
      }
      // One that ends no later than an intent that was forgotten may be that one, and its record is gone. Whoever serves it
      // asks the rule first (Rules::JudgeRequest). This holds if it did not: the effect is in the same commit (ADR-115).
      const std::uint64_t forgottenThrough = m_index.ForgottenThroughSeconds();
      if (forgottenThrough != 0 && _entry.served.endsAtNanoseconds / NANOSECONDS_IN_A_SECOND <= forgottenThrough)
      {
        return Refuse(StoreFault::IntentForgotten);
      }
    }
    m_judged.parts.emplace_back(_entry.served);
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::KeptValueEntry& _entry) noexcept
  {
    m_judged.parts.emplace_back(_entry);
    return {};
  }

  /// Judged as if all of them were gone, since what is dropped together may rest on each other.
  [[nodiscard]] Verdict Judge(const Encoding::DropKeyEventsEntry& _entry) noexcept
  {
    DroppedKeyEvents dropped;
    for (const HeldKeyEvent& event : m_index.KeyEvents())
    {
      if (std::ranges::binary_search(_entry.names, event.name))
      {
        dropped.names.insert(event.name);
      }
    }
    for (const HeldKeyEvent& event : m_index.KeyEvents())
    {
      if (!dropped.names.contains(event.name) &&
          std::ranges::any_of(event.restsOn, [&dropped](const Crypto::Hash256& _name) { return dropped.names.contains(_name); }))
      {
        return Refuse(StoreFault::RestedOn);
      }
    }
    if (!dropped.names.empty())
    {
      m_judged.parts.emplace_back(std::move(dropped));
    }
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::CacheStoreEntry& /*_entry*/) noexcept
  {
    if (!m_index.IsCacheStore())
    {
      m_judged.parts.emplace_back(CacheStarted{});
    }
    return {};
  }

  [[nodiscard]] Verdict Judge(const Encoding::DropChunksEntry& _entry) noexcept
  {
    if (!m_index.IsCacheStore())
    {
      return Refuse(StoreFault::NoCacheStore);
    }
    DroppedChunks dropped;
    std::ranges::copy_if(_entry.names, std::back_inserter(dropped.names),
                         [this](const Crypto::Hash256& _name) { return m_index.FindItem(Encoding::ItemKind::Chunk, _name) != nullptr; });
    if (!dropped.names.empty())
    {
      m_judged.parts.emplace_back(std::move(dropped));
    }
    return {};
  }

  /// Only where the store itself begins or ends a copy, which is not a commit that anybody makes (StoreIndex::TakeRecord).
  [[nodiscard]] static Verdict Judge(const Encoding::CopyBegunEntry& /*_entry*/) noexcept
  {
    return Refuse(StoreFault::CopyOutOfPlace);
  }

  [[nodiscard]] static Verdict Judge(const Encoding::CopyWholeEntry& /*_entry*/) noexcept
  {
    return Refuse(StoreFault::CopyOutOfPlace);
  }

  /// Only a store that was written anew says it, of what it copied.
  [[nodiscard]] Verdict Judge(const Encoding::ChainSignaturesKeptEntry& _entry) noexcept
  {
    if (m_origin == CommitOrigin::Own)
    {
      return Refuse(StoreFault::Unreadable);
    }
    if (!std::ranges::all_of(_entry.subjects, [this](const Crypto::Hash256& _subject)
                             { return m_index.HoldsLink(_subject) && m_index.FindSignatures(_subject) != nullptr; }))
    {
      return Refuse(StoreFault::SubjectMissing);
    }
    m_judged.parts.emplace_back(KeptChainSignatures{.subjects = _entry.subjects});
    return {};
  }

  /// The mark comes with what is forgotten under it, and covers every intent among it. What the runtime's kept values
  /// are records of is the runtime's to know, so they are not held against it.
  [[nodiscard]] Verdict Judge(const Encoding::ForgetIntentsEntry& _entry) noexcept
  {
    ForgottenIntents forgotten{.forgottenThroughSeconds = _entry.forgottenThroughSeconds, .intents = {}, .values = {}};
    for (const Crypto::Hash256& name : _entry.intents)
    {
      const Encoding::ServedIntent* served = m_index.FindIntent(name);
      if (served == nullptr)
      {
        continue;
      }
      // An end within a second counts for the whole of it.
      const std::uint64_t whole = served->endsAtNanoseconds / NANOSECONDS_IN_A_SECOND;
      const std::uint64_t endSeconds = whole + (served->endsAtNanoseconds % NANOSECONDS_IN_A_SECOND == 0 ? 0 : 1);
      if (endSeconds > _entry.forgottenThroughSeconds)
      {
        return Refuse(StoreFault::IntentNotEnded);
      }
      forgotten.intents.push_back(name);
    }
    std::ranges::copy_if(_entry.values, std::back_inserter(forgotten.values), [this](const Crypto::Hash256& _name)
                         { return m_index.FindKeptValue(Encoding::KeepingService::Runtime, _name) != nullptr; });
    if (!forgotten.intents.empty() || !forgotten.values.empty() || forgotten.forgottenThroughSeconds > m_index.ForgottenThroughSeconds())
    {
      m_judged.parts.emplace_back(std::move(forgotten));
    }
    return {};
  }

  /// The store's own count of days never goes down, and a day more leaves no part of the day before behind.
  [[nodiscard]] Verdict Judge(const Encoding::DayCountEntry& _entry) noexcept
  {
    if (const auto& kept = m_index.DayCountKept(); kept && _entry.dayCount < kept->dayCount)
    {
      return Refuse(StoreFault::Unreadable);
    }
    m_judged.parts.emplace_back(_entry);
    return {};
  }

  /// Notes on versions (ADR-130). What this store read before stands as it was written, and what it is about may come
  /// after it: a store that was written anew has its notes before its changes. A note that is made now has to fit what
  /// is here, and the chunks that go with it are held against every version that stays, whoever asked for them to go.
  [[nodiscard]] Verdict Judge(const Encoding::VersionNotesEntry& _entry) noexcept
  {
    NotedVersions noted{.notes = _entry.notes, .chunks = {}, .identityTurn = _entry.identityTurn};
    if (m_origin == CommitOrigin::Own)
    {
      for (const Encoding::VersionNote& note : _entry.notes)
      {
        const Verdict verdict = JudgeNote(note);
        if (!verdict)
        {
          return verdict;
        }
      }
      const Verdict verdict = JudgeChunksGivenUp(_entry);
      if (!verdict)
      {
        return verdict;
      }
    }
    std::ranges::copy_if(_entry.chunks, std::back_inserter(noted.chunks),
                         [this](const Crypto::Hash256& _name) { return m_index.FindItem(Encoding::ItemKind::Chunk, _name) != nullptr; });
    m_judged.parts.emplace_back(std::move(noted));
    return {};
  }

  [[nodiscard]] std::expected<JudgedCommit, Refusal> Finish() noexcept
  {
    if (!m_toBeSigned.empty())
    {
      return Refuse(StoreFault::Unsigned);
    }
    return std::move(m_judged);
  }

private:
  [[nodiscard]] Verdict JudgePlace(const Crypto::Hash256& _device, const Encoding::ChainPlace& _place) const noexcept
  {
    if (m_origin == CommitOrigin::Settled)
    {
      return {};
    }
    const Encoding::ItemLink end = ChainEndOf(_device);
    if (_place.number == end.number + 1 && _place.previous == end.hash)
    {
      return {};
    }
    Refusal refusal{.fault = StoreFault::ChainMoved, .present = {}};
    refusal.present.chainEnd = end;
    return std::unexpected(std::move(refusal));
  }

  [[nodiscard]] Verdict JudgeWrite(const Crypto::Hash256& _name, const Encoding::Change& _change,
                                   const Encoding::WriteObject& _write) const noexcept
  {
    const Encoding::CreateObject* creation = CreationOf(_write.object);
    if (creation == nullptr)
    {
      return Refuse(StoreFault::ObjectMissing);
    }
    if (!std::ranges::all_of(_write.follows, [this, &_write](const Crypto::Hash256& _name) { return ObjectOf(_name) == _write.object; }))
    {
      return Refuse(StoreFault::FollowedMissing);
    }
    if (const auto writer = OnlyWriterOf(creation->mode); writer && m_origin == CommitOrigin::Own)
    {
      if (*writer != _change.signer.device)
      {
        const Verdict inherited = JudgeInheritedWrite(_name, _change, _write);
        return inherited ? JudgeManifest(_name, _change, _write, *creation) : inherited;
      }
      const std::set<Crypto::Hash256> heads = HeadsOf(_write.object);
      if (!std::ranges::equal(_write.follows, heads))
      {
        Refusal refusal{.fault = StoreFault::HeadsMoved, .present = {}};
        refusal.present.heads.assign(heads.begin(), heads.end());
        // An answer has room for as many as a change can follow.
        refusal.present.heads.resize(std::min(refusal.present.heads.size(), Encoding::FOLLOWED_CHANGES_MAX));
        return std::unexpected(std::move(refusal));
      }
    }
    return JudgeManifest(_name, _change, _write, *creation);
  }

  /// A write of this device's to an object that another device was to decide or write. Whether this device is its heir
  /// is the broker's to judge, from the key-event log, and the broker says where the order ends as it judges it (ADR-077).
  /// What is checked here is what a broker that lost its place could get wrong: that the write follows that one entry, and
  /// that no write of this device's follows it already, which would be a second order beside the first.
  [[nodiscard]] Verdict JudgeInheritedWrite(const Crypto::Hash256& _name, const Encoding::Change& _change,
                                            const Encoding::WriteObject& _write) const noexcept
  {
    const auto stated = m_inheritedHeads.find(_name);
    if (stated == m_inheritedHeads.end())
    {
      return Refuse(StoreFault::NotDecidedHere);
    }
    const Crypto::Hash256& head = stated->second;
    const auto moved = [this, &_write]()
    {
      const std::set<Crypto::Hash256> heads = HeadsOf(_write.object);
      Refusal refusal{.fault = StoreFault::HeadsMoved, .present = {}};
      refusal.present.heads.assign(heads.begin(), heads.end());
      refusal.present.heads.resize(std::min(refusal.present.heads.size(), Encoding::FOLLOWED_CHANGES_MAX));
      return Verdict(std::unexpected(std::move(refusal)));
    };
    if (_write.follows.size() != 1 || _write.follows.front() != head)
    {
      return moved();
    }
    const auto followsHead = [&](const Encoding::Change& _other)
    {
      const auto* write = std::get_if<Encoding::WriteObject>(&_other.body);
      return write != nullptr && write->object == _write.object && _other.signer.device == _change.signer.device &&
             std::ranges::find(write->follows, head) != write->follows.end();
    };
    if (const HeldObject* object = m_index.FindObject(_write.object))
    {
      for (const Crypto::Hash256& written : object->writes)
      {
        const HeldChange* held = m_index.FindChange(written);
        // Only this device's own are read, and those it has written itself.
        const auto other = held != nullptr && held->device == _change.signer.device
                             ? Encoding::ReadChange(held->bytes)
                             : std::expected<Encoding::Change, EncodingFault>(std::unexpected(EncodingFault::Truncated));
        if (other && followsHead(*other))
        {
          return moved();
        }
      }
    }
    for (const CommitPart& part : m_judged.parts)
    {
      const auto* change = std::get_if<NewChange>(&part);
      if (change != nullptr && followsHead(change->change))
      {
        return moved();
      }
    }
    return {};
  }

  /// Whether this store knows its device, and the key event that added it says that it is a home device.
  [[nodiscard]] bool IsOfAHomeDevice() noexcept
  {
    if (!m_isOfAHomeDevice)
    {
      m_isOfAHomeDevice = m_self && m_index.RoleOf(*m_self) == Encoding::DeviceRole::Home;
    }
    return *m_isOfAHomeDevice;
  }

  /// Whether this device, which decides the object, knows that this version of it did not stand for the period. Worked
  /// out once for each object of a commit.
  [[nodiscard]] bool DidNotStandLongHere(const Crypto::Hash256& _name, const HeldObject& _object, const Crypto::Hash256& _version) noexcept
  {
    const auto [found, isNew] = m_notLongHere.try_emplace(_name);
    if (isNew && m_self)
    {
      const std::vector<Sync::Stood> stood = StoodOnDecider(m_index, _object, *m_self, m_periodDays);
      for (std::size_t place = 0; place != stood.size(); ++place)
      {
        if (stood[place] == Sync::Stood::NotLong)
        {
          found->second.insert(_object.writes[place]);
        }
      }
    }
    return found->second.contains(_version);
  }

  /// A note that this device makes now.
  [[nodiscard]] Verdict JudgeNote(const Encoding::VersionNote& _note) noexcept
  {
    const HeldChange* change = m_index.FindChange(_note.version);
    // The one note that may stand before its change: the change is taken without content because the note says so.
    // Only sync writes one, in the record that takes the change (SyncRound::CommitHeldBack). Nothing here holds it to
    // that, and one for a name that never comes would stay, at VERSION_NOTES_BYTES.
    if (change == nullptr && _note.kind == Encoding::VersionNoteKind::WithoutContent)
    {
      return {};
    }
    const HeldObject* object = change == nullptr || !change->manifest ? nullptr : m_index.FindObject(change->object);
    if (object == nullptr || !object->creation.isEachVersionWhole)
    {
      return Refuse(StoreFault::NoOldVersions);
    }
    const bool hasDay = _note.kind == Encoding::VersionNoteKind::BecameHead || _note.kind == Encoding::VersionNoteKind::CountBegan ||
                        _note.kind == Encoding::VersionNoteKind::WrittenHere;
    if (hasDay && (!m_index.DayCountKept() || m_index.DayCountKept()->dayCount != _note.day))
    {
      return Refuse(StoreFault::NoteOutOfPlace);
    }
    // Only of a write that this device signed is it said that it was written here.
    if (_note.kind == Encoding::VersionNoteKind::WrittenHere)
    {
      return m_self && change->device == *m_self && !m_index.IsCacheStore() ? Verdict{} : Refuse(StoreFault::NoteOutOfPlace);
    }
    // Only the device that the creation names as the decider says that a version did not stand long, of a version
    // that is no head. To itself it says so only of what it would say so of to another device.
    if (_note.kind == Encoding::VersionNoteKind::NotLongByWord)
    {
      const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&object->creation.mode);
      const bool isInPlace = decided != nullptr && _note.device == decided->device && !object->heads.contains(_note.version) &&
                             !m_index.IsCacheStore() &&
                             (m_self != _note.device || DidNotStandLongHere(change->object, *object, _note.version));
      return isInPlace ? Verdict{} : Refuse(StoreFault::NoteOutOfPlace);
    }
    // That the content has come is said of a version that was without it, once every chunk it names is here.
    if (_note.kind == Encoding::VersionNoteKind::ContentIsHere)
    {
      const HeldVersionNotes* noted = m_index.FindVersionNotes(_note.version);
      return noted != nullptr && noted->content != VersionContent::Here && IsWholeHere(_note.version) ? Verdict{}
                                                                                                      : Refuse(StoreFault::NoteOutOfPlace);
    }
    // The head never goes, nor anything beside a second head or below a head that is not whole, nor what was never
    // counted or is kept for having stood long, nor before its count has run for the period: whoever asks holds the
    // days too, and what goes can't come back (ADR-130).
    // A version without content may be a head: one that was given up and is the value again, which is asked for anew.
    if (_note.kind == Encoding::VersionNoteKind::GivenUp)
    {
      const HeldVersionNotes* noted = m_index.FindVersionNotes(_note.version);
      const std::optional<Encoding::DayCountEntry>& kept = m_index.DayCountKept();
      const bool hasCountRun = noted != nullptr && noted->countBeganDay && kept && kept->dayCount >= *noted->countBeganDay &&
                               kept->dayCount - *noted->countBeganDay >= m_periodDays;
      // On every device, the one that decides the object too, the decider has said that the version did not stand long
      // there. And only a home device lets anything go: this store knows its device, and the event that added it says so.
      const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&object->creation.mode);
      const bool hasDeciderLetGo = decided != nullptr && noted != nullptr && noted->notLongBy && *noted->notLongBy == decided->device;
      const bool mayGo = !m_index.IsCacheStore() && object->heads.size() == 1 && !object->heads.contains(_note.version) &&
                         IsWholeHere(*object->heads.begin()) && hasCountRun && !noted->hasStoodLong && noted->stoodLongBy.empty() &&
                         hasDeciderLetGo && IsOfAHomeDevice();
      if (!mayGo)
      {
        return Refuse(StoreFault::NoteOutOfPlace);
      }
    }
    return {};
  }

  /// Whether a write is here with every chunk its manifest names.
  [[nodiscard]] bool IsWholeHere(const Crypto::Hash256& _version) const noexcept
  {
    const HeldChange* change = m_index.FindChange(_version);
    const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : m_index.FindManifest(*change->manifest);
    return manifest != nullptr && std::ranges::all_of(manifest->chunks, [this](const Crypto::Hash256& _chunk)
                                                      { return m_index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
  }

  /// The chunks that go with versions given up now: each is here, is one that those versions name, was not stored again
  /// in this life of the process, and is named by no manifest in the store but those of versions that are given up.
  [[nodiscard]] Verdict JudgeChunksGivenUp(const Encoding::VersionNotesEntry& _entry) const noexcept
  {
    if (_entry.chunks.empty())
    {
      return {};
    }
    std::set<Crypto::Hash256> manifestsGivenUp;
    std::set<Crypto::Hash256> mayGo;
    const auto manifestOf = [this](const Crypto::Hash256& _version) -> std::optional<Crypto::Hash256>
    {
      const HeldChange* change = m_index.FindChange(_version);
      return change == nullptr ? std::nullopt : change->manifest;
    };
    for (const auto& [version, noted] : m_index.VersionNotes())
    {
      if (const auto manifest = manifestOf(version); manifest && noted.content == VersionContent::GivenUp)
      {
        manifestsGivenUp.insert(*manifest);
      }
    }
    for (const Encoding::VersionNote& note : _entry.notes)
    {
      const auto name = note.kind == Encoding::VersionNoteKind::GivenUp ? manifestOf(note.version) : std::nullopt;
      if (!name)
      {
        continue;
      }
      if (const HeldManifest* manifest = m_index.FindManifest(*name))
      {
        manifestsGivenUp.insert(*name);
        mayGo.insert(manifest->chunks.begin(), manifest->chunks.end());
      }
    }
    for (const Crypto::Hash256& chunk : _entry.chunks)
    {
      const HeldItem* item = m_index.FindItem(Encoding::ItemKind::Chunk, chunk);
      if (item == nullptr || item->wantedMark == WANTED_FOR_LIFE || !mayGo.contains(chunk))
      {
        return Refuse(StoreFault::ChunkNamed);
      }
    }
    for (const auto& [name, manifest] : m_index.Manifests())
    {
      const bool isKept = !manifestsGivenUp.contains(name);
      if (isKept && std::ranges::any_of(_entry.chunks, [&manifest](const Crypto::Hash256& _chunk)
                                        { return std::ranges::binary_search(manifest.chunks, _chunk); }))
      {
        return Refuse(StoreFault::ChunkNamed);
      }
    }
    return {};
  }

  /// Whether a note says that a version's chunks need not be here: one in the index, or one judged before in this commit.
  [[nodiscard]] bool IsNotedWithoutContent(const Crypto::Hash256& _version) const noexcept
  {
    const HeldVersionNotes* held = m_index.FindVersionNotes(_version);
    if (held != nullptr && held->content != VersionContent::Here)
    {
      return true;
    }
    const auto says = [&_version](const Encoding::VersionNote& _note)
    {
      return _note.version == _version &&
             (_note.kind == Encoding::VersionNoteKind::WithoutContent || _note.kind == Encoding::VersionNoteKind::GivenUp);
    };
    return std::ranges::any_of(m_judged.parts,
                               [&says](const CommitPart& _part)
                               {
                                 const auto* noted = std::get_if<NotedVersions>(&_part);
                                 return noted != nullptr && std::ranges::any_of(noted->notes, says);
                               });
  }

  [[nodiscard]] Verdict JudgeManifest(const Crypto::Hash256& _name, const Encoding::Change& _change, const Encoding::WriteObject& _write,
                                      const Encoding::CreateObject& _creation) const noexcept
  {
    // One that is here already is not read again: the index knows what it names.
    std::optional<HeldManifest> given;
    const HeldManifest* manifest = m_index.FindManifest(_write.manifest);
    if (const auto bytes = m_manifests.find(_write.manifest); bytes != m_manifests.end())
    {
      const auto read = Encoding::ReadManifest(bytes->second);
      if (!read)
      {
        return RefuseRecord(read.error());
      }
      manifest = &given.emplace(ManifestAsHeld(*read));
    }
    if (manifest == nullptr)
    {
      return Refuse(StoreFault::ManifestMissing);
    }
    if (manifest->object != _write.object || manifest->device != _change.signer.device || manifest->number != _change.place.number ||
        manifest->objectType != _creation.objectType)
    {
      return Refuse(StoreFault::ManifestDiffers);
    }
    // A cache device takes the versions of others without their chunks. What it writes itself is whole: nobody else has it.
    // So does any device, of an object whose old versions go, for a version it noted as one without content (ADR-130).
    const bool mayLack =
      m_origin == CommitOrigin::Settled && (m_index.IsCacheStore() || (_creation.isEachVersionWhole && IsNotedWithoutContent(_name)));
    const bool isWhole = mayLack || std::ranges::all_of(manifest->chunks, [this](const Crypto::Hash256& _chunk)
                                                        { return m_index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
    if (!isWhole)
    {
      return Refuse(StoreFault::ChunkMissing);
    }
    // A version is here only with the record of every epoch it names, so that whoever is sent the version can be sent the
    // way to its key, and an epoch of another object opens nothing of this one (ADR-072).
    const bool hasEpochs = std::ranges::all_of(manifest->epochs,
                                               [this, &_write](const Crypto::Hash256& _epoch)
                                               {
                                                 const Crypto::Hash256* object = m_index.FindEpochObject(_epoch);
                                                 return object != nullptr && *object == _write.object;
                                               });
    return hasEpochs ? Verdict{} : Refuse(StoreFault::EpochMissing);
  }

  // ── What is here once the parts judged so far are taken ──

  [[nodiscard]] const NewChange* FindNew(const Crypto::Hash256& _change) const noexcept
  {
    for (const CommitPart& part : m_judged.parts)
    {
      const auto* change = std::get_if<NewChange>(&part);
      if (change != nullptr && change->name == _change)
      {
        return change;
      }
    }
    return nullptr;
  }

  [[nodiscard]] const Encoding::CreateObject* CreationOf(const Crypto::Hash256& _object) const noexcept
  {
    if (const HeldObject* held = m_index.FindObject(_object))
    {
      return &held->creation;
    }
    const NewChange* change = FindNew(_object);
    return change == nullptr ? nullptr : std::get_if<Encoding::CreateObject>(&change->change.body);
  }

  /// The object a change is of: a creation is of the one it creates, which is named by it.
  [[nodiscard]] std::optional<Crypto::Hash256> ObjectOf(const Crypto::Hash256& _change) const noexcept
  {
    if (const HeldChange* held = m_index.FindChange(_change))
    {
      return held->object;
    }
    const NewChange* change = FindNew(_change);
    if (change == nullptr)
    {
      return std::nullopt;
    }
    const auto* write = std::get_if<Encoding::WriteObject>(&change->change.body);
    return write == nullptr ? _change : write->object;
  }

  [[nodiscard]] std::set<Crypto::Hash256> HeadsOf(const Crypto::Hash256& _object) const noexcept
  {
    std::set<Crypto::Hash256> heads;
    if (const HeldObject* held = m_index.FindObject(_object))
    {
      heads = held->heads;
    }
    for (const CommitPart& part : m_judged.parts)
    {
      const auto* change = std::get_if<NewChange>(&part);
      if (change == nullptr || ObjectOf(change->name) != _object)
      {
        continue;
      }
      if (const auto* write = std::get_if<Encoding::WriteObject>(&change->change.body))
      {
        const Encoding::CreateObject* creation = CreationOf(_object);
        if (creation != nullptr && !m_index.CountsForTheOrder(*creation, change->change.signer.device, change->change.place.number))
        {
          continue;
        }
        for (const Crypto::Hash256& followed : write->follows)
        {
          heads.erase(followed);
        }
      }
      heads.insert(change->name);
    }
    return heads;
  }

  /// The entry a part puts on a chain, if it does.
  [[nodiscard]] static std::optional<Encoding::ChainLinkEntry> LinkIn(const CommitPart& _part) noexcept
  {
    if (const auto* change = std::get_if<NewChange>(&_part))
    {
      const Encoding::ChainPlace& place = change->change.place;
      return Encoding::ChainLinkEntry{
        .device = change->change.signer.device,
        .link = {.number = place.number, .kind = Encoding::LinkKind::Change, .item = change->name, .previous = place.previous}};
    }
    if (const auto* event = std::get_if<NewKeyEvent>(&_part))
    {
      return event->link;
    }
    const auto* link = std::get_if<Encoding::ChainLinkEntry>(&_part);
    return link == nullptr ? std::nullopt : std::optional(*link);
  }

  /// Only of the device that commits, whose every new entry follows the one before it.
  [[nodiscard]] Encoding::ItemLink ChainEndOf(const Crypto::Hash256& _device) const noexcept
  {
    const HeldChain* held = m_index.FindChain(_device);
    Encoding::ItemLink end = held == nullptr ? Encoding::ItemLink{} : held->end;
    for (const CommitPart& part : m_judged.parts)
    {
      if (const auto link = LinkIn(part); link && link->device == _device)
      {
        end = {.number = link->link.number, .hash = LinkOf(_device, link->link)};
      }
    }
    return end;
  }

  [[nodiscard]] bool HoldsRecord(const Crypto::Hash256& _name) const noexcept
  {
    return m_index.HoldsRecord(_name) || std::ranges::any_of(m_judged.parts,
                                                             [&_name](const CommitPart& _part)
                                                             {
                                                               const auto* event = std::get_if<NewKeyEvent>(&_part);
                                                               const auto* credential = std::get_if<HeldCredential>(&_part);
                                                               return (event != nullptr && event->event.name == _name) ||
                                                                      (credential != nullptr && credential->name == _name);
                                                             });
  }

  /// What has a place on a chain is signed by its link, and what has none by its name.
  [[nodiscard]] bool IsSubjectHere(const Crypto::Hash256& _subject) const noexcept
  {
    return m_index.HoldsLink(_subject) || HoldsRecord(_subject) ||
           std::ranges::any_of(m_judged.parts,
                               [&_subject](const CommitPart& _part)
                               {
                                 const auto link = LinkIn(_part);
                                 return link && LinkOf(link->device, link->link) == _subject;
                               });
  }

  [[nodiscard]] bool IsEntryHeld(const Encoding::ChainLinkEntry& _entry) const noexcept
  {
    const HeldChain* chain = m_index.FindChain(_entry.device);
    if (chain == nullptr)
    {
      return false;
    }
    const auto found = chain->entries.find(_entry.link.number);
    return found != chain->entries.end() && std::ranges::contains(found->second, _entry.link);
  }

  const StoreIndex& m_index;
  const ManifestsByName& m_manifests;
  const InheritedHeads& m_inheritedHeads;
  CommitOrigin m_origin;
  std::uint64_t m_periodDays;
  std::optional<Crypto::Hash256> m_self;
  std::optional<bool> m_isOfAHomeDevice;                              // once it was asked for
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> m_notLongHere; // by object, as DidNotStandLongHere worked it out
  JudgedCommit m_judged;
  /// Key events and credentials that no signature in the commit was over yet.
  std::vector<Crypto::Hash256> m_toBeSigned;
};

} // namespace

bool IsDrop(const Encoding::StoreCommit& _commit) noexcept
{
  return _commit.entries.size() == 1 && (std::holds_alternative<Encoding::DropKeyEventsEntry>(_commit.entries.front()) ||
                                         std::holds_alternative<Encoding::DropChunksEntry>(_commit.entries.front()) ||
                                         std::holds_alternative<Encoding::ForgetIntentsEntry>(_commit.entries.front()) ||
                                         std::holds_alternative<Encoding::DayCountEntry>(_commit.entries.front()) ||
                                         std::holds_alternative<Encoding::VersionNotesEntry>(_commit.entries.front()));
}

std::expected<JudgedCommit, Refusal> JudgeCommit(const StoreIndex& _index, const Encoding::StoreCommit& _commit, CommitOrigin _origin,
                                                 const ManifestsByName& _manifests, const InheritedHeads& _inheritedHeads,
                                                 std::uint64_t _periodDays, const std::optional<Crypto::Hash256>& _self) noexcept
{
  CommitJudge judge(_index, _origin, _manifests, _inheritedHeads, _periodDays, _self);
  for (const Encoding::StoreEntry& entry : _commit.entries)
  {
    Verdict verdict = WithChoice(entry, [&judge](const auto& _entry) { return judge.Judge(_entry); });
    if (!verdict)
    {
      return std::unexpected(std::move(verdict.error()));
    }
  }
  return judge.Finish();
}

} // namespace Neuron::ObjectStoreCore
