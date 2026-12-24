// Tests/BrokerCoreTests/NodeStoreStandIn.h
//
// A storage node's store, for tests of the node's broker: it keeps everything in memory. The real one is
// ObjectStoreCore/NodeKeeper.h, with its own tests.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/HashKind.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/Keys.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCoreTests
{

/// A node's store that keeps everything in memory, and does what the real one does with a whole item in one piece.
struct StoreOfANode
{
  struct Item
  {
    Bytes bytes;
    std::set<Hash256> senders;
  };

  [[nodiscard]] std::optional<Encoding::NodeStoreAnswer> Serve(const Encoding::NodeStoreCall& _call)
  {
    if (isFailing)
    {
      return std::nullopt;
    }
    if (const auto* have = std::get_if<Encoding::NodeStoreHave>(&_call))
    {
      Encoding::NodeHaveAnswer answer;
      for (const Encoding::NodeItemName& item : have->items)
      {
        const auto found = items.find({have->holding, item});
        answer.isThere.push_back(found != items.end() && found->second.senders.contains(have->sender));
      }
      return answer;
    }
    if (const auto* put = std::get_if<Encoding::NodeStorePut>(&_call))
    {
      if (Encoding::NameOfNodeItem(put->put.item.kind, put->put.bytes) != put->put.item.name)
      {
        return Encoding::NodePutAnswer{.status = Encoding::NodeStatus::WrongName, .nextOffsetBytes = 0};
      }
      if (put->put.bytes.size() > put->roomBytes)
      {
        return Encoding::NodePutAnswer{.status = Encoding::NodeStatus::NoRoom, .nextOffsetBytes = 0};
      }
      ++putCount;
      Item& item = items[{put->holding, put->put.item}];
      item.bytes = put->put.bytes;
      item.senders.insert(put->sender);
      return Encoding::NodePutAnswer{.status = Encoding::NodeStatus::Done, .nextOffsetBytes = put->put.itemBytes};
    }
    if (const auto* get = std::get_if<Encoding::NodeStoreGet>(&_call))
    {
      const auto found = items.find({get->holding, get->get.item});
      if (found == items.end() || (get->sender && !found->second.senders.contains(*get->sender)))
      {
        return Encoding::NodeGetAnswer{.status = Encoding::NodeStatus::NotThere, .itemBytes = 0, .bytes = {}};
      }
      Bytes bytes = found->second.bytes;
      if (spoiledKind == get->get.item.kind)
      {
        bytes.back() ^= 1u; // a node whose disk, or whose runner, changed what it keeps
      }
      return Encoding::NodeGetAnswer{
        .status = Encoding::NodeStatus::Done, .itemBytes = static_cast<std::uint32_t>(bytes.size()), .bytes = std::move(bytes)};
    }
    if (const auto* list = std::get_if<Encoding::NodeStoreList>(&_call))
    {
      Encoding::NodeListAnswer answer{.status = Encoding::NodeStatus::Done, .names = {}, .isLast = true};
      for (const auto& [key, item] : items)
      {
        if (key.first == list->holding && key.second.kind == list->list.kind)
        {
          answer.names.push_back(key.second.name);
        }
      }
      return answer;
    }
    if (const auto* keep = std::get_if<Encoding::NodeStoreKeepLog>(&_call))
    {
      std::vector<Encoding::SignedRecord>& log = logs[keep->holding];
      std::erase_if(log, [keep](const Encoding::SignedRecord& _event)
                    { return std::ranges::binary_search(keep->dropped, Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record)); });
      log.insert(log.end(), keep->events.begin(), keep->events.end());
      Microsoft::VisualStudio::CppUnitTestFramework::Assert::AreEqual(keep->events.size(), keep->layers.size());
      layers.insert(layers.end(), keep->layers.begin(), keep->layers.end());
      return Encoding::NodeLogKept{.status = Encoding::NodeStatus::Done};
    }
    if (const auto* used = std::get_if<Encoding::NodeStoreUsed>(&_call))
    {
      Encoding::NodeUsedAnswer answer{.status = Encoding::NodeStatus::Done, .usedBytes = {}};
      for (const Hash256& sender : used->senders)
      {
        std::uint64_t bytes = 0;
        for (const auto& [key, item] : items)
        {
          bytes += key.first == used->holding && item.senders.contains(sender) ? item.bytes.size() : 0;
        }
        answer.usedBytes.push_back(bytes);
      }
      return answer;
    }
    const auto& read = std::get<Encoding::NodeStoreReadLog>(_call);
    const std::vector<Encoding::SignedRecord>& log = logs[read.holding];
    // Two at a time, so that a log takes several calls.
    Encoding::NodeLogReadAnswer answer{.status = Encoding::NodeStatus::Done, .events = {}, .isLast = true};
    std::size_t index = 0;
    if (read.after)
    {
      const auto after = std::ranges::find_if(log, [&read](const Encoding::SignedRecord& _event)
                                              { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record) == *read.after; });
      if (after == log.end())
      {
        return Encoding::NodeLogReadAnswer{.status = Encoding::NodeStatus::NotThere, .events = {}, .isLast = false};
      }
      index = static_cast<std::size_t>(after - log.begin()) + 1;
    }
    for (; index < log.size(); ++index)
    {
      if (answer.events.size() == 2)
      {
        answer.isLast = false;
        break;
      }
      answer.events.push_back(log[index]);
    }
    return answer;
  }

  std::map<std::pair<Hash256, Encoding::NodeItemName>, Item> items;
  std::map<Hash256, std::vector<Encoding::SignedRecord>> logs;
  std::vector<std::uint8_t> layers; // of every event that was kept, as they came
  bool isFailing = false;
  std::size_t putCount = 0;
  /// Items of this kind are given back with a bit changed.
  std::optional<Encoding::NodeItemKind> spoiledKind;
};

[[nodiscard]] inline Bytes SignedByAll(const Hash256& _subject, const std::vector<TestKey>& _keys)
{
  Encoding::SignatureRecord all{.subject = _subject, .groups = {}};
  for (const TestKey& key : _keys)
  {
    all.groups.push_back(Encoding::ReadSignatureRecord(key.Sign(_subject))->groups.at(0));
  }
  std::ranges::sort(all.groups, {}, &Encoding::GroupSignature::keyGroup);
  return *Encoding::WriteSignatureRecord(all);
}

} // namespace Neuron::BrokerCoreTests
