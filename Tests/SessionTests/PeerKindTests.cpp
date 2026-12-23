// Tests/SessionTests/PeerKindTests.cpp
//
// Sessions with a machine that is known by its key and is in no log (ADR-124): that it is a peer of a kind of its own, that
// neither kind is taken for the other, that each kind has room of its own, and that a connection can be ended on which
// something was asked that its kind may not ask.
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Session/PeerName.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::RequestOutcome;

constexpr std::uint8_t ASKER = 0;
constexpr std::uint8_t OTHER = 1;

/// Has two machines know each other by their keys, and as nothing else.
void KnowByKey(SimulatedLink& _link, std::uint8_t _one, std::uint8_t _other)
{
  const auto know = [&_link](std::uint8_t _machine, std::uint8_t _whom)
  {
    Machine& machine = *_link.machines[_machine];
    machine.identity.knownByKey.insert(MachineName(_whom).name);
    std::vector<Session::PeerName> peers{DeviceName(_machine)};
    for (std::size_t place = 0; place < _link.machines.size(); ++place)
    {
      const auto index = static_cast<std::uint8_t>(place);
      if (index != _machine)
      {
        peers.push_back(machine.identity.knownByKey.contains(MachineName(index).name) ? MachineName(index) : DeviceName(index));
      }
    }
    machine.endpoint->SetPeers(peers);
  };
  know(_one, _other);
  know(_other, _one);
}

[[nodiscard]] Session::RequestId AskMachine(SimulatedLink& _link, std::uint8_t _from, std::uint8_t _to, Bytes _request,
                                            std::uint64_t _timeLeftNanoseconds)
{
  const auto id = _link.At(_from).Ask(MachineName(_to), AddressOf(_to), std::move(_request), _link.now + _timeLeftNanoseconds, _link.now);
  Assert::IsTrue(id.has_value(), L"the request was not taken");
  return *id;
}

void RequireOutcome(const SimulatedLink& _link, std::uint8_t _machine, Session::RequestId _id, RequestOutcome _outcome)
{
  const Session::RequestEnded* ended = _link.EndOf(_machine, _id);
  Assert::IsTrue(ended != nullptr, L"the request has not ended");
  Assert::AreEqual(static_cast<int>(_outcome), static_cast<int>(ended->outcome));
}

} // namespace

TEST_CLASS(PeerKindTests)
{
public:
  TEST_METHOD(AMachineKnownByItsKeyIsAskedAndNamedByIt)
  {
    SimulatedLink link;
    KnowByKey(link, ASKER, OTHER);
    const auto id = AskMachine(link, ASKER, OTHER, {1, 2, 3}, 2 * SECOND);
    link.Run(SECOND);
    RequireOutcome(link, ASKER, id, RequestOutcome::Answered);
    Assert::AreEqual(std::size_t{1}, link.machines[OTHER]->arrived.size());
    Assert::IsTrue(link.machines[OTHER]->arrived.front().peer == MachineName(ASKER));
    Assert::IsFalse(link.machines[OTHER]->arrived.front().peer == DeviceName(ASKER));
  }

  TEST_METHOD(AMachineIsNotReachedUnderADevicesName)
  {
    SimulatedLink link;
    KnowByKey(link, ASKER, OTHER);
    // The asker has no such device: the name is the same 32 bytes, and of another kind.
    const auto refused = link.At(ASKER).Ask(DeviceName(OTHER), AddressOf(OTHER), {1}, link.now + SECOND, link.now);
    Assert::IsTrue(!refused && refused.error() == Session::AskFault::NotAPeer);

    // And where it has both names for one address, what answers there is one of them and never the other.
    link.At(ASKER).SetPeers(std::vector{DeviceName(ASKER), DeviceName(OTHER), MachineName(OTHER)});
    const auto asDevice = link.At(ASKER).Ask(DeviceName(OTHER), AddressOf(OTHER), {1}, link.now + 20 * SECOND, link.now);
    link.Run(20 * SECOND);
    RequireOutcome(link, ASKER, asDevice.value_or(0), RequestOutcome::Unreachable);
    Assert::IsTrue(link.requestBytesSent.empty());
    Assert::IsTrue(link.machines[OTHER]->arrived.empty());
  }

  TEST_METHOD(ADeviceIsNotReachedUnderAMachinesName)
  {
    SimulatedLink link;
    // Both take the other for a device of the log, and the asker has been told its key as a machine's too.
    link.At(ASKER).SetPeers(std::vector{DeviceName(ASKER), DeviceName(OTHER), MachineName(OTHER)});
    const auto id = AskMachine(link, ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(20 * SECOND);
    RequireOutcome(link, ASKER, id, RequestOutcome::Unreachable);
    Assert::IsTrue(link.requestBytesSent.empty());
    Assert::IsTrue(link.machines[OTHER]->arrived.empty());
  }

  TEST_METHOD(TheAnswererSaysOfWhatKindTheStarterIs)
  {
    SimulatedLink link;
    KnowByKey(link, ASKER, OTHER);
    // The answerer was told the key, and its owner names no such machine as a peer: only a device with those bytes.
    link.At(OTHER).SetPeers(std::vector{DeviceName(OTHER), DeviceName(ASKER)});
    const auto id = AskMachine(link, ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(20 * SECOND);
    RequireOutcome(link, ASKER, id, RequestOutcome::Unreachable);
    Assert::IsTrue(link.machines[OTHER]->arrived.empty());
  }

  TEST_METHOD(AConnectionIsEndedOnWhichTheWrongThingWasAsked)
  {
    SimulatedLink link;
    KnowByKey(link, ASKER, OTHER);
    std::size_t arrivedCount = 0; // at the machine that ends connections
    link.onArrived = [&arrivedCount](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    {
      arrivedCount += _machine == OTHER ? 1 : 0;
      if (_request.request.front() == 0xBAu)
      {
        _link.At(_machine).End(_request.exchange);
        _link.At(_machine).End(_request.exchange); // and once more, which does nothing
      }
      else
      {
        _link.AnswerWithTheSame(_machine, _request);
      }
    };
    const auto good = AskMachine(link, ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(SECOND);
    RequireOutcome(link, ASKER, good, RequestOutcome::Answered);

    // What the answerer itself asked on that connection ends with it.
    link.fateOf = [](std::uint8_t _from, std::uint8_t, const Bytes&) { return _from == OTHER ? Fate{SECOND} : Fate{ONE_WAY_NANOSECONDS}; };
    const auto theirs = AskMachine(link, OTHER, ASKER, {7}, 20 * SECOND);
    link.Run(MILLISECOND);
    const auto bad = AskMachine(link, ASKER, OTHER, {0xBA}, 5 * SECOND);
    link.Run(100 * MILLISECOND);
    Assert::IsTrue(link.EndOf(OTHER, theirs) != nullptr, L"a request stayed open on a connection that was ended");
    link.fateOf = [](std::uint8_t, std::uint8_t, const Bytes&) { return Fate{ONE_WAY_NANOSECONDS}; };
    link.Run(6 * SECOND);
    // It left, and nothing says what became of it.
    RequireOutcome(link, ASKER, bad, RequestOutcome::TimedOut);

    // The machine is still a peer, and a new session is made for what it asks next.
    const auto after = AskMachine(link, ASKER, OTHER, {2}, 20 * SECOND);
    link.Run(20 * SECOND);
    RequireOutcome(link, ASKER, after, RequestOutcome::Answered);
    Assert::AreEqual(std::size_t{3}, arrivedCount);
  }

  TEST_METHOD(AMachineThatIsNoLongerKnownByItsKeyIsCutOff)
  {
    SimulatedLink link;
    KnowByKey(link, ASKER, OTHER);
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    const auto sent = AskMachine(link, ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(SECOND);
    // The owner still names it, and its proof now shows a device: what it showed for being a machine stands no longer.
    link.machines[ASKER]->identity.knownByKey.clear();
    link.At(ASKER).SetPeers(std::vector{DeviceName(ASKER), MachineName(OTHER)});
    link.Run(MILLISECOND);
    RequireOutcome(link, ASKER, sent, RequestOutcome::TimedOut);
  }

  TEST_METHOD(MachinesAndDevicesEachHaveTheirOwnRequests)
  {
    SimulatedLink link(3);
    KnowByKey(link, ASKER, OTHER);
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    for (std::size_t request = 0; request < Session::REQUESTS_PER_MACHINE_MAX; ++request)
    {
      static_cast<void>(AskMachine(link, ASKER, OTHER, {1}, 20 * SECOND));
    }
    const auto full = link.At(ASKER).Ask(MachineName(OTHER), AddressOf(OTHER), {1}, link.now + SECOND, link.now);
    Assert::IsTrue(!full && full.error() == Session::AskFault::Full);
    // A device has all of its own left.
    for (std::size_t request = 0; request < Session::REQUESTS_PER_DEVICE_MAX; ++request)
    {
      link.Ask(ASKER, 2, {1}, 20 * SECOND);
    }
    const auto fullToo = link.At(ASKER).Ask(DeviceName(2), AddressOf(2), {1}, link.now + SECOND, link.now);
    Assert::IsTrue(!fullToo && fullToo.error() == Session::AskFault::Full);
    link.Run(SECOND);
    Assert::AreEqual(Session::REQUESTS_PER_MACHINE_MAX, link.machines[OTHER]->arrived.size());
    Assert::AreEqual(Session::REQUESTS_PER_DEVICE_MAX, link.machines[2]->arrived.size());
  }

  TEST_METHOD(MachinesTakeNoConnectionFromADevice)
  {
    // One more machine than there are connections for machines, and one device.
    constexpr std::uint8_t MACHINE_COUNT = static_cast<std::uint8_t>(Session::MACHINE_CONNECTIONS_MAX + 1);
    constexpr std::uint8_t DEVICE = MACHINE_COUNT + 1;
    SimulatedLink link(static_cast<std::uint8_t>(DEVICE + 1));
    link.isObserved = false;
    for (std::uint8_t machine = 1; machine <= MACHINE_COUNT; ++machine)
    {
      KnowByKey(link, ASKER, machine);
    }
    // Nothing is answered, so every connection stays in use and none makes way.
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    for (std::uint8_t machine = 1; machine <= MACHINE_COUNT; ++machine)
    {
      static_cast<void>(AskMachine(link, ASKER, machine, {machine}, 30 * SECOND));
    }
    link.Run(10 * SECOND);
    std::size_t reachedCount = 0;
    for (std::uint8_t machine = 1; machine <= MACHINE_COUNT; ++machine)
    {
      reachedCount += link.machines[machine]->arrived.size();
    }
    Assert::AreEqual(Session::MACHINE_CONNECTIONS_MAX, reachedCount);

    link.Ask(ASKER, DEVICE, {9}, 20 * SECOND);
    link.Run(SECOND);
    Assert::AreEqual(std::size_t{1}, link.machines[DEVICE]->arrived.size());
    Assert::IsTrue(link.machines[DEVICE]->arrived.front().peer == DeviceName(ASKER));
  }

  TEST_METHOD(StrangersAreNoPeersUnlessTheirKindIsOpen)
  {
    constexpr std::uint8_t STRANGER = 1;
    SimulatedLink link;
    link.machines[ASKER]->identity.strangers.insert(DeviceName(STRANGER).name);
    link.At(ASKER).SetPeers(std::vector{DeviceName(ASKER)});
    link.Ask(STRANGER, ASKER, {1}, 5 * SECOND);
    link.Run(5 * SECOND);
    Assert::IsTrue(link.machines[ASKER]->arrived.empty());

    link.At(ASKER).SetOpenKind(Session::PeerKind::Pairing, true);
    link.Ask(STRANGER, ASKER, {2}, 5 * SECOND);
    link.Run(SECOND);
    Assert::AreEqual(std::size_t{1}, link.machines[ASKER]->arrived.size());
    Assert::IsTrue(link.machines[ASKER]->arrived.front().peer == Session::PeerName{Session::PeerKind::Pairing, DeviceName(STRANGER).name});

    // Closing the kind ends them all, and no more arrives.
    link.At(ASKER).SetOpenKind(Session::PeerKind::Pairing, false);
    link.Ask(STRANGER, ASKER, {3}, 5 * SECOND);
    link.Run(5 * SECOND);
    Assert::AreEqual(std::size_t{1}, link.machines[ASKER]->arrived.size());
  }

  TEST_METHOD(StrangersThatHoldEveryPlaceMakeWayForTheOneThatIsMeant)
  {
    // One more stranger than a pairing has connections, and the machine that the pairing is for, which comes last.
    constexpr std::uint8_t STRANGER_COUNT = static_cast<std::uint8_t>(Session::PAIRING_CONNECTIONS_MAX + 1);
    constexpr std::uint8_t JOINER = STRANGER_COUNT + 1;
    constexpr std::uint8_t DEVICE = JOINER + 1;
    SimulatedLink link(static_cast<std::uint8_t>(DEVICE + 1));
    link.isObserved = false;
    for (std::uint8_t machine = 1; machine <= JOINER; ++machine)
    {
      link.machines[ASKER]->identity.strangers.insert(DeviceName(machine).name);
    }
    link.At(ASKER).SetPeers(std::vector{DeviceName(ASKER), DeviceName(DEVICE)});
    link.At(ASKER).SetOpenKind(Session::PeerKind::Pairing, true);
    const Session::PeerName joiner{Session::PeerKind::Pairing, DeviceName(JOINER).name};
    const auto arrivedFrom = [&link](const Session::PeerName& _peer)
    {
      return std::ranges::count_if(link.machines[ASKER]->arrived,
                                   [&_peer](const Session::RequestArrived& _request) { return _request.peer == _peer; });
    };
    // Nothing is answered, so every connection stays in use.
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    for (std::uint8_t stranger = 1; stranger <= Session::PAIRING_CONNECTIONS_MAX; ++stranger)
    {
      link.Ask(stranger, ASKER, {stranger}, 60 * SECOND);
    }
    link.Run(5 * SECOND);
    Assert::AreEqual(Session::PAIRING_CONNECTIONS_MAX, link.machines[ASKER]->arrived.size());

    // The one that is meant gets a place although all are held, and once it is kept no stranger takes that from it.
    const Session::RequestId first = link.Ask(JOINER, ASKER, {0x4A}, 60 * SECOND);
    link.Run(5 * SECOND);
    Assert::AreEqual(std::ptrdiff_t{1}, arrivedFrom(joiner));
    const Session::Exchange exchange = link.machines[ASKER]->arrived.back().exchange;
    link.At(ASKER).Keep(joiner);
    for (std::uint8_t round = 0; round < 3; ++round)
    {
      for (std::uint8_t stranger = 1; stranger <= STRANGER_COUNT; ++stranger)
      {
        link.Ask(stranger, ASKER, {stranger}, 60 * SECOND);
        link.Run(SECOND);
      }
    }
    // What it asked before the strangers came back is still answered: its connection was never ended.
    Assert::IsTrue(link.At(ASKER).Answer(exchange, {0x4C}, link.now + 5 * SECOND));
    link.Run(SECOND);
    RequireOutcome(link, JOINER, first, RequestOutcome::Answered);
    link.Ask(JOINER, ASKER, {0x4B}, 60 * SECOND);
    link.Run(5 * SECOND);
    Assert::AreEqual(std::ptrdiff_t{2}, arrivedFrom(joiner));
    Assert::IsTrue(std::ranges::any_of(link.machines[ASKER]->arrived, [&joiner](const Session::RequestArrived& _request)
                                       { return _request.peer == joiner && _request.request == Bytes{0x4B}; }));

    // And none of it took a device's place.
    link.Ask(DEVICE, ASKER, {9}, 20 * SECOND);
    link.Run(SECOND);
    Assert::AreEqual(std::ptrdiff_t{1}, arrivedFrom(DeviceName(DEVICE)));
  }
};

} // namespace Neuron::SessionTests
