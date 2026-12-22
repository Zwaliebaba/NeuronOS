// Tests/GateCoreTests/LimitTests.cpp
//
// Who counts as one sender, which connection IDs are remembered, and who has room with the broker.
#include "pch.h"
#include "GateCore/MessageRoom.h"
#include "GateCore/OwnConnections.h"
#include "GateCore/Sender.h"
#include "Tests/GateCoreTests/GateSamples.h"

#include <cstddef>
#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::GateCoreTests
{
namespace
{

using GateCore::MessageRoom;
using GateCore::OwnConnections;
using GateCore::OwnRole;
using GateCore::Standing;

void Replied(OwnConnections& _own, Encoding::ConnectionId _answererId, const Encoding::PeerAddress& _to)
{
  _own.NoteSent(Encoding::ReplyDatagram{.starterId = 1, .answererId = _answererId, .place = {}, .piece = {}}, _to);
}

MessageRoom::Place PlaceOf(std::uint8_t _machine, Standing _standing, std::size_t _bytes = 100)
{
  return {.sender = GateCore::SenderOf(AddressOf(_machine)), .standing = _standing, .bytes = _bytes};
}

/// Takes places of this kind until there is no room, and says how many there were.
std::size_t Fill(MessageRoom& _room, const MessageRoom::Place& _place)
{
  std::size_t count = 0;
  while (_room.HasRoom(_place))
  {
    _room.Take(_place);
    ++count;
  }
  return count;
}

} // namespace

TEST_CLASS(LimitTests)
{
public:
  TEST_METHOD(ASenderIsAnIpv4AddressOrTheNetworkOfAnIpv6One)
  {
    Assert::IsTrue(GateCore::SenderOf(AddressOf(1, 1)) == GateCore::SenderOf(AddressOf(1, 2)));
    Assert::IsFalse(GateCore::SenderOf(AddressOf(1)) == GateCore::SenderOf(AddressOf(2)));
    const Encoding::PeerAddress one{.ipv6 = {0x20, 1, 0xD, 0xB8, 0, 0, 0, 7, 1, 2, 3, 4, 5, 6, 7, 8}, .portNumber = 1};
    Encoding::PeerAddress neighbor = one;
    neighbor.ipv6[8] = 99;
    Encoding::PeerAddress elsewhere = one;
    elsewhere.ipv6[7] = 8;
    Assert::IsTrue(GateCore::SenderOf(one) == GateCore::SenderOf(neighbor));
    Assert::IsFalse(GateCore::SenderOf(one) == GateCore::SenderOf(elsewhere));
  }

  TEST_METHOD(OneSenderCantMakeTheGateForgetTheConnectionsOfOthers)
  {
    OwnConnections own;
    Replied(own, 1, AddressOf(1));
    own.NoteSent(Encoding::KnockDatagram{.starterId = 2}, AddressOf(9));
    for (std::uint64_t id = 100; id < 10000; ++id)
    {
      Replied(own, id, AddressOf(9));
    }
    Assert::IsTrue(own.Count() == 2 + GateCore::ANSWERED_PER_SENDER_MAX);
    Assert::IsTrue(own.IsAt(1, OwnRole::Answerer, AddressOf(1)));
    Assert::IsTrue(own.IsAt(2, OwnRole::Starter, AddressOf(9)), L"one the broker started is not of the sender's making");
    Assert::IsTrue(own.IsAt(9999, OwnRole::Answerer, AddressOf(9)));
    own.NoteSent(Encoding::KnockDatagram{.starterId = 3}, AddressOf(9));
    Assert::IsTrue(own.Count() == 3 + GateCore::ANSWERED_PER_SENDER_MAX, L"one the broker starts takes no other's place");
  }

  TEST_METHOD(TheConnectionUsedLongestAgoIsForgottenFirst)
  {
    OwnConnections own;
    for (std::uint64_t id = 1; id <= GateCore::OWN_CONNECTIONS_MAX; ++id)
    {
      own.NoteSent(Encoding::KnockDatagram{.starterId = id}, AddressOf(1));
    }
    Assert::IsTrue(own.Use(1));
    own.NoteSent(Encoding::KnockDatagram{.starterId = 1'000'000}, AddressOf(1));
    Assert::IsTrue(own.Count() == GateCore::OWN_CONNECTIONS_MAX);
    Assert::IsTrue(own.Use(1));
    Assert::IsFalse(own.Use(2));
  }

  TEST_METHOD(StrangersLeaveRoomForConnections)
  {
    MessageRoom room;
    std::size_t claimed = 0;
    std::size_t shown = 0;
    for (std::uint8_t machine = 0; machine < 100; ++machine)
    {
      claimed += Fill(room, PlaceOf(machine, Standing::Claimed));
      shown += Fill(room, PlaceOf(static_cast<std::uint8_t>(100 + machine), Standing::Shown));
    }
    Assert::IsTrue(claimed == GateCore::CLAIMED_MESSAGES_MAX);
    Assert::IsTrue(shown == GateCore::SHOWN_MESSAGES_MAX);
    Assert::IsTrue(Fill(room, PlaceOf(250, Standing::Connection)) == Encoding::GATE_MESSAGES_WAITING_MAX - claimed - shown);
    Assert::IsTrue(Fill(room, PlaceOf(251, Standing::Connection)) == 0, L"more messages than the broker takes");
  }

  TEST_METHOD(OneSenderLeavesRoomForOthers)
  {
    MessageRoom room;
    Assert::IsTrue(Fill(room, PlaceOf(1, Standing::Claimed)) == GateCore::SENDER_MESSAGES_WITHOUT_CONNECTION_MAX);
    Assert::IsTrue(Fill(room, PlaceOf(1, Standing::Shown)) == 0, L"both count for the same share");
    Assert::IsTrue(Fill(room, PlaceOf(1, Standing::Connection)) ==
                   GateCore::SENDER_MESSAGES_MAX - GateCore::SENDER_MESSAGES_WITHOUT_CONNECTION_MAX);
    Assert::IsTrue(room.HasRoom(PlaceOf(2, Standing::Claimed)));
    Assert::IsTrue(room.HasRoom(PlaceOf(2, Standing::Connection)));
  }

  TEST_METHOD(RoomThatIsGivenBackIsThereAgain)
  {
    MessageRoom room;
    const auto large = PlaceOf(1, Standing::Connection, Encoding::GATE_MESSAGE_BYTES_WAITING_MAX);
    Assert::IsTrue(room.HasRoom(large));
    room.Take(large);
    Assert::IsFalse(room.HasRoom(PlaceOf(2, Standing::Connection, 1)), L"the bytes are bounded too");
    room.GiveBack(large);
    const auto claimed = PlaceOf(1, Standing::Claimed);
    const std::size_t count = Fill(room, claimed);
    Assert::IsTrue(count == GateCore::SENDER_MESSAGES_WITHOUT_CONNECTION_MAX);
    for (std::size_t index = 0; index < count; ++index)
    {
      room.GiveBack(claimed);
    }
    Assert::IsTrue(room.MessageCount() == 0);
    Assert::IsTrue(Fill(room, claimed) == count);
  }
};

} // namespace Neuron::GateCoreTests
