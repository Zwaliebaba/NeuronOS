// Tests/RuntimeTests/CallValuesTests.cpp
//
// The copying of a call's values, held to bytes written out by hand (Design/Components.md, "A call's values" and
// "What `calli` reads"; ADR-009): what a message and an answer are for each shape and kind of value, where each value
// lies in a call area, what a slot holds when a number arrives, and everything that is refused. The memory of each
// test starts as 0xEE in every byte, so a byte that was written when it should not have been, or not written when it
// should, shows.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "Runtime/CallValues.h"
#include "Runtime/Component.h"
#include "Runtime/Memory.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using Runtime::CallFault;

constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;
constexpr std::uint8_t UNTOUCHED = 0xEE;

// One interface with an operation for each thing the copying has to get right.
constexpr std::string_view SHAPES = R"pasm(
.version 1
.interface Shapes fused import
  .operation Numbers write
    .param value u8
    .param value i8
    .param value u16
    .param value i16
    .param value u32
    .param value i32
    .param value u64
    .param value i64
    .param value bool
    .param value f32
    .param value f64
  .operation Record write
    .param block 16 { u8*1 @0, u32*1 @4, u16*2 @8, bool*1 @13 }
    .result block 16 { u8*1 @0, u32*1 @4, u16*2 @8, bool*1 @13 }
  .operation Rows write
    .param array 8 { u16*1 @0, u32*1 @4 }
    .result array 8 { u16*1 @0, u32*1 @4 }
  .operation Bytes write
    .param array 1 { u8*1 @0 }
    .result array 1 { u8*1 @0 }
  .operation Give write
    .result value u8
    .result value i16
    .result value u32
    .result value f64
    .result value bool
  .operation Flags write
    .param array 2 { bool*1 @0, u8*1 @1 }
    .result array 2 { bool*1 @0, u8*1 @1 }
  .operation Nothing read
  .operation Tail write
    .param block 3 { u8*3 @0 }
    .param array 1 { u8*1 @0 }
  .operation Pair write
    .result value u32
    .result array 1 { u8*1 @0 }
    .result array 2 { u16*1 @0 }
.end
)pasm";

constexpr std::size_t NUMBERS = 0;
constexpr std::size_t RECORD = 1;
constexpr std::size_t ROWS = 2;
constexpr std::size_t BYTES = 3;
constexpr std::size_t GIVE = 4;
constexpr std::size_t FLAGS = 5;
constexpr std::size_t NOTHING = 6;
constexpr std::size_t TAIL = 7;
constexpr std::size_t PAIR = 8;

using Bytes = std::vector<std::uint8_t>;
using Slots = std::vector<std::uint64_t>;

// The interface above and a memory to copy to and from.
class Fixture
{
public:
  explicit Fixture(std::size_t _memoryBytes, std::uint64_t _readOnlyBytes = 0)
    : m_component(VerifiedComponent(SHAPES)),
      m_bytes(_memoryBytes, UNTOUCHED),
      m_memory(m_bytes, _readOnlyBytes)
  {
  }

  [[nodiscard]] const PCode::InterfaceDescription& Interface() const
  {
    return m_component->Interfaces()[0].description;
  }

  [[nodiscard]] const PCode::OperationDescription& Operation(std::size_t _index) const
  {
    return Interface().operations[_index];
  }

  [[nodiscard]] const Runtime::Memory& Memory() const
  {
    return m_memory;
  }

  // Puts bytes at an offset from the memory's first address.
  void Put(std::size_t _offset, std::initializer_list<std::uint8_t> _bytes)
  {
    std::size_t at = _offset;
    for (const std::uint8_t byte : _bytes)
    {
      m_bytes[at] = byte;
      ++at;
    }
  }

  // The bytes at an offset must be these.
  void Expect(std::size_t _offset, std::initializer_list<std::uint8_t> _bytes) const
  {
    std::size_t at = _offset;
    for (const std::uint8_t byte : _bytes)
    {
      Assert::AreEqual(std::uint32_t{byte}, std::uint32_t{m_bytes[at]}, (L"the byte at offset " + std::to_wstring(at)).c_str());
      ++at;
    }
  }

  // Every byte from an offset on, for a count, must be as the fixture began.
  void ExpectUntouched(std::size_t _offset, std::size_t _byteCount) const
  {
    for (std::size_t at = _offset; at < _offset + _byteCount; ++at)
    {
      Assert::AreEqual(std::uint32_t{UNTOUCHED}, std::uint32_t{m_bytes[at]}, (L"the byte at offset " + std::to_wstring(at)).c_str());
    }
  }

  [[nodiscard]] CallFault Encode(std::size_t _operation, const Slots& _slots, Bytes& _outMessage,
                                 std::uint64_t _messageBytesMax = 4096) const
  {
    return Runtime::EncodeMessage(Interface(), Operation(_operation), _slots, m_memory, _messageBytesMax, _outMessage, m_handles);
  }

  [[nodiscard]] CallFault Decode(std::size_t _operation, const Bytes& _message, std::uint64_t _callAreaBytes, Slots& _outSlots) const
  {
    std::uint64_t areaBytes = 0;
    return Decode(_operation, _message, _callAreaBytes, _outSlots, areaBytes);
  }

  [[nodiscard]] CallFault Decode(std::size_t _operation, const Bytes& _message, std::uint64_t _callAreaBytes, Slots& _outSlots,
                                 std::uint64_t& _outAreaBytes) const
  {
    _outSlots.assign(Runtime::ValueSlotCount(Interface(), Operation(_operation)), 0xDEADDEADDEADDEADu);
    return Runtime::DecodeMessage(Interface(), Operation(_operation), _message, {}, m_memory, _callAreaBytes, _outSlots, _outAreaBytes);
  }

  [[nodiscard]] CallFault EncodeAnswer(std::size_t _operation, const Slots& _slots, Bytes& _outAnswer) const
  {
    return Runtime::EncodeAnswer(Interface(), Operation(_operation), _slots, m_memory, _outAnswer, m_handles);
  }

  [[nodiscard]] CallFault DecodeAnswer(std::size_t _operation, const Bytes& _answer, const Slots& _slots) const
  {
    return Runtime::DecodeAnswer(Interface(), Operation(_operation), _answer, {}, _slots, m_memory);
  }

private:
  std::unique_ptr<Runtime::Component> m_component;
  Bytes m_bytes;
  Runtime::Memory m_memory;
  mutable std::vector<Runtime::HandleValue> m_handles; // none, for every operation of this interface
};

void ExpectFault(CallFault _expected, CallFault _actual)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_actual));
}

void ExpectBytes(const Bytes& _expected, const Bytes& _actual)
{
  Assert::AreEqual(_expected.size(), _actual.size(), L"how many bytes");
  for (std::size_t index = 0; index < _expected.size(); ++index)
  {
    Assert::AreEqual(std::uint32_t{_expected[index]}, std::uint32_t{_actual[index]}, (L"byte " + std::to_wstring(index)).c_str());
  }
}

void ExpectSlots(const Slots& _expected, const Slots& _actual)
{
  Assert::AreEqual(_expected.size(), _actual.size(), L"how many slots");
  for (std::size_t index = 0; index < _expected.size(); ++index)
  {
    Assert::AreEqual(_expected[index], _actual[index], (L"slot " + std::to_wstring(index)).c_str());
  }
}

// Every kind of number once, as a message: 43 bytes with nothing between them.
constexpr std::initializer_list<std::uint8_t> NUMBERS_MESSAGE = {
  0x12,                                           // u8
  0x80,                                           // i8, -128
  0x56, 0x34,                                     // u16
  0x01, 0x80,                                     // i16, -32767
  0xDE, 0xBC, 0x9A, 0x78,                         // u32
  0x01, 0x00, 0x00, 0x80,                         // i32, -2147483647
  0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, // u64
  0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, // i64
  0x01,                                           // bool
  0x00, 0x00, 0x80, 0x3F,                         // f32, 1.0
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40  // f64, 2.0
};

// One Record as it lies in memory: 16 bytes, of which 6 are between its runs.
constexpr std::initializer_list<std::uint8_t> RECORD_IN_MEMORY = {0x11, 0xEE, 0xEE, 0xEE, 0x44, 0x33, 0x22, 0x11,
                                                                  0xA2, 0xA1, 0xB2, 0xB1, 0xEE, 0x01, 0xEE, 0xEE};
// And in a call: its runs, 10 bytes.
constexpr std::initializer_list<std::uint8_t> RECORD_IN_CALL = {0x11, 0x44, 0x33, 0x22, 0x11, 0xA2, 0xA1, 0xB2, 0xB1, 0x01};

// Two Rows in memory, 8 bytes each with 2 between the runs, and in a call, 6 bytes each.
constexpr std::initializer_list<std::uint8_t> ROWS_IN_MEMORY = {0x02, 0x01, 0xEE, 0xEE, 0x0D, 0x0C, 0x0B, 0x0A,
                                                                0x04, 0x03, 0xEE, 0xEE, 0x1D, 0x1C, 0x1B, 0x1A};
constexpr std::initializer_list<std::uint8_t> ROWS_IN_CALL = {0x02, 0x01, 0x0D, 0x0C, 0x0B, 0x0A, 0x04, 0x03, 0x1D, 0x1C, 0x1B, 0x1A};

[[nodiscard]] Bytes Joined(std::initializer_list<Bytes> _parts)
{
  Bytes joined;
  for (const Bytes& part : _parts)
  {
    joined.insert(joined.end(), part.begin(), part.end());
  }
  return joined;
}

} // namespace

TEST_CLASS(CallValuesTests)
{
public:
  TEST_METHOD(AnOperationPassesOneSlotForEachValueAndMoreForAnArray)
  {
    const Fixture fixture(64);
    const auto slotCount = [&fixture](std::size_t _operation)
    { return Runtime::ValueSlotCount(fixture.Interface(), fixture.Operation(_operation)); };
    Assert::AreEqual(std::uint32_t{11}, slotCount(NUMBERS));
    Assert::AreEqual(std::uint32_t{2}, slotCount(RECORD));
    Assert::AreEqual(std::uint32_t{5}, slotCount(ROWS)); // an address and a count; an address, the room and where the count goes
    Assert::AreEqual(std::uint32_t{5}, slotCount(GIVE));
    Assert::AreEqual(std::uint32_t{0}, slotCount(NOTHING));
    Assert::AreEqual(std::uint32_t{3}, slotCount(TAIL));
    Assert::AreEqual(std::uint32_t{7}, slotCount(PAIR));
  }

  TEST_METHOD(AHandleIsBesideTheBytesAndNeverAmongThem)
  {
    // A handle on its own, then an array whose elements of 16 bytes hold a number and a handle each, and back: an
    // array of nothing but handles.
    const std::unique_ptr<Runtime::Component> component = VerifiedComponent(R"pasm(
.version 1
.interface Hold fused import
  .operation Pass write
    .param value handle lend self
    .param array 16 { u32*1 @0, handle give self*1 @8 }
    .result array 8 { handle give self*1 @0 }
.end
)pasm");
    const PCode::InterfaceDescription& hold = component->Interfaces()[0].description;
    const PCode::OperationDescription& pass = hold.operations[0];
    Bytes bytes(128, UNTOUCHED);
    const Runtime::Memory memory(bytes, 0);
    const Bytes elements = {0x0A, 0, 0, 0, 0xEE, 0xEE, 0xEE, 0xEE, 7, 0, 0, 0, 0, 0, 0, 1,
                            0x0B, 0, 0, 0, 0xEE, 0xEE, 0xEE, 0xEE, 8, 0, 0, 0, 0, 0, 0, 0};
    std::ranges::copy(elements, bytes.begin());

    // Out: the bytes are the count, the two numbers and the room, and the handles are in the list, all 64 bits.
    const Slots slots = {5, BASE, 2, BASE + 64, 3, BASE + 120};
    const Bytes expected = {2, 0, 0, 0, 0x0A, 0, 0, 0, 0x0B, 0, 0, 0, 3, 0, 0, 0};
    Bytes message;
    std::vector<Runtime::HandleValue> handles;
    ExpectFault(CallFault::None, Runtime::EncodeMessage(hold, pass, slots, memory, 16 + (3 * 8), message, handles));
    ExpectBytes(expected, message);
    Assert::AreEqual(std::size_t{3}, handles.size());
    Assert::AreEqual(std::uint64_t{5}, handles[0].number);
    Assert::IsTrue(handles[0].mode == PCode::HandleMode::Lent);
    Assert::AreEqual(std::uint64_t{0x0100000000000007u}, handles[1].number);
    Assert::AreEqual(std::uint64_t{8}, handles[2].number);
    Assert::IsTrue(handles[2].mode == PCode::HandleMode::Given);
    Assert::AreEqual(std::uint64_t{3}, Runtime::ResultHandleCountMax(hold, pass, slots));
    // Each handle counts its eight bytes against the ceiling.
    ExpectFault(CallFault::TooLarge, Runtime::EncodeMessage(hold, pass, slots, memory, 16 + (3 * 8) - 1, message, handles));
    Assert::IsTrue(message.empty() && handles.empty());

    // How many there are is in the message, and any other number of them is not this message's.
    ExpectFault(CallFault::None, Runtime::ListMessageHandles(hold, pass, expected, 3, handles));
    Assert::AreEqual(std::size_t{3}, handles.size());
    ExpectFault(CallFault::BadValue, Runtime::ListMessageHandles(hold, pass, expected, 2, handles));
    ExpectFault(CallFault::BadValue, Runtime::ListMessageHandles(hold, pass, expected, 4, handles));

    // In: the receiver's own numbers are written, in the slot and in the call area.
    Bytes theirs(128, UNTOUCHED);
    const Runtime::Memory theirMemory(theirs, 0);
    Slots theirSlots(6, 0);
    std::uint64_t areaBytes = 0;
    const Slots two = {21, 22};
    const Slots three = {21, 22, 23};
    const Slots four = {21, 22, 23, 24};
    for (const Slots& wrong : {Slots{}, two, four})
    {
      ExpectFault(CallFault::BadValue, Runtime::DecodeMessage(hold, pass, expected, wrong, theirMemory, 64, theirSlots, areaBytes));
    }
    Assert::IsTrue(theirs == Bytes(128, UNTOUCHED));
    ExpectFault(CallFault::None, Runtime::DecodeMessage(hold, pass, expected, three, theirMemory, 64, theirSlots, areaBytes));
    ExpectSlots({21, BASE + 64, 2, BASE + 96, 3, BASE + 120}, theirSlots);
    const Bytes arrived = {0x0A, 0, 0, 0, 0, 0, 0, 0, 22, 0, 0, 0, 0, 0, 0, 0, 0x0B, 0, 0, 0, 0, 0, 0, 0, 23, 0, 0, 0, 0, 0, 0, 0};
    Assert::IsTrue(std::equal(arrived.begin(), arrived.end(), theirs.begin() + 64));
    Assert::AreEqual(std::uint64_t{32 + 24 + 4}, areaBytes);

    // Back: a count, and the handles beside it.
    theirs[96] = 31;
    theirs[104] = 32;
    theirs[120] = 2;
    Bytes answer;
    ExpectFault(CallFault::None, Runtime::EncodeAnswer(hold, pass, theirSlots, theirMemory, answer, handles));
    ExpectBytes({2, 0, 0, 0}, answer);
    Assert::AreEqual(std::size_t{2}, handles.size());
    Assert::AreEqual(std::uint64_t{32}, handles[1].number);
    ExpectFault(CallFault::BadValue, Runtime::DecodeAnswer(hold, pass, answer, three, slots, memory));
    Assert::AreEqual(std::uint32_t{UNTOUCHED}, std::uint32_t{bytes[64]});
    ExpectFault(CallFault::None, Runtime::DecodeAnswer(hold, pass, answer, two, slots, memory));
    Assert::AreEqual(std::uint32_t{21}, std::uint32_t{bytes[64]});
    Assert::AreEqual(std::uint32_t{22}, std::uint32_t{bytes[72]});
    Assert::AreEqual(std::uint32_t{UNTOUCHED}, std::uint32_t{bytes[80]});
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{bytes[120]});
  }

  TEST_METHOD(AnArrayOfNothingHasItsPlaceAtTheVeryEndOfTheCallArea)
  {
    // Tail is a block of 3 bytes and then an array. In a call area of 8 the block takes the first 3, and an array of
    // nothing has its place at the next multiple of 8, which is the area's end: it takes no byte there.
    const Fixture fixture(128);
    Slots slots;
    ExpectFault(CallFault::None, fixture.Decode(TAIL, {1, 2, 3, 0, 0, 0, 0}, 8, slots));
    ExpectSlots({BASE + 120, BASE + 128, 0}, slots);
    fixture.Expect(120, {1, 2, 3});
    fixture.ExpectUntouched(0, 120);
    // One element is one byte too many.
    const Fixture full(128);
    ExpectFault(CallFault::TooLarge, full.Decode(TAIL, {1, 2, 3, 1, 0, 0, 0, 9}, 8, slots));
    full.ExpectUntouched(0, 128);
    // And a call area can be the whole of the memory.
    const Fixture whole(16);
    ExpectFault(CallFault::None, whole.Decode(TAIL, {1, 2, 3, 1, 0, 0, 0, 9}, 16, slots));
    ExpectSlots({BASE, BASE + 8, 1}, slots);
    whole.Expect(0, {1, 2, 3});
    whole.Expect(8, {9});
  }

  TEST_METHOD(EachOfSeveralArraysThatComeBackHasItsOwnRoomAndItsOwnCount)
  {
    // Pair returns a number and two arrays. What goes out is the room for each array, in order.
    const Slots callerSlots = {BASE, BASE + 8, 2, BASE + 16, BASE + 24, 3, BASE + 32};
    const Fixture caller(128);
    Bytes message;
    ExpectFault(CallFault::None, caller.Encode(PAIR, callerSlots, message));
    ExpectBytes({0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00}, message);

    // It arrives as room for the number, then for each array its room and where its count goes.
    Fixture called(128);
    Slots slots;
    ExpectFault(CallFault::None, called.Decode(PAIR, message, 48, slots));
    ExpectSlots({BASE + 80, BASE + 88, 2, BASE + 96, BASE + 104, 3, BASE + 112}, slots);
    called.Expect(80, {0, 0, 0, 0});
    called.Expect(88, {0, 0});
    called.Expect(96, {0, 0, 0, 0});
    called.Expect(104, {0, 0, 0, 0, 0, 0});
    called.Expect(112, {0, 0, 0, 0});

    // The called component returns one byte of the two there was room for, and all three numbers.
    called.Put(80, {0x78, 0x56, 0x34, 0x12});
    called.Put(88, {0xAA, 0xBB});
    called.Put(96, {0x01, 0x00, 0x00, 0x00});
    called.Put(104, {0x01, 0x00, 0x02, 0x00, 0x03, 0x00});
    called.Put(112, {0x03, 0x00, 0x00, 0x00});
    Bytes answer;
    ExpectFault(CallFault::None, called.EncodeAnswer(PAIR, slots, answer));
    ExpectBytes({0x78, 0x56, 0x34, 0x12, 0x01, 0x00, 0x00, 0x00, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00}, answer);

    ExpectFault(CallFault::None, caller.DecodeAnswer(PAIR, answer, callerSlots));
    caller.Expect(0, {0x78, 0x56, 0x34, 0x12});
    caller.Expect(8, {0xAA});
    caller.ExpectUntouched(9, 7);
    caller.Expect(16, {0x01, 0x00, 0x00, 0x00});
    caller.Expect(24, {0x01, 0x00, 0x02, 0x00, 0x03, 0x00});
    caller.Expect(32, {0x03, 0x00, 0x00, 0x00});
    caller.ExpectUntouched(36, 92);
  }

  TEST_METHOD(ANumberGoesOutAsTheLowBytesOfItsSlot)
  {
    // Each slot has bits above the number's width that are not part of it.
    const Fixture fixture(64);
    const Slots slots = {0xFFFFFFFFFFFFFF12u, 0xFFFFFFFFFFFFFF80u, 0xAAAAAAAAAAAA3456u, 0xBBBBBBBBBBBB8001u,
                         0xCCCCCCCC789ABCDEu, 0xDDDDDDDD80000001u, 0x0102030405060708u, 0x8000000000000001u,
                         0xFFFFFFFFFFFFFF01u, 0xEEEEEEEE3F800000u, 0x4000000000000000u};
    Bytes message;
    ExpectFault(CallFault::None, fixture.Encode(NUMBERS, slots, message));
    ExpectBytes(NUMBERS_MESSAGE, message);
  }

  TEST_METHOD(ANumberArrivesWidenedAsALoadWidensIt)
  {
    // An unsigned number, a bool and a float fill the rest of the slot with zero, and a signed one with its sign.
    // Nothing goes in the call area, so one of no bytes will do.
    const Fixture fixture(64);
    Slots slots;
    ExpectFault(CallFault::None, fixture.Decode(NUMBERS, NUMBERS_MESSAGE, 0, slots));
    ExpectSlots({0x12u, 0xFFFFFFFFFFFFFF80u, 0x3456u, 0xFFFFFFFFFFFF8001u, 0x789ABCDEu, 0xFFFFFFFF80000001u, 0x0102030405060708u,
                 0x8000000000000001u, 1u, 0x3F800000u, 0x4000000000000000u},
                slots);
    fixture.ExpectUntouched(0, 64);
  }

  TEST_METHOD(ABoolThatIsNeitherZeroNorOneRefusesTheCall)
  {
    const Fixture fixture(64);
    Slots slots(11, 0);
    Bytes message;
    // On the way out it is the low byte of its slot that is looked at.
    slots[8] = 2;
    ExpectFault(CallFault::BadValue, fixture.Encode(NUMBERS, slots, message));
    // The bytes that were being written are not a message, and are there to be counted: all 43.
    Assert::AreEqual(std::size_t{43}, message.size());
    slots[8] = 0xFF;
    ExpectFault(CallFault::BadValue, fixture.Encode(NUMBERS, slots, message));
    slots[8] = 0x100;
    ExpectFault(CallFault::None, fixture.Encode(NUMBERS, slots, message));
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{message[30]});

    // And on the way in, the byte of the message: the bool is the 31st.
    Bytes arriving = NUMBERS_MESSAGE;
    arriving[30] = 2;
    Slots arrived;
    ExpectFault(CallFault::BadValue, fixture.Decode(NUMBERS, arriving, 0, arrived));
    arriving[30] = 0;
    ExpectFault(CallFault::None, fixture.Decode(NUMBERS, arriving, 0, arrived));
    Assert::AreEqual(std::uint64_t{0}, arrived[8]);
  }

  TEST_METHOD(AMessageIsHeldToTheLargestItMayBe)
  {
    const Fixture fixture(64);
    const Slots slots(11, 0);
    Bytes message;
    ExpectFault(CallFault::None, fixture.Encode(NUMBERS, slots, message, 43));
    Assert::AreEqual(std::size_t{43}, message.size());
    ExpectFault(CallFault::TooLarge, fixture.Encode(NUMBERS, slots, message, 42));
    Assert::IsTrue(message.empty());
    ExpectFault(CallFault::TooLarge, fixture.Encode(NUMBERS, slots, message, 0));
  }

  TEST_METHOD(ABlockGoesOutAsItsRunsWithNothingBetweenThem)
  {
    Fixture fixture(128);
    fixture.Put(32, RECORD_IN_MEMORY);
    Bytes message;
    // The block's address, and the address its result goes to, which adds nothing to the message.
    ExpectFault(CallFault::None, fixture.Encode(RECORD, {BASE + 32, BASE + 64}, message));
    ExpectBytes(RECORD_IN_CALL, message);

    // The bool in it is looked at, and the bytes between the runs are not.
    fixture.Put(32 + 13, {0x02});
    ExpectFault(CallFault::BadValue, fixture.Encode(RECORD, {BASE + 32, BASE + 64}, message));
    Assert::AreEqual(RECORD_IN_CALL.size(), message.size());
  }

  TEST_METHOD(ABlockArrivesInTheCallAreaWithZeroBetweenItsRuns)
  {
    // 128 bytes of memory of which the last 48 are the call area: it begins at offset 80.
    const Fixture fixture(128);
    Slots slots;
    ExpectFault(CallFault::None, fixture.Decode(RECORD, RECORD_IN_CALL, 48, slots));
    // The block at the area's start, and the room for the result block after it.
    ExpectSlots({BASE + 80, BASE + 96}, slots);
    fixture.Expect(80, {0x11, 0x00, 0x00, 0x00, 0x44, 0x33, 0x22, 0x11, 0xA2, 0xA1, 0xB2, 0xB1, 0x00, 0x01, 0x00, 0x00});
    fixture.Expect(96, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    fixture.ExpectUntouched(0, 80);
    fixture.ExpectUntouched(112, 16);
  }

  TEST_METHOD(ValuesThatDoNotFitTheCallAreaRefuseTheCallAndWriteNothing)
  {
    // A Record and the room for one take 32 bytes.
    const Fixture exact(128);
    Slots slots;
    ExpectFault(CallFault::None, exact.Decode(RECORD, RECORD_IN_CALL, 32, slots));
    ExpectSlots({BASE + 96, BASE + 112}, slots);

    const Fixture short1(128);
    ExpectFault(CallFault::TooLarge, short1.Decode(RECORD, RECORD_IN_CALL, 31, slots));
    short1.ExpectUntouched(0, 128);
    const Fixture none(128);
    ExpectFault(CallFault::TooLarge, none.Decode(RECORD, RECORD_IN_CALL, 0, slots));
    none.ExpectUntouched(0, 128);
    // A call area can't be larger than the memory it is the end of.
    ExpectFault(CallFault::TooLarge, none.Decode(RECORD, RECORD_IN_CALL, 129, slots));
  }

  TEST_METHOD(EachValueInTheCallAreaBeginsAtAMultipleOfEight)
  {
    // 133 bytes of memory with a call area of 40: it begins at offset 93, and the first multiple of 8 in it is 96.
    const Fixture fixture(133);
    Slots slots;
    ExpectFault(CallFault::None, fixture.Decode(RECORD, RECORD_IN_CALL, 40, slots));
    ExpectSlots({BASE + 96, BASE + 112}, slots);
    fixture.ExpectUntouched(93, 3);
    fixture.Expect(96, {0x11, 0x00, 0x00, 0x00});
    fixture.ExpectUntouched(128, 5);

    // With 34 bytes from offset 93 the second block would end one byte past the area.
    const Fixture tight(127);
    ExpectFault(CallFault::TooLarge, tight.Decode(RECORD, RECORD_IN_CALL, 34, slots));
    tight.ExpectUntouched(0, 127);
    const Fixture enough(128);
    ExpectFault(CallFault::None, enough.Decode(RECORD, RECORD_IN_CALL, 35, slots));

    // One result of each width: each begins at the next multiple of 8, whatever its size.
    const Fixture give(128);
    ExpectFault(CallFault::None, give.Decode(GIVE, {}, 48, slots));
    ExpectSlots({BASE + 80, BASE + 88, BASE + 96, BASE + 104, BASE + 112}, slots);
    give.Expect(80, {0x00});
    give.ExpectUntouched(81, 7);
    give.Expect(88, {0x00, 0x00});
    give.ExpectUntouched(90, 6);
    give.Expect(96, {0x00, 0x00, 0x00, 0x00});
    give.ExpectUntouched(100, 4);
    give.Expect(104, {0, 0, 0, 0, 0, 0, 0, 0});
    give.Expect(112, {0x00});
    give.ExpectUntouched(113, 15);
    // The last of them needs one byte at offset 112: 33 bytes of area, and 32 are one too few.
    const Fixture giveExact(128);
    ExpectFault(CallFault::None, giveExact.Decode(GIVE, {}, 33 + 15, slots));
    const Fixture giveShort(113);
    ExpectFault(CallFault::None, giveShort.Decode(GIVE, {}, 33, slots));
    const Fixture giveShorter(112);
    ExpectFault(CallFault::TooLarge, giveShorter.Decode(GIVE, {}, 32, slots));
  }

  TEST_METHOD(AnArrayGoesOutAsItsCountAndItsElements)
  {
    Fixture fixture(128);
    fixture.Put(16, ROWS_IN_MEMORY);
    Bytes message;
    // The count is 32 bits: the low half of its slot. The room for the array that comes back is the last 4 bytes.
    const Slots slots = {BASE + 16, 0x7777777700000002u, BASE + 64, 0x5555555500000003u, BASE + 96};
    ExpectFault(CallFault::None, fixture.Encode(ROWS, slots, message));
    ExpectBytes(Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0x03, 0x00, 0x00, 0x00}}), message);
  }

  TEST_METHOD(AnArrayOfNothingHasNoAddressToCheck)
  {
    const Fixture fixture(128);
    Bytes message;
    // No element is read and no room is written, so neither address is looked at. Where the count goes still is.
    ExpectFault(CallFault::None, fixture.Encode(ROWS, {0, 0, 0xFFFFFFFFFFFFFFFFu, 0, BASE + 96}, message));
    ExpectBytes({0, 0, 0, 0, 0, 0, 0, 0}, message);
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {0, 0, 0, 0, 0}, message));
  }

  TEST_METHOD(AnAddressOutsideTheMemoryStopsTheCaller)
  {
    Fixture fixture(128);
    fixture.Put(112, ROWS_IN_MEMORY);
    Bytes message;
    // Two rows are 16 bytes: at offset 112 they end with the memory, and at 113 one byte past it.
    ExpectFault(CallFault::None, fixture.Encode(ROWS, {BASE + 112, 2, BASE, 0, BASE}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {BASE + 113, 2, BASE, 0, BASE}, message));
    Assert::IsTrue(message.empty());
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {BASE - 1, 1, BASE, 0, BASE}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {0, 1, BASE, 0, BASE}, message));
    // The largest count there is, of elements of 8 bytes: far more than any memory, and nothing wraps.
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {BASE, 0xFFFFFFFFu, BASE, 0, BASE}, message));
    // A block is checked for its whole size.
    fixture.Put(112, RECORD_IN_MEMORY);
    ExpectFault(CallFault::None, fixture.Encode(RECORD, {BASE + 112, BASE}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(RECORD, {BASE + 113, BASE}, message));
  }

  TEST_METHOD(AnAddressForAResultIsCheckedBeforeTheCallIsMade)
  {
    // The first 16 bytes can't be written.
    Fixture fixture(128, 16);
    fixture.Put(0, RECORD_IN_MEMORY);
    fixture.Put(32, RECORD_IN_MEMORY);
    Bytes message;
    ExpectFault(CallFault::None, fixture.Encode(RECORD, {BASE + 32, BASE + 16}, message));
    ExpectFault(CallFault::ReadOnlyMemory, fixture.Encode(RECORD, {BASE + 32, BASE + 15}, message));
    ExpectFault(CallFault::ReadOnlyMemory, fixture.Encode(RECORD, {BASE + 32, BASE}, message));
    Assert::IsTrue(message.empty());
    // A parameter may lie where nothing can be written: it is only read.
    ExpectFault(CallFault::None, fixture.Encode(RECORD, {BASE, BASE + 16}, message));
    // The whole result has to be in the memory, and outside the memory comes before can't be written.
    ExpectFault(CallFault::None, fixture.Encode(RECORD, {BASE + 32, BASE + 112}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(RECORD, {BASE + 32, BASE + 113}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(RECORD, {BASE + 32, BASE - 8}, message));
    // The values are taken in order, so a parameter's address is found before a result's.
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(RECORD, {BASE + 113, BASE}, message));

    // An array that comes back: its room, and the 4 bytes its count is written to.
    ExpectFault(CallFault::None, fixture.Encode(ROWS, {0, 0, BASE + 16, 14, BASE + 124}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {0, 0, BASE + 16, 15, BASE + 124}, message));
    ExpectFault(CallFault::ReadOnlyMemory, fixture.Encode(ROWS, {0, 0, BASE + 8, 1, BASE + 124}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(ROWS, {0, 0, BASE + 16, 1, BASE + 125}, message));
    ExpectFault(CallFault::ReadOnlyMemory, fixture.Encode(ROWS, {0, 0, BASE + 16, 1, BASE + 12}, message));
    // One number that comes back is as many bytes as its kind: the last of Give is a bool, one byte.
    ExpectFault(CallFault::None, fixture.Encode(GIVE, {BASE + 127, BASE + 126, BASE + 124, BASE + 120, BASE + 127}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(GIVE, {BASE + 127, BASE + 127, BASE + 124, BASE + 120, BASE + 127}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(GIVE, {BASE + 127, BASE + 126, BASE + 125, BASE + 120, BASE + 127}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(GIVE, {BASE + 127, BASE + 126, BASE + 124, BASE + 121, BASE + 127}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(GIVE, {BASE + 127, BASE + 126, BASE + 124, BASE + 120, BASE + 128}, message));
    ExpectFault(CallFault::OutsideMemory, fixture.Encode(GIVE, {BASE + 128, BASE + 126, BASE + 124, BASE + 120, BASE + 127}, message));
  }

  TEST_METHOD(AnArrayArrivesWithItsCountAndRoomForWhatGoesBack)
  {
    // 128 bytes with a call area of 48, from offset 80: two rows, then room for three, then the count of what goes
    // back, each at a multiple of 8.
    const Fixture fixture(128);
    const Bytes message = Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0x03, 0x00, 0x00, 0x00}});
    Slots slots;
    ExpectFault(CallFault::None, fixture.Decode(ROWS, message, 48, slots));
    ExpectSlots({BASE + 80, 2, BASE + 96, 3, BASE + 120}, slots);
    fixture.Expect(80, {0x02, 0x01, 0x00, 0x00, 0x0D, 0x0C, 0x0B, 0x0A, 0x04, 0x03, 0x00, 0x00, 0x1D, 0x1C, 0x1B, 0x1A});
    fixture.Expect(96, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    fixture.Expect(120, {0, 0, 0, 0});
    fixture.ExpectUntouched(124, 4);
    fixture.ExpectUntouched(0, 80);

    // It takes 44 bytes, and 43 are one too few.
    const Fixture exact(124);
    ExpectFault(CallFault::None, exact.Decode(ROWS, message, 44, slots));
    const Fixture tight(123);
    ExpectFault(CallFault::TooLarge, tight.Decode(ROWS, message, 43, slots));
    tight.ExpectUntouched(0, 123);

    // An array of nothing and room for nothing still have their places, and the count its 4 bytes.
    const Fixture empty(128);
    ExpectFault(CallFault::None, empty.Decode(ROWS, {0, 0, 0, 0, 0, 0, 0, 0}, 48, slots));
    ExpectSlots({BASE + 80, 0, BASE + 80, 0, BASE + 80}, slots);
    empty.Expect(80, {0, 0, 0, 0});
    empty.ExpectUntouched(84, 44);
  }

  TEST_METHOD(TheBytesWrittenToACallAreaAreCounted)
  {
    const Fixture fixture(128);
    Slots slots;
    std::uint64_t areaBytes = 99;
    // A Record of 16 bytes as C lays it out, of which the message has 10, and the room for one: 32.
    ExpectFault(CallFault::None, fixture.Decode(RECORD, RECORD_IN_CALL, 48, slots, areaBytes));
    Assert::AreEqual(std::uint64_t{32}, areaBytes);
    // Two rows of 8 bytes, room for three, and the 4 bytes of the count that goes back. What lies between them to
    // make each begin at a multiple of 8 is not written, and not counted.
    const Bytes rows = Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0x03, 0x00, 0x00, 0x00}});
    ExpectFault(CallFault::None, fixture.Decode(ROWS, rows, 48, slots, areaBytes));
    Assert::AreEqual(std::uint64_t{16 + 24 + 4}, areaBytes);
    // An array of nothing and room for nothing: only the count.
    ExpectFault(CallFault::None, fixture.Decode(ROWS, {0, 0, 0, 0, 0, 0, 0, 0}, 48, slots, areaBytes));
    Assert::AreEqual(std::uint64_t{4}, areaBytes);
    // Numbers arrive in slots, and nothing of the call area is written for them.
    ExpectFault(CallFault::None, fixture.Decode(NUMBERS, NUMBERS_MESSAGE, 0, slots, areaBytes));
    Assert::AreEqual(std::uint64_t{0}, areaBytes);
    // A message that is refused wrote nothing.
    areaBytes = 99;
    ExpectFault(CallFault::TooLarge, fixture.Decode(RECORD, RECORD_IN_CALL, 31, slots, areaBytes));
    Assert::AreEqual(std::uint64_t{0}, areaBytes);
    areaBytes = 99;
    ExpectFault(CallFault::BadValue, fixture.Decode(RECORD, {1, 2, 3}, 48, slots, areaBytes));
    Assert::AreEqual(std::uint64_t{0}, areaBytes);
  }

  TEST_METHOD(AMessageThatIsNotTheOperationsValuesIsRefused)
  {
    const Fixture fixture(128);
    Slots slots;
    const Bytes message = Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0x03, 0x00, 0x00, 0x00}});
    // Every length short of the whole message, and one byte more.
    for (std::size_t length = 0; length < message.size(); ++length)
    {
      ExpectFault(CallFault::BadValue,
                  fixture.Decode(ROWS, Bytes(message.begin(), message.begin() + static_cast<std::ptrdiff_t>(length)), 48, slots));
    }
    Bytes longer = message;
    longer.push_back(0);
    ExpectFault(CallFault::BadValue, fixture.Decode(ROWS, longer, 48, slots));
    // A count the message has no elements for, up to the largest there is.
    ExpectFault(CallFault::BadValue,
                fixture.Decode(ROWS, Joined({{0x03, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0x03, 0x00, 0x00, 0x00}}), 48, slots));
    ExpectFault(CallFault::BadValue,
                fixture.Decode(ROWS, Joined({{0xFF, 0xFF, 0xFF, 0xFF}, ROWS_IN_CALL, {0x03, 0x00, 0x00, 0x00}}), 48, slots));
    // Room for more than the area has, up to the largest there is.
    ExpectFault(CallFault::TooLarge,
                fixture.Decode(ROWS, Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0x04, 0x00, 0x00, 0x00}}), 48, slots));
    ExpectFault(CallFault::TooLarge,
                fixture.Decode(ROWS, Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL, {0xFF, 0xFF, 0xFF, 0xFF}}), 48, slots));
    fixture.ExpectUntouched(0, 128);

    // An operation of no values has a message of no bytes.
    ExpectFault(CallFault::None, fixture.Decode(NOTHING, {}, 0, slots));
    ExpectFault(CallFault::BadValue, fixture.Decode(NOTHING, {0}, 0, slots));
    Bytes nothing = {1};
    ExpectFault(CallFault::None, fixture.Encode(NOTHING, {}, nothing));
    Assert::IsTrue(nothing.empty());
  }

  TEST_METHOD(TheWrongNumberOfSlotsIsRefused)
  {
    const Fixture fixture(128);
    Bytes bytes;
    ExpectFault(CallFault::BadValue, fixture.Encode(RECORD, {BASE}, bytes));
    ExpectFault(CallFault::BadValue, fixture.Encode(RECORD, {BASE, BASE, BASE}, bytes));
    ExpectFault(CallFault::BadValue, fixture.EncodeAnswer(RECORD, {BASE}, bytes));
    ExpectFault(CallFault::BadValue, fixture.DecodeAnswer(RECORD, RECORD_IN_CALL, {BASE}));
    Slots one(1, 0);
    std::uint64_t areaBytes = 0;
    ExpectFault(CallFault::BadValue, Runtime::DecodeMessage(fixture.Interface(), fixture.Operation(RECORD), RECORD_IN_CALL, {},
                                                            fixture.Memory(), 48, one, areaBytes));
    fixture.ExpectUntouched(0, 128);
  }

  TEST_METHOD(ABoolInAnArrayIsLookedAtInEveryElement)
  {
    Fixture fixture(128);
    Bytes message;
    // Three elements of a bool and a byte.
    fixture.Put(8, {0x01, 0xAA, 0x00, 0xBB, 0x01, 0xCC});
    ExpectFault(CallFault::None, fixture.Encode(FLAGS, {BASE + 8, 3, 0, 0, BASE + 64}, message));
    ExpectBytes({0x03, 0x00, 0x00, 0x00, 0x01, 0xAA, 0x00, 0xBB, 0x01, 0xCC, 0x00, 0x00, 0x00, 0x00}, message);
    fixture.Put(12, {0x02});
    ExpectFault(CallFault::BadValue, fixture.Encode(FLAGS, {BASE + 8, 3, 0, 0, BASE + 64}, message));
    // The third element is not part of an array of two.
    ExpectFault(CallFault::None, fixture.Encode(FLAGS, {BASE + 8, 2, 0, 0, BASE + 64}, message));

    Slots slots;
    const Fixture arriving(128);
    ExpectFault(CallFault::None,
                arriving.Decode(FLAGS, {0x02, 0x00, 0x00, 0x00, 0x01, 0xAA, 0x00, 0xBB, 0x00, 0x00, 0x00, 0x00}, 48, slots));
    arriving.Expect(80, {0x01, 0xAA, 0x00, 0xBB});
    const Fixture refused(128);
    ExpectFault(CallFault::BadValue,
                refused.Decode(FLAGS, {0x02, 0x00, 0x00, 0x00, 0x01, 0xAA, 0x02, 0xBB, 0x00, 0x00, 0x00, 0x00}, 48, slots));
    refused.ExpectUntouched(0, 128);
    // The byte beside the bool may be anything.
    const Fixture beside(128);
    ExpectFault(CallFault::None, beside.Decode(FLAGS, {0x02, 0x00, 0x00, 0x00, 0x01, 0x02, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00}, 48, slots));
  }

  TEST_METHOD(AnAnswerIsWhatTheCalledComponentLeftInItsRoom)
  {
    // One of each width, each where the runtime put its room: at multiples of 8 from offset 80.
    Fixture fixture(128);
    fixture.Put(80, {0x7F});
    fixture.Put(88, {0xFE, 0xFF});
    fixture.Put(96, {0x04, 0x03, 0x02, 0x01});
    fixture.Put(104, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F});
    fixture.Put(112, {0x01});
    const Slots slots = {BASE + 80, BASE + 88, BASE + 96, BASE + 104, BASE + 112};
    Bytes answer;
    ExpectFault(CallFault::None, fixture.EncodeAnswer(GIVE, slots, answer));
    ExpectBytes({0x7F, 0xFE, 0xFF, 0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F, 0x01}, answer);

    // A bool that is neither 0 nor 1 refuses the answer.
    fixture.Put(112, {0x02});
    ExpectFault(CallFault::BadValue, fixture.EncodeAnswer(GIVE, slots, answer));
    Assert::IsTrue(answer.empty());

    // A block is its runs, and the parameter's slot is not looked at.
    fixture.Put(16, RECORD_IN_MEMORY);
    ExpectFault(CallFault::None, fixture.EncodeAnswer(RECORD, {0xFFFFFFFFFFFFFFFFu, BASE + 16}, answer));
    ExpectBytes(RECORD_IN_CALL, answer);
  }

  TEST_METHOD(AnArrayComesBackWithTheCountTheCalledComponentWrote)
  {
    Fixture fixture(128);
    fixture.Put(32, ROWS_IN_MEMORY);
    // The room was for three, and the count was written at offset 64.
    const Slots slots = {0, 0, BASE + 32, 3, BASE + 64};
    Bytes answer;
    fixture.Put(64, {0x02, 0x00, 0x00, 0x00});
    ExpectFault(CallFault::None, fixture.EncodeAnswer(ROWS, slots, answer));
    ExpectBytes(Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL}), answer);

    fixture.Put(64, {0x00, 0x00, 0x00, 0x00});
    ExpectFault(CallFault::None, fixture.EncodeAnswer(ROWS, slots, answer));
    ExpectBytes({0x00, 0x00, 0x00, 0x00}, answer);

    fixture.Put(64, {0x03, 0x00, 0x00, 0x00});
    ExpectFault(CallFault::None, fixture.EncodeAnswer(ROWS, slots, answer));
    Assert::AreEqual(std::size_t{4 + 18}, answer.size());

    // More than there was room for breaks the interface: nothing is delivered.
    fixture.Put(64, {0x04, 0x00, 0x00, 0x00});
    ExpectFault(CallFault::ResultTooLarge, fixture.EncodeAnswer(ROWS, slots, answer));
    Assert::IsTrue(answer.empty());
    fixture.Put(64, {0xFF, 0xFF, 0xFF, 0xFF});
    ExpectFault(CallFault::ResultTooLarge, fixture.EncodeAnswer(ROWS, slots, answer));
    // The room is the low half of its slot.
    fixture.Put(64, {0x03, 0x00, 0x00, 0x00});
    ExpectFault(CallFault::None, fixture.EncodeAnswer(ROWS, {0, 0, BASE + 32, 0xFFFFFFFF00000003u, BASE + 64}, answer));
    ExpectFault(CallFault::ResultTooLarge, fixture.EncodeAnswer(ROWS, {0, 0, BASE + 32, 0xFFFFFFFF00000002u, BASE + 64}, answer));

    // Slots that do not lie in the memory are refused before anything is read. A count is 4 bytes, and the last 4
    // of the memory will do for it.
    fixture.Put(124, {0x01, 0x00, 0x00, 0x00});
    ExpectFault(CallFault::None, fixture.EncodeAnswer(ROWS, {0, 0, BASE + 32, 3, BASE + 124}, answer));
    Assert::AreEqual(std::size_t{4 + 6}, answer.size());
    ExpectFault(CallFault::OutsideMemory, fixture.EncodeAnswer(ROWS, {0, 0, BASE + 32, 3, BASE + 125}, answer));
    ExpectFault(CallFault::OutsideMemory, fixture.EncodeAnswer(ROWS, {0, 0, BASE + 120, 3, BASE + 64}, answer));
    ExpectFault(CallFault::OutsideMemory, fixture.EncodeAnswer(RECORD, {0, BASE + 113}, answer));
  }

  TEST_METHOD(AnAnswerIsWrittenWhereTheCallerSaidAndNowhereElse)
  {
    const Fixture fixture(128);
    // Each number takes as many bytes as its kind, and the bytes beside it are left alone.
    const Bytes answer = {0x7F, 0xFE, 0xFF, 0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F, 0x01};
    ExpectFault(CallFault::None, fixture.DecodeAnswer(GIVE, answer, {BASE + 1, BASE + 11, BASE + 21, BASE + 31, BASE + 41}));
    fixture.ExpectUntouched(0, 1);
    fixture.Expect(1, {0x7F});
    fixture.ExpectUntouched(2, 9);
    fixture.Expect(11, {0xFE, 0xFF});
    fixture.ExpectUntouched(13, 8);
    fixture.Expect(21, {0x04, 0x03, 0x02, 0x01});
    fixture.ExpectUntouched(25, 6);
    fixture.Expect(31, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F});
    fixture.ExpectUntouched(39, 2);
    fixture.Expect(41, {0x01});
    fixture.ExpectUntouched(42, 86);

    // Of a block only the bytes its runs cover are written.
    const Fixture block(128);
    ExpectFault(CallFault::None, block.DecodeAnswer(RECORD, RECORD_IN_CALL, {0, BASE + 48}));
    block.Expect(48, RECORD_IN_MEMORY);
    block.ExpectUntouched(0, 48);
    block.ExpectUntouched(64, 64);
  }

  TEST_METHOD(OfAnArrayOnlyTheElementsThatCameBackAreWritten)
  {
    const Fixture fixture(128);
    // Room for three rows at offset 32, and the count goes to offset 100.
    const Slots slots = {0, 0, BASE + 32, 3, BASE + 100};
    ExpectFault(CallFault::None, fixture.DecodeAnswer(ROWS, Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL}), slots));
    fixture.Expect(32, ROWS_IN_MEMORY);
    fixture.ExpectUntouched(48, 52);
    fixture.Expect(100, {0x02, 0x00, 0x00, 0x00});
    fixture.ExpectUntouched(104, 24);

    // None came back: only the count is written.
    const Fixture none(128);
    ExpectFault(CallFault::None, none.DecodeAnswer(ROWS, {0x00, 0x00, 0x00, 0x00}, slots));
    none.ExpectUntouched(0, 100);
    none.Expect(100, {0x00, 0x00, 0x00, 0x00});

    // A count is 4 bytes: the last 4 of the memory will do for it, and one further on will not.
    const Fixture last(128);
    ExpectFault(CallFault::None, last.DecodeAnswer(ROWS, {0x00, 0x00, 0x00, 0x00}, {0, 0, BASE + 32, 3, BASE + 124}));
    last.Expect(124, {0x00, 0x00, 0x00, 0x00});
    last.ExpectUntouched(0, 124);
    ExpectFault(CallFault::OutsideMemory, last.DecodeAnswer(ROWS, {0x00, 0x00, 0x00, 0x00}, {0, 0, BASE + 32, 3, BASE + 125}));
  }

  TEST_METHOD(AnAnswerThatIsNotTheOperationsResultsIsRefusedAndNothingIsWritten)
  {
    const Fixture fixture(128, 16);
    const Slots slots = {0, 0, BASE + 32, 3, BASE + 100};
    const Bytes answer = Joined({{0x02, 0x00, 0x00, 0x00}, ROWS_IN_CALL});
    for (std::size_t length = 0; length < answer.size(); ++length)
    {
      ExpectFault(CallFault::BadValue,
                  fixture.DecodeAnswer(ROWS, Bytes(answer.begin(), answer.begin() + static_cast<std::ptrdiff_t>(length)), slots));
    }
    Bytes longer = answer;
    longer.push_back(0);
    ExpectFault(CallFault::BadValue, fixture.DecodeAnswer(ROWS, longer, slots));
    // More than the caller made room for, whether or not the bytes are there.
    ExpectFault(CallFault::ResultTooLarge, fixture.DecodeAnswer(ROWS, {0x04, 0x00, 0x00, 0x00}, slots));
    ExpectFault(CallFault::ResultTooLarge,
                fixture.DecodeAnswer(ROWS, Joined({{0x04, 0x00, 0x00, 0x00}, ROWS_IN_CALL, ROWS_IN_CALL}), slots));
    ExpectFault(CallFault::ResultTooLarge, fixture.DecodeAnswer(ROWS, {0xFF, 0xFF, 0xFF, 0xFF}, slots));
    // A bool that is neither 0 nor 1, in the last result of five: the four before it are not written either.
    ExpectFault(CallFault::BadValue,
                fixture.DecodeAnswer(GIVE, {0x7F, 0xFE, 0xFF, 0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x3F, 0x02},
                                     {BASE + 17, BASE + 27, BASE + 37, BASE + 47, BASE + 57}));
    // The addresses are held to what they were held to when the call was made.
    ExpectFault(CallFault::ReadOnlyMemory, fixture.DecodeAnswer(ROWS, answer, {0, 0, BASE + 8, 3, BASE + 100}));
    ExpectFault(CallFault::OutsideMemory, fixture.DecodeAnswer(ROWS, answer, {0, 0, BASE + 32, 3, BASE + 125}));
    ExpectFault(CallFault::OutsideMemory, fixture.DecodeAnswer(ROWS, answer, {0, 0, BASE + 112, 3, BASE + 100}));
    ExpectFault(CallFault::ReadOnlyMemory, fixture.DecodeAnswer(RECORD, RECORD_IN_CALL, {0, BASE + 15}));
    fixture.ExpectUntouched(0, 128);
  }

  TEST_METHOD(BytesCrossAsTheyAre)
  {
    // An array of bytes is the same bytes in memory and in a call. 300 of them, out, in, back and home.
    Fixture caller(1024);
    for (std::size_t index = 0; index < 300; ++index)
    {
      caller.Put(100 + index, {static_cast<std::uint8_t>(index * 7)});
    }
    Bytes message;
    ExpectFault(CallFault::None, caller.Encode(BYTES, {BASE + 100, 300, BASE + 500, 400, BASE + 1000}, message));
    Assert::AreEqual(std::size_t{4 + 300 + 4}, message.size());
    Assert::AreEqual(std::uint32_t{0x2C}, std::uint32_t{message[0]});
    Assert::AreEqual(std::uint32_t{0x01}, std::uint32_t{message[1]});
    Assert::AreEqual(std::uint32_t{7}, std::uint32_t{message[5]});
    Assert::AreEqual(std::uint32_t{0x90}, std::uint32_t{message[304]}); // the room, 400
    Assert::AreEqual(std::uint32_t{0x01}, std::uint32_t{message[305]});

    // The called component has 1024 bytes of which the last 720 are its call area, from offset 304.
    Fixture callee(1024);
    Slots slots;
    ExpectFault(CallFault::None, callee.Decode(BYTES, message, 720, slots));
    ExpectSlots({BASE + 304, 300, BASE + 608, 400, BASE + 1008}, slots);
    callee.Expect(304, {0, 7, 14, 21});
    callee.Expect(304 + 299, {static_cast<std::uint8_t>(299 * 7)});
    callee.ExpectUntouched(604, 4);
    callee.Expect(608, {0, 0, 0, 0});
    callee.Expect(1007, {0});
    callee.Expect(1008, {0, 0, 0, 0});
    callee.ExpectUntouched(1012, 12);

    // It returns the first five bytes it was given, backwards.
    callee.Put(608, {28, 21, 14, 7, 0});
    callee.Put(1008, {5, 0, 0, 0});
    Bytes answer;
    ExpectFault(CallFault::None, callee.EncodeAnswer(BYTES, slots, answer));
    ExpectBytes({5, 0, 0, 0, 28, 21, 14, 7, 0}, answer);

    ExpectFault(CallFault::None, caller.DecodeAnswer(BYTES, answer, {BASE + 100, 300, BASE + 500, 400, BASE + 1000}));
    caller.Expect(500, {28, 21, 14, 7, 0});
    caller.ExpectUntouched(505, 495);
    caller.Expect(1000, {5, 0, 0, 0});
    caller.ExpectUntouched(1004, 20);
  }
};

} // namespace Neuron::RuntimeTests
