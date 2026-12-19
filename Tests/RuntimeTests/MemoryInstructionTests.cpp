// Tests/RuntimeTests/MemoryInstructionTests.cpp
//
// Known answers for the instructions that read and write the instance's memory (Design/Components.md, "The
// instructions", Memory): what each load and store does with its bytes, and every way an access stops the instance —
// below the memory's start, past its end, by a sum that wraps, and by a write to the part that can't be written. An
// instruction that stops the instance has written nothing.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using PCode::FaultKind;

// The memory every test here runs in: 4096 bytes from address 65,536, of which the first eight can't be written.
constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;
constexpr std::uint64_t MEMORY_BYTES = 4096;
constexpr std::uint64_t END = BASE + MEMORY_BYTES; // the first address past the memory
constexpr std::uint64_t READ_ONLY = BASE;          // eight bytes: 11 22 33 44 55 66 77 88
constexpr std::uint64_t DATA = BASE + 8;           // nine bytes: 80 91 A2 B3 C4 D5 E6 F7 01, and zeros after them

constexpr std::string_view MEMORY_LAYOUT = ".version 1\n.memory 4096\n.frames 16\n"
                                           ".rodata\n.u8 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88\n"
                                           ".data\n.u8 0x80, 0x91, 0xA2, 0xB3, 0xC4, 0xD5, 0xE6, 0xF7, 0x01\n";

// A program with that memory and one function.
std::string InMemory(std::string_view _signature, std::string_view _lines)
{
  return std::string(MEMORY_LAYOUT) + ".function F " + std::string(_signature) + "\n" + std::string(_lines) + "\n.end\n";
}

// A load of what is at `_address` + `_offset`; the slot for the result starts as all ones.
std::string LoadText(std::string_view _instruction, std::uint32_t _offset)
{
  return InMemory("returns params 1 slots 2",
                  "const64 s1, -1\n" + std::string(_instruction) + " s1, s0, " + std::to_string(_offset) + "\nret s1");
}

void ExpectLoad(std::string_view _instruction, std::uint64_t _address, std::uint32_t _offset, std::uint64_t _expected)
{
  Program program(LoadText(_instruction, _offset));
  Assert::AreEqual(_expected, program.Returns(1, {_address}), Wide(_instruction).c_str());
}

void ExpectLoadFault(std::string_view _instruction, std::uint64_t _address, std::uint32_t _offset)
{
  Program program(LoadText(_instruction, _offset));
  ExpectFaultAt(program.Call(1, {_address}), FaultKind::OutsideMemory, 1, 1);
}

// A store of `_value` at `_address` + `_offset`.
std::string StoreText(std::string_view _instruction, std::uint32_t _offset)
{
  return InMemory("params 2 slots 2", std::string(_instruction) + " s0, s1, " + std::to_string(_offset) + "\nretv");
}

// The bytes of the memory from an address on.
std::vector<std::uint8_t> BytesAt(Program& _program, std::uint64_t _address, std::size_t _count)
{
  const auto first = _program.Memory().begin() + static_cast<std::ptrdiff_t>(_address - BASE);
  return {first, first + static_cast<std::ptrdiff_t>(_count)};
}

void ExpectStore(std::string_view _instruction, std::uint64_t _value, const std::vector<std::uint8_t>& _expectedBytes)
{
  // Into the zeros after the data, with a byte on either side that must stay as it was.
  constexpr std::uint64_t TARGET = DATA + 32;
  Program program(StoreText(_instruction, 1));
  program.Memory()[static_cast<std::size_t>(TARGET - BASE)] = 0xEE;
  program.Memory()[static_cast<std::size_t>(TARGET - BASE) + 1 + _expectedBytes.size()] = 0xEE;
  Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                   static_cast<std::uint32_t>(program.Call(1, {_value, TARGET}).status));
  Assert::IsTrue(BytesAt(program, TARGET + 1, _expectedBytes.size()) == _expectedBytes, Wide(_instruction).c_str());
  Assert::AreEqual(std::uint32_t{0xEE}, program.ByteAt(TARGET), L"the byte before must stay");
  Assert::AreEqual(std::uint32_t{0xEE}, program.ByteAt(TARGET + 1 + _expectedBytes.size()), L"the byte after must stay");
}

// A store that stops the instance, and leaves every byte of the memory as it was.
void ExpectStoreFault(std::string_view _instruction, std::uint64_t _address, std::uint32_t _offset, FaultKind _kind)
{
  Program program(StoreText(_instruction, _offset));
  const std::vector<std::uint8_t> before = program.Memory();
  ExpectFaultAt(program.Call(1, {0xFFFFFFFFFFFFFFFFu, _address}), _kind, 1, 0);
  Assert::IsTrue(program.Memory() == before, L"a store that stops the instance writes nothing");
}

// `copy`, `fill` and `compare` with their three slots as given. `compare` finds its second address in the slot
// after b, so it is handed four.
constexpr std::string_view COPY = "copy s0, s1, s2\nretv";
constexpr std::string_view FILL = "fill s0, s1, s2\nretv";
constexpr std::string_view COMPARE = "const64 s4, -1\ncompare s4, s0, s2\nret s4";

std::uint64_t Compare(std::uint64_t _first, std::uint64_t _second, std::uint64_t _byteCount, std::string_view _data)
{
  Program program(".version 1\n.memory 4096\n.frames 16\n.data\n" + std::string(_data) + "\n.function F returns params 3 slots 5\n" +
                  std::string(COMPARE) + "\n.end\n");
  return program.Returns(1, {_first, _second, _byteCount});
}

} // namespace

TEST_CLASS(MemoryInstructionTests)
{
public:
  TEST_METHOD(ALoadReadsLittleEndianAndWidensAsItsNameSays)
  {
    ExpectLoad("ld8u", DATA, 0, 0x80u);
    ExpectLoad("ld8s", DATA, 0, 0xFFFFFFFFFFFFFF80u);
    ExpectLoad("ld16u", DATA, 0, 0x9180u);
    ExpectLoad("ld16s", DATA, 0, 0xFFFFFFFFFFFF9180u);
    ExpectLoad("ld32u", DATA, 0, 0xB3A29180u);
    ExpectLoad("ld32s", DATA, 0, 0xFFFFFFFFB3A29180u);
    ExpectLoad("ld64", DATA, 0, 0xF7E6D5C4B3A29180u);
  }

  TEST_METHOD(ASignedLoadOfAPositiveNumberLeavesTheRestZero)
  {
    ExpectLoad("ld8s", READ_ONLY, 0, 0x11u);
    ExpectLoad("ld16s", READ_ONLY, 0, 0x2211u);
    ExpectLoad("ld32s", READ_ONLY, 0, 0x44332211u);
  }

  TEST_METHOD(ALoadAddsItsOffsetAndNeedsNoAlignment)
  {
    ExpectLoad("ld8u", DATA, 8, 0x01u);
    ExpectLoad("ld16u", DATA, 7, 0x01F7u);
    ExpectLoad("ld32u", DATA, 1, 0xC4B3A291u);
    ExpectLoad("ld64", DATA, 1, 0x01F7E6D5C4B3A291u);
    ExpectLoad("ld64", READ_ONLY, 3, 0xA291808877665544u);
    // The largest offset there is.
    ExpectLoad("ld8u", DATA - 65535, 65535, 0x80u);
  }

  TEST_METHOD(ALoadMayTouchTheFirstAndTheLastByte)
  {
    ExpectLoad("ld8u", BASE, 0, 0x11u);
    ExpectLoad("ld8u", END - 1, 0, 0);
    ExpectLoad("ld16u", END - 2, 0, 0);
    ExpectLoad("ld32u", END - 4, 0, 0);
    ExpectLoad("ld64", END - 8, 0, 0);
    ExpectLoad("ld64", END - 16, 8, 0);
  }

  TEST_METHOD(ALoadPastTheEndStopsTheInstance)
  {
    for (const char* instruction : {"ld8u", "ld8s"})
    {
      ExpectLoadFault(instruction, END, 0);
      ExpectLoadFault(instruction, END - 1, 1);
    }
    for (const char* instruction : {"ld16u", "ld16s"})
    {
      ExpectLoadFault(instruction, END - 1, 0);
      ExpectLoadFault(instruction, END, 0);
    }
    for (const char* instruction : {"ld32u", "ld32s"})
    {
      ExpectLoadFault(instruction, END - 3, 0);
      ExpectLoadFault(instruction, END - 4, 1);
    }
    ExpectLoadFault("ld64", END - 7, 0);
    ExpectLoadFault("ld64", END - 8, 1);
    ExpectLoadFault("ld64", 0x7FFFFFFFFFFFFFFFu, 0);
  }

  TEST_METHOD(ALoadBelowTheStartStopsTheInstance)
  {
    for (const char* instruction : {"ld8u", "ld8s", "ld16u", "ld16s", "ld32u", "ld32s", "ld64"})
    {
      ExpectLoadFault(instruction, 0, 0); // a null pointer
      ExpectLoadFault(instruction, 8, 0);
      ExpectLoadFault(instruction, BASE - 1, 0);
      ExpectLoadFault(instruction, 0, 65535);
    }
  }

  TEST_METHOD(AnAddressThatWrapsStopsTheInstance)
  {
    for (const char* instruction : {"ld8u", "ld16s", "ld32u", "ld64"})
    {
      // The sum wraps to 0, to 65,534 and to 1: all below the memory's start.
      ExpectLoadFault(instruction, 0xFFFFFFFFFFFFFFFFu, 1);
      ExpectLoadFault(instruction, 0xFFFFFFFFFFFFFFFFu, 65535);
      ExpectLoadFault(instruction, 0xFFFFFFFFFFFF0002u, 65535);
      ExpectLoadFault(instruction, 0xFFFFFFFFFFFFFFFFu, 0);
    }
    ExpectStoreFault("st64", 0xFFFFFFFFFFFFFFFFu, 65535, FaultKind::OutsideMemory);
    ExpectStoreFault("st8", 0xFFFFFFFFFFFFFFFFu, 1, FaultKind::OutsideMemory);
  }

  TEST_METHOD(AStoreWritesTheLowBitsLittleEndian)
  {
    ExpectStore("st8", 0x1122334455667788u, {0x88});
    ExpectStore("st16", 0x1122334455667788u, {0x88, 0x77});
    ExpectStore("st32", 0x1122334455667788u, {0x88, 0x77, 0x66, 0x55});
    ExpectStore("st64", 0x1122334455667788u, {0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11});
  }

  TEST_METHOD(AStoreMayTouchTheFirstWritableAndTheLastByte)
  {
    for (const char* instruction : {"st8", "st16", "st32", "st64"})
    {
      Program program(StoreText(instruction, 0));
      Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                       static_cast<std::uint32_t>(program.Call(1, {0xAAu, DATA}).status), Wide(instruction).c_str());
      Assert::AreEqual(std::uint32_t{0xAA}, program.ByteAt(DATA));
    }
    // Each at the last address it fits at.
    const std::pair<const char*, std::uint64_t> last[] = {{"st8", 1}, {"st16", 2}, {"st32", 4}, {"st64", 8}};
    for (const auto& [instruction, byteCount] : last)
    {
      Program program(StoreText(instruction, 0));
      Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                       static_cast<std::uint32_t>(program.Call(1, {0x5A5A5A5A5A5A5A5Au, END - byteCount}).status),
                       Wide(instruction).c_str());
      Assert::AreEqual(std::uint32_t{0x5A}, program.ByteAt(END - 1));
      Assert::AreEqual(std::uint32_t{0x5A}, program.ByteAt(END - byteCount));
      Assert::AreEqual(std::uint32_t{0}, program.ByteAt(END - byteCount - 1));
    }
    Program last64(StoreText("st64", 8));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(last64.Call(1, {0x0102030405060708u, END - 16}).status));
    Assert::AreEqual(std::uint32_t{0x08}, last64.ByteAt(END - 8));
    Assert::AreEqual(std::uint32_t{0x01}, last64.ByteAt(END - 1));
  }

  TEST_METHOD(AStoreOutsideTheMemoryStopsTheInstance)
  {
    ExpectStoreFault("st8", END, 0, FaultKind::OutsideMemory);
    ExpectStoreFault("st16", END - 1, 0, FaultKind::OutsideMemory);
    ExpectStoreFault("st32", END - 3, 0, FaultKind::OutsideMemory);
    ExpectStoreFault("st64", END - 7, 0, FaultKind::OutsideMemory);
    ExpectStoreFault("st64", END - 8, 1, FaultKind::OutsideMemory);
    for (const char* instruction : {"st8", "st16", "st32", "st64"})
    {
      // Below the start is outside the memory, and is never taken for the part that can't be written.
      ExpectStoreFault(instruction, 0, 0, FaultKind::OutsideMemory);
      ExpectStoreFault(instruction, BASE - 1, 0, FaultKind::OutsideMemory);
    }
  }

  TEST_METHOD(AStoreToWhatCannotBeWrittenStopsTheInstance)
  {
    for (const char* instruction : {"st8", "st16", "st32", "st64"})
    {
      ExpectStoreFault(instruction, READ_ONLY, 0, FaultKind::ReadOnlyMemory);
      ExpectStoreFault(instruction, READ_ONLY, 7, FaultKind::ReadOnlyMemory); // its last byte
    }
    // One that begins in that part and ends past it has touched a byte of it.
    ExpectStoreFault("st16", DATA - 1, 0, FaultKind::ReadOnlyMemory);
    ExpectStoreFault("st32", DATA - 1, 0, FaultKind::ReadOnlyMemory);
    ExpectStoreFault("st64", DATA - 1, 0, FaultKind::ReadOnlyMemory);
  }

  TEST_METHOD(AMemoryOfNoBytesHasNoAddress)
  {
    Program load(".version 1\n.frames 4\n.function F returns params 1 slots 2\nld8u s1, s0, 0\nret s1\n.end\n");
    ExpectFaultAt(load.Call(1, {BASE}), FaultKind::OutsideMemory, 1, 0);
    Program store(".version 1\n.frames 4\n.function F params 1 slots 1\nst8 s0, s0, 0\nretv\n.end\n");
    ExpectFaultAt(store.Call(1, {BASE}), FaultKind::OutsideMemory, 1, 0);
    Program fill(".version 1\n.frames 4\n.function F params 3 slots 3\nfill s0, s1, s2\nretv\n.end\n");
    ExpectFaultAt(fill.Call(1, {BASE, 0, 1}), FaultKind::OutsideMemory, 1, 0);
  }

  TEST_METHOD(CopyCopiesItsBytes)
  {
    Program program(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(program.Call(1, {DATA + 100, READ_ONLY, 12}).status));
    const std::vector<std::uint8_t> expected{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x80, 0x91, 0xA2, 0xB3};
    Assert::IsTrue(BytesAt(program, DATA + 100, 12) == expected);
    Assert::AreEqual(std::uint32_t{0}, program.ByteAt(DATA + 99));
    Assert::AreEqual(std::uint32_t{0}, program.ByteAt(DATA + 112));
  }

  TEST_METHOD(CopyOfOverlappingRangesGivesWhatAThirdPlaceWould)
  {
    // Forwards by two: 80 91 A2 B3 C4 D5 E6 F7 becomes 80 91 80 91 A2 B3 C4 D5.
    Program forwards(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(forwards.Call(1, {DATA + 2, DATA, 6}).status));
    Assert::IsTrue(BytesAt(forwards, DATA, 9) == std::vector<std::uint8_t>{0x80, 0x91, 0x80, 0x91, 0xA2, 0xB3, 0xC4, 0xD5, 0x01});

    // Backwards by two: it becomes A2 B3 C4 D5 E6 F7 E6 F7.
    Program backwards(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(backwards.Call(1, {DATA, DATA + 2, 6}).status));
    Assert::IsTrue(BytesAt(backwards, DATA, 9) == std::vector<std::uint8_t>{0xA2, 0xB3, 0xC4, 0xD5, 0xE6, 0xF7, 0xE6, 0xF7, 0x01});

    // Onto itself.
    Program same(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(same.Call(1, {DATA, DATA, 9}).status));
    Assert::IsTrue(BytesAt(same, DATA, 9) == std::vector<std::uint8_t>{0x80, 0x91, 0xA2, 0xB3, 0xC4, 0xD5, 0xE6, 0xF7, 0x01});
  }

  TEST_METHOD(CopyMayReachTheLastByteAndNoFurther)
  {
    Program fits(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(fits.Call(1, {END - 8, READ_ONLY, 8}).status));
    Assert::AreEqual(std::uint32_t{0x88}, fits.ByteAt(END - 1));

    // The whole writable part, from the whole memory less eight bytes.
    Program whole(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(whole.Call(1, {DATA, BASE, MEMORY_BYTES - 8}).status));
    Assert::AreEqual(std::uint32_t{0x11}, whole.ByteAt(DATA));
  }

  TEST_METHOD(ACopyThatWouldLeaveTheMemoryWritesNothing)
  {
    const std::uint64_t cases[][3] = {
      {END - 7, READ_ONLY, 8},           // its last byte would be written past the end
      {DATA, END - 7, 8},                // its last byte would be read past the end
      {DATA, BASE, MEMORY_BYTES + 1},    // longer than the memory
      {DATA, BASE, 0xFFFFFFFFFFFFFFFFu}, // a length no memory has
      {DATA, 0, 1},                      // from a null pointer
      {0, DATA, 1},                      // to one
      {BASE - 1, DATA, 2},               // from just below the start
      {0xFFFFFFFFFFFFFFFFu, DATA, 2},    // an address at the top of the range
      {DATA, DATA + 1, 0x8000000000000000u},
    };
    for (const auto& one : cases)
    {
      Program program(InMemory("params 3 slots 3", COPY));
      const std::vector<std::uint8_t> before = program.Memory();
      ExpectFaultAt(program.Call(1, {one[0], one[1], one[2]}), FaultKind::OutsideMemory, 1, 0);
      Assert::IsTrue(program.Memory() == before, L"a copy that stops the instance writes nothing");
    }
  }

  TEST_METHOD(ACopyOntoWhatCannotBeWrittenWritesNothing)
  {
    for (const std::uint64_t to : {READ_ONLY, READ_ONLY + 7, DATA - 1})
    {
      Program program(InMemory("params 3 slots 3", COPY));
      const std::vector<std::uint8_t> before = program.Memory();
      ExpectFaultAt(program.Call(1, {to, DATA + 64, 4}), FaultKind::ReadOnlyMemory, 1, 0);
      Assert::IsTrue(program.Memory() == before, L"a copy that stops the instance writes nothing");
    }
    // Reading that part is ordinary, and so is copying out of it.
    Program reads(InMemory("params 3 slots 3", COPY));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(reads.Call(1, {DATA, READ_ONLY, 8}).status));
  }

  TEST_METHOD(ABlockOfNoBytesTouchesNothingWhateverItsAddresses)
  {
    const std::uint64_t addresses[] = {0, 1, BASE - 1, READ_ONLY, END, END + 1, 0xFFFFFFFFFFFFFFFFu};
    for (const std::uint64_t first : addresses)
    {
      for (const std::uint64_t second : addresses)
      {
        Program copy(InMemory("params 3 slots 3", COPY));
        const std::vector<std::uint8_t> before = copy.Memory();
        Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                         static_cast<std::uint32_t>(copy.Call(1, {first, second, 0}).status));
        Assert::IsTrue(copy.Memory() == before);

        Program fill(InMemory("params 3 slots 3", FILL));
        Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                         static_cast<std::uint32_t>(fill.Call(1, {first, 0xFF, 0}).status));
        Assert::IsTrue(fill.Memory() == before);

        // And such a `compare` gives 0.
        Program compare(InMemory("returns params 3 slots 5", COMPARE));
        Assert::AreEqual(std::uint64_t{0}, compare.Returns(1, {first, second, 0}));
      }
    }
  }

  TEST_METHOD(FillWritesTheLowEightBitsOfItsValue)
  {
    Program program(InMemory("params 3 slots 3", FILL));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(program.Call(1, {DATA + 2, 0x123456789ABCDEA5u, 5}).status));
    Assert::IsTrue(BytesAt(program, DATA, 9) == std::vector<std::uint8_t>{0x80, 0x91, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5, 0xF7, 0x01});

    Program toTheEnd(InMemory("params 3 slots 3", FILL));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned),
                     static_cast<std::uint32_t>(toTheEnd.Call(1, {DATA, 0x100u, MEMORY_BYTES - 8}).status));
    Assert::AreEqual(std::uint32_t{0}, toTheEnd.ByteAt(DATA));
    Assert::AreEqual(std::uint32_t{0x11}, toTheEnd.ByteAt(READ_ONLY));
  }

  TEST_METHOD(AFillThatWouldLeaveTheMemoryOrWriteWhatItCannotWritesNothing)
  {
    const std::uint64_t outside[][2] = {
      {END - 3, 4}, {DATA, MEMORY_BYTES - 7}, {DATA, 0xFFFFFFFFFFFFFFFFu}, {0, 1}, {BASE - 1, 2}, {END, 1}, {0xFFFFFFFFFFFFFFFFu, 2},
    };
    for (const auto& one : outside)
    {
      Program program(InMemory("params 3 slots 3", FILL));
      const std::vector<std::uint8_t> before = program.Memory();
      ExpectFaultAt(program.Call(1, {one[0], 0xFF, one[1]}), FaultKind::OutsideMemory, 1, 0);
      Assert::IsTrue(program.Memory() == before, L"a fill that stops the instance writes nothing");
    }
    for (const std::uint64_t to : {READ_ONLY, READ_ONLY + 7})
    {
      Program program(InMemory("params 3 slots 3", FILL));
      const std::vector<std::uint8_t> before = program.Memory();
      ExpectFaultAt(program.Call(1, {to, 0xFF, 16}), FaultKind::ReadOnlyMemory, 1, 0);
      Assert::IsTrue(program.Memory() == before, L"a fill that stops the instance writes nothing");
    }
  }

  TEST_METHOD(CompareSaysWhichWayTheFirstDifferenceGoes)
  {
    constexpr std::string_view DATA_TEXT = ".bytes \"abcdefgh\"\n.bytes \"abcdEfgh\"\n.u8 0x80, 0x7F, 0x00, 0xFF";
    constexpr std::uint64_t LEFT = BASE;           // abcdefgh
    constexpr std::uint64_t RIGHT = BASE + 8;      // abcdEfgh
    constexpr std::uint64_t HIGH = BASE + 16;      // 80
    constexpr std::uint64_t LOW = BASE + 17;       // 7F
    constexpr std::uint64_t ZERO = BASE + 18;      // 00
    constexpr std::uint64_t TOP = BASE + 19;       // FF
    constexpr std::uint64_t SMALLER = 0xFFFFFFFFu; // the 32-bit number minus one, with the upper half zero

    Assert::AreEqual(std::uint64_t{0}, Compare(LEFT, LEFT, 8, DATA_TEXT));
    Assert::AreEqual(std::uint64_t{0}, Compare(LEFT, RIGHT, 4, DATA_TEXT));
    Assert::AreEqual(std::uint64_t{1}, Compare(LEFT, RIGHT, 5, DATA_TEXT)); // 'e' is larger than 'E'
    Assert::AreEqual(SMALLER, Compare(RIGHT, LEFT, 5, DATA_TEXT));
    Assert::AreEqual(std::uint64_t{1}, Compare(LEFT, RIGHT, 8, DATA_TEXT));
    Assert::AreEqual(SMALLER, Compare(RIGHT, LEFT, 8, DATA_TEXT));
    // The bytes after the first difference decide nothing.
    Assert::AreEqual(SMALLER, Compare(LEFT, LEFT + 1, 7, DATA_TEXT));
    // As unsigned bytes: 80 is larger than 7F, and FF than 00.
    Assert::AreEqual(std::uint64_t{1}, Compare(HIGH, LOW, 1, DATA_TEXT));
    Assert::AreEqual(SMALLER, Compare(LOW, HIGH, 1, DATA_TEXT));
    Assert::AreEqual(std::uint64_t{1}, Compare(TOP, ZERO, 1, DATA_TEXT));
    Assert::AreEqual(SMALLER, Compare(ZERO, TOP, 1, DATA_TEXT));
  }

  TEST_METHOD(CompareMayReachTheLastByteAndNoFurther)
  {
    Assert::AreEqual(std::uint64_t{0}, Compare(END - 8, END - 16, 8, ".u8 1"));
    Assert::AreEqual(std::uint64_t{1}, Compare(BASE, END - 1, 1, ".u8 1"));

    const std::uint64_t cases[][3] = {
      {END - 7, BASE, 8}, {BASE, END - 7, 8},  {BASE, BASE, MEMORY_BYTES + 1},    {0, BASE, 1},
      {BASE, 0, 1},       {BASE, BASE - 1, 2}, {BASE, BASE, 0xFFFFFFFFFFFFFFFFu}, {0xFFFFFFFFFFFFFFFFu, BASE, 2},
    };
    for (const auto& one : cases)
    {
      Program program(InMemory("returns params 3 slots 5", COMPARE));
      ExpectFaultAt(program.Call(1, {one[0], one[1], one[2]}), FaultKind::OutsideMemory, 1, 1);
    }
  }

  TEST_METHOD(TheMemoryStartsAsItsImageAndZeroAfterIt)
  {
    Program program(InMemory("params 0 slots 1", "retv"));
    const std::vector<std::uint8_t> image{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x80,
                                          0x91, 0xA2, 0xB3, 0xC4, 0xD5, 0xE6, 0xF7, 0x01};
    Assert::IsTrue(BytesAt(program, BASE, image.size()) == image);
    for (std::uint64_t address = BASE + image.size(); address < END; ++address)
    {
      Assert::AreEqual(std::uint32_t{0}, program.ByteAt(address));
    }
  }
};

} // namespace Neuron::RuntimeTests
