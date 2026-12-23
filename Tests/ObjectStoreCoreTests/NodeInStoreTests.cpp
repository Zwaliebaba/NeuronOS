// Tests/ObjectStoreCoreTests/NodeInStoreTests.cpp
//
// A storage node's store inside the object store's process (ADR-082): the broker's call reaches it, it has a byte store of
// its own beside the device's, and what it answered is there after the power was cut.
#include "pch.h"
#include "CppUnitTest.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/NodeRecord.h"
#include "PCode/Outcome.h"
#include "Tests/ObjectStoreCoreTests/StoreClient.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::BrokerToStore;
using Encoding::NodeItemKind;
using Encoding::NodeItemName;
using Encoding::NodeStatus;
using Encoding::RuntimeToStore;

inline constexpr std::uint64_t ROOM_BYTES = std::uint64_t{1} << 20u;

[[nodiscard]] Step AskNode(const Encoding::NodeStoreCall& _call)
{
  const auto bytes = Encoding::WriteNodeStoreCall(_call);
  Assert::IsTrue(bytes.has_value());
  return BrokerToStore{Encoding::ServeNode{.call = *bytes}};
}

[[nodiscard]] Encoding::NodeStoreAnswer NodeAnswerOf(const Encoding::BrokerToStoreAnswer& _answer)
{
  Assert::IsTrue(_answer.outcome == PCode::Outcome::Done, L"the node's call was refused");
  const auto* served = _answer.results ? std::get_if<Encoding::NodeServed>(&*_answer.results) : nullptr;
  Assert::IsTrue(served != nullptr, L"the answer is of another call");
  const auto answer = Encoding::ReadNodeStoreAnswer(served->answer);
  Assert::IsTrue(answer.has_value(), L"the node's answer does not read");
  return *answer;
}

[[nodiscard]] Step PutWhole(const Hash256& _holding, const Hash256& _sender, const NodeItemName& _name, const Bytes& _item)
{
  return AskNode(Encoding::NodeStorePut{
    .holding = _holding,
    .sender = _sender,
    .roomBytes = ROOM_BYTES,
    .put = {.item = _name, .itemBytes = static_cast<std::uint32_t>(_item.size()), .offsetBytes = 0, .bytes = _item}});
}

} // namespace

TEST_CLASS(NodeInStoreTests)
{
public:
  TEST_METHOD(TheBrokersCallReachesTheNodesStoreAndItsAnswerOutlivesAPowerCut)
  {
    const Hash256 holding = Name(0x31);
    const Hash256 laptop = Name(0x32);
    const Bytes item = ChunkOf("kept for another household");
    const NodeItemName name{.kind = NodeItemKind::Chunk, .name = Encoding::NameOfNodeItem(NodeItemKind::Chunk, item)};
    const Step get = AskNode(Encoding::NodeStoreGet{.holding = holding, .sender = laptop, .get = {.item = name, .offsetBytes = 0}});

    Machine machine(3);
    machine.Start({get, PutWhole(holding, laptop, name, item), get}, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
    Assert::IsFalse(machine.Told().isBroken);
    const auto& first = machine.Told().brokerAnswers;
    Assert::IsTrue(std::get<Encoding::NodeGetAnswer>(NodeAnswerOf(first.at(0))).status == NodeStatus::NotThere);
    Assert::IsTrue(std::get<Encoding::NodePutAnswer>(NodeAnswerOf(first.at(1))).status == NodeStatus::Done);
    Assert::IsTrue(std::get<Encoding::NodeGetAnswer>(NodeAnswerOf(first.at(2))).bytes == item);
    // The node's records are in a byte store of their own, and the device's store holds none of them.
    Assert::IsFalse(machine.Simulation().StoreRecords(machine.Number(), INSTALLATION, Encoding::NODE_STORE_NAME).empty());
    Assert::IsTrue(machine.Stored().empty());

    machine.SwitchOff();
    machine.Start({get}, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
    const auto again = std::get<Encoding::NodeGetAnswer>(NodeAnswerOf(machine.Told().brokerAnswers.at(0)));
    Assert::IsTrue(again.status == NodeStatus::Done && again.bytes == item);
  }

  TEST_METHOD(TheDevicesOwnStoreWorksBesideTheNodes)
  {
    const Hash256 holding = Name(0x31);
    const Hash256 laptop = Name(0x32);
    const Bytes item = ChunkOf("theirs");
    const Bytes chunk = ChunkOf("ours");
    const NodeItemName name{.kind = NodeItemKind::Chunk, .name = Encoding::NameOfNodeItem(NodeItemKind::Chunk, item)};
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});

    Machine machine(4);
    // Not waiting for each: calls to the two stores are under way at once.
    machine.Start({RuntimeToStore{Encoding::KeepChunk{.object = Name(0x01), .chunk = chunk}}, PutWhole(holding, laptop, name, item),
                   BrokerToStore{Encoding::CommitEntries{{creation.entry}}},
                   AskNode(Encoding::NodeStoreGet{.holding = holding, .sender = laptop, .get = {.item = name, .offsetBytes = 0}}),
                   BrokerToStore{Encoding::ReadCreation{creation.name}}});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
    RequireAllDone(machine.Told());
    // The answers come as each store is done, so they are told apart by what they hold.
    std::size_t putCount = 0;
    std::size_t gotCount = 0;
    std::size_t ownCount = 0;
    for (const auto& answer : machine.Told().brokerAnswers)
    {
      if (!answer.results || !std::holds_alternative<Encoding::NodeServed>(*answer.results))
      {
        ++ownCount;
        continue;
      }
      const Encoding::NodeStoreAnswer served = NodeAnswerOf(answer);
      if (const auto* put = std::get_if<Encoding::NodePutAnswer>(&served))
      {
        putCount += put->status == NodeStatus::Done ? 1 : 0;
      }
      else if (const auto* got = std::get_if<Encoding::NodeGetAnswer>(&served))
      {
        gotCount += got->bytes == item ? 1 : 0;
      }
    }
    Assert::IsTrue(putCount == 1 && gotCount == 1 && ownCount == 2);
    Assert::IsFalse(machine.Stored().empty());
  }

  TEST_METHOD(ACallThatDoesNotReadIsRefused)
  {
    Machine machine(5);
    machine.Start({BrokerToStore{Encoding::ServeNode{.call = {0xFF, 0x00, 0x01}}}}, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
    const auto& answer = machine.Told().brokerAnswers.at(0);
    Assert::IsTrue(answer.outcome == PCode::Outcome::Rejected);
    // And nothing was opened for it.
    Assert::IsTrue(machine.Simulation().StoreRecords(machine.Number(), INSTALLATION, Encoding::NODE_STORE_NAME).empty());
  }
};

} // namespace Neuron::ObjectStoreCoreTests
