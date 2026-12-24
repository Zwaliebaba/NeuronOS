// Tests/ObjectStoreCoreTests/NodeKeeperTests.cpp
//
// A storage node's store (ADR-082): what it keeps and for whom, what a machine is told, how room is counted, and what is
// there after the power was cut.
#include "pch.h"
#include "CppUnitTest.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/NodeRecord.h"
#include "ObjectStoreCore/NodeKeeper.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Platform/UdpAddress.h"
#include "Tests/ObjectStoreCoreTests/StoreClient.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::NodeItemKind;
using Encoding::NodeItemName;
using Encoding::NodeStatus;
using ObjectStoreCore::NodeKeeper;

inline constexpr std::uint64_t ROOM_BYTES = std::uint64_t{64} << 20u;

[[nodiscard]] Crypto::Hash256 Named(std::uint8_t _fill)
{
  Crypto::Hash256 name{};
  name.fill(_fill);
  return name;
}

[[nodiscard]] Crypto::Hash256 Holding()
{
  return Named(0x11);
}
[[nodiscard]] Crypto::Hash256 OtherHolding()
{
  return Named(0x12);
}
[[nodiscard]] Crypto::Hash256 Laptop()
{
  return Named(0x21);
}
[[nodiscard]] Crypto::Hash256 Center()
{
  return Named(0x22);
}

[[nodiscard]] Bytes Content(std::size_t _size, std::uint8_t _seed)
{
  Bytes bytes(_size);
  for (std::size_t index = 0; index < _size; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>(_seed + index * 7 + (index >> 9u));
  }
  return bytes;
}

/// Key events for the holding's log and names to drop from it, as the node's broker hands them over. The events are of
/// one of the rules' layers: of the devices unless the test says otherwise.
[[nodiscard]] Encoding::NodeStoreKeepLog Kept(std::vector<Encoding::SignedRecord> _events, std::vector<Crypto::Hash256> _dropped,
                                              std::uint8_t _layer = 2)
{
  std::vector<std::uint8_t> layers(_events.size(), _layer);
  return {.holding = Holding(), .events = std::move(_events), .layers = std::move(layers), .dropped = std::move(_dropped)};
}

[[nodiscard]] NodeItemName NameOf(NodeItemKind _kind, const Bytes& _item)
{
  return {.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _item)};
}

/// A machine with a node's store on it, which the test asks as a broker would.
class Node
{
public:
  Node()
    : m_choices(7),
      m_simulation(m_choices)
  {
    const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, 9}, 0);
    m_machine = m_simulation.AddMachine({&address, 1});
    m_simulation.AddInstallation(m_machine, INSTALLATION);
    m_simulation.AddProgram("ByHand", {});
    SwitchOn();
  }

  void SwitchOn()
  {
    m_port = &m_simulation.PortOf(m_simulation.Launch(m_machine, "ByHand", {}));
    Assert::IsTrue(m_port->OpenInstallation(TextBytes(INSTALLATION)).has_value());
    m_keeper = std::make_unique<NodeKeeper>(*m_port);
  }

  void CutPower()
  {
    m_keeper.reset();
    m_simulation.CutPower(m_machine);
  }

  /// Asks, and waits for the answer.
  [[nodiscard]] Encoding::NodeStoreAnswer Ask(Encoding::NodeStoreCall _call)
  {
    const std::uint64_t token = ++m_token;
    m_keeper->Serve(token, std::move(_call));
    Encoding::NodeStoreAnswer answer{};
    bool isAnswered = false;
    for (int turn = 0; turn < 10'000 && !isAnswered; ++turn)
    {
      m_keeper->Turn();
      std::vector<NodeKeeper::Served> served = m_keeper->TakeServed();
      if (!served.empty())
      {
        Assert::IsTrue(served.front().token == token, L"an answer came for another call");
        answer = std::move(served.front().answer);
        isAnswered = true;
      }
      else
      {
        Assert::IsFalse(m_keeper->Failure().has_value(), L"the node's store failed");
        const Platform::Event event = m_port->Wait(Platform::WAIT_FOREVER);
        Assert::IsTrue(m_keeper->Handle(event), L"an event was not the store's");
      }
    }
    Assert::IsTrue(isAnswered, L"the node did not answer");
    return answer;
  }

  /// Sends an item whole, piece by piece, and says how the last piece was answered.
  [[nodiscard]] Encoding::NodePutAnswer Put(const Crypto::Hash256& _sender, const NodeItemName& _name, const Bytes& _item,
                                            std::uint64_t _roomBytes = ROOM_BYTES, const Crypto::Hash256& _holding = Holding())
  {
    Encoding::NodePutAnswer answer;
    for (std::size_t offset = 0; offset < _item.size(); offset += Encoding::NODE_PIECE_BYTES_MAX)
    {
      const std::size_t size = std::min(Encoding::NODE_PIECE_BYTES_MAX, _item.size() - offset);
      answer = std::get<Encoding::NodePutAnswer>(
        Ask(Encoding::NodeStorePut{.holding = _holding,
                                   .sender = _sender,
                                   .roomBytes = _roomBytes,
                                   .put = {.item = _name,
                                           .itemBytes = static_cast<std::uint32_t>(_item.size()),
                                           .offsetBytes = static_cast<std::uint32_t>(offset),
                                           .bytes = Bytes(_item.begin() + static_cast<std::ptrdiff_t>(offset),
                                                          _item.begin() + static_cast<std::ptrdiff_t>(offset + size))}}));
      if (answer.status != NodeStatus::Done || answer.nextOffsetBytes == _item.size())
      {
        break;
      }
    }
    return answer;
  }

  [[nodiscard]] bool Has(const Crypto::Hash256& _sender, const NodeItemName& _name, const Crypto::Hash256& _holding = Holding())
  {
    return std::get<Encoding::NodeHaveAnswer>(Ask(Encoding::NodeStoreHave{.holding = _holding, .sender = _sender, .items = {_name}}))
      .isThere.at(0);
  }

  /// The item as the node gives it, or nothing.
  [[nodiscard]] std::optional<Bytes> Get(const std::optional<Crypto::Hash256>& _sender, const NodeItemName& _name)
  {
    Bytes item;
    for (std::uint32_t offset = 0;; offset += static_cast<std::uint32_t>(Encoding::NODE_PIECE_BYTES_MAX))
    {
      const auto answer = std::get<Encoding::NodeGetAnswer>(
        Ask(Encoding::NodeStoreGet{.holding = Holding(), .sender = _sender, .get = {.item = _name, .offsetBytes = offset}}));
      if (answer.status != NodeStatus::Done)
      {
        return std::nullopt;
      }
      item.insert(item.end(), answer.bytes.begin(), answer.bytes.end());
      if (item.size() >= answer.itemBytes)
      {
        return item;
      }
    }
  }

  [[nodiscard]] std::vector<Crypto::Hash256> Listed(NodeItemKind _kind, const std::optional<Crypto::Hash256>& _after = std::nullopt)
  {
    return std::get<Encoding::NodeListAnswer>(Ask(Encoding::NodeStoreList{.holding = Holding(), .list = {.kind = _kind, .after = _after}}))
      .names;
  }

  [[nodiscard]] std::vector<Encoding::SignedRecord> Log()
  {
    return std::get<Encoding::NodeLogReadAnswer>(Ask(Encoding::NodeStoreReadLog{.holding = Holding(), .after = {}})).events;
  }

  [[nodiscard]] std::vector<Bytes> Stored() const
  {
    return m_simulation.StoreRecords(m_machine, INSTALLATION, Encoding::NODE_STORE_NAME);
  }

  /// Has the byte store hold a record that the keeper did not write, durably.
  void WriteByHand(const Encoding::NodeRecord& _record)
  {
    m_keeper.reset();
    const auto store = m_port->OpenStore(Encoding::NODE_STORE_NAME);
    Assert::IsTrue(store.has_value());
    for (;;)
    {
      if (std::holds_alternative<Platform::StoreOpened>(m_port->Wait(Platform::WAIT_FOREVER)))
      {
        break;
      }
    }
    Assert::IsTrue(m_port->Append(*store, *Encoding::WriteNodeRecord(_record)).has_value() && m_port->Flush(*store).has_value());
    Assert::IsTrue(std::holds_alternative<Platform::StoreDurable>(m_port->Wait(Platform::WAIT_FOREVER)));
    m_simulation.CutPower(m_machine);
  }

  [[nodiscard]] const NodeKeeper& Keeper() const
  {
    return *m_keeper;
  }

private:
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  Platform::Port* m_port = nullptr;
  std::unique_ptr<NodeKeeper> m_keeper;
  std::uint64_t m_token = 0;
};

[[nodiscard]] Encoding::SignedRecord Event(std::uint8_t _seed)
{
  return {.record = Content(40, _seed), .signatures = Content(70, static_cast<std::uint8_t>(_seed + 1))};
}

} // namespace

TEST_CLASS(NodeKeeperTests)
{
public:
  TEST_METHOD(AnItemInPiecesIsKeptAndGivenBack)
  {
    Node node;
    const Bytes item = Content(Encoding::NODE_PIECE_BYTES_MAX * 2 + 4567, 3);
    const NodeItemName name = NameOf(NodeItemKind::Chunk, item);
    Assert::IsFalse(node.Has(Laptop(), name));
    const auto put = node.Put(Laptop(), name, item);
    Assert::IsTrue(put.status == NodeStatus::Done && put.nextOffsetBytes == item.size());
    Assert::IsTrue(node.Has(Laptop(), name));
    Assert::IsTrue(node.Get(Laptop(), name) == item, L"the sender did not get back what it sent");
    Assert::IsTrue(node.Get(std::nullopt, name) == item, L"a reader did not get the item");
    Assert::AreEqual(std::size_t{4}, node.Stored().size(), L"three pieces and who sent them");
  }

  TEST_METHOD(AMachineIsToldOnlyOfWhatItSentItself)
  {
    Node node;
    const Bytes item = Content(5000, 9);
    const NodeItemName name = NameOf(NodeItemKind::Record, item);
    Assert::IsTrue(node.Put(Laptop(), name, item).status == NodeStatus::Done);
    Assert::IsFalse(node.Has(Center(), name), L"the center was told what the laptop stored");
    Assert::IsFalse(node.Get(Center(), name).has_value(), L"the center read what the laptop stored");
    Assert::IsFalse(node.Has(Laptop(), name, OtherHolding()), L"another holding has it too");
    // Once it has sent the bytes itself it is told, and the node still keeps one copy.
    Assert::IsTrue(node.Put(Center(), name, item).status == NodeStatus::Done);
    Assert::IsTrue(node.Has(Center(), name) && node.Get(Center(), name) == item);
    Assert::AreEqual(std::size_t{3}, node.Stored().size(), L"the item was stored a second time");
  }

  TEST_METHOD(BytesThatDoNotGiveTheNameAreNotKept)
  {
    Node node;
    const Bytes item = Content(3000, 1);
    NodeItemName name = NameOf(NodeItemKind::Manifest, item);
    // The same bytes under another kind have another name.
    name.kind = NodeItemKind::Chunk;
    Assert::IsTrue(node.Put(Laptop(), name, item).status == NodeStatus::WrongName);
    Assert::IsFalse(node.Has(Laptop(), name));
    Assert::IsTrue(node.Stored().empty());
    // And nobody gets to count as a sender by naming an item whose bytes it does not have.
    const NodeItemName real = NameOf(NodeItemKind::Manifest, item);
    Assert::IsTrue(node.Put(Laptop(), real, item).status == NodeStatus::Done);
    Bytes guess = item;
    guess[17] ^= 1u;
    Assert::IsTrue(node.Put(Center(), real, guess).status == NodeStatus::WrongName);
    Assert::IsFalse(node.Has(Center(), real));
  }

  TEST_METHOD(EachMachineFillsItsOwnRoomAndNoMore)
  {
    Node node;
    const Bytes first = Content(6000, 1);
    const Bytes second = Content(6000, 2);
    const std::uint64_t room = 10'000;
    Assert::IsTrue(node.Put(Laptop(), NameOf(NodeItemKind::Chunk, first), first, room).status == NodeStatus::Done);
    Assert::IsTrue(node.Put(Laptop(), NameOf(NodeItemKind::Chunk, second), second, room).status == NodeStatus::NoRoom,
                   L"the laptop went past its room");
    // What the laptop used is not the center's.
    Assert::IsTrue(node.Put(Center(), NameOf(NodeItemKind::Chunk, second), second, room).status == NodeStatus::Done);
    // An item that is there is counted as a note and not by its size. Room is asked for all of it all the same, so that
    // the answer does not tell the center what the laptop sent.
    Assert::IsTrue(node.Put(Center(), NameOf(NodeItemKind::Chunk, first), first, room).status == NodeStatus::NoRoom);
    Assert::IsTrue(node.Put(Center(), NameOf(NodeItemKind::Chunk, first), first, 2 * room).status == NodeStatus::Done);
    Assert::IsTrue(node.Has(Center(), NameOf(NodeItemKind::Chunk, first)));
    Assert::AreEqual(ObjectStoreCore::NODE_ITEM_ENTRY_BYTES + 6000 + ObjectStoreCore::NODE_SENT_ENTRY_BYTES,
                     node.Keeper().Index().UsedBytes(Holding(), Center()));
    // The node's person is told the same, of each machine that was asked about, and nothing of one that never sent.
    std::vector<Crypto::Hash256> senders{Laptop(), Center(), Crypto::HashOf(Crypto::HashKind::Chunk, Bytes{7})};
    std::ranges::sort(senders);
    const auto used = std::get<Encoding::NodeUsedAnswer>(node.Ask(Encoding::NodeStoreUsed{.holding = Holding(), .senders = senders}));
    Assert::IsTrue(used.status == NodeStatus::Done);
    Assert::AreEqual(senders.size(), used.usedBytes.size());
    for (std::size_t index = 0; index != senders.size(); ++index)
    {
      Assert::AreEqual(node.Keeper().Index().UsedBytes(Holding(), senders[index]), used.usedBytes[index]);
      Assert::AreEqual(senders[index] == Laptop() || senders[index] == Center(), used.usedBytes[index] != 0);
    }
  }

  TEST_METHOD(APieceOutOfPlaceIsRefusedAndAFirstPieceBeginsAgain)
  {
    Node node;
    const Bytes item = Content(Encoding::NODE_PIECE_BYTES_MAX + 100, 5);
    const NodeItemName name = NameOf(NodeItemKind::Chunk, item);
    const auto piece = [&](std::size_t _offset)
    {
      const std::size_t size = std::min(Encoding::NODE_PIECE_BYTES_MAX, item.size() - _offset);
      return Encoding::NodeStorePut{.holding = Holding(),
                                    .sender = Laptop(),
                                    .roomBytes = ROOM_BYTES,
                                    .put = {.item = name,
                                            .itemBytes = static_cast<std::uint32_t>(item.size()),
                                            .offsetBytes = static_cast<std::uint32_t>(_offset),
                                            .bytes = Bytes(item.begin() + static_cast<std::ptrdiff_t>(_offset),
                                                           item.begin() + static_cast<std::ptrdiff_t>(_offset + size))}};
    };
    auto answer = std::get<Encoding::NodePutAnswer>(node.Ask(piece(Encoding::NODE_PIECE_BYTES_MAX)));
    Assert::IsTrue(answer.status == NodeStatus::OutOfPlace && answer.nextOffsetBytes == 0, L"a second piece came first");
    answer = std::get<Encoding::NodePutAnswer>(node.Ask(piece(0)));
    Assert::IsTrue(answer.status == NodeStatus::Done && answer.nextOffsetBytes == Encoding::NODE_PIECE_BYTES_MAX);
    Assert::IsFalse(node.Has(Laptop(), name), L"half an item is there");
    // It begins again, and then goes to the end.
    answer = std::get<Encoding::NodePutAnswer>(node.Ask(piece(0)));
    Assert::IsTrue(answer.status == NodeStatus::Done);
    answer = std::get<Encoding::NodePutAnswer>(node.Ask(piece(Encoding::NODE_PIECE_BYTES_MAX)));
    Assert::IsTrue(answer.status == NodeStatus::Done && answer.nextOffsetBytes == item.size());
    Assert::IsTrue(node.Get(Laptop(), name) == item);
  }

  TEST_METHOD(WhatWasAnsweredIsThereAfterThePowerWasCut)
  {
    Node node;
    const Bytes item = Content(Encoding::NODE_PIECE_BYTES_MAX + 9, 4);
    const NodeItemName name = NameOf(NodeItemKind::Chunk, item);
    Assert::IsTrue(node.Put(Laptop(), name, item).status == NodeStatus::Done);
    Assert::IsTrue(std::get<Encoding::NodeLogKept>(node.Ask(Kept({Event(1)}, {}))).status == NodeStatus::Done);
    node.CutPower();
    node.SwitchOn();
    Assert::IsTrue(node.Has(Laptop(), name) && node.Get(Laptop(), name) == item);
    Assert::IsTrue(node.Log() == std::vector{Event(1)});
    // Its room is counted again from what is stored.
    const Bytes more = Content(500, 8);
    Assert::IsTrue(node.Put(Laptop(), NameOf(NodeItemKind::Chunk, more), more, item.size() + 300).status == NodeStatus::NoRoom);
  }

  TEST_METHOD(AnItemThatACrashCutOffIsThereForNobody)
  {
    Node node;
    const Bytes item = Content(Encoding::NODE_PIECE_BYTES_MAX + 9, 6);
    const NodeItemName name = NameOf(NodeItemKind::Chunk, item);
    // Its first piece alone, and then one that is whole but that nobody is noted to have sent.
    node.WriteByHand(Encoding::NodeItemPiece{.holding = Holding(),
                                             .item = name,
                                             .itemBytes = static_cast<std::uint32_t>(item.size()),
                                             .offsetBytes = 0,
                                             .bytes = Bytes(item.begin(), item.begin() + Encoding::NODE_PIECE_BYTES_MAX)});
    const Bytes small = Content(700, 2);
    const NodeItemName smallName = NameOf(NodeItemKind::Head, small);
    node.SwitchOn();
    node.WriteByHand(Encoding::NodeItemPiece{
      .holding = Holding(), .item = smallName, .itemBytes = static_cast<std::uint32_t>(small.size()), .offsetBytes = 0, .bytes = small});
    node.SwitchOn();
    Assert::IsFalse(node.Has(Laptop(), name) || node.Get(std::nullopt, name).has_value(), L"half an item is given");
    Assert::IsFalse(node.Has(Laptop(), smallName));
    Assert::IsTrue(node.Listed(NodeItemKind::Head).empty(), L"an item nobody sent whole is listed");
    // Both can be sent again.
    Assert::IsTrue(node.Put(Laptop(), name, item).status == NodeStatus::Done && node.Get(Laptop(), name) == item);
    Assert::IsTrue(node.Put(Laptop(), smallName, small).status == NodeStatus::Done);
    Assert::IsTrue(node.Listed(NodeItemKind::Head) == std::vector{smallName.name});
  }

  TEST_METHOD(ItemsOfAKindAreListedInOrder)
  {
    Node node;
    std::vector<Crypto::Hash256> heads;
    for (std::uint8_t seed = 1; seed <= 5; ++seed)
    {
      const Bytes head = Content(100, seed);
      heads.push_back(Encoding::NameOfNodeItem(NodeItemKind::Head, head));
      Assert::IsTrue(node.Put(Laptop(), {.kind = NodeItemKind::Head, .name = heads.back()}, head).status == NodeStatus::Done);
    }
    const Bytes other = Content(100, 9);
    Assert::IsTrue(node.Put(Laptop(), NameOf(NodeItemKind::Record, other), other).status == NodeStatus::Done);
    std::ranges::sort(heads);
    Assert::IsTrue(node.Listed(NodeItemKind::Head) == heads);
    Assert::IsTrue(node.Listed(NodeItemKind::Head, heads[2]) == std::vector(heads.begin() + 3, heads.end()));
    Assert::IsTrue(node.Listed(NodeItemKind::KeyGrant).empty());
  }

  TEST_METHOD(KeyEventsAreKeptInOrderAndDroppedByName)
  {
    Node node;
    const auto keep = [&](std::vector<Encoding::SignedRecord> _events, std::vector<Crypto::Hash256> _dropped)
    { return std::get<Encoding::NodeLogKept>(node.Ask(Kept(std::move(_events), std::move(_dropped)))).status; };
    Assert::IsTrue(keep({Event(1), Event(3)}, {}) == NodeStatus::Done);
    Assert::IsTrue(keep({Event(5), Event(1)}, {}) == NodeStatus::Done);
    Assert::IsTrue(node.Log() == std::vector{Event(1), Event(3), Event(5)}, L"an event is there twice, or out of order");
    Assert::IsTrue(keep({}, {ObjectStoreCore::NameOfLogEvent(Event(3))}) == NodeStatus::Done);
    Assert::IsTrue(node.Log() == std::vector{Event(1), Event(5)});
    node.CutPower();
    node.SwitchOn();
    Assert::IsTrue(node.Log() == std::vector{Event(1), Event(5)});
    // One that was dropped may come again, and is then the last.
    Assert::IsTrue(keep({Event(3)}, {}) == NodeStatus::Done);
    Assert::IsTrue(node.Log() == std::vector{Event(1), Event(5), Event(3)});
  }

  TEST_METHOD(ReviewAReaderOfTheLogMissesNoEventWhenAnotherIsDropped)
  {
    Node node;
    std::vector<Encoding::SignedRecord> events;
    for (std::uint8_t index = 0; index <= Encoding::NODE_EVENTS_MAX; ++index)
    {
      events.push_back(Event(index));
    }
    const Encoding::SignedRecord last = events.back();
    const Crypto::Hash256 first = ObjectStoreCore::NameOfLogEvent(events.front());
    events.pop_back();
    static_cast<void>(node.Ask(Kept(events, {})));
    static_cast<void>(node.Ask(Kept({last}, {})));

    // A reader takes the first part, a device's events have the node drop a spent one, and the reader reads on.
    auto part = std::get<Encoding::NodeLogReadAnswer>(node.Ask(Encoding::NodeStoreReadLog{.holding = Holding(), .after = {}}));
    Assert::IsFalse(part.isLast);
    std::vector<Encoding::SignedRecord> read = part.events;
    static_cast<void>(node.Ask(Kept({}, {first})));
    part = std::get<Encoding::NodeLogReadAnswer>(
      node.Ask(Encoding::NodeStoreReadLog{.holding = Holding(), .after = ObjectStoreCore::NameOfLogEvent(read.back())}));
    read.insert(read.end(), part.events.begin(), part.events.end());
    Assert::IsTrue(!part.isLast || std::ranges::find(read, last) != read.end(), L"the reader was told that it has the whole log");
  }

  TEST_METHOD(ReviewItemsThatWereBegunAndLeftKeepNobodyOut)
  {
    // Four machines begin a large item and are switched off.
    Node node;
    for (std::uint8_t index = 0; index < 4; ++index)
    {
      const Encoding::NodeStorePut begun{.holding = OtherHolding(),
                                         .sender = Named(static_cast<std::uint8_t>(0x31 + index)),
                                         .roomBytes = ROOM_BYTES,
                                         .put = {.item = {.kind = NodeItemKind::Chunk, .name = Named(0x77)},
                                                 .itemBytes = static_cast<std::uint32_t>(Encoding::NODE_ITEM_BYTES_MAX),
                                                 .offsetBytes = 0,
                                                 .bytes = Content(Encoding::NODE_PIECE_BYTES_MAX, 1)}};
      Assert::IsTrue(std::get<Encoding::NodePutAnswer>(node.Ask(begun)).status == NodeStatus::Done);
    }
    const Bytes item = Content(5000, 9);
    Assert::IsTrue(node.Put(Laptop(), NameOf(NodeItemKind::Record, item), item).status == NodeStatus::Done,
                   L"a machine can store nothing because others stopped halfway");
  }

  TEST_METHOD(ReviewRoomSaysNothingOfWhatAnotherMachineSent)
  {
    // The center's room is too small for the item. Whether the laptop has sent it must make no difference to the answer.
    Node node;
    const Bytes item = Content(5000, 9);
    const NodeItemName name = NameOf(NodeItemKind::Record, item);
    const auto absent = node.Put(Center(), name, item, 1000);
    Assert::IsTrue(node.Put(Laptop(), name, item).status == NodeStatus::Done);
    const auto held = node.Put(Center(), name, item, 1000);
    Assert::IsTrue(absent == held, L"the center learns that somebody else sent the item");
  }

  TEST_METHOD(OneMachinesTinyItemsFillItsShareOfTheIndexAndNobodyElses)
  {
    // The index by itself, since it takes some hundred thousand items: no byte store is needed to count them.
    ObjectStoreCore::NodeIndex index;
    std::uint64_t count = 0;
    while (index.HasRoomForItem(Laptop()))
    {
      Crypto::Hash256 name{};
      for (std::size_t octet = 0; octet < sizeof(count); ++octet)
      {
        name[octet] = static_cast<std::uint8_t>(count >> (8 * octet));
      }
      const NodeItemName item{.kind = NodeItemKind::Record, .name = name};
      Assert::IsTrue(
        index.Take(Encoding::NodeItemPiece{.holding = Holding(), .item = item, .itemBytes = 1, .offsetBytes = 0, .bytes = {1}}, {}));
      Assert::IsTrue(index.Take(Encoding::NodeItemSent{.holding = Holding(), .sender = Laptop(), .item = item}, {}));
      ++count;
      Assert::IsTrue(count < 1'000'000, L"a machine's share has no end");
    }
    Assert::IsTrue(index.HasRoomForItem(Center()));
    const std::vector<Encoding::SignedRecord> events{Event(1)};
    const std::vector<std::uint8_t> layers{1};
    Assert::IsTrue(index.HasRoomForEvents(Holding(), events, layers, {}));
    Assert::IsTrue(index.HasRoomForEvents(OtherHolding(), events, layers, {}));
  }

  TEST_METHOD(ReviewARemovalIsKeptWhenWhatItMakesSpentFilledTheLog)
  {
    // A stolen root key has signed large events until the holding's log is full. The event that replaces the key makes
    // them spent, and they are dropped with it.
    Node node;
    std::vector<Crypto::Hash256> dropped;
    for (std::uint32_t index = 0;; ++index)
    {
      Encoding::SignedRecord large{.record = Content(Encoding::KEY_EVENT_BYTES_MAX, 1), .signatures = Content(70, 2)};
      large.record[0] = static_cast<std::uint8_t>(index);
      large.record[1] = static_cast<std::uint8_t>(index >> 8u);
      const Crypto::Hash256 name = ObjectStoreCore::NameOfLogEvent(large);
      if (std::get<Encoding::NodeLogKept>(node.Ask(Kept({std::move(large)}, {}))).status != NodeStatus::Done)
      {
        break;
      }
      dropped.push_back(name);
    }
    std::ranges::sort(dropped);
    const Encoding::SignedRecord replacement{.record = Content(Encoding::KEY_EVENT_BYTES_MAX, 3), .signatures = Content(70, 4)};
    Assert::IsTrue(std::get<Encoding::NodeLogKept>(node.Ask(Kept({replacement}, dropped))).status == NodeStatus::Done,
                   L"the node refuses the event that frees the room");
  }

  TEST_METHOD(AFullLayerOfTheLogKeepsNoEventOfAnotherLayerOut)
  {
    // Events that add devices fill their layer. The event that replaces the root key that signed them is of another.
    Node node;
    for (std::uint32_t index = 0;; ++index)
    {
      Encoding::SignedRecord large{.record = Content(Encoding::KEY_EVENT_BYTES_MAX, 1), .signatures = Content(70, 2)};
      large.record[0] = static_cast<std::uint8_t>(index);
      large.record[1] = static_cast<std::uint8_t>(index >> 8u);
      if (std::get<Encoding::NodeLogKept>(node.Ask(Kept({std::move(large)}, {}))).status != NodeStatus::Done)
      {
        break;
      }
      Assert::IsTrue(index < 10'000, L"a layer has no end");
    }
    const Encoding::SignedRecord replacement{.record = Content(Encoding::KEY_EVENT_BYTES_MAX, 3), .signatures = Content(70, 4)};
    Assert::IsTrue(std::get<Encoding::NodeLogKept>(node.Ask(Kept({replacement}, {}))).status == NodeStatus::NoRoom);
    Assert::IsTrue(std::get<Encoding::NodeLogKept>(node.Ask(Kept({replacement}, {}, 1))).status == NodeStatus::Done);
    // And it is there after the power was cut, in its layer.
    node.CutPower();
    node.SwitchOn();
    const Encoding::SignedRecord another{.record = Content(Encoding::KEY_EVENT_BYTES_MAX, 5), .signatures = Content(70, 6)};
    Assert::IsTrue(std::get<Encoding::NodeLogKept>(node.Ask(Kept({another}, {}))).status == NodeStatus::NoRoom);
    Assert::IsTrue(std::get<Encoding::NodeLogKept>(node.Ask(Kept({another}, {}, 1))).status == NodeStatus::Done);
  }
};

} // namespace Neuron::ObjectStoreCoreTests
