// Tests/RuntimeTests/CallHelpers.h
//
// The components the tests of calls across an interface are made of, as text (Design/Components.md, "The text form";
// ADR-005): a service that exports one interface with an operation for each thing a call has to get right, a client
// that imports it, and what writes the two from one list so that both hold the same interface.
#pragma once

#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::RuntimeTests
{

/// One operation of an interface in a test: its name, and its `.param` and `.result` lines.
struct TextOperation
{
  std::string_view name;
  std::string_view values;
  std::uint32_t valueSlotCount = 0; // the slots a call passes for its values, counted by hand
};

/// An interface as text, for the side that imports it or for the side that exports it. The exported one names, for
/// each operation, the function of the same name.
inline std::string InterfaceText(std::string_view _name, std::span<const TextOperation> _operations, bool _isExported)
{
  std::string text = ".interface " + std::string(_name) + " fused " + (_isExported ? "export" : "import") + "\n";
  for (const TextOperation& operation : _operations)
  {
    text += "  .operation " + std::string(operation.name) + " write\n" + std::string(operation.values);
    if (_isExported)
    {
      text += "    .export " + std::string(operation.name) + "\n";
    }
  }
  return text + ".end\n";
}

/// A function that passes its parameters on as a call across an interface: the handle, then a slot for each value.
/// It returns what the call left in the outcome's slot. The call is the function's instruction number
/// `_valueSlotCount + 1`, counted from 0.
inline std::string Stub(std::string_view _name, std::string_view _target, std::uint32_t _valueSlotCount,
                        std::string_view _instruction = "calli")
{
  const std::uint32_t passed = _valueSlotCount + 1;
  std::string text =
    ".function " + std::string(_name) + " returns params " + std::to_string(passed) + " slots " + std::to_string((2 * passed) + 1) + "\n";
  for (std::uint32_t index = 0; index < passed; ++index)
  {
    text += "    mov s" + std::to_string(passed + 1 + index) + ", s" + std::to_string(index) + "\n";
  }
  text += "    " + std::string(_instruction) + " s" + std::to_string(passed) + ", " + std::string(_target) + "\n";
  text += "    ret s" + std::to_string(passed) + "\n.end\n";
  return text;
}

/// The operations of the interface `Service`, in order. Their places are the constants below.
inline const std::vector<TextOperation>& ServiceOperations()
{
  static const std::vector<TextOperation> OPERATIONS = {
    {"Add", "    .param value u64\n    .param value u64\n    .result value u64\n", 3},
    {"SumBytes", "    .param array 1 { u8*1 @0 }\n    .result value u64\n", 3},
    {"Answer", "    .param value u64\n", 1},
    {"Layout", "    .param block 3 { u8*3 @0 }\n    .param array 1 { u8*1 @0 }\n    .result array 8 { u64*1 @0 }\n", 6},
    {"Fill", "    .param value u32\n    .result array 1 { u8*1 @0 }\n", 4},
    {"Truth", "    .param value u64\n    .result value bool\n", 2},
    {"Lazy", "    .result value u64\n", 1},
    {"Wide", "", 0},
    {"Crash", "    .param value u64\n", 1},
    {"Quit", "", 0},
    {"Flag", "    .param value bool\n    .result value u64\n", 2},
  };
  return OPERATIONS;
}

inline constexpr std::uint32_t SERVICE_ADD = 0;
inline constexpr std::uint32_t SERVICE_SUM_BYTES = 1;
inline constexpr std::uint32_t SERVICE_ANSWER = 2;
inline constexpr std::uint32_t SERVICE_LAYOUT = 3;
inline constexpr std::uint32_t SERVICE_FILL = 4;
inline constexpr std::uint32_t SERVICE_TRUTH = 5;
inline constexpr std::uint32_t SERVICE_LAZY = 6;
inline constexpr std::uint32_t SERVICE_WIDE = 7;
inline constexpr std::uint32_t SERVICE_CRASH = 8;
inline constexpr std::uint32_t SERVICE_QUIT = 9;
inline constexpr std::uint32_t SERVICE_FLAG = 10;

/// In the service, the function that carries out an operation has the operation's place plus one as its number, and
/// in the client so has the function that calls it.
[[nodiscard]] constexpr std::uint32_t FunctionOf(std::uint32_t _operation) noexcept
{
  return _operation + 1;
}

/// The service's memory is 4096 bytes, of which the last 256 are its call area; it counts its calls in the 8 bytes at
/// its first address.
inline constexpr std::uint64_t SERVICE_CALLS_ADDRESS = PCode::MEMORY_BASE_ADDRESS;
inline constexpr std::uint64_t SERVICE_CALL_AREA_ADDRESS = PCode::MEMORY_BASE_ADDRESS + 4096 - 256;
inline constexpr std::uint64_t SERVICE_CALL_AREA_BYTES = 256;

/// The component that exports `Service`. Each function is called with the handle in s0 and then a slot for each
/// value, and returns an outcome with no detail unless it says otherwise.
inline std::string ServiceText()
{
  return ".version 1\n.memory 4096\n.frames 64\n.callarea 256\n" + InterfaceText("Service", ServiceOperations(), true) + R"pasm(
.data
calls: .u64 0

; s1 and s2 the numbers, s3 where the result goes
.function Add returns params 4 slots 6
    call    CountCall, s0, s0
    add64   s4, s1, s2
    st64    s4, s3, 0
    const32 s5, 1
    ret     s5
.end

; s1 the bytes' address, s2 their count, s3 where the result goes
.function SumBytes returns params 4 slots 7
    call    CountCall, s0, s0
    const32 s4, 0
    jz      s2, done
next:
    ld8u    s5, s1, 0
    add64   s4, s4, s5
    addi64  s1, 1
    addi64  s2, -1
    jnz     s2, next
done:
    st64    s4, s3, 0
    const32 s6, 1
    ret     s6
.end

; s1 is what it returns: an outcome in the low half and a detail in the upper
.function Answer returns params 2 slots 2
    call    CountCall, s0, s0
    ret     s1
.end

; Writes the seven slots it was called with to the array that goes back.
.function Layout returns params 7 slots 9
    st64    s0, s4, 0
    st64    s1, s4, 8
    st64    s2, s4, 16
    st64    s3, s4, 24
    st64    s4, s4, 32
    st64    s5, s4, 40
    st64    s6, s4, 48
    const32 s7, 7
    st32    s7, s6, 0
    const32 s8, 1
    ret     s8
.end

; s1 is how many bytes it says it returns, whatever the room: s2 the array, s3 the room, s4 where the count goes
.function Fill returns params 5 slots 6
    call    CountCall, s0, s0
    st32    s1, s4, 0
    const32 s5, 1
    ret     s5
.end

; Returns the low byte of s1 as a bool, whatever it is.
.function Truth returns params 3 slots 4
    st8     s1, s2, 0
    const32 s3, 1
    ret     s3
.end

; Leaves the room for its result as it found it.
.function Lazy returns params 2 slots 3
    const32 s2, 1
    ret     s2
.end

; A frame of more slots than the component has.
.function Wide returns params 1 slots 100
    ret     s0
.end

; Divides by s1.
.function Crash returns params 2 slots 4
    const32 s2, 1
    divu32  s2, s2, s1
    const32 s3, 1
    ret     s3
.end

.function Quit returns params 1 slots 1
    const32 s0, 9
    end     s0
.end

; s1 the bool as it arrived, s2 where the result goes
.function Flag returns params 3 slots 4
    call    CountCall, s0, s0
    st64    s1, s2, 0
    const32 s3, 1
    ret     s3
.end

.function CountCall params 0 slots 2
    const32 s0, calls
    ld64    s1, s0, 0
    addi64  s1, 1
    st64    s1, s0, 0
    retv
.end
)pasm";
}

/// The component that imports `Service`: 4096 bytes of memory of which the first 16 can't be written, and for each
/// operation a function that calls it with the slots it was given.
inline std::string ClientText()
{
  std::string text = ".version 1\n.memory 4096\n.frames 64\n" + InterfaceText("Service", ServiceOperations(), false) +
                     ".rodata\n.u64 0x0807060504030201, 0x100F0E0D0C0B0A09\n";
  for (const TextOperation& operation : ServiceOperations())
  {
    text += Stub("Call" + std::string(operation.name), "Service." + std::string(operation.name), operation.valueSlotCount);
  }
  // After those: the same call of Add asked for again, which nothing here can be.
  text += Stub("RetryAdd", "Service.Add", 3, "retryi");
  return text;
}

inline constexpr std::uint32_t CLIENT_RETRY_ADD = 12;
inline constexpr std::uint64_t CLIENT_READ_ONLY_BYTES = 16;

/// A client and the service it calls, as one instance: component 0 and component 1.
inline std::vector<Group::Part> ClientAndService()
{
  static const std::string CLIENT = ClientText();
  static const std::string SERVICE = ServiceText();
  return {{CLIENT, {Group::ToComponent(1, 0)}}, {SERVICE, {}}};
}

} // namespace Neuron::RuntimeTests
