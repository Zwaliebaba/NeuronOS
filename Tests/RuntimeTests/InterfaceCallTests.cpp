// Tests/RuntimeTests/InterfaceCallTests.cpp
//
// Calls across a fused link between two components of one instance (Design/Components.md, "What a call carries",
// "What `calli` reads" and "Components and links"; ADR-009): what crosses and where it lands, what a called function's
// return value becomes, every way the runtime refuses a call, every fault a call can be, and what a call costs in
// steps. The components are in CallHelpers.h.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/CallHelpers.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using PCode::Detail;
using PCode::FaultKind;
using Runtime::InstanceState;
using Runtime::RunStatus;

constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;
constexpr std::uint32_t CLIENT = 0;
constexpr std::uint32_t SERVICE = 1;

// The one handle the client was handed.
constexpr std::uint64_t HANDLE = 1;

// A place in the client's memory for a result, well clear of everything else.
constexpr std::uint64_t RESULT = BASE + 1024;

[[nodiscard]] std::uint64_t DoneWith(std::uint32_t _detail)
{
  return PCode::MakeResultWord(PCode::Outcome::Done, _detail);
}

void Fill(std::vector<std::uint8_t>& _memory, std::uint64_t _address, std::size_t _byteCount, std::uint8_t _value)
{
  std::fill_n(_memory.begin() + static_cast<std::ptrdiff_t>(_address - BASE), _byteCount, _value);
}

void Put(std::vector<std::uint8_t>& _memory, std::uint64_t _address, std::initializer_list<std::uint8_t> _bytes)
{
  std::copy(_bytes.begin(), _bytes.end(), _memory.begin() + static_cast<std::ptrdiff_t>(_address - BASE));
}

[[nodiscard]] std::uint32_t ByteAt(const std::vector<std::uint8_t>& _memory, std::uint64_t _address)
{
  return _memory[static_cast<std::size_t>(_address - BASE)];
}

void ExpectState(InstanceState _expected, Group& _group)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_group.Instance().State()));
}

// How often the service was entered: it counts its own calls.
[[nodiscard]] std::uint64_t ServiceCalls(const Group& _group)
{
  return _group.U64At(SERVICE, SERVICE_CALLS_ADDRESS);
}

// A component that exports the interface `Hop` and imports it too. Hop(n) with n above zero calls Hop(n - 1) on
// its own import, and Start(n) calls Hop(n) on it. The interface is in the list twice, so `calli` names it by its
// place: the import is at place 1, and its one operation is number 0.
constexpr std::string_view RELAY = R"pasm(
.version 1
.memory 256
.frames 32
.callarea 64
.interface Hop fused export
  .operation Hop write
    .param value u64
    .export OnHop
.end
.interface Hop fused import
  .operation Hop write
    .param value u64
.end
.function OnHop returns params 2 slots 6
    jz      s1, done
    addi64  s1, -1
    const32 s3, 1
    mov     s4, s1
    calli   s2, 65536
done:
    const32 s5, 1
    ret     s5
.end
.function Start returns params 1 slots 4
    const32 s2, 1
    mov     s3, s0
    calli   s1, 65536
    ret     s1
.end
)pasm";

// An interface whose one operation takes three numbers and returns none.
[[nodiscard]] std::string LeanInterface(bool _isExported)
{
  return std::string(".interface Lean fused ") + (_isExported ? "export" : "import") +
         "\n  .operation Sum write\n    .param value u64\n    .param value u64\n    .param value u64\n" +
         (_isExported ? "    .export Sum\n" : "") + ".end\n";
}

constexpr std::uint32_t RELAY_ON_HOP = 1;
constexpr std::uint32_t RELAY_START = 2;

// As many relays as asked for, each calling the next and the last calling the first.
[[nodiscard]] std::vector<Group::Part> Ring(std::uint32_t _count)
{
  std::vector<Group::Part> parts;
  parts.reserve(_count);
  for (std::uint32_t index = 0; index < _count; ++index)
  {
    parts.push_back(Group::Part{RELAY, {Group::ToComponent((index + 1) % _count, 0)}});
  }
  return parts;
}

} // namespace

TEST_CLASS(InterfaceCallTests)
{
public:
  TEST_METHOD(ACallCarriesItsValuesOverAndItsResultBack)
  {
    Group group(ClientAndService());
    Assert::AreEqual(CLIENT_READ_ONLY_BYTES, group.Component(CLIENT).Header().readOnlyBytes);
    Assert::AreEqual(SERVICE_CALL_AREA_BYTES, group.Component(SERVICE).Header().callAreaBytes);

    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, RESULT}));
    Assert::AreEqual(std::uint64_t{7}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
    ExpectState(InstanceState::Idle, group);

    // Whole 64-bit numbers cross, and the service is entered again once it has returned.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 0xFFFFFFFFFFFFFFFEu, 0x8000000000000003u, RESULT + 8}));
    Assert::AreEqual(std::uint64_t{0x8000000000000001u}, group.U64At(CLIENT, RESULT + 8));
    Assert::AreEqual(std::uint64_t{7}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{2}, ServiceCalls(group));
  }

  TEST_METHOD(AFunctionEnteredByItsNumberKeepsNoBytesOfACallItMade)
  {
    // The service's answer to the client passed through the instance. It is the client's, and whoever entered the
    // client's function by its number is handed what that function returned and nothing else.
    Group group(ClientAndService());
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 0x1111111111111111u, 0x2222222222222222u, RESULT}));
    Assert::AreEqual(std::uint64_t{0x3333333333333333u}, group.U64At(CLIENT, RESULT));
    ExpectState(InstanceState::Idle, group);
    Assert::IsTrue(group.Instance().AnswerBytes().empty());
  }

  TEST_METHOD(BytesCrossAsACountedArray)
  {
    Group group(ClientAndService());
    Put(group.Memory(CLIENT), BASE + 512, {1, 2, 3, 250});
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 512, 4, RESULT}));
    Assert::AreEqual(std::uint64_t{256}, group.U64At(CLIENT, RESULT));
    // A count is 32 bits: what the upper half of its slot holds is not part of it.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 512, 0xABCDEF0000000003u, RESULT}));
    Assert::AreEqual(std::uint64_t{6}, group.U64At(CLIENT, RESULT));
    // The array may lie where the client can't write: it is only read.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE, 16, RESULT}));
    Assert::AreEqual(std::uint64_t{136}, group.U64At(CLIENT, RESULT));
    // An array of nothing has no address to be wrong.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, 0, 0, RESULT}));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{4}, ServiceCalls(group));
  }

  TEST_METHOD(WhatArrivesLiesInTheCallAreaInOrderEachAtAMultipleOfEight)
  {
    Group group(ClientAndService());
    Put(group.Memory(CLIENT), BASE + 600, {0xA1, 0xA2, 0xA3});
    Put(group.Memory(CLIENT), BASE + 700, {0xB1, 0xB2, 0xB3, 0xB4, 0xB5});
    // A block of 3 bytes, an array of 5, and room for 8 numbers to come back, with their count.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_LAYOUT), {HANDLE, BASE + 600, BASE + 700, 5, RESULT, 8, BASE + 2000}));

    // The service returned the seven slots it was called with.
    Assert::AreEqual(std::uint64_t{7}, group.U64At(CLIENT, BASE + 2000) & 0xFFFFFFFFu);
    const std::uint64_t area = SERVICE_CALL_AREA_ADDRESS;
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, RESULT), L"its own handle is zero for now");
    Assert::AreEqual(area, group.U64At(CLIENT, RESULT + 8), L"the block");
    Assert::AreEqual(area + 8, group.U64At(CLIENT, RESULT + 16), L"the array");
    Assert::AreEqual(std::uint64_t{5}, group.U64At(CLIENT, RESULT + 24), L"its count");
    Assert::AreEqual(area + 16, group.U64At(CLIENT, RESULT + 32), L"the room for the array that goes back");
    Assert::AreEqual(std::uint64_t{8}, group.U64At(CLIENT, RESULT + 40), L"the room there is");
    Assert::AreEqual(area + 80, group.U64At(CLIENT, RESULT + 48), L"where its count goes");
    // The eighth number was never returned, so the client's memory there is as it was.
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, RESULT + 56));

    // And in the service's memory the values are where it was told.
    const std::vector<std::uint8_t>& service = group.Memory(SERVICE);
    Assert::AreEqual(std::uint32_t{0xA1}, ByteAt(service, area));
    Assert::AreEqual(std::uint32_t{0xA3}, ByteAt(service, area + 2));
    Assert::AreEqual(std::uint32_t{0xB1}, ByteAt(service, area + 8));
    Assert::AreEqual(std::uint32_t{0xB5}, ByteAt(service, area + 12));
  }

  TEST_METHOD(TheRoomForAResultIsZeroBeforeTheCalledFunctionRuns)
  {
    Group group(ClientAndService());
    // Add leaves 7 in the first 8 bytes of the service's call area, which is where the room for Lazy's result is too.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, RESULT}));
    Assert::AreEqual(std::uint64_t{7}, group.U64At(SERVICE, SERVICE_CALL_AREA_ADDRESS));
    // Lazy writes nothing, so what comes back is the zero the runtime put there.
    Fill(group.Memory(CLIENT), RESULT, 8, 0x77);
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_LAZY), {HANDLE, RESULT}));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(SERVICE, SERVICE_CALL_AREA_ADDRESS));
  }

  TEST_METHOD(AServiceSaysWhatBecameOfTheCallAndOnlyAnInterfacesOwnDetailIsPassedOn)
  {
    // The service returns what it is given. Any outcome whose effect is *none* or *done* is its to give, and so is
    // any detail but the ones NeuronCore keeps for itself: numbers 1 to 255, which reach the caller as zero.
    Group group(ClientAndService());
    const auto answer = [&group](std::uint64_t _returned)
    { return group.Returns(CLIENT, FunctionOf(SERVICE_ANSWER), {HANDLE, _returned}); };
    Assert::AreEqual(DONE, answer(1));
    Assert::AreEqual(std::uint64_t{2}, answer(2)); // not yet synced, which is done
    Assert::AreEqual(PCode::MakeResultWord(PCode::Outcome::Rejected, 300), answer(PCode::MakeResultWord(PCode::Outcome::Rejected, 300)));
    Assert::AreEqual(std::uint64_t{8}, answer(PCode::MakeResultWord(PCode::Outcome::Busy, 5)));
    Assert::AreEqual(DoneWith(256), answer(DoneWith(256)));
    Assert::AreEqual(DONE, answer(DoneWith(255)));
    Assert::AreEqual(DONE, answer(DoneWith(1)));
    Assert::AreEqual(DoneWith(0xFFFFFFFFu), answer(DoneWith(0xFFFFFFFFu)));
    Assert::AreEqual(std::uint64_t{8}, ServiceCalls(group));
  }

  TEST_METHOD(AServiceThatReturnsNoOutcomeOrOneWhoseEffectIsUnknownHasBrokenTheInterface)
  {
    // Unknown leaves a write to resolve, which nothing can until `retryi` is designed, and a number that is no
    // outcome says nothing at all. Across a fused link that is a fault where it returned: Answer's `ret` is its
    // instruction 1.
    for (const std::uint64_t returned :
         {std::uint64_t{0}, std::uint64_t{3}, std::uint64_t{13}, std::uint64_t{15}, std::uint64_t{0xFFFFFFFFu},
          PCode::MakeResultWord(PCode::Outcome::NeedsChecking, static_cast<std::uint32_t>(Detail::Faulted)), 0xFFFFFFFFFFFFFFFFu})
    {
      Group group(ClientAndService());
      ExpectFaultIn(group.Call(CLIENT, FunctionOf(SERVICE_ANSWER), {HANDLE, returned}), SERVICE, FaultKind::BadAnswer,
                    FunctionOf(SERVICE_ANSWER), 1);
      ExpectState(InstanceState::Faulted, group);
      Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
    }
  }

  TEST_METHOD(AsManyElementsAsThereWasRoomForComeBack)
  {
    Group group(ClientAndService());
    std::vector<std::uint8_t>& client = group.Memory(CLIENT);
    const std::uint64_t count = BASE + 2000;
    Fill(client, RESULT, 16, 0x77);
    Fill(client, count, 8, 0x77);

    // The service says it returns three bytes into room for four: they are the zeros its room began as.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FILL), {HANDLE, 3, RESULT, 4, count}));
    Assert::AreEqual(std::uint64_t{0x7777777700000003u}, group.U64At(CLIENT, count));
    Assert::AreEqual(std::uint64_t{0x7777777777000000u}, group.U64At(CLIENT, RESULT));

    // Exactly the room is fine, and the room is the low half of its slot.
    Fill(client, RESULT, 16, 0x55);
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FILL), {HANDLE, 4, RESULT, 0xFFFFFFFF00000004u, count}));
    Assert::AreEqual(std::uint64_t{0x5555555500000000u}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{0x7777777700000004u}, group.U64At(CLIENT, count));
  }

  TEST_METHOD(MoreElementsThanThereWasRoomForStopTheInstanceAndDeliverNothing)
  {
    // The service has broken the interface, and across a fused link that is a fault where it returned: Fill's `ret`
    // is its instruction 3. The caller's memory is as it was.
    for (const std::uint64_t said : {std::uint64_t{5}, std::uint64_t{0xFFFFFFFFu}})
    {
      Group group(ClientAndService());
      std::vector<std::uint8_t>& client = group.Memory(CLIENT);
      const std::uint64_t count = BASE + 2000;
      Fill(client, RESULT, 16, 0x55);
      Fill(client, count, 8, 0x55);
      const Runtime::RunResult result = group.Call(CLIENT, FunctionOf(SERVICE_FILL), {HANDLE, said, RESULT, 4, count});
      ExpectFaultIn(result, SERVICE, FaultKind::BadAnswer, FunctionOf(SERVICE_FILL), 3);
      ExpectState(InstanceState::Faulted, group);
      Assert::AreEqual(std::uint64_t{0x5555555555555555u}, group.U64At(CLIENT, count));
      Assert::AreEqual(std::uint64_t{0x5555555555555555u}, group.U64At(CLIENT, RESULT));
      Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
      Assert::IsTrue(group.Instance().AnswerBytes().empty());
      // It stays stopped.
      ExpectFaultIn(group.Instance().Run(NO_BUDGET), SERVICE, FaultKind::BadAnswer, FunctionOf(SERVICE_FILL), 3);
    }
  }

  TEST_METHOD(ABoolThatComesBackAsNeitherZeroNorOneStopsTheInstance)
  {
    Group group(ClientAndService());
    std::vector<std::uint8_t>& client = group.Memory(CLIENT);

    // The service returns the byte it is given as a bool.
    Fill(client, RESULT, 8, 0x77);
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_TRUTH), {HANDLE, 1, RESULT}));
    Assert::AreEqual(std::uint64_t{0x7777777777777701u}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_TRUTH), {HANDLE, 0x100, RESULT}));
    Assert::AreEqual(std::uint64_t{0x7777777777777700u}, group.U64At(CLIENT, RESULT));
    // A byte that is no bool is the service's fault, where it returned: Truth's `ret` is its instruction 2.
    Fill(client, RESULT, 8, 0x77);
    ExpectFaultIn(group.Call(CLIENT, FunctionOf(SERVICE_TRUTH), {HANDLE, 2, RESULT}), SERVICE, FaultKind::BadAnswer,
                  FunctionOf(SERVICE_TRUTH), 2);
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(CLIENT, RESULT));
    ExpectState(InstanceState::Faulted, group);
  }

  TEST_METHOD(ABoolThatIsNeitherZeroNorOneRejectsTheCall)
  {
    Group group(ClientAndService());

    // Going over: the call is refused before the service is entered.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FLAG), {HANDLE, 1, RESULT}));
    Assert::AreEqual(std::uint64_t{1}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
    Assert::AreEqual(RejectedFor(Detail::BadValue), group.Returns(CLIENT, FunctionOf(SERVICE_FLAG), {HANDLE, 2, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::BadValue), group.Returns(CLIENT, FunctionOf(SERVICE_FLAG), {HANDLE, 0xFF, RESULT}));
    Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
    Assert::AreEqual(std::uint64_t{1}, group.U64At(CLIENT, RESULT));
    // A bool is the low byte of its slot, and arrives as that byte with zero above it.
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FLAG), {HANDLE, 0xFFFFFFFFFFFFFF01u, RESULT}));
    Assert::AreEqual(std::uint64_t{1}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FLAG), {HANDLE, 0xFFFFFFFFFFFFFF00u, RESULT}));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, RESULT));
  }

  TEST_METHOD(ValuesThatDoNotFitTheCallAreaRejectTheCall)
  {
    // The service's call area is 256 bytes. An array of 248 bytes and the 8 for the result fill it.
    Group group(ClientAndService());
    Fill(group.Memory(CLIENT), BASE + 2048, 300, 1);
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 2048, 248, RESULT}));
    Assert::AreEqual(std::uint64_t{248}, group.U64At(CLIENT, RESULT));
    Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
    // One byte more and the result's room would begin past the area.
    Assert::AreEqual(RejectedFor(Detail::TooLarge),
                     group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 2048, 249, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::TooLarge),
                     group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 2048, 300, RESULT}));
    Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
    Assert::AreEqual(std::uint64_t{248}, group.U64At(CLIENT, RESULT));
    // Room asked for is held to the area too.
    Assert::AreEqual(RejectedFor(Detail::TooLarge), group.Returns(CLIENT, FunctionOf(SERVICE_FILL), {HANDLE, 0, BASE + 2048, 253, RESULT}));
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FILL), {HANDLE, 0, BASE + 2048, 248, RESULT}));
  }

  TEST_METHOD(ANumberThatNamesNoHandleRejectsTheCall)
  {
    Group group(ClientAndService());
    for (const std::uint64_t handle : {std::uint64_t{0}, std::uint64_t{2}, std::uint64_t{0x100000001u}, std::uint64_t{0xFFFFFFFFFFFFFFFFu}})
    {
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {handle, 3, 4, RESULT}));
      // Nothing else about the call is looked at: not even an address that would stop the client.
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {handle, 3, 4, 0}));
    }
    Assert::AreEqual(std::uint64_t{0}, ServiceCalls(group));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(CLIENT, RESULT));
  }

  TEST_METHOD(AskingAgainForACallIsRefusedBecauseNothingIsEverUnknown)
  {
    Group group(ClientAndService());
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, CLIENT_RETRY_ADD, {HANDLE, 3, 4, RESULT}));
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, CLIENT_RETRY_ADD, {HANDLE, 3, 4, RESULT}));
    // The handle is looked at first, and nothing else: an address that would stop a call is not reached.
    Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(CLIENT, CLIENT_RETRY_ADD, {0, 3, 4, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, CLIENT_RETRY_ADD, {HANDLE, 3, 4, 0}));
    Assert::AreEqual(std::uint64_t{1}, ServiceCalls(group));
  }

  TEST_METHOD(AnAddressOutsideTheCallersMemoryStopsTheInstanceBeforeAnythingIsDone)
  {
    // The call is the client function's instruction 4: after one mov for the handle and one for each of three values.
    {
      Group group(ClientAndService());
      ExpectFaultIn(group.Call(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 4093, 4, RESULT}), CLIENT, FaultKind::OutsideMemory,
                    FunctionOf(SERVICE_SUM_BYTES), 4);
      Assert::AreEqual(std::uint64_t{0}, ServiceCalls(group));
      ExpectState(InstanceState::Faulted, group);
    }
    {
      // Where the result goes is checked before the call is made, not when it comes back.
      Group group(ClientAndService());
      ExpectFaultIn(group.Call(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, BASE + 4089}), CLIENT, FaultKind::OutsideMemory,
                    FunctionOf(SERVICE_ADD), 4);
      Assert::AreEqual(std::uint64_t{0}, ServiceCalls(group));
    }
    {
      Group group(ClientAndService());
      ExpectFaultIn(group.Call(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, BASE + 8}), CLIENT, FaultKind::ReadOnlyMemory,
                    FunctionOf(SERVICE_ADD), 4);
      Assert::AreEqual(std::uint64_t{0}, ServiceCalls(group));
    }
    {
      // The last 8 bytes of the memory, and the first 8 that can be written, are fine.
      Group group(ClientAndService());
      Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, BASE + 4088}));
      Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, BASE + CLIENT_READ_ONLY_BYTES}));
    }
  }

  TEST_METHOD(AFaultInTheCalledComponentStopsTheWholeInstance)
  {
    Group group(ClientAndService());
    Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_CRASH), {HANDLE, 1}));
    // The division is the service function's instruction 1.
    const Runtime::RunResult result = group.Call(CLIENT, FunctionOf(SERVICE_CRASH), {HANDLE, 0});
    ExpectFaultIn(result, SERVICE, FaultKind::DivisionByZero, FunctionOf(SERVICE_CRASH), 1);
    ExpectState(InstanceState::Faulted, group);
    // It stays stopped: the client never goes on, and nothing can be entered.
    ExpectFaultIn(group.Instance().Run(NO_BUDGET), SERVICE, FaultKind::DivisionByZero, FunctionOf(SERVICE_CRASH), 1);
    const std::uint64_t one = 1;
    Assert::AreEqual(
      static_cast<std::uint32_t>(Runtime::EnterStatus::NotIdle),
      static_cast<std::uint32_t>(group.Instance().Enter(SERVICE, FunctionOf(SERVICE_QUIT), std::span<const std::uint64_t>(&one, 1))));
  }

  TEST_METHOD(ACalledFunctionWhoseFrameDoesNotFitStopsTheInstanceAtItsFirstInstruction)
  {
    Group group(ClientAndService());
    ExpectFaultIn(group.Call(CLIENT, FunctionOf(SERVICE_WIDE), {HANDLE}), SERVICE, FaultKind::FrameSlotsExceeded, FunctionOf(SERVICE_WIDE),
                  0);
    ExpectState(InstanceState::Faulted, group);
  }

  TEST_METHOD(EndInTheCalledComponentEndsTheWholeInstance)
  {
    Group group(ClientAndService());
    const Runtime::RunResult result = group.Call(CLIENT, FunctionOf(SERVICE_QUIT), {HANDLE});
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Ended), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(std::uint64_t{9}, result.value);
    ExpectState(InstanceState::Ended, group);
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Ended), static_cast<std::uint32_t>(group.Instance().Run(NO_BUDGET).status));
  }

  TEST_METHOD(ACallBackIntoAComponentThatIsWaitingStopsTheInstance)
  {
    {
      // Two relays that call each other. One hop reaches the second, which returns.
      Group group(Ring(2));
      Assert::AreEqual(DONE, group.Returns(0, RELAY_START, {0}));
      Assert::AreEqual(DONE, group.Returns(0, RELAY_START, {0}));
      // A second hop would come back into the first, which is waiting on the call it made. The `calli` is the
      // second relay's OnHop, instruction 4.
      ExpectFaultIn(group.Call(0, RELAY_START, {1}), 1, FaultKind::CallBack, RELAY_ON_HOP, 4);
      ExpectState(InstanceState::Faulted, group);
    }
    {
      // Three relays in a ring: two hops are fine, and the third comes back.
      Group group(Ring(3));
      Assert::AreEqual(DONE, group.Returns(0, RELAY_START, {1}));
      Assert::AreEqual(DONE, group.Returns(1, RELAY_START, {1}));
      ExpectFaultIn(group.Call(0, RELAY_START, {2}), 2, FaultKind::CallBack, RELAY_ON_HOP, 4);
    }
    {
      // A component whose import is its own export is waiting whenever it calls: Start's `calli` is its instruction 2.
      Group group(Ring(1));
      ExpectFaultIn(group.Call(0, RELAY_START, {0}), 0, FaultKind::CallBack, RELAY_START, 2);
    }
  }

  TEST_METHOD(ACallCostsItsInstructionAndEverythingTheRuntimeWritesForIt)
  {
    // The frames here: a client function of n passed slots has 2n + 1, the service's Add has 6, SumBytes 7 and Fill
    // 6, and CountCall, which each of those calls, has 2.
    {
      // Add: 6 instructions in the client and 10 in the service, in frames of 9, 6 and 2 slots. 16 bytes over, the
      // 8 of the call area that are zeroed for the result, and 8 back.
      Group group(ClientAndService());
      Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, RESULT}));
      Assert::AreEqual(std::uint64_t{6 + 10 + (9 + 6 + 2) + 16 + 8 + 8}, group.Instance().StepCount());
      // A call that is refused before anything is copied costs its instruction and nothing more: here with the 6
      // instructions and the frame of the function that makes it.
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(CLIENT, FunctionOf(SERVICE_ADD), {0, 3, 4, RESULT}));
      Assert::AreEqual(std::uint64_t{65 + 6 + 9}, group.Instance().StepCount());
      Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(CLIENT, CLIENT_RETRY_ADD, {HANDLE, 3, 4, RESULT}));
      Assert::AreEqual(std::uint64_t{80 + 6 + 9}, group.Instance().StepCount());
    }
    {
      // SumBytes over 4 bytes: 6 in the client, 11 and 5 for each byte in the service, in frames of 9, 7 and 2. A
      // count and 4 bytes over; in the call area the 4 bytes and the 8 for the result; 8 back.
      Group group(ClientAndService());
      Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 512, 4, RESULT}));
      Assert::AreEqual(std::uint64_t{6 + 11 + (5 * 4) + (9 + 7 + 2) + (4 + 4) + (4 + 8) + 8}, group.Instance().StepCount());
    }
    {
      // Fill with four bytes: 7 in the client and 9 in the service, in frames of 11, 6 and 2. A number and the room
      // over, 4 bytes each; in the call area the room and its count; a count and 4 bytes back.
      Group group(ClientAndService());
      Assert::AreEqual(DONE, group.Returns(CLIENT, FunctionOf(SERVICE_FILL), {HANDLE, 4, RESULT, 4, BASE + 2000}));
      Assert::AreEqual(std::uint64_t{7 + 9 + (11 + 6 + 2) + (4 + 4) + (4 + 4) + (4 + 4)}, group.Instance().StepCount());
    }
  }

  TEST_METHOD(ACallTheRuntimeRefusesCostsTheBytesItHadWritten)
  {
    Group group(ClientAndService());
    // A bool that refuses the call on its way over: 5 instructions in a frame of 7 slots, and the one byte the
    // message would have been, which was being written when it was seen.
    Assert::AreEqual(RejectedFor(Detail::BadValue), group.Returns(CLIENT, FunctionOf(SERVICE_FLAG), {HANDLE, 2, RESULT}));
    Assert::AreEqual(std::uint64_t{5 + 7 + 1}, group.Instance().StepCount());
    // A message that can't fit the call area whatever it holds is counted before it is written, and is never
    // written: 6 instructions in a frame of 9, and no bytes.
    Assert::AreEqual(RejectedFor(Detail::TooLarge),
                     group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 2048, 300, RESULT}));
    Assert::AreEqual(std::uint64_t{13 + 6 + 9}, group.Instance().StepCount());
    // One that could have fit is written, 4 bytes of count and 256 bytes, and then does not fit beside the 8 for the
    // result: nothing of the call area is written.
    Assert::AreEqual(RejectedFor(Detail::TooLarge),
                     group.Returns(CLIENT, FunctionOf(SERVICE_SUM_BYTES), {HANDLE, BASE + 2048, 256, RESULT}));
    Assert::AreEqual(std::uint64_t{28 + 6 + 9 + 260}, group.Instance().StepCount());
    Assert::AreEqual(std::uint64_t{0}, ServiceCalls(group));
  }

  TEST_METHOD(ACallAndTheReturnFromItArePlacesToPause)
  {
    // Add with one step at a time. Entering the client's function makes its frame of 9 slots. Then the run stops
    // after each instruction that charges: the `calli` after four `mov`s, with the 16 bytes of its message, the 8 of
    // the call area and the service's frame of 6 slots; the service's `call`, with a frame of 2; the `retv` back from
    // it, after 5 instructions; the service's `ret`, after 4, with the 8 bytes of the answer; and then the client's
    // own `ret` ends the call.
    Group group(ClientAndService());
    const std::vector<std::uint64_t> arguments = {HANDLE, 3, 4, RESULT};
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::Entered),
                     static_cast<std::uint32_t>(group.Instance().Enter(CLIENT, FunctionOf(SERVICE_ADD), arguments)));
    Assert::AreEqual(std::uint64_t{9}, group.Instance().StepCount());
    for (const std::uint64_t steps :
         {std::uint64_t{9 + 5 + 16 + 8 + 6}, std::uint64_t{44 + 1 + 2}, std::uint64_t{47 + 5}, std::uint64_t{52 + 4 + 8}})
    {
      Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Paused), static_cast<std::uint32_t>(group.Instance().Run(1).status));
      Assert::AreEqual(steps, group.Instance().StepCount());
      ExpectState(InstanceState::InCall, group);
    }
    const Runtime::RunResult result = group.Instance().Run(1);
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Returned), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(DONE, result.value);
    Assert::AreEqual(std::uint64_t{65}, group.Instance().StepCount());
    Assert::AreEqual(std::uint64_t{7}, group.U64At(CLIENT, RESULT));
  }

  TEST_METHOD(AnInstanceOfSeveralComponentsCannotTellThatItWasPaused)
  {
    // The same calls run whole, and with budgets that stop them in every place there is: the outcomes, the steps
    // and every byte of both memories come out the same.
    const auto run = [](std::uint64_t _budget, std::vector<std::uint8_t>& _outClient, std::vector<std::uint8_t>& _outService,
                        std::vector<std::uint64_t>& _outValues)
    {
      Group group(ClientAndService());
      for (std::size_t index = 0; index < 64; ++index)
      {
        group.Memory(CLIENT)[512 + index] = static_cast<std::uint8_t>(index * 3);
      }
      const std::vector<std::vector<std::uint64_t>> calls = {
        {FunctionOf(SERVICE_SUM_BYTES), HANDLE, BASE + 512, 64, RESULT},
        {FunctionOf(SERVICE_ADD), HANDLE, 3, 4, RESULT + 8},
        {FunctionOf(SERVICE_FILL), HANDLE, 4, RESULT + 16, 4, BASE + 2000},
        {FunctionOf(SERVICE_LAYOUT), HANDLE, BASE + 600, BASE + 700, 5, RESULT + 64, 8, BASE + 2008},
        {FunctionOf(SERVICE_ADD), 0, 3, 4, RESULT + 8},
        // Refused after its message was written: 256 bytes do not fit the call area beside the result.
        {FunctionOf(SERVICE_SUM_BYTES), HANDLE, BASE + 2048, 256, RESULT},
      };
      for (const std::vector<std::uint64_t>& call : calls)
      {
        const std::span<const std::uint64_t> arguments = std::span<const std::uint64_t>(call).subspan(1);
        Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::Entered),
                         static_cast<std::uint32_t>(group.Instance().Enter(CLIENT, static_cast<std::uint32_t>(call[0]), arguments)));
        Runtime::RunResult result = group.Instance().Run(_budget);
        while (result.status == RunStatus::Paused)
        {
          result = group.Instance().Run(_budget);
        }
        Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Returned), static_cast<std::uint32_t>(result.status));
        _outValues.push_back(result.value);
      }
      _outValues.push_back(group.Instance().StepCount());
      _outClient = group.Memory(CLIENT);
      _outService = group.Memory(SERVICE);
    };

    std::vector<std::uint8_t> wholeClient;
    std::vector<std::uint8_t> wholeService;
    std::vector<std::uint64_t> wholeValues;
    run(NO_BUDGET, wholeClient, wholeService, wholeValues);
    Assert::AreEqual(std::size_t{7}, wholeValues.size());
    for (const std::uint64_t budget : {std::uint64_t{1}, std::uint64_t{2}, std::uint64_t{7}, std::uint64_t{16}, std::uint64_t{1000}})
    {
      std::vector<std::uint8_t> client;
      std::vector<std::uint8_t> service;
      std::vector<std::uint64_t> values;
      run(budget, client, service, values);
      Assert::IsTrue(values == wholeValues, L"the outcomes and the steps");
      Assert::IsTrue(client == wholeClient, L"the client's memory");
      Assert::IsTrue(service == wholeService, L"the service's memory");
    }
  }

  TEST_METHOD(TwoComponentsHoldAHandleEachToOneService)
  {
    // Two clients of one text, each with a memory of its own, and one service behind both.
    static const std::string CLIENT_TEXT = ClientText();
    static const std::string SERVICE_TEXT = ServiceText();
    Group group({{CLIENT_TEXT, {Group::ToComponent(2, 0)}}, {CLIENT_TEXT, {Group::ToComponent(2, 0)}}, {SERVICE_TEXT, {}}});
    Assert::AreEqual(DONE, group.Returns(0, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, RESULT}));
    Assert::AreEqual(std::uint64_t{7}, group.U64At(0, RESULT));
    Assert::AreEqual(std::uint64_t{0}, group.U64At(1, RESULT));
    Assert::AreEqual(DONE, group.Returns(1, FunctionOf(SERVICE_ADD), {HANDLE, 30, 40, RESULT}));
    Assert::AreEqual(std::uint64_t{7}, group.U64At(0, RESULT));
    Assert::AreEqual(std::uint64_t{70}, group.U64At(1, RESULT));
    Assert::AreEqual(std::uint64_t{2}, group.U64At(2, SERVICE_CALLS_ADDRESS));
    // A fault says which of them it was in.
    ExpectFaultIn(group.Call(1, FunctionOf(SERVICE_ADD), {HANDLE, 3, 4, 0}), 1, FaultKind::OutsideMemory, FunctionOf(SERVICE_ADD), 4);
  }

  TEST_METHOD(NumbersCrossToAComponentThatHasNoCallArea)
  {
    // A number arrives in a slot and takes nothing of the call area, so three of them reach a component that has
    // none: 24 bytes of message, and no room needed.
    static const std::string LEAN_CLIENT = ".version 1\n.memory 64\n.frames 16\n" + LeanInterface(false) + Stub("CallSum", "Lean.Sum", 3);
    static const std::string LEAN = ".version 1\n.memory 64\n.frames 16\n" + LeanInterface(true) + R"pasm(
.function Sum returns params 4 slots 6
    add64   s1, s1, s2
    add64   s1, s1, s3
    const32 s4, 65536
    st64    s1, s4, 0
    const32 s5, 1
    ret     s5
.end
)pasm";
    Group group({{LEAN_CLIENT, {Group::ToComponent(1, 0)}}, {LEAN, {}}});
    Assert::AreEqual(DONE, group.Returns(CLIENT, 1, {HANDLE, 100, 200, 0xFFFFFFFF00000000u}));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFF0000012Cu}, group.U64At(SERVICE, BASE));
  }

  TEST_METHOD(AnOperationIsNamedByAllSixteenBitsOfItsNumber)
  {
    // An interface of 300 operations. Each but the last is carried out by one function and the last by another,
    // and each function says which it is in the detail. Operation 299 and operation 43 differ above the low byte only.
    constexpr std::uint32_t OPERATION_COUNT = 300;
    std::string imported = ".interface Many fused import\n";
    std::string exported = ".interface Many fused export\n";
    for (std::uint32_t index = 0; index < OPERATION_COUNT; ++index)
    {
      const std::string operation = "  .operation Op" + std::to_string(index) + " write\n";
      imported += operation;
      exported += operation + (index + 1 == OPERATION_COUNT ? "    .export Last\n" : "    .export Other\n");
    }
    const std::string client = ".version 1\n.memory 0\n.frames 16\n" + imported + ".end\n" + Stub("CallLast", "Many.Op299", 0) +
                               Stub("CallOther", "Many.Op43", 0) + Stub("CallByNumber", "299", 0);
    const std::string service = ".version 1\n.memory 0\n.frames 16\n" + exported + ".end\n" + R"pasm(
.function Other returns params 1 slots 2
    constw  s1, =0x0000012C00000001
    ret     s1
.end
.function Last returns params 1 slots 2
    constw  s1, =0x0000019000000001
    ret     s1
.end
)pasm";
    Group group({{client, {Group::ToComponent(1, 0)}}, {service, {}}});
    Assert::AreEqual(DoneWith(400), group.Returns(CLIENT, 1, {HANDLE}));
    Assert::AreEqual(DoneWith(300), group.Returns(CLIENT, 2, {HANDLE}));
    Assert::AreEqual(DoneWith(400), group.Returns(CLIENT, 3, {HANDLE}));
  }
};

} // namespace Neuron::RuntimeTests
