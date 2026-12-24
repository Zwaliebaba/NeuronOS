// BrokerCore/BackupEgress.cpp
#include "pch.h"
#include "BrokerCore/BackupEgress.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/StoreRecord.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

/// Whether the bytes are an item of that kind as its own reader takes it, under the name the request says.
[[nodiscard]] bool IsWhatItSays(const Encoding::NodePut& _put, std::span<const std::uint8_t> _wholeItem) noexcept
{
  if (_wholeItem.empty() || _wholeItem.size() != _put.itemBytes || Encoding::NameOfNodeItem(_put.item.kind, _wholeItem) != _put.item.name)
  {
    return false;
  }
  switch (_put.item.kind)
  {
  case Encoding::NodeItemKind::Chunk:
    // A chunk of the null scheme is no chunk (ADR-073): content that is not encrypted never leaves.
    return Encoding::IsItemWellFormed(Encoding::ItemKind::Chunk, _wholeItem);
  case Encoding::NodeItemKind::Manifest:
    return Encoding::IsItemWellFormed(Encoding::ItemKind::Manifest, _wholeItem);
  case Encoding::NodeItemKind::Component:
    return Encoding::IsItemWellFormed(Encoding::ItemKind::Component, _wholeItem);
  case Encoding::NodeItemKind::EpochRecord:
    return Encoding::IsItemWellFormed(Encoding::ItemKind::EpochRecord, _wholeItem);
  case Encoding::NodeItemKind::KeyGrant:
    return Encoding::IsItemWellFormed(Encoding::ItemKind::KeyGrant, _wholeItem);
  case Encoding::NodeItemKind::Record:
    return Encoding::ReadBackupRecord(_wholeItem).has_value();
  case Encoding::NodeItemKind::Change:
    return Encoding::ReadChange(_wholeItem).has_value();
  case Encoding::NodeItemKind::Head:
    return Encoding::ReadBackupHead(_wholeItem).has_value();
  case Encoding::NodeItemKind::RecoveryKeyLocks:
    return Encoding::ReadRecoveryKeyLocks(_wholeItem).has_value();
  }
  return false;
}

} // namespace

std::uint8_t LayerOfKeyEvent(const Encoding::SignedRecord& _event) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event.record);
  Rules::KeyEventKind kind = Rules::KeyEventKind::AddDevice; // every kind not named here is in the layer of the devices
  if (event && std::holds_alternative<Encoding::Inception>(event->body))
  {
    kind = Rules::KeyEventKind::Inception;
  }
  else if (event && std::holds_alternative<Encoding::SwitchRootKeys>(event->body))
  {
    kind = Rules::KeyEventKind::Switch;
  }
  else if (event && std::holds_alternative<Encoding::ReplaceRootKey>(event->body))
  {
    kind = Rules::KeyEventKind::ReplaceRootKey;
  }
  return static_cast<std::uint8_t>(Rules::LayerOf(kind));
}

bool IsForCheckpoint(const Encoding::SignedRecord& _event) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event.record);
  return event && (LayerOfKeyEvent(_event) <= 1 || std::holds_alternative<Encoding::SetAlgorithms>(event->body));
}

bool MayLeaveForBackup(const Encoding::BackupBook& _book, const Crypto::Hash256& _node, const Encoding::NodeRequest& _request,
                       std::span<const std::uint8_t> _wholeItem) noexcept
{
  const auto named = std::ranges::find_if(_book.nodes, [&_node](const Encoding::NamedNode& _named)
                                          { return Encoding::NameOf(_named.keys).value_or(Crypto::Hash256{}) == _node; });
  if (named == _book.nodes.end())
  {
    return false;
  }
  const bool isCheckpoint = named->role == Encoding::NodeRole::Checkpoint;
  const auto isHead = [](const Encoding::NodeItemName& _item) { return _item.kind == Encoding::NodeItemKind::Head; };
  if (const auto* have = std::get_if<Encoding::NodeHave>(&_request))
  {
    return !isCheckpoint || std::ranges::all_of(have->items, isHead);
  }
  if (const auto* put = std::get_if<Encoding::NodePut>(&_request))
  {
    return (!isCheckpoint || isHead(put->item)) && IsWhatItSays(*put, _wholeItem);
  }
  if (const auto* get = std::get_if<Encoding::NodeGet>(&_request))
  {
    return !isCheckpoint || isHead(get->item);
  }
  if (const auto* log = std::get_if<Encoding::NodeLogPut>(&_request))
  {
    return !isCheckpoint || std::ranges::all_of(log->events, IsForCheckpoint);
  }
  // A device lists nothing, reads no log back and shows no permission: those are a restore's, which is not a device yet.
  return false;
}

bool MayLeaveForRestore(const Encoding::NodeRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::NodeShowPermit>(_request) || std::holds_alternative<Encoding::NodeLogRead>(_request) ||
         std::holds_alternative<Encoding::NodeList>(_request) || std::holds_alternative<Encoding::NodeGet>(_request) ||
         std::holds_alternative<Encoding::NodeShowProof>(_request);
}

} // namespace Neuron::BrokerCore
