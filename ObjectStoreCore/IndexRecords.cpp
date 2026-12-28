// ObjectStoreCore/IndexRecords.cpp
#include "pch.h"
#include "ObjectStoreCore/IndexRecords.h"

#include <utility>

namespace Neuron::ObjectStoreCore
{
namespace
{

/// What an entry takes in a record beside its bytes, at most.
constexpr std::size_t ENTRY_BYTES = 128;

} // namespace

IndexRecords::IndexRecords(const StoreIndex& _index) noexcept
  : m_index(_index)
{
}

bool IndexRecords::Takes(std::size_t _entryCount, std::size_t _bytes) const noexcept
{
  return m_commit.entries.empty() ||
         (m_commit.entries.size() + _entryCount <= Encoding::STORE_ENTRIES_MAX && m_commitBytes + _bytes <= INDEX_COMMIT_BYTES);
}

template <class Entry> void IndexRecords::Add(Entry _entry, std::size_t _bytes) noexcept
{
  m_commit.entries.emplace_back(std::move(_entry));
  m_commitBytes += _bytes + ENTRY_BYTES;
}

std::expected<std::optional<std::vector<std::uint8_t>>, StoreFault> IndexRecords::Next() noexcept
{
  // A commit is of one section. That costs a record here and there, and keeps each section's rule in one place.
  while (m_section != Section::Done && m_commit.entries.empty())
  {
    std::expected<bool, StoreFault> isDone = false;
    switch (m_section)
    {
    case Section::Links:
      isDone = FillLinks();
      break;
    case Section::Credentials:
      isDone = FillCredentials();
      break;
    case Section::KeyEvents:
      isDone = FillKeyEvents();
      break;
    case Section::VersionNotes:
      isDone = FillVersionNotes();
      break;
    case Section::Objects:
      isDone = FillObjects();
      break;
    case Section::OtherChanges:
      isDone = FillOtherChanges();
      break;
    case Section::Signatures:
      isDone = FillSignatures();
      break;
    case Section::KeptSignatures:
      isDone = FillKeptSignatures();
      break;
    case Section::Intents:
      isDone = FillIntents();
      break;
    case Section::BrokerValues:
      isDone = FillValues(Encoding::KeepingService::Broker);
      break;
    case Section::RuntimeValues:
      isDone = FillValues(Encoding::KeepingService::Runtime);
      break;
    case Section::Forgotten:
      isDone = FillForgotten();
      break;
    case Section::DayCount:
      isDone = FillDayCount();
      break;
    case Section::Done:
      break;
    }
    if (!isDone)
    {
      m_section = Section::Done;
      m_commit.entries.clear();
      return std::unexpected(isDone.error());
    }
    if (*isDone)
    {
      m_section = static_cast<Section>(static_cast<std::uint8_t>(m_section) + 1);
      m_after.reset();
      m_linkNumber = 0;
      m_place = 0;
    }
  }
  if (m_commit.entries.empty())
  {
    return std::optional<std::vector<std::uint8_t>>{};
  }
  auto record = Encoding::WriteStoreRecord(m_commit);
  m_commit.entries.clear();
  m_commitBytes = 0;
  if (!record)
  {
    m_section = Section::Done;
    return std::unexpected(StoreFault::TooLarge);
  }
  return std::optional(std::move(*record));
}

bool IndexRecords::FillLinks() noexcept
{
  const auto& chains = m_index.Chains();
  // m_after is the last chain that is done, m_linkNumber the last number done in the one after it, and m_place the
  // entries done of the number after that.
  for (auto chain = m_after ? chains.upper_bound(*m_after) : chains.begin(); chain != chains.end(); ++chain)
  {
    const auto& entries = chain->second.entries;
    for (auto number = entries.upper_bound(m_linkNumber); number != entries.end(); ++number)
    {
      for (; m_place != number->second.size(); ++m_place)
      {
        if (!Takes(1, 0))
        {
          return false;
        }
        Add(Encoding::ChainLinkEntry{.device = chain->first, .link = number->second[m_place]}, 0);
      }
      m_place = 0;
      m_linkNumber = number->first;
    }
    m_linkNumber = 0;
    m_after = chain->first;
  }
  return true;
}

std::expected<bool, StoreFault> IndexRecords::FillCredentials() noexcept
{
  const std::vector<HeldCredential>& credentials = m_index.CredentialsHeld();
  for (; m_place != credentials.size(); ++m_place)
  {
    const HeldCredential& credential = credentials[m_place];
    const std::vector<std::uint8_t>* signatures = m_index.FindSignatures(credential.name);
    if (signatures == nullptr)
    {
      return std::unexpected(StoreFault::Unsigned);
    }
    if (!Takes(2, credential.bytes.size() + signatures->size()))
    {
      return false;
    }
    Add(Encoding::CredentialEntry{.kind = credential.kind, .credential = credential.bytes}, credential.bytes.size());
    Add(Encoding::SignatureEntry{.signatures = *signatures}, signatures->size());
  }
  return true;
}

std::expected<bool, StoreFault> IndexRecords::FillKeyEvents() noexcept
{
  const std::vector<HeldKeyEvent>& events = m_index.KeyEvents();
  for (; m_place != events.size(); ++m_place)
  {
    const HeldKeyEvent& event = events[m_place];
    const std::vector<std::uint8_t>* signatures = m_index.FindSignatures(event.subject);
    if (signatures == nullptr)
    {
      return std::unexpected(StoreFault::Unsigned);
    }
    if (!Takes(2, event.bytes.size() + signatures->size()))
    {
      return false;
    }
    Add(Encoding::KeyEventEntry{.event = event.bytes}, event.bytes.size());
    Add(Encoding::SignatureEntry{.signatures = *signatures}, signatures->size());
  }
  return true;
}

bool IndexRecords::FillVersionNotes() noexcept
{
  // The entry goes alone, so each call makes one. The turn of the identity goes with the first, before any count.
  const auto& versions = m_index.VersionNotes();
  Encoding::VersionNotesEntry entry;
  if (m_place == 0)
  {
    m_place = 1;
    entry.identityTurn = m_index.IdentityTurn();
  }
  for (auto version = m_after ? versions.upper_bound(*m_after) : versions.begin(); version != versions.end(); ++version)
  {
    // In the order of the kinds, which is the order an entry has them in.
    const HeldVersionNotes& held = version->second;
    std::vector<Encoding::VersionNote> notes;
    const auto note = [&notes, &version](Encoding::VersionNoteKind _kind, std::uint64_t _day, std::optional<Crypto::Hash256> _device)
    { notes.push_back({.version = version->first, .kind = _kind, .day = _day, .device = _device}); };
    if (held.headSinceDay)
    {
      note(Encoding::VersionNoteKind::BecameHead, *held.headSinceDay, std::nullopt);
    }
    if (held.countBeganDay)
    {
      note(Encoding::VersionNoteKind::CountBegan, *held.countBeganDay, std::nullopt);
    }
    if (held.hasStoodLong)
    {
      note(Encoding::VersionNoteKind::StoodLong, 0, std::nullopt);
    }
    for (const Crypto::Hash256& device : held.stoodLongBy)
    {
      note(Encoding::VersionNoteKind::StoodLongByWord, 0, device);
    }
    if (held.content != VersionContent::Here)
    {
      const bool isGivenUp = held.content == VersionContent::GivenUp;
      note(isGivenUp ? Encoding::VersionNoteKind::GivenUp : Encoding::VersionNoteKind::WithoutContent, 0, std::nullopt);
    }
    if (held.notLongBy)
    {
      note(Encoding::VersionNoteKind::NotLongByWord, 0, held.notLongBy);
    }
    if (held.writtenDay)
    {
      note(Encoding::VersionNoteKind::WrittenHere, held.writtenDay.value_or(0), std::nullopt);
    }
    if (!entry.notes.empty() && entry.notes.size() + notes.size() > Encoding::VERSION_NOTES_MAX)
    {
      break;
    }
    entry.notes.insert(entry.notes.end(), notes.begin(), notes.end());
    m_after = version->first;
  }
  if (entry.notes.empty() && !entry.identityTurn)
  {
    return true;
  }
  Add(std::move(entry), 0);
  return false;
}

bool IndexRecords::FillObjects() noexcept
{
  const auto& objects = m_index.Objects();
  for (auto object = m_after ? objects.upper_bound(*m_after) : objects.begin(); object != objects.end(); ++object)
  {
    // m_place 0 is the creation, and each one after it a write.
    for (; m_place != object->second.writes.size() + 1; ++m_place)
    {
      const HeldChange* change = m_index.FindChange(m_place == 0 ? object->first : object->second.writes[m_place - 1]);
      if (change == nullptr)
      {
        continue; // a change is held for as long as its object names it
      }
      if (!Takes(1, change->bytes.size()))
      {
        return false;
      }
      Add(Encoding::ChangeEntry{.change = change->bytes}, change->bytes.size());
    }
    m_place = 0;
    m_after = object->first;
  }
  return true;
}

bool IndexRecords::FillOtherChanges() noexcept
{
  const auto& changes = m_index.Changes();
  for (auto change = m_after ? changes.upper_bound(*m_after) : changes.begin(); change != changes.end(); ++change)
  {
    // A creation is named as its object is, and a write names a manifest. Both went with their objects.
    if (!change->second.manifest && m_index.FindObject(change->first) == nullptr)
    {
      if (!Takes(1, change->second.bytes.size()))
      {
        return false;
      }
      Add(Encoding::ChangeEntry{.change = change->second.bytes}, change->second.bytes.size());
    }
    m_after = change->first;
  }
  return true;
}

bool IndexRecords::FillSignatures() noexcept
{
  if (!m_isEventLinksMade)
  {
    m_isEventLinksMade = true;
    for (const HeldKeyEvent& event : m_index.KeyEvents())
    {
      if (event.subject != event.name)
      {
        m_eventLinks.insert(event.subject);
      }
    }
  }
  const auto& signatures = m_index.Signatures();
  for (auto held = m_after ? signatures.upper_bound(*m_after) : signatures.begin(); held != signatures.end(); ++held)
  {
    // Those of a credential or a key event went with it.
    if (!m_index.HoldsRecord(held->first) && !m_eventLinks.contains(held->first))
    {
      if (!Takes(1, held->second.size()))
      {
        return false;
      }
      Add(Encoding::SignatureEntry{.signatures = held->second}, held->second.size());
    }
    m_after = held->first;
  }
  return true;
}

bool IndexRecords::FillKeptSignatures() noexcept
{
  // The entry goes alone, so each call makes one.
  const auto& kept = m_index.SignaturesKeptForChains();
  Encoding::ChainSignaturesKeptEntry entry;
  auto subject = m_after ? kept.upper_bound(*m_after) : kept.begin();
  for (; subject != kept.end() && entry.subjects.size() != Encoding::KEPT_SIGNATURES_MAX; ++subject)
  {
    entry.subjects.push_back(*subject);
  }
  if (entry.subjects.empty())
  {
    return true;
  }
  m_after = entry.subjects.back();
  Add(Encoding::ChainSignaturesKeptEntry{entry}, 0);
  return false;
}

bool IndexRecords::FillIntents() noexcept
{
  const auto& intents = m_index.Intents();
  for (auto intent = m_after ? intents.upper_bound(*m_after) : intents.begin(); intent != intents.end(); ++intent)
  {
    if (!Takes(1, intent->second.reply.size()))
    {
      return false;
    }
    Add(Encoding::ServedIntentEntry{.served = intent->second}, intent->second.reply.size());
    m_after = intent->first;
  }
  return true;
}

bool IndexRecords::FillValues(Encoding::KeepingService _service) noexcept
{
  const auto& values = m_index.KeptValues(_service);
  for (auto value = m_after ? values.upper_bound(*m_after) : values.begin(); value != values.end(); ++value)
  {
    if (!Takes(1, value->second.size()))
    {
      return false;
    }
    Add(Encoding::KeptValueEntry{.service = _service, .name = value->first, .value = value->second}, value->second.size());
    m_after = value->first;
  }
  return true;
}

bool IndexRecords::FillForgotten() noexcept
{
  // The entry goes alone.
  if (m_index.ForgottenThroughSeconds() == 0 || m_place != 0)
  {
    return true;
  }
  m_place = 1;
  Add(Encoding::ForgetIntentsEntry{.forgottenThroughSeconds = m_index.ForgottenThroughSeconds(), .intents = {}, .values = {}}, 0);
  return false;
}

bool IndexRecords::FillDayCount() noexcept
{
  // The entry goes alone.
  if (!m_index.DayCountKept() || m_place != 0)
  {
    return true;
  }
  m_place = 1;
  Add(*m_index.DayCountKept(), 0);
  return false;
}

} // namespace Neuron::ObjectStoreCore
