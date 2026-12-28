// BrokerCore/Restoring.cpp
#include "pch.h"
#include "BrokerCore/Restoring.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/SigningChain.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <expected>
#include <iterator>
#include <limits>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

/// Hands the variant's value to `_fn`, whatever its kind is. std::visit may throw, and nothing here does.
template <class Variant, class Fn, std::size_t... Kinds>
void ForKind(Variant& _variant, Fn&& _fn, std::index_sequence<Kinds...> /*_kinds*/) noexcept
{
  const auto apply = [&_fn](auto* _kind)
  {
    if (_kind != nullptr)
    {
      _fn(*_kind);
    }
  };
  (apply(std::get_if<Kinds>(&_variant)), ...);
}

using Encoding::BackupVerdict;
using Encoding::NodeItemKind;
using Encoding::OwnerAnswer;
using PCode::Outcome;
using Read = NodeReader::Read;

constexpr std::uint32_t STORE_ANSWER_BYTES_MAX = 4096;
constexpr std::uint64_t STORE_ANSWER_NANOSECONDS = std::uint64_t{30} * NANOSECONDS_PER_SECOND;

[[nodiscard]] OwnerAnswer Refused(std::uint32_t _detail) noexcept
{
  return {.outcome = Outcome::Rejected, .detail = _detail, .body = {}};
}

[[nodiscard]] OwnerAnswer Done(const Encoding::BackupResult& _result) noexcept
{
  auto body = Encoding::WriteBackupResult(_result);
  if (!body)
  {
    return Refused(static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)};
}

void Say(Restoring::OnCarried& _onCarried, const Sync::SyncAnswer& _answer) noexcept
{
  auto bytes = Sync::WriteSyncAnswer(_answer);
  if (!bytes)
  {
    _onCarried(Outcome::Rejected, {});
    return;
  }
  _onCarried(Outcome::Done, std::move(*bytes));
}

/// A backup record of one kind, or nothing.
template <class Record> [[nodiscard]] std::optional<Record> RecordOf(std::span<const std::uint8_t> _bytes) noexcept
{
  auto record = Encoding::ReadBackupRecord(_bytes);
  auto* found = record ? std::get_if<Record>(&*record) : nullptr;
  return found == nullptr ? std::nullopt : std::optional<Record>(std::move(*found));
}

[[nodiscard]] Sync::RecordKind KindOf(Encoding::CredentialKind _kind) noexcept
{
  switch (_kind)
  {
  case Encoding::CredentialKind::Token:
    return Sync::RecordKind::Token;
  case Encoding::CredentialKind::HostingDecision:
    return Sync::RecordKind::HostingDecision;
  case Encoding::CredentialKind::Approval:
    return Sync::RecordKind::Approval;
  case Encoding::CredentialKind::Withdrawal:
    return Sync::RecordKind::Withdrawal;
  case Encoding::CredentialKind::TaskRegions:
    return Sync::RecordKind::TaskRegions;
  case Encoding::CredentialKind::AgentDelegation:
    return Sync::RecordKind::AgentDelegation;
  case Encoding::CredentialKind::WorkingKeyCertificate:
    break;
  }
  return Sync::RecordKind::WorkingKeyCertificate;
}

[[nodiscard]] NodeItemKind KindOf(Sync::NeededKind _kind) noexcept
{
  switch (_kind)
  {
  case Sync::NeededKind::Chunk:
    return NodeItemKind::Chunk;
  case Sync::NeededKind::Component:
    return NodeItemKind::Component;
  case Sync::NeededKind::Epoch:
    return NodeItemKind::EpochRecord;
  case Sync::NeededKind::Manifest:
    break;
  }
  return NodeItemKind::Manifest;
}

/// The places a statement names, highest first.
[[nodiscard]] std::vector<Encoding::ItemLink> PlacesOf(const Sync::ChainStatement* _statement) noexcept
{
  std::vector<Encoding::ItemLink> places;
  if (_statement == nullptr)
  {
    return places;
  }
  if (_statement->from.number != 0)
  {
    places.push_back(_statement->from);
  }
  for (const auto* stated : {&_statement->line, &_statement->tips})
  {
    for (const Sync::StatedPlace& place : *stated)
    {
      places.push_back({.number = place.number, .hash = place.link});
    }
  }
  std::ranges::sort(places, std::greater{}, &Encoding::ItemLink::number);
  return places;
}

[[nodiscard]] const Sync::ChainStatement* StatementOf(const Sync::CompareChains& _asked, const Crypto::Hash256& _device) noexcept
{
  const auto found = std::ranges::find(_asked.chains, _device, &Sync::ChainStatement::device);
  return found == _asked.chains.end() ? nullptr : &*found;
}

/// The device that a suspension says signed it. Nothing for any other key event.
[[nodiscard]] std::optional<Crypto::Hash256> SignerOf(const Encoding::SignedRecord& _event) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event.record);
  const auto* suspension = event ? std::get_if<Encoding::SuspendDevice>(&event->body) : nullptr;
  return suspension != nullptr ? std::optional(suspension->signer.device) : std::nullopt;
}

[[nodiscard]] bool IsFetched(const Sync::RecordsFetched& _fetched, const Crypto::Hash256& _event) noexcept
{
  return std::ranges::any_of(_fetched.records, [&_event](const Sync::FetchedRecord& _record)
                             { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _record.record) == _event; });
}

/// The names of a list from a place on, as a store answers them (Sync/SyncMessage.h, ListRecords).
template <class Names, class NameOf>
[[nodiscard]] Sync::RecordsListed Listed(const Names& _names, const Sync::ListRecords& _asked, NameOf&& _nameOf) noexcept
{
  std::uint64_t start = _asked.start;
  const bool isSamePlace = start == 0 || (start <= _names.size() && _asked.before && _nameOf(_names[start - 1]) == *_asked.before);
  if (!isSamePlace)
  {
    start = 0;
  }
  Sync::RecordsListed listed{.start = start, .names = {}, .isLast = false};
  std::size_t index = static_cast<std::size_t>(start);
  for (; index < _names.size() && listed.names.size() < Sync::LISTED_NAMES_MAX; ++index)
  {
    listed.names.push_back(_nameOf(_names[index]));
  }
  listed.isLast = index == _names.size();
  return listed;
}

} // namespace

struct Restoring::Comparing
{
  Crypto::Hash256 device{};
  std::uint64_t loadNumber = 0;
  Sync::CompareChains asked;
  std::size_t chain = 0;
  std::size_t getCount = 0;
  std::size_t bytes = 0;
  Sync::ChainsCompared compared{.stretches = {}, .isLast = true};
  OnCarried onCarried;
};

Restoring::Restoring(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void Restoring::Start(std::optional<Encoding::RecoveryNote>&& _note) noexcept
{
  m_note = std::move(_note);
  m_parts.identity.isReadOnly = IsReading();
  if (!m_note || !m_note->isReadOnly)
  {
    return;
  }
  m_readers.push_back(std::make_unique<NodeReader>(m_parts.port, m_parts.sessions, m_note->backup));
  if (m_note->checkpoint)
  {
    m_readers.push_back(std::make_unique<NodeReader>(m_parts.port, m_parts.sessions, *m_note->checkpoint));
  }
  m_openAtNanoseconds = m_parts.port.MonotonicNanoseconds();
}

bool Restoring::HasAnsweredFor(const Crypto::Hash256& _device) const noexcept
{
  return m_answeredFor.contains(_device);
}

bool Restoring::IsReading() const noexcept
{
  return m_note && m_note->isReadOnly;
}

std::vector<Encoding::KnownMachine> Restoring::Nodes() const noexcept
{
  std::vector<Encoding::KnownMachine> nodes;
  if (m_note && m_note->isReadOnly)
  {
    nodes.push_back({.keys = m_note->backup.node.keys, .address = m_note->backup.node.address});
    if (m_note->checkpoint)
    {
      nodes.push_back({.keys = m_note->checkpoint->node.keys, .address = m_note->checkpoint->node.address});
    }
  }
  return nodes;
}

NodeReader& Restoring::Backup() noexcept
{
  return *m_readers.front();
}

std::uint64_t Restoring::NextWakeNanoseconds() const noexcept
{
  if (m_readers.empty())
  {
    return std::numeric_limits<std::uint64_t>::max();
  }
  std::uint64_t next = m_isOpen ? m_judgeAtNanoseconds : (m_isOpening ? std::numeric_limits<std::uint64_t>::max() : m_openAtNanoseconds);
  for (const auto& [device, source] : m_sources)
  {
    if (source.retryAtNanoseconds != 0)
    {
      next = std::min(next, source.retryAtNanoseconds);
    }
  }
  return next;
}

void Restoring::Turn() noexcept
{
  if (m_readers.empty())
  {
    return;
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (!m_isOpen)
  {
    if (!m_isOpening && m_openAtNanoseconds <= now)
    {
      Open();
    }
    return;
  }
  for (auto& [device, source] : m_sources)
  {
    if (source.retryAtNanoseconds != 0 && source.retryAtNanoseconds <= now)
    {
      source.retryAtNanoseconds = 0;
      LoadCandidate(device);
    }
  }
  if (m_judgeAtNanoseconds <= now)
  {
    m_judgeAtNanoseconds = now + RESTORE_JUDGE_NANOSECONDS;
    Judge();
  }
}

// ── Reading what the nodes hold ──

void Restoring::Open() noexcept
{
  m_isOpening = true;
  const auto later = [this]
  {
    m_isOpening = false;
    m_openAtNanoseconds = m_parts.port.MonotonicNanoseconds() + RESTORE_RETRY_NANOSECONDS;
  };
  Backup().ReadLog(PAIRING_LOG_EVENTS_MAX, PAIRING_LOG_BYTES_MAX,
                   [this, later](std::optional<std::vector<Encoding::SignedRecord>>&& _events)
                   {
                     if (!_events)
                     {
                       later();
                       return;
                     }
                     m_events = std::move(*_events);
                     m_eventNames.clear();
                     for (const Encoding::SignedRecord& event : m_events)
                     {
                       m_eventNames.push_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record));
                     }
                     m_isHeadListCut = false;
                     m_isCheckpointLacking = false;
                     ListHeads(0);
                   });
}

void Restoring::ListHeads(std::size_t _reader) noexcept
{
  // One more than is read, so that a list that was cut short shows.
  m_readers[_reader]->List(NodeItemKind::Head, RESTORE_HEADS_MAX + 1,
                           [this, _reader](std::optional<std::vector<Crypto::Hash256>>&& _names)
                           {
                             if (!_names)
                             {
                               OnHeadsRead(_reader, std::nullopt);
                               return;
                             }
                             if (_names->size() > RESTORE_HEADS_MAX)
                             {
                               m_isHeadListCut = true;
                               _names->resize(RESTORE_HEADS_MAX);
                             }
                             ReadHeads(_reader, std::move(*_names), 0, {});
                           });
}

void Restoring::KeepHead(std::vector<Encoding::BackupHead>& _heads, Encoding::BackupHead&& _head) noexcept
{
  // Of one device the newest are kept, by the number its own chain gives: the names are hashes, so the heads come in no
  // order, and a year of hourly backups is thousands of them.
  // What a removed device signed above its cut is passed over anyway, and takes no place from what it signed below.
  if (Rules::StandingOf(m_parts.identity.log.Judged(), _head.device).isRemoved && _head.entry.number > CutOf(_head.device))
  {
    return;
  }
  std::size_t count = 0;
  Encoding::BackupHead* oldest = nullptr;
  for (Encoding::BackupHead& held : _heads)
  {
    if (held.device == _head.device)
    {
      ++count;
      oldest = oldest == nullptr || held.entry.number < oldest->entry.number ? &held : oldest;
    }
  }
  if (count >= RESTORE_DEVICE_HEADS_MAX)
  {
    if (oldest->entry.number < _head.entry.number)
    {
      *oldest = std::move(_head);
    }
    return;
  }
  if (_heads.size() >= RESTORE_KEPT_HEADS_MAX)
  {
    m_isHeadListCut = true;
    return;
  }
  _heads.push_back(std::move(_head));
}

void Restoring::ReadHeads(std::size_t _reader, std::vector<Crypto::Hash256>&& _names, std::size_t _next,
                          std::vector<Encoding::BackupHead>&& _heads) noexcept
{
  if (_next == _names.size())
  {
    OnHeadsRead(_reader, std::move(_heads));
    return;
  }
  const Encoding::NodeItemName item{.kind = NodeItemKind::Head, .name = _names[_next]};
  m_readers[_reader]->ReadItem(
    item,
    [this, _reader, names = std::move(_names), _next, heads = std::move(_heads)](Read _read, std::vector<std::uint8_t>&& _bytes) mutable
    {
      if (_read == Read::NoAnswer)
      {
        OnHeadsRead(_reader, std::nullopt);
        return;
      }
      auto head = _read == Read::Whole
                    ? Encoding::ReadBackupHead(_bytes)
                    : std::expected<Encoding::BackupHead, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      if (head)
      {
        KeepHead(heads, std::move(*head));
      }
      else if (_reader == 0)
      {
        m_hadMissing = true; // the backup node listed a head and does not have it
      }
      else
      {
        m_isCheckpointLacking = true; // it may be the newest, and then nothing says that the backup is old
      }
      ReadHeads(_reader, std::move(names), _next + 1, std::move(heads));
    });
}

void Restoring::OnHeadsRead(std::size_t _reader, std::optional<std::vector<Encoding::BackupHead>>&& _heads) noexcept
{
  if (_reader == 1)
  {
    m_checkpointHeads = std::move(_heads); // none: the checkpoint is not reached, and the backup is judged without it
  }
  else if (!_heads)
  {
    m_isOpening = false;
    m_openAtNanoseconds = m_parts.port.MonotonicNanoseconds() + RESTORE_RETRY_NANOSECONDS;
    return;
  }
  else
  {
    m_sources.clear();
    m_stretchCount = 0;
    m_saidWithoutContentCount = 0;
    m_carriedBytes = 0;
    for (Encoding::BackupHead& head : *_heads)
    {
      // Of a device of this identity, and not of this one, which was no device when any backup was made.
      if (m_parts.identity.log.FindDevice(head.device) != nullptr && head.device != m_parts.identity.Self())
      {
        Source& source = m_sources[head.device];
        source.device = head.device;
        source.heads.push_back(std::move(head));
      }
    }
    for (auto& [device, source] : m_sources)
    {
      std::ranges::sort(source.heads, std::greater{}, &Encoding::BackupHead::generation);
    }
    if (m_readers.size() == 2)
    {
      ListHeads(1);
      return;
    }
  }
  m_isOpening = false;
  m_isOpen = true;
  m_lastProgressNanoseconds = m_parts.port.MonotonicNanoseconds();
  m_judgeAtNanoseconds = m_lastProgressNanoseconds;
  std::vector<Crypto::Hash256> devices;
  devices.reserve(m_sources.size());
  for (const auto& [device, source] : m_sources)
  {
    devices.push_back(device);
  }
  for (const Crypto::Hash256& device : devices)
  {
    LoadCandidate(device);
  }
}

bool Restoring::IsSuspendedOnly(const Crypto::Hash256& _device) const noexcept
{
  const Rules::DeviceStanding standing = Rules::StandingOf(m_parts.identity.log.Judged(), _device);
  return standing.isSuspended && !standing.isRemoved;
}

bool Restoring::IsAnyPassedOverForASuspension() const noexcept
{
  // A removal is a root key's word and a suspension is any device's: a stolen device suspends the others below their
  // backups, and its own would be the only one read. What is passed over for a suspension alone is said.
  const auto isPassedOver = [this](const Encoding::BackupHead& _head)
  { return _head.device != m_parts.identity.Self() && IsSuspendedOnly(_head.device) && _head.entry.number > CutOf(_head.device); };
  if (m_checkpointHeads && std::ranges::any_of(*m_checkpointHeads, isPassedOver))
  {
    return true;
  }
  return std::ranges::any_of(m_sources,
                             [&isPassedOver](const auto& _source) { return std::ranges::any_of(_source.second.heads, isPassedOver); });
}

std::uint64_t Restoring::CutOf(const Crypto::Hash256& _device, bool _isWithSuspensions) const noexcept
{
  const Rules::JudgedLog& judged = m_parts.identity.log.Judged();
  const bool isSuspended = _isWithSuspensions && Rules::StandingOf(judged, _device).isSuspended;
  std::uint64_t cut = std::numeric_limits<std::uint64_t>::max();
  for (std::size_t index = 0; index < judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = judged.events[index];
    const bool isCut = event.subject == _device && ((event.kind == Rules::KeyEventKind::Remove && Rules::IsRemovalInForce(judged, index)) ||
                                                    (event.kind == Rules::KeyEventKind::Suspend && isSuspended));
    if (isCut)
    {
      cut = std::min(cut, event.link.number);
    }
  }
  return cut;
}

Restoring::Source* Restoring::FindLoad(const Crypto::Hash256& _device, std::uint64_t _loadNumber) noexcept
{
  const auto found = m_sources.find(_device);
  return found == m_sources.end() || found->second.loadNumber != _loadNumber ? nullptr : &found->second;
}

void Restoring::Drop(Source& _source, bool _isMissing) noexcept
{
  m_hadMissing = m_hadMissing || _isMissing;
  ++_source.candidate;
  LoadCandidate(_source.device);
}

void Restoring::DropCarried(Source& _source) noexcept
{
  m_carriedBytes -= _source.carriedBytes;
  _source.carriedBytes = 0;
  _source.carried.clear();
  _source.isVoid.clear();
}

void Restoring::LoadAgainLater(Source& _source) noexcept
{
  _source.isLoading = false;
  _source.retryAtNanoseconds = m_parts.port.MonotonicNanoseconds() + RESTORE_RETRY_NANOSECONDS;
}

void Restoring::LoadCandidate(const Crypto::Hash256& _device) noexcept
{
  Source& source = m_sources.at(_device);
  ++source.loadNumber;
  for (const ChainTable& chain : source.chains)
  {
    m_stretchCount -= chain.stretches.size();
  }
  m_saidWithoutContentCount -= source.saidWithoutContent.size();
  source.saidWithoutContent.clear();
  source.isLoaded = source.isProven = source.isComplete = source.isJudging = source.isFrontierHeld = false;
  source.manifest = {};
  source.credentials.clear();
  source.credentialRecords.clear();
  source.lists.clear();
  source.chains.clear();
  source.eventNames = m_eventNames;
  source.suspensions.clear();
  source.suspensionBytes = 0;
  DropCarried(source);
  source.isCarriedCut = false;
  source.passedOverAt.reset();
  source.lockRecords.clear();
  source.retryAtNanoseconds = 0;
  // What its device signed above a cut is passed over: a head is the signature over the manifest's own link.
  const std::uint64_t cut = CutOf(_device);
  source.cut = cut;
  while (source.candidate < source.heads.size() && source.heads[source.candidate].entry.number > cut)
  {
    ++source.candidate;
  }
  if (source.candidate >= source.heads.size())
  {
    source.isLoading = false;
    source.isGone = true;
    return;
  }
  source.isLoading = true;
  source.wasTried = true;
  const Encoding::BackupHead& head = source.heads[source.candidate];
  Backup().ReadItem({.kind = NodeItemKind::Record, .name = head.entry.item},
                    [this, _device, number = source.loadNumber](Read _read, std::vector<std::uint8_t>&& _bytes)
                    {
                      Source* found = FindLoad(_device, number);
                      if (found == nullptr)
                      {
                        return;
                      }
                      if (_read == Read::NoAnswer)
                      {
                        LoadAgainLater(*found);
                        return;
                      }
                      const Encoding::BackupHead& tried = found->heads[found->candidate];
                      auto manifest = _read == Read::Whole ? RecordOf<Encoding::BackupManifest>(_bytes) : std::nullopt;
                      const bool isOfTheHead = manifest && manifest->device == _device && manifest->generation == tried.generation &&
                                               manifest->place.number == tried.entry.number &&
                                               manifest->place.previous == tried.entry.previous;
                      if (!isOfTheHead)
                      {
                        Drop(*found, true);
                        return;
                      }
                      found->manifest = std::move(*manifest);
                      found->manifestLink =
                        Encoding::LinkOf(_device, found->manifest.place, Encoding::LinkKind::BackupManifest, tried.entry.item);
                      LoadList(_device, number, 0);
                    });
}

void Restoring::LoadList(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _list) noexcept
{
  Source* source = FindLoad(_device, _loadNumber);
  if (source == nullptr)
  {
    return;
  }
  if (_list == source->manifest.credentialLists.size())
  {
    LoadStretch(_device, _loadNumber, 0, 0);
    return;
  }
  const Crypto::Hash256 name = source->manifest.credentialLists[_list];
  Backup().ReadItem({.kind = NodeItemKind::Record, .name = name},
                    [this, _device, _loadNumber, _list, name](Read _read, std::vector<std::uint8_t>&& _bytes)
                    {
                      Source* found = FindLoad(_device, _loadNumber);
                      if (found == nullptr)
                      {
                        return;
                      }
                      if (_read == Read::NoAnswer)
                      {
                        LoadAgainLater(*found);
                        return;
                      }
                      const auto list = _read == Read::Whole ? RecordOf<Encoding::BackedCredentialList>(_bytes) : std::nullopt;
                      if (!list || found->credentials.size() + list->credentials.size() > RESTORE_CREDENTIALS_MAX)
                      {
                        Drop(*found, true);
                        return;
                      }
                      found->lists.push_back(
                        {.name = name, .firstIndex = found->credentials.size(), .count = list->credentials.size(), .isHeld = false});
                      for (const Encoding::BackedCredentialPlace& place : list->credentials)
                      {
                        found->credentials.push_back(place);
                        found->credentialRecords[place.credential] = place.record;
                      }
                      LoadList(_device, _loadNumber, _list + 1);
                    });
}

void Restoring::LoadStretch(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _chain, std::size_t _stretch) noexcept
{
  Source* source = FindLoad(_device, _loadNumber);
  if (source == nullptr)
  {
    return;
  }
  const std::vector<Encoding::BackedChainEnd>& ends = source->manifest.chains;
  while (_chain < ends.size() && _stretch == ends[_chain].stretches.size())
  {
    // The stretches of a chain follow each other from its beginning, and end where the manifest says the chain ends.
    if (source->chains.size() != _chain + 1 || source->chains[_chain].stretches.empty() ||
        source->chains[_chain].stretches.back().end != ends[_chain].end)
    {
      Drop(*source, true);
      return;
    }
    ++_chain;
    _stretch = 0;
  }
  if (_chain == ends.size())
  {
    LoadSuspensions(_device, _loadNumber, 0);
    return;
  }
  if (m_stretchCount == RESTORE_STRETCHES_MAX)
  {
    Drop(*source, true); // more than this device keeps in mind: it is not read, and the backup is not called whole
    return;
  }
  const Crypto::Hash256 name = ends[_chain].stretches[_stretch];
  Backup().ReadItem(
    {.kind = NodeItemKind::Record, .name = name},
    [this, _device, _loadNumber, _chain, _stretch, name](Read _read, std::vector<std::uint8_t>&& _bytes)
    {
      Source* found = FindLoad(_device, _loadNumber);
      if (found == nullptr)
      {
        return;
      }
      if (_read == Read::NoAnswer)
      {
        LoadAgainLater(*found);
        return;
      }
      const Encoding::BackedChainEnd& end = found->manifest.chains[_chain];
      if (_stretch == 0)
      {
        found->chains.push_back({.device = end.device, .stretches = {}});
      }
      ChainTable& table = found->chains.back();
      const auto chain = _read == Read::Whole ? RecordOf<Encoding::BackedChain>(_bytes) : std::nullopt;
      const Encoding::ItemLink start = table.stretches.empty() ? Encoding::ItemLink{} : table.stretches.back().end;
      std::vector<Encoding::LinkedItem> items;
      items.reserve(chain ? chain->items.size() : 0);
      for (const Encoding::BackedLink& link : chain ? chain->items : std::vector<Encoding::BackedLink>{})
      {
        items.push_back({.kind = link.kind, .name = link.name});
      }
      const auto followed =
        chain && chain->device == end.device && chain->start == start
          ? Encoding::FollowChain(end.device, start, items)
          : std::expected<Encoding::ItemLink, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Contradiction));
      if (!followed)
      {
        Drop(*found, true);
        return;
      }
      table.stretches.push_back({.name = name, .start = start, .end = *followed, .isHeld = false});
      ++m_stretchCount;
      for (const Encoding::BackedLink& link : chain->items)
      {
        // Without room for more, the chunks of the rest are missing: the backup is then not whole.
        if (link.held == Encoding::BackedAs::HeldWithoutContent && m_saidWithoutContentCount < Encoding::RESTORED_WITHOUT_CONTENT_MAX &&
            found->saidWithoutContent.insert(link.name).second)
        {
          ++m_saidWithoutContentCount;
        }
      }
      LoadStretch(_device, _loadNumber, _chain, _stretch + 1);
    });
}

void Restoring::LoadSuspensions(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _list) noexcept
{
  Source* source = FindLoad(_device, _loadNumber);
  if (source == nullptr)
  {
    return;
  }
  if (_list == source->manifest.suspensionLists.size())
  {
    LoadLocks(_device, _loadNumber, 0);
    return;
  }
  // The key events as the device held them. The node's log has no suspensions, and has dropped what its own log left
  // out since, so those come from here, and are judged by this device's own log as any key event that another device
  // hands over. A record that does not come is a hole, and the backup is called incomplete. The manifest stays in use,
  // as with the locks: older manifests name the same record.
  const Crypto::Hash256 name = source->manifest.suspensionLists[_list];
  if (source->suspensionBytes > Encoding::BACKUP_SUSPENSION_BYTES_MAX)
  {
    m_hadMissing = true; // no device backs up so much: the rest is not read, and the backup is not called whole
    LoadLocks(_device, _loadNumber, 0);
    return;
  }
  Backup().ReadItem({.kind = NodeItemKind::Record, .name = name},
                    [this, _device, _loadNumber, _list, name](Read _read, std::vector<std::uint8_t>&& _bytes)
                    {
                      Source* found = FindLoad(_device, _loadNumber);
                      if (found == nullptr)
                      {
                        return;
                      }
                      if (_read == Read::NoAnswer)
                      {
                        LoadAgainLater(*found);
                        return;
                      }
                      found->suspensionBytes += _bytes.size();
                      const auto suspensions = _read == Read::Whole ? RecordOf<Encoding::BackedSuspensions>(_bytes) : std::nullopt;
                      if (!suspensions || !std::ranges::all_of(suspensions->events, [](const auto& _event)
                                                               { return Encoding::ReadKeyEvent(_event.record).has_value(); }))
                      {
                        m_hadMissing = true;
                      }
                      else
                      {
                        for (const Encoding::SignedRecord& event : suspensions->events)
                        {
                          const Crypto::Hash256 carried = Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record);
                          const BackedSuspension backed{.record = name, .signer = SignerOf(event).value_or(Crypto::Hash256{})};
                          if (!std::ranges::contains(m_eventNames, carried) && found->suspensions.emplace(carried, backed).second)
                          {
                            found->eventNames.push_back(carried);
                          }
                          // Kept as the manifest names them, also those the node's log has: a node chooses the
                          // signatures its log hands out, and what is passed over as void is judged by these alone.
                          const std::size_t eventBytes = event.record.size() + event.signatures.size();
                          if (found->isCarriedCut || found->carried.contains(carried))
                          {
                            continue;
                          }
                          if (m_carriedBytes + eventBytes > RESTORE_CARRIED_BYTES_MAX)
                          {
                            DropCarried(*found);
                            found->isCarriedCut = true;
                            continue;
                          }
                          found->carried.emplace(carried, event);
                          found->carriedBytes += eventBytes;
                          m_carriedBytes += eventBytes;
                        }
                      }
                      LoadSuspensions(_device, _loadNumber, _list + 1);
                    });
}

void Restoring::LoadLocks(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _record) noexcept
{
  Source* source = FindLoad(_device, _loadNumber);
  if (source == nullptr)
  {
    return;
  }
  if (_record == source->manifest.lockRecords.size())
  {
    source->isLoading = false;
    source->isLoaded = true;
    return;
  }
  // The recovery key's locks as this device backed them up (ADR-137). Nobody signs a lock: what stands for them is
  // their name in the manifest, so no other record on the node fills the place of one that does not come or is not
  // what its name says. That is a hole, and the backup is called incomplete. The manifest stays in use all the same:
  // the record is the same item in every backup until a lock changes, so every older manifest names it too, and
  // dropping them all would lose everything the device wrote for the sake of a few hundred bytes (finding 35).
  Backup().ReadItem({.kind = NodeItemKind::RecoveryKeyLocks, .name = source->manifest.lockRecords[_record]},
                    [this, _device, _loadNumber, _record](Read _read, std::vector<std::uint8_t>&& _bytes)
                    {
                      Source* found = FindLoad(_device, _loadNumber);
                      if (found == nullptr)
                      {
                        return;
                      }
                      if (_read == Read::NoAnswer)
                      {
                        LoadAgainLater(*found);
                        return;
                      }
                      const auto locks = _read == Read::Whole ? Encoding::ReadRecoveryKeyLocks(_bytes)
                                                              : std::expected<Encoding::RecoveryKeyLocks, Encoding::EncodingFault>(
                                                                  std::unexpected(Encoding::EncodingFault::Truncated));
                      if (locks && locks->identity == m_parts.identity.log.Identity())
                      {
                        found->lockRecords.push_back(std::move(_bytes));
                      }
                      else
                      {
                        m_hadMissing = true;
                      }
                      LoadLocks(_device, _loadNumber, _record + 1);
                    });
}

bool Restoring::AddLocks() noexcept
{
  if (!m_note)
  {
    return false;
  }
  // From every backup that is proven by now, whatever else of it is missing: the manifest names them under its
  // device's signature, and each record is what its name says. Each device's stay apart. What the note holds stays
  // when nothing newer is proven: a backup may be proven long after the verdict, and after a restart fewer are proven
  // than were (finding 36). Where they are more than are kept, those of devices that are not removed go first, and
  // the person is told.
  const Encoding::RecoveryNote before = *m_note;
  const Rules::JudgedLog& judged = m_parts.identity.log.Judged();
  for (const bool isOfRemoved : {false, true})
  {
    for (const auto& [device, source] : m_sources)
    {
      if (!source.isLoaded || !source.isProven || Rules::StandingOf(judged, device).isRemoved != isOfRemoved)
      {
        continue;
      }
      std::vector<Encoding::RestoredLocks>& locks = m_note->locks;
      const auto ofDevice = [&device](const Encoding::RestoredLocks& _held) { return _held.device == device; };
      // A device's records are those of the last of its manifests that is proven: when it locked anew, the lock before
      // went out of its record, and comes back from no earlier backup (finding 38). Which is the last is said by the
      // manifest's number in the chain, of which there is one, and not by the generation the device says of itself
      // (finding 39). A later manifest takes the place of an earlier one only if it names a record and all it names
      // came, so that a hole in the last never costs the locks an earlier one brought. The same manifest adds what was
      // missing. An earlier one adds nothing.
      const std::uint64_t number = source.manifest.place.number;
      const std::uint64_t removalCut = CutOf(device, false);
      const auto held = std::ranges::find_if(locks, ofDevice);
      // What is held from above the cut of a removal was signed after the device was lost. It gives way to any proven
      // backup at or below the cut that brought a record, and nothing from above the cut takes the place of what is
      // held from below. A suspension's cut does not count here: a device in other hands can sign one.
      const bool isHeldPastRemoval = held != locks.end() && held->number > removalCut;
      const bool isWhole = !source.lockRecords.empty() && source.lockRecords.size() == source.manifest.lockRecords.size();
      const bool isReplacing = held != locks.end() && ((isHeldPastRemoval && number <= removalCut && !source.lockRecords.empty()) ||
                                                       (!isHeldPastRemoval && number > held->number && number <= removalCut && isWhole));
      if (held != locks.end() && !isReplacing && number != held->number)
      {
        continue;
      }
      if (isReplacing)
      {
        std::erase_if(locks, ofDevice);
      }
      for (const std::vector<std::uint8_t>& record : source.lockRecords)
      {
        Encoding::RestoredLocks added{.device = device, .number = number, .record = record};
        if (std::ranges::contains(locks, added))
        {
          continue;
        }
        // Never more of one device than one manifest names, whatever a node holds: the note must stay writable.
        if (locks.size() == Encoding::RESTORED_LOCK_RECORDS_MAX ||
            static_cast<std::size_t>(std::ranges::count_if(locks, ofDevice)) == Encoding::BACKUP_LOCK_RECORDS_MAX)
        {
          m_note->areLocksCut = true;
          break;
        }
        locks.push_back(std::move(added));
      }
    }
  }
  std::ranges::stable_sort(m_note->locks, {}, &Encoding::RestoredLocks::device);
  return *m_note != before;
}

void Restoring::ProveSources() noexcept
{
  std::vector<Crypto::Hash256> devices;
  devices.reserve(m_sources.size());
  for (const auto& [device, source] : m_sources)
  {
    devices.push_back(device);
  }
  for (const Crypto::Hash256& device : devices)
  {
    JudgeSource(device);
  }
}

void Restoring::ProveOn() noexcept
{
  // The verdict stands, and the device still reads: chains still come back, and a backup that was not proven when the
  // verdict was due is proven now. Its locks are taken then, or a chain that came back slowly, or one a single bad head
  // made look incomplete, would bring everything but the way to open it (finding 36).
  if (!m_note || m_isKeeping || m_sources.empty())
  {
    return;
  }
  const Encoding::RecoveryNote before = *m_note;
  ProveSources();
  if (!AddLocks())
  {
    return;
  }
  KeepNote(
    [this, before](bool _isKept)
    {
      if (!_isKept && m_note)
      {
        *m_note = before; // added again at the next turn
      }
    });
}

std::span<const Encoding::RestoredLocks> Restoring::Locks() const noexcept
{
  return m_note ? std::span<const Encoding::RestoredLocks>(m_note->locks) : std::span<const Encoding::RestoredLocks>{};
}

// ── Answering this device's store as the lost device's store would ──

void Restoring::Carry(const Crypto::Hash256& _device, std::span<const std::uint8_t> _message, OnCarried&& _onCarried) noexcept
{
  const auto found = m_sources.find(_device);
  if (!m_isOpen || (found != m_sources.end() && !found->second.isLoaded && !found->second.isGone))
  {
    _onCarried(Outcome::Busy, {});
    return;
  }
  if (found == m_sources.end() || found->second.isGone)
  {
    _onCarried(Outcome::Unreachable, {}); // no backup of that device: it is as far away as a lost device is
    return;
  }
  m_answeredFor.insert(_device);
  const auto request = Sync::ReadSyncRequest(_message);
  if (!request)
  {
    _onCarried(Outcome::Rejected, {});
    return;
  }
  ForKind(
    *request, [this, &found, &_onCarried](const auto& _asked) { Answer(found->second, _asked, std::move(_onCarried)); },
    std::make_index_sequence<std::variant_size_v<Sync::SyncRequest>>{});
}

void Restoring::Answer(Source& _source, const Sync::ListRecords& _asked, OnCarried&& _onCarried) noexcept
{
  if (_asked.list == Sync::RecordList::KeyEvents)
  {
    Say(_onCarried, Listed(_source.eventNames, _asked, [](const Crypto::Hash256& _name) { return _name; }));
    return;
  }
  Say(_onCarried, Listed(_source.credentials, _asked, [](const Encoding::BackedCredentialPlace& _place) { return _place.credential; }));
}

void Restoring::Answer(Source& _source, const Sync::FetchRecords& _asked, OnCarried&& _onCarried) noexcept
{
  if (_asked.list == Sync::RecordList::Credentials)
  {
    FetchNext(std::make_shared<Sync::FetchRecords>(_asked), _source.device, _source.loadNumber, 0, 0,
              std::make_shared<Sync::RecordsFetched>(), std::make_shared<OnCarried>(std::move(_onCarried)));
    return;
  }
  const auto fetched = std::make_shared<Sync::RecordsFetched>();
  std::size_t bytes = 0;
  for (const Crypto::Hash256& name : _asked.names)
  {
    const auto found = std::ranges::find(m_eventNames, name);
    if (found == m_eventNames.end() || fetched->records.size() == Sync::FETCHED_RECORDS_MAX || bytes >= Sync::ANSWER_FILL_BYTES)
    {
      continue;
    }
    const Encoding::SignedRecord& event = m_events[static_cast<std::size_t>(found - m_eventNames.begin())];
    bytes += event.record.size() + event.signatures.size();
    fetched->records.push_back({.kind = Sync::RecordKind::KeyEvent, .record = event.record, .signatures = event.signatures});
  }
  FetchSuspensions(std::make_shared<Sync::FetchRecords>(_asked), _source.device, _source.loadNumber, 0, bytes, fetched,
                   std::make_shared<OnCarried>(std::move(_onCarried)));
}

void Restoring::FetchSuspensions(const std::shared_ptr<Sync::FetchRecords>& _asked, Crypto::Hash256 _device, std::uint64_t _loadNumber,
                                 std::size_t _next, std::size_t _bytes, const std::shared_ptr<Sync::RecordsFetched>& _fetched,
                                 const std::shared_ptr<OnCarried>& _onCarried) noexcept
{
  Source* source = FindLoad(_device, _loadNumber);
  if (source == nullptr)
  {
    (*_onCarried)(Outcome::Busy, {});
    return;
  }
  while (_next < _asked->names.size() &&
         (!source->suspensions.contains(_asked->names[_next]) || IsFetched(*_fetched, _asked->names[_next])))
  {
    ++_next;
  }
  if (_next == _asked->names.size() || _fetched->records.size() == Sync::FETCHED_RECORDS_MAX || _bytes >= Sync::ANSWER_FILL_BYTES)
  {
    Say(*_onCarried, *_fetched);
    return;
  }
  // One record holds many of them: all it has of what was asked for goes with this read.
  Backup().ReadItem({.kind = NodeItemKind::Record, .name = source->suspensions.at(_asked->names[_next]).record},
                    [this, _asked, _device, _loadNumber, _next, _bytes, _fetched, _onCarried](Read _read, std::vector<std::uint8_t>&& _item)
                    {
                      if (_read == Read::NoAnswer)
                      {
                        (*_onCarried)(Outcome::Unreachable, {});
                        return;
                      }
                      auto suspensions = _read == Read::Whole ? RecordOf<Encoding::BackedSuspensions>(_item) : std::nullopt;
                      if (!suspensions)
                      {
                        m_hadMissing = true; // it was there when the manifest was read
                        FetchSuspensions(_asked, _device, _loadNumber, _next + 1, _bytes, _fetched, _onCarried);
                        return;
                      }
                      std::size_t bytes = _bytes;
                      for (Encoding::SignedRecord& event : suspensions->events)
                      {
                        const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record);
                        if (!std::ranges::contains(_asked->names, name) || IsFetched(*_fetched, name) ||
                            _fetched->records.size() == Sync::FETCHED_RECORDS_MAX || bytes >= Sync::ANSWER_FILL_BYTES)
                        {
                          continue;
                        }
                        bytes += event.record.size() + event.signatures.size();
                        _fetched->records.push_back({.kind = Sync::RecordKind::KeyEvent,
                                                     .record = std::move(event.record),
                                                     .signatures = std::move(event.signatures)});
                      }
                      FetchSuspensions(_asked, _device, _loadNumber, _next + 1, bytes, _fetched, _onCarried);
                    });
}

void Restoring::FetchNext(const std::shared_ptr<Sync::FetchRecords>& _asked, Crypto::Hash256 _device, std::uint64_t _loadNumber,
                          std::size_t _next, std::size_t _bytes, const std::shared_ptr<Sync::RecordsFetched>& _fetched,
                          const std::shared_ptr<OnCarried>& _onCarried) noexcept
{
  Source* source = FindLoad(_device, _loadNumber);
  if (source == nullptr)
  {
    (*_onCarried)(Outcome::Busy, {});
    return;
  }
  // Those it holds, in the order they were asked for, as far as they fit.
  while (_next < _asked->names.size() && !source->credentialRecords.contains(_asked->names[_next]))
  {
    ++_next;
  }
  if (_next == _asked->names.size() || _fetched->records.size() == Sync::FETCHED_RECORDS_MAX ||
      _fetched->records.size() == RESTORE_GETS_MAX || _bytes >= Sync::ANSWER_FILL_BYTES)
  {
    Say(*_onCarried, *_fetched);
    return;
  }
  const Crypto::Hash256 name = _asked->names[_next];
  Backup().ReadItem(
    {.kind = NodeItemKind::Record, .name = source->credentialRecords.at(name)},
    [this, _asked, _device, _loadNumber, _next, _bytes, _fetched, _onCarried, name](Read _read, std::vector<std::uint8_t>&& _item)
    {
      if (_read == Read::NoAnswer)
      {
        (*_onCarried)(Outcome::Unreachable, {});
        return;
      }
      auto backed = _read == Read::Whole ? RecordOf<Encoding::BackedCredential>(_item) : std::nullopt;
      std::size_t bytes = _bytes;
      if (backed && Encoding::NameOf(backed->credential) == name)
      {
        bytes += backed->credential.item.size() + backed->credential.signatures.size();
        _fetched->records.push_back({.kind = KindOf(backed->credential.kind),
                                     .record = std::move(backed->credential.item),
                                     .signatures = std::move(backed->credential.signatures)});
      }
      else
      {
        m_hadMissing = true;
      }
      FetchNext(_asked, _device, _loadNumber, _next + 1, bytes, _fetched, _onCarried);
    });
}

void Restoring::Answer(Source& _source, const Sync::CompareChains& _asked, OnCarried&& _onCarried) noexcept
{
  auto comparing = std::make_shared<Comparing>();
  comparing->device = _source.device;
  comparing->loadNumber = _source.loadNumber;
  comparing->asked = _asked;
  comparing->onCarried = std::move(_onCarried);
  CompareNext(comparing);
}

void Restoring::CompareNext(const std::shared_ptr<Comparing>& _comparing) noexcept
{
  Comparing& comparing = *_comparing;
  Source* source = FindLoad(comparing.device, comparing.loadNumber);
  if (source == nullptr)
  {
    comparing.onCarried(Outcome::Busy, {});
    return;
  }
  for (; comparing.chain < source->chains.size(); ++comparing.chain)
  {
    const ChainTable& table = source->chains[comparing.chain];
    // The stretch after the highest place the asker states that this chain has. A place inside a stretch gets that
    // stretch whole: the asker's broker takes what follows what it holds, and the rest is what it holds already.
    std::size_t next = 0;
    for (const Encoding::ItemLink& place : PlacesOf(StatementOf(comparing.asked, table.device)))
    {
      if (place.number > table.stretches.back().end.number)
      {
        continue; // it has more of this chain than the backup, or the backup's own link
      }
      const auto within =
        std::ranges::lower_bound(table.stretches, place.number, {}, [](const StretchPlace& _stretch) { return _stretch.end.number; });
      const std::size_t index = static_cast<std::size_t>(within - table.stretches.begin());
      if (place.number != within->end.number)
      {
        next = index;
        break;
      }
      if (place.hash == within->end.hash)
      {
        next = index + 1;
        break;
      }
      // Another link with that number: the device signed twice, and the asker's broker says which branch counts.
    }
    if (next == table.stretches.size())
    {
      continue;
    }
    if (comparing.getCount == RESTORE_GETS_MAX || comparing.bytes >= Sync::ANSWER_FILL_BYTES ||
        comparing.compared.stretches.size() == Sync::STRETCHES_MAX)
    {
      comparing.compared.isLast = false;
      break;
    }
    ++comparing.getCount;
    const bool isEnd = next + 1 == table.stretches.size();
    Backup().ReadItem({.kind = NodeItemKind::Record, .name = table.stretches[next].name},
                      [this, _comparing, isEnd](Read _read, std::vector<std::uint8_t>&& _bytes)
                      {
                        if (_read == Read::NoAnswer)
                        {
                          _comparing->onCarried(Outcome::Unreachable, {});
                          return;
                        }
                        auto chain = _read == Read::Whole ? RecordOf<Encoding::BackedChain>(_bytes) : std::nullopt;
                        if (!chain)
                        {
                          m_hadMissing = true; // it was there when the manifest was read
                        }
                        else
                        {
                          Sync::Stretch stretch{.device = chain->device, .start = chain->start, .items = {}, .signatures = {}};
                          for (const Encoding::BackedLink& link : chain->items)
                          {
                            // The kind is the one in the link, so a backup that says another gives links nobody
                            // signed. Given is what a store gives another: a change or a key event that was held.
                            const bool isGiven = link.held != Encoding::BackedAs::NotHeld &&
                                                 (link.kind == Encoding::LinkKind::Change || link.kind == Encoding::LinkKind::KeyEvent);
                            stretch.items.push_back({.name = link.name, .kind = link.kind, .isGiven = isGiven});
                          }
                          stretch.signatures = std::move(chain->signatures);
                          _comparing->bytes += stretch.items.size() * 40 + stretch.signatures.size();
                          _comparing->compared.stretches.push_back(std::move(stretch));
                          _comparing->compared.isLast = _comparing->compared.isLast && isEnd;
                        }
                        ++_comparing->chain;
                        CompareNext(_comparing);
                      });
    return;
  }
  // The manifest's own link, which no store holds an item for: it follows the end of the device's chain as the
  // manifest names it, and the head is the device's signature over it. Once the asker's broker has taken it, the
  // backup is the device's and not something a node put together.
  if (comparing.chain == source->chains.size())
  {
    const Encoding::ChainPlace& place = source->manifest.place;
    const Encoding::ItemLink before{.number = place.number - 1, .hash = place.previous};
    const std::vector<Encoding::ItemLink> places = PlacesOf(StatementOf(comparing.asked, source->device));
    const bool isTaken = std::ranges::contains(places, Encoding::ItemLink{.number = place.number, .hash = source->manifestLink});
    if (!isTaken && (before.number == 0 || std::ranges::contains(places, before)) &&
        comparing.compared.stretches.size() < Sync::STRETCHES_MAX)
    {
      const Encoding::BackupHead& head = source->heads[source->candidate];
      comparing.compared.stretches.push_back(
        {.device = source->device,
         .start = before,
         .items = {{.name = head.entry.item, .kind = Encoding::LinkKind::BackupManifest, .isGiven = false}},
         .signatures = head.signatures});
    }
    else if (!isTaken)
    {
      comparing.compared.isLast = false;
    }
  }
  Say(comparing.onCarried, comparing.compared);
}

void Restoring::Answer(Source& _source, const Sync::FetchChanges& _asked, OnCarried&& _onCarried) noexcept
{
  struct Fetching
  {
    Sync::FetchChanges asked;
    Sync::ChangesFetched fetched;
    std::size_t next = 0;
    std::size_t bytes = 0;
    OnCarried onCarried;
    std::function<void(std::shared_ptr<Fetching>)> goOn;
  };
  auto fetching = std::make_shared<Fetching>();
  fetching->asked = _asked;
  fetching->onCarried = std::move(_onCarried);
  static_cast<void>(_source);
  fetching->goOn = [this](const std::shared_ptr<Fetching>& _fetching)
  {
    Fetching& state = *_fetching;
    if (state.next == state.asked.names.size() || state.next == Sync::FETCHED_CHANGES_MAX || state.next == 4 * RESTORE_GETS_MAX ||
        state.bytes >= Sync::ANSWER_FILL_BYTES)
    {
      state.goOn = nullptr; // it holds itself otherwise
      Say(state.onCarried, state.fetched);
      return;
    }
    Backup().ReadItem({.kind = NodeItemKind::Change, .name = state.asked.names[state.next]},
                      [this, _fetching](Read _read, std::vector<std::uint8_t>&& _bytes)
                      {
                        if (_read == Read::NoAnswer)
                        {
                          _fetching->goOn = nullptr;
                          _fetching->onCarried(Outcome::Unreachable, {});
                          return;
                        }
                        if (_read == Read::Whole)
                        {
                          _fetching->bytes += _bytes.size();
                          _fetching->fetched.changes.push_back(std::move(_bytes));
                        }
                        else
                        {
                          m_hadMissing = true;
                        }
                        ++_fetching->next;
                        const auto goOn = _fetching->goOn;
                        goOn(_fetching);
                      });
  };
  const auto goOn = fetching->goOn;
  goOn(fetching);
}

void Restoring::Answer(Source& _source, const Sync::AskStood& _asked, OnCarried&& _onCarried) noexcept
{
  // A backup holds no count of days: of how long a version stood on the lost device it knows nothing (ADR-130).
  static_cast<void>(_source);
  Say(_onCarried, Sync::StoodAnswered{.answers = std::vector(_asked.versions.size(), Sync::Stood::NotKnown)});
}

void Restoring::Answer(Source& _source, const Sync::FetchItems& _asked, OnCarried&& _onCarried) noexcept
{
  struct Fetching
  {
    Sync::FetchItems asked;
    Sync::ItemsFetched fetched;
    std::size_t next = 0;
    std::size_t bytes = 0;
    std::set<Crypto::Hash256> notInBackup;
    OnCarried onCarried;
    std::function<void(std::shared_ptr<Fetching>)> goOn;
  };
  auto fetching = std::make_shared<Fetching>();
  fetching->asked = _asked;
  fetching->onCarried = std::move(_onCarried);
  fetching->goOn = [this, device = _source.device, loadNumber = _source.loadNumber](const std::shared_ptr<Fetching>& _fetching)
  {
    Fetching& state = *_fetching;
    if (state.next == state.asked.wanted.size() || state.next == Sync::WANTED_PIECES_MAX || state.next == RESTORE_GETS_MAX ||
        state.bytes >= Sync::ANSWER_FILL_BYTES)
    {
      state.goOn = nullptr;
      state.fetched.notInBackup.assign(state.notInBackup.begin(), state.notInBackup.end());
      Say(state.onCarried, state.fetched);
      return;
    }
    const Sync::WantedPiece& wanted = state.asked.wanted[state.next];
    // One piece, as it was asked for. The store puts the pieces together and holds the whole against its name, so
    // nothing is checked here that it does not check.
    Backup().Ask(Encoding::NodeGet{.item = {.kind = KindOf(wanted.kind), .name = wanted.name}, .offsetBytes = wanted.offsetBytes},
                 [this, _fetching, wanted, device, loadNumber](std::optional<Encoding::NodeAnswer>&& _answer)
                 {
                   const auto* got = _answer ? std::get_if<Encoding::NodeGetAnswer>(&*_answer) : nullptr;
                   if (got == nullptr || got->status == Encoding::NodeStatus::Busy)
                   {
                     _fetching->goOn = nullptr;
                     _fetching->onCarried(Outcome::Unreachable, {});
                     return;
                   }
                   if (got->status == Encoding::NodeStatus::Done && !got->bytes.empty() && got->bytes.size() <= Sync::PIECE_BYTES_MAX)
                   {
                     _fetching->bytes += got->bytes.size();
                     _fetching->fetched.pieces.push_back({.change = wanted.change,
                                                          .kind = wanted.kind,
                                                          .name = wanted.name,
                                                          .itemBytes = got->itemBytes,
                                                          .offsetBytes = wanted.offsetBytes,
                                                          .bytes = got->bytes});
                   }
                   else
                   {
                     const Source* source = FindLoad(device, loadNumber);
                     if (got->status == Encoding::NodeStatus::NotThere && wanted.kind == Sync::NeededKind::Chunk && source != nullptr &&
                         source->saidWithoutContent.contains(wanted.change))
                     {
                       // Its device had no content of it either, and says so in the backup. The store takes the version
                       // without content if it is an old one of a kind that may go (ADR-130), and what it took so is
                       // counted when the backup is judged. Any other chunk that is not there is missing.
                       _fetching->notInBackup.insert(wanted.change);
                     }
                     m_hadUnanswered = true; // the store may ask for what no manifest names: a component kept elsewhere
                   }
                   ++_fetching->next;
                   const auto goOn = _fetching->goOn;
                   goOn(_fetching);
                 });
  };
  const auto goOn = fetching->goOn;
  goOn(fetching);
}

// ── Judging ──

void Restoring::AskHeld(const Crypto::Hash256& _device, std::uint64_t _loadNumber, Encoding::AskBackupHeld&& _asked,
                        std::set<Crypto::Hash256>&& _saidWithoutContent, std::function<void(Source&)>&& _onHeld) noexcept
{
  // What was passed over was passed over by the log as it stood. If the log has other events when the store answers, the
  // answer is for a question that may be the wrong one by then, and it is asked again at the next turn.
  Source* const asking = FindLoad(_device, _loadNumber);
  const bool hasLeftOut = asking != nullptr && LeaveOutVoid(*asking, _asked.records);
  const auto held =
    [this, _device, _loadNumber, hasLeftOut, revision = m_parts.identity.log.Revision(), onHeld = std::move(_onHeld)](bool _isHeld)
  {
    Source* source = FindLoad(_device, _loadNumber);
    if (source == nullptr)
    {
      return;
    }
    source->isJudging = false;
    if (_isHeld && (!hasLeftOut || revision == m_parts.identity.log.Revision()))
    {
      m_lastProgressNanoseconds = m_parts.port.MonotonicNanoseconds();
      if (hasLeftOut)
      {
        source->passedOverAt = revision;
      }
      onHeld(*source);
      JudgeSource(_device);
    }
  };
  if (_asked.changes.empty() && _asked.records.empty())
  {
    held(true);
    return;
  }
  auto question = Encoding::WriteBackupQuestion(_asked);
  auto record = question ? Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadForBackup{std::move(*question)}})
                         : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(question.error()));
  if (!record)
  {
    held(false);
    return;
  }
  m_parts.store.Call(std::move(*record), STORE_ANSWER_BYTES_MAX, m_parts.port.MonotonicNanoseconds() + STORE_ANSWER_NANOSECONDS,
                     [this, alive = std::weak_ptr<bool>(m_alive), held, said = std::move(_saidWithoutContent)](CallResult&& _result)
                     {
                       if (alive.expired())
                       {
                         return;
                       }
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       const auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                            : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                                std::unexpected(Encoding::EncodingFault::Truncated));
                       const auto* read = answer && answer->outcome == Outcome::Done && answer->results
                                            ? std::get_if<Encoding::BackupRead>(&*answer->results)
                                            : nullptr;
                       const auto told = read != nullptr ? Encoding::ReadBackupAnswer(read->answer)
                                                         : std::expected<Encoding::BackupAnswer, Encoding::EncodingFault>(
                                                             std::unexpected(Encoding::EncodingFault::Truncated));
                       const auto* count = told ? std::get_if<Encoding::BackupHeld>(&*told) : nullptr;
                       // Whichever backup's word the store took a version on, here it is held against this one's.
                       std::vector<Crypto::Hash256> counted;
                       for (const Crypto::Hash256& version : count != nullptr ? count->withoutContent : std::vector<Crypto::Hash256>{})
                       {
                         if (said.contains(version))
                         {
                           counted.push_back(version);
                         }
                       }
                       CountWithoutContent(counted);
                       const bool isAllSaid = count == nullptr || counted.size() == count->withoutContent.size();
                       // The store asks for no content of what it took without. So this is the one place that sees it, also after a start
                       // of the broker.
                       m_hadUnanswered = m_hadUnanswered || !isAllSaid;
                       held(count != nullptr && count->missingCount == 0 && isAllSaid);
                     });
}

void Restoring::CountWithoutContent(std::span<const Crypto::Hash256> _versions) noexcept
{
  // By name, since two lost devices' backups name the same chains.
  for (const Crypto::Hash256& version : _versions)
  {
    if (m_withoutContent.size() == Encoding::RESTORED_WITHOUT_CONTENT_MAX)
    {
      return;
    }
    m_withoutContent.insert(version);
  }
}

bool Restoring::LeaveOutVoid(Source& _source, std::vector<Crypto::Hash256>& _records) noexcept
{
  const KeyLog& log = m_parts.identity.log;
  if (_source.voidRevision != log.Revision())
  {
    _source.isVoid.clear();
    _source.voidRevision = log.Revision();
  }
  std::size_t judgedCount = 0;
  const std::size_t before = _records.size();
  std::erase_if(_records,
                [&log, &_source, &judgedCount](const Crypto::Hash256& _name)
                {
                  // A removal ends the suspensions its device signed, but for those it keeps, and no store holds them
                  // from then on. A backup from before still names them. That is settled by the removal alone: a
                  // suspension that this device's log has no room or no certificate for is missing (ADR-083).
                  const auto backed = _source.suspensions.find(_name);
                  if (backed != _source.suspensions.end() && log.IsSuspensionEndedByRemoval(_name, backed->second.signer))
                  {
                    return true;
                  }
                  // An event that a switch, a removal or the replacement of a root key made void is in no log that holds
                  // what voided it, and a backup from before still names it. That is settled by this device's own log,
                  // judged with the event as the backup's device held it, and by nothing less: an event that is not
                  // carried, or that rests on one that is neither held nor carried, is missing.
                  if (!_source.carried.contains(_name) || Rules::FindEvent(log.Judged(), _name) != Rules::NO_EVENT)
                  {
                    return false;
                  }
                  auto judged = _source.isVoid.find(_name);
                  if (judged == _source.isVoid.end())
                  {
                    if (judgedCount == RESTORE_VOID_JUDGINGS_MAX)
                    {
                      return false;
                    }
                    ++judgedCount;
                    judged = _source.isVoid.emplace(_name, log.IsVoidWith(_name, _source.carried)).first;
                  }
                  return judged->second;
                });
  return _records.size() != before;
}

void Restoring::JudgeSource(const Crypto::Hash256& _device) noexcept
{
  Source& source = m_sources.at(_device);
  // What was passed over as void was void in the log of then. An event that came since may have made it count again, so
  // the whole backup is asked about anew, also where it was whole.
  if (source.passedOverAt && *source.passedOverAt != m_parts.identity.log.Revision())
  {
    source.passedOverAt.reset();
    source.isFrontierHeld = source.isComplete = false;
    for (CredentialList& list : source.lists)
    {
      list.isHeld = false;
    }
    for (ChainTable& chain : source.chains)
    {
      for (StretchPlace& stretch : chain.stretches)
      {
        stretch.isHeld = false;
      }
    }
  }
  // A suspension may be lifted while this device only reads. What was passed over for it is tried again from the newest.
  const std::uint64_t cutNow = CutOf(_device);
  if (std::ranges::any_of(source.heads, [&source, cutNow](const Encoding::BackupHead& _head)
                          { return _head.entry.number > source.cut && _head.entry.number <= cutNow; }))
  {
    source.candidate = 0;
    source.isGone = false;
    LoadCandidate(_device);
    return;
  }
  // A backup that is whole is given up all the same when a removal's cut comes below it: its device signed it after it
  // was lost, and the one from before must be read in this run too (finding 40). Removals only, so that a suspension,
  // which a device in other hands can sign, takes back no source that is whole.
  if (source.isLoaded && !source.isJudging && source.isComplete && source.manifest.place.number > CutOf(_device, false))
  {
    Drop(source, false);
    return;
  }
  if (!source.isLoaded || source.isJudging || source.isComplete)
  {
    return;
  }
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::ChainPlace& place = source.manifest.place;
  // A cut may have come with the chains since this manifest was chosen.
  if (place.number > CutOf(_device))
  {
    Drop(source, false);
    return;
  }
  const std::optional<Crypto::Hash256> link = identity.chains.LinkAt(_device, place.number);
  if (!link)
  {
    return; // the store has not taken the device's chain that far yet
  }
  if (*link != source.manifestLink)
  {
    Drop(source, false); // not a link of the device's chain: somebody else's manifest under the device's name
    return;
  }
  source.isProven = true;
  const std::uint64_t number = source.loadNumber;
  if (!source.isFrontierHeld)
  {
    source.isJudging = true;
    AskHeld(_device, number, {.changes = {}, .records = source.manifest.logFrontier}, {},
            [](Source& _source) { _source.isFrontierHeld = true; });
    return;
  }
  for (std::size_t index = 0; index != source.lists.size(); ++index)
  {
    const CredentialList& list = source.lists[index];
    if (list.isHeld)
    {
      continue;
    }
    Encoding::AskBackupHeld asked;
    asked.records.reserve(list.count);
    for (std::size_t listed = list.firstIndex; listed != list.firstIndex + list.count; ++listed)
    {
      asked.records.push_back(source.credentials[listed].credential);
    }
    source.isJudging = true;
    AskHeld(_device, number, std::move(asked), {}, [index](Source& _source) { _source.lists[index].isHeld = true; });
    return;
  }
  for (std::size_t chain = 0; chain != source.chains.size(); ++chain)
  {
    const ChainTable& table = source.chains[chain];
    for (std::size_t index = 0; index != table.stretches.size(); ++index)
    {
      const StretchPlace& stretch = table.stretches[index];
      if (stretch.isHeld)
      {
        continue;
      }
      if (identity.chains.LinkAt(table.device, stretch.end.number) != std::optional(stretch.end.hash))
      {
        return; // the chain has not come back that far
      }
      source.isJudging = true;
      Backup().ReadItem({.kind = NodeItemKind::Record, .name = stretch.name},
                        [this, _device, number, chain, index](Read _read, std::vector<std::uint8_t>&& _bytes)
                        {
                          Source* found = FindLoad(_device, number);
                          if (found == nullptr)
                          {
                            return;
                          }
                          const auto backed = _read == Read::Whole ? RecordOf<Encoding::BackedChain>(_bytes) : std::nullopt;
                          if (!backed)
                          {
                            m_hadMissing = m_hadMissing || _read == Read::Missing;
                            found->isJudging = false;
                            return;
                          }
                          Encoding::AskBackupHeld asked;
                          std::set<Crypto::Hash256> said;
                          for (const Encoding::BackedLink& link : backed->items)
                          {
                            const bool isHeld = link.held != Encoding::BackedAs::NotHeld;
                            if (link.held == Encoding::BackedAs::HeldWithoutContent)
                            {
                              said.insert(link.name);
                            }
                            if (isHeld && link.kind == Encoding::LinkKind::Change)
                            {
                              asked.changes.push_back(link.name);
                            }
                            else if (isHeld)
                            {
                              asked.records.push_back(link.name);
                            }
                          }
                          AskHeld(_device, number, std::move(asked), std::move(said),
                                  [chain, index](Source& _source) { _source.chains[chain].stretches[index].isHeld = true; });
                        });
      return;
    }
  }
  source.isComplete = true;
}

bool Restoring::IsSignedBy(const Crypto::Hash256& _device, const Crypto::Hash256& _link,
                           std::span<const std::uint8_t> _signatures) const noexcept
{
  const KeyLog& log = m_parts.identity.log;
  const auto signatures = Encoding::ReadSignatureRecord(_signatures);
  if (!signatures || signatures->groups.size() != 1 || signatures->subject != _link)
  {
    return false;
  }
  const Encoding::KeyGroup* workingKeys = log.FindWorkingKeys(signatures->groups[0].keyGroup);
  return workingKeys != nullptr && CheckGroup(*workingKeys, _link, signatures->groups[0]) == SignatureVerdict::Holds &&
         !log.CertificatesOf(_device, *workingKeys).empty();
}

Encoding::BackupVerdict Restoring::AgainstCheckpoint() const noexcept
{
  if (!m_checkpointHeads)
  {
    return BackupVerdict::Unknown;
  }
  const LocalIdentity& identity = m_parts.identity;
  bool isStale = false;
  bool isUnknown = false;
  std::size_t coveredCount = 0;
  for (const Encoding::BackupHead& head : *m_checkpointHeads)
  {
    const std::uint64_t cut = CutOf(head.device);
    if (identity.log.FindDevice(head.device) == nullptr)
    {
      // The checkpoint node took it from a machine its runner let in, and the log that came back does not know the
      // device: the backup node may have left out the event that added it, and with it every newer backup.
      isUnknown = true;
      continue;
    }
    if (head.device == identity.Self() || head.entry.number > cut)
    {
      continue; // this device's own, or signed above a removal: a removed device's high number says nothing
    }
    const Crypto::Hash256 link = Encoding::LinkOf(head.device, {.number = head.entry.number, .previous = head.entry.previous},
                                                  Encoding::LinkKind::BackupManifest, head.entry.item);
    const std::optional<Crypto::Hash256> held = identity.chains.LinkAt(head.device, head.entry.number);
    if (held == std::optional(link))
    {
      // A link that came back says that the backup was made, and not what it named. A stolen device that made a backup
      // of its own has this chain too, and says of what it likes that it was not held. So the device's own backup, this
      // one or a later one, has to be whole.
      const auto source = m_sources.find(head.device);
      const bool isRead =
        source != m_sources.end() && source->second.isComplete && source->second.manifest.place.number >= head.entry.number;
      coveredCount += isRead ? 1 : 0;
      isUnknown = isUnknown || !isRead;
      continue;
    }
    const bool isSigned = IsSignedBy(head.device, link, head.signatures);
    if (held)
    {
      isUnknown = isUnknown || isSigned; // the device signed two links with one number
    }
    else if (isSigned)
    {
      isStale = true; // a backup was made after the one that is here
    }
    else
    {
      // Perhaps under a working key whose certificate did not come back. Below a removal's cut too: many of these
      // would else take the places of the one that says the backup is old.
      isUnknown = true;
    }
  }
  if (isStale)
  {
    return BackupVerdict::Stale; // known to be old, whatever else can't be said
  }
  // These turn verified into unknown and nothing else. A list that was cut short may lack the newest head on both
  // nodes alike, a head the checkpoint can't give may be the newest, and what was passed over for a suspension may be
  // the person's own. A device whose heads were tried and of whose backups none is whole: heads cost a writer nothing
  // to make, and enough of them under another device's name take the places of that device's own.
  const bool isAnyTriedInVain =
    std::ranges::any_of(m_sources, [](const auto& _source) { return _source.second.wasTried && !_source.second.isComplete; });
  if (isUnknown || coveredCount == 0 || m_isHeadListCut || m_isCheckpointLacking || isAnyTriedInVain || IsAnyPassedOverForASuspension())
  {
    return BackupVerdict::Unknown;
  }
  return BackupVerdict::Verified;
}

void Restoring::Judge() noexcept
{
  if (m_note && m_note->verdict != BackupVerdict::NotYet)
  {
    ProveOn();
    return;
  }
  if (!m_note || m_isKeeping)
  {
    return;
  }
  std::vector<Crypto::Hash256> devices;
  devices.reserve(m_sources.size());
  for (const auto& [device, source] : m_sources)
  {
    devices.push_back(device);
  }
  bool isAllEnded = true;
  bool isAnyWhole = false;
  for (const Crypto::Hash256& device : devices)
  {
    JudgeSource(device);
    const Source& source = m_sources.at(device);
    isAllEnded = isAllEnded && (source.isGone || source.isComplete);
    isAnyWhole = isAnyWhole || source.isComplete;
  }
  if (isAllEnded)
  {
    // Whole as far as it goes. Something that was missing on the way makes it incomplete all the same: a manifest that
    // could not be read may have named more.
    Conclude(m_hadMissing ? BackupVerdict::Incomplete : (isAnyWhole ? AgainstCheckpoint() : BackupVerdict::Unknown));
  }
  else if ((m_hadMissing || m_hadUnanswered) && m_parts.port.MonotonicNanoseconds() - m_lastProgressNanoseconds > RESTORE_STILL_NANOSECONDS)
  {
    Conclude(BackupVerdict::Incomplete);
  }
}

void Restoring::KeepNote(std::function<void(bool)>&& _onKept) noexcept
{
  if (!m_note)
  {
    _onKept(false);
    return;
  }
  auto bytes = Encoding::WriteRecoveryNote(*m_note);
  if (!bytes)
  {
    _onKept(false);
    return;
  }
  m_isKeeping = true;
  m_parts.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_RECOVERY_NOTE, .bytes = std::move(bytes)}});
      return plan;
    },
    [this, onKept = std::move(_onKept)](CommitEnd&& _end)
    {
      m_isKeeping = false;
      onKept(PCode::EffectOf(_end.outcome) == PCode::Effect::Done);
    });
}

void Restoring::Conclude(Encoding::BackupVerdict _verdict) noexcept
{
  if (!m_note)
  {
    return;
  }
  const Encoding::RecoveryNote before = *m_note;
  m_note->verdict = _verdict;
  m_note->isReadOnly = _verdict != BackupVerdict::Verified;
  m_note->withoutContentCount = static_cast<std::uint32_t>(m_withoutContent.size());
  static_cast<void>(AddLocks());
  // The device goes on by what the store keeps, and only once it keeps it: so a power cut never finds it writing under
  // a verdict that was lost.
  KeepNote(
    [this, before](bool _isKept)
    {
      if (!_isKept)
      {
        *m_note = before; // judged again at the next turn
        return;
      }
      if (!m_note->isReadOnly)
      {
        m_parts.identity.isReadOnly = false;
        Close();
      }
    });
}

void Restoring::Close() noexcept
{
  m_readers.clear();
  m_sources.clear();
  m_events.clear();
  m_eventNames.clear();
  m_checkpointHeads.reset();
  m_withoutContent.clear();
  m_isOpen = false;
  m_isOpening = false;
  m_stretchCount = 0;
  m_saidWithoutContentCount = 0;
  m_carriedBytes = 0;
  m_parts.sessions.SetQuiet(false);
}

// ── The desk ──

bool Restoring::IsAskedHere(const Encoding::BackupRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::AskBeginRecovery>(_request) || std::holds_alternative<Encoding::AskReadBackup>(_request) ||
         std::holds_alternative<Encoding::AskRecoveryState>(_request) || std::holds_alternative<Encoding::AskRecover>(_request) ||
         std::holds_alternative<Encoding::AskContinueFromBackup>(_request) || std::holds_alternative<Encoding::AskStopRecovery>(_request);
}

Encoding::RecoveryState Restoring::State() const noexcept
{
  Encoding::RecoveryState state;
  if (!m_note)
  {
    return state;
  }
  state.verdict = m_note->verdict;
  state.isReadOnly = m_note->isReadOnly;
  state.lockRecordCount = static_cast<std::uint32_t>(m_note->locks.size());
  state.areLocksCut = m_note->areLocksCut;
  state.withoutContentCount = m_note->withoutContentCount;
  state.stage = m_note->verdict == BackupVerdict::NotYet ? Encoding::RecoveryStage::Restoring : Encoding::RecoveryStage::Done;
  if (!m_readers.empty() && !m_readers.front()->IsReached() && m_note->verdict == BackupVerdict::NotYet)
  {
    state.trouble = Encoding::BackupTrouble::Unreachable;
  }
  for (const auto& [device, source] : m_sources)
  {
    if (source.isLoaded && state.devices.size() < Encoding::RECOVERY_DEVICES_MAX)
    {
      state.devices.push_back({.device = device,
                               .generation = source.manifest.generation,
                               .takenAtNanoseconds = source.manifest.takenAtNanoseconds,
                               .isProven = source.isProven,
                               .lockRecordCount = static_cast<std::uint32_t>(source.manifest.lockRecords.size())});
    }
  }
  const Rules::JudgedLog& judged = m_parts.identity.log.Judged();
  for (const Crypto::Hash256& member : m_parts.identity.log.Members())
  {
    if (member != m_parts.identity.Self() && !Rules::StandingOf(judged, member).isRemoved &&
        state.toRemove.size() < Encoding::RECOVERY_DEVICES_MAX)
    {
      state.toRemove.push_back(member);
    }
  }
  std::ranges::sort(state.toRemove);
  std::ranges::copy_if(state.toRemove, std::back_inserter(state.suspended),
                       [this](const Crypto::Hash256& _device) { return IsSuspendedOnly(_device); });
  return state;
}

void Restoring::Serve(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  if (std::holds_alternative<Encoding::AskRecoveryState>(_request))
  {
    _onAnswer(Done(State()));
    return;
  }
  if (!std::holds_alternative<Encoding::AskContinueFromBackup>(_request) || !m_note || !m_note->isReadOnly)
  {
    // A device is no machine that comes back, and one that is not reading has nothing to go on from.
    _onAnswer(Refused(static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
    return;
  }
  if (m_isKeeping)
  {
    _onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  // The person's decision, and nothing else ends the reading of a backup that is not verified.
  const Encoding::RecoveryNote before = *m_note;
  m_note->isReadOnly = false;
  if (m_note->verdict == BackupVerdict::NotYet)
  {
    m_note->verdict = m_hadMissing || m_hadUnanswered ? BackupVerdict::Incomplete : BackupVerdict::Unknown;
    m_note->withoutContentCount = static_cast<std::uint32_t>(m_withoutContent.size());
  }
  // The reading ends here, so what is proven by now is the last that brings locks.
  ProveSources();
  static_cast<void>(AddLocks());
  KeepNote(
    [this, before, onAnswer = std::move(_onAnswer)](bool _isKept)
    {
      if (!_isKept)
      {
        *m_note = before;
        onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}});
        return;
      }
      m_parts.identity.isReadOnly = false;
      Close();
      onAnswer(Done(State()));
    });
}

} // namespace Neuron::BrokerCore
