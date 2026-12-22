// Fuzz/CallValuesFuzz/CallValuesFuzz.cpp
//
// The fuzz target of a call's values (AGENTS.md §3; ADR-009, ADR-022, ADR-046): the routines of Runtime/CallValues.h,
// which copy the operands and results of a call between a component's memory and bytes that may come from another
// machine. An input is an interface's description and what follows it: a caller's memory and slots, and bytes to put in
// the place of a message and of an answer. The description comes from a component that was verified, so one the reader
// refuses ends the input; everything after it is untrusted.
//
// Three messages are decoded for each input: the one the caller's slots and memory make, that one with a byte changed
// or its end cut off, and one that is bytes from the input alone. The second is what reaches past the first check: a
// message made up from nothing seldom has the length its counts ask for. Answers go the same three ways. What is held:
//
//   - a message or an answer that is refused has changed no memory, and an answer to a call that was made is never
//     refused for an address;
//   - what was decoded lies in the call area, nothing outside the call area is written, and it encodes back to the same
//     bytes and the same handles;
//   - one number of handles fits a message, and with any other it is refused;
//   - what the encoder makes, the decoder takes, unless the call area is too small.
//
// Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "CoreLibrary/LittleEndian.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"
#include "Runtime/CallValues.h"
#include "Runtime/Memory.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::CallValuesFuzz
{
namespace
{

using PCode::InterfaceDescription;
using PCode::OperationDescription;
using PCode::ValueDescription;
using PCode::ValueShape;
using Runtime::CallFault;
using Runtime::HandleValue;
using Runtime::Memory;

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t MEMORY_BYTES = 1024;
constexpr std::uint64_t MESSAGE_BYTES_MAX = 4096;
constexpr std::size_t MADE_UP_BYTES_MAX = 255;
constexpr std::size_t HANDLE_COUNT_TRIED_MAX = 64;
constexpr std::uint64_t FIRST_RECEIVER_NUMBER = 0x1122334455660001;

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

/// The input after its description, from the front. Once it is used up, every byte is zero.
class Input
{
public:
  explicit Input(std::span<const std::uint8_t> _bytes) noexcept
    : m_bytes(_bytes)
  {
  }

  [[nodiscard]] std::uint8_t TakeU8() noexcept
  {
    if (m_bytes.empty())
    {
      return 0;
    }
    const std::uint8_t byte = m_bytes.front();
    m_bytes = m_bytes.subspan(1);
    return byte;
  }

  [[nodiscard]] std::uint16_t TakeU16() noexcept
  {
    const std::array<std::uint8_t, sizeof(std::uint16_t)> number{TakeU8(), TakeU8()};
    return CoreLibrary::LoadLe16(number.data());
  }

  [[nodiscard]] std::uint64_t TakeU64() noexcept
  {
    std::uint64_t value = 0;
    for (std::uint32_t shift = 0; shift < 64; shift += 8)
    {
      value |= std::uint64_t{TakeU8()} << shift;
    }
    return value;
  }

  /// A length of one byte, and as many bytes as it says or as there are.
  [[nodiscard]] Bytes TakeBytes() noexcept
  {
    static_assert(MADE_UP_BYTES_MAX == 0xFF);
    // The length first and in a statement of its own: the order in which arguments are evaluated is the compiler's.
    const std::size_t wanted = TakeU8();
    const std::size_t byteCount = std::min(wanted, m_bytes.size());
    const std::span<const std::uint8_t> taken = m_bytes.first(byteCount);
    m_bytes = m_bytes.subspan(byteCount);
    return {taken.begin(), taken.end()};
  }

private:
  std::span<const std::uint8_t> m_bytes;
};

/// The operation under test, and what each routine is driven by.
struct Call
{
  const InterfaceDescription& description;
  const OperationDescription& operation;
};

/// A memory filled from the input, a few bytes over and over.
[[nodiscard]] Bytes MemoryFrom(Input& _input)
{
  const Bytes pattern = _input.TakeBytes();
  Bytes memory(MEMORY_BYTES);
  for (std::size_t index = 0; !pattern.empty() && index < memory.size(); ++index)
  {
    memory[index] = pattern[index % pattern.size()];
  }
  return memory;
}

/// An address in the memory, or, for the input's highest values, any 64 bits.
[[nodiscard]] std::uint64_t AddressFrom(Input& _input) noexcept
{
  constexpr std::uint16_t FIRST_ANY_VALUE = 0xFF00;
  const std::uint16_t chosen = _input.TakeU16();
  return chosen >= FIRST_ANY_VALUE ? _input.TakeU64() : PCode::MEMORY_BASE_ADDRESS + (chosen % MEMORY_BYTES);
}

/// A small count, or, for the input's highest values, any 64 bits: the high half of a count's slot means nothing.
[[nodiscard]] std::uint64_t CountFrom(Input& _input) noexcept
{
  constexpr std::uint8_t FIRST_ANY_VALUE = 0xF0;
  const std::uint8_t chosen = _input.TakeU8();
  return chosen >= FIRST_ANY_VALUE ? _input.TakeU64() : chosen;
}

/// The slots a caller passes, as Design/Components.md lays them out.
[[nodiscard]] std::vector<std::uint64_t> CallerSlots(const Call& _call, Input& _input)
{
  std::vector<std::uint64_t> slots;
  for (const ValueDescription& parameter : _call.description.ParametersOf(_call.operation))
  {
    slots.push_back(parameter.shape == ValueShape::One ? _input.TakeU64() : AddressFrom(_input));
    if (parameter.shape == ValueShape::CountedArray)
    {
      slots.push_back(CountFrom(_input));
    }
  }
  for (const ValueDescription& result : _call.description.ResultsOf(_call.operation))
  {
    slots.push_back(AddressFrom(_input));
    if (result.shape == ValueShape::CountedArray)
    {
      slots.push_back(CountFrom(_input));
      slots.push_back(AddressFrom(_input));
    }
  }
  Require(slots.size() == Runtime::ValueSlotCount(_call.description, _call.operation));
  return slots;
}

/// The receiver's numbers for the handles of a message: any will do, as long as each is its own.
[[nodiscard]] std::vector<std::uint64_t> ReceiverNumbers(std::size_t _count)
{
  std::vector<std::uint64_t> numbers(_count);
  for (std::size_t index = 0; index < _count; ++index)
  {
    numbers[index] = FIRST_RECEIVER_NUMBER + index;
  }
  return numbers;
}

/// The handles that came back are those that were listed, each with the receiver's number.
void RequireSameHandles(std::span<const HandleValue> _handles, std::span<const HandleValue> _listed,
                        std::span<const std::uint64_t> _numbers)
{
  Require(_handles.size() == _listed.size() && _handles.size() == _numbers.size());
  for (std::size_t index = 0; index < _handles.size(); ++index)
  {
    Require(_handles[index].number == _numbers[index]);
    Require(_handles[index].handleInterface == _listed[index].handleInterface && _handles[index].mode == _listed[index].mode);
  }
}

using ListRoutine = decltype(&Runtime::ListMessageHandles);

/// How many handles go with these bytes, found by asking for each number in turn. At most one is right. None when no
/// number fits, or when more would than are tried.
[[nodiscard]] std::optional<std::size_t> HandleCountOf(const Call& _call, ListRoutine _list, std::span<const std::uint8_t> _bytes)
{
  std::optional<std::size_t> found;
  std::vector<HandleValue> listed;
  for (std::size_t count = 0; count <= HANDLE_COUNT_TRIED_MAX; ++count)
  {
    const CallFault fault = _list(_call.description, _call.operation, _bytes, count, listed);
    Require(fault == CallFault::None || fault == CallFault::BadValue);
    if (fault == CallFault::None)
    {
      Require(!found.has_value() && listed.size() == count);
      found = count;
    }
  }
  return found;
}

/// Whether decoding an answer into slots whose results may lie over each other can be undone.
enum class ResultRoom
{
  Apart,
  MayOverlap
};

/// One answer to a call that was made with these slots: they passed EncodeMessage or came from DecodeMessage, so no
/// answer is refused for an address. `_handleCount` handles come with it.
CallFault CheckAnswer(const Call& _call, std::span<const std::uint8_t> _answer, std::size_t _handleCount,
                      std::span<const std::uint64_t> _slots, const Bytes& _memory, std::uint64_t _readOnlyBytes, ResultRoom _room)
{
  Bytes after = _memory;
  const Memory memory(after, _readOnlyBytes);
  const std::vector<std::uint64_t> numbers = ReceiverNumbers(_handleCount);
  const CallFault fault = Runtime::DecodeAnswer(_call.description, _call.operation, _answer, numbers, _slots, memory);
  if (fault != CallFault::None)
  {
    Require(fault == CallFault::BadValue || fault == CallFault::ResultTooLarge);
    Require(after == _memory);
    return fault;
  }
  Require(std::equal(after.begin(), after.begin() + static_cast<std::ptrdiff_t>(_readOnlyBytes), _memory.begin()));
  std::vector<HandleValue> listed;
  Require(Runtime::ListAnswerHandles(_call.description, _call.operation, _answer, _handleCount, listed) == CallFault::None);
  Require(_handleCount <= Runtime::ResultHandleCountMax(_call.description, _call.operation, _slots));
  if (_room == ResultRoom::Apart)
  {
    Bytes answer;
    std::vector<HandleValue> handles;
    Require(Runtime::EncodeAnswer(_call.description, _call.operation, _slots, memory, answer, handles) == CallFault::None);
    Require(std::ranges::equal(answer, _answer));
    RequireSameHandles(handles, listed, numbers);
  }
  return fault;
}

/// Bytes that may be anything as an answer, with the number of handles that fits them and with one that does not.
void CheckAnyAnswer(const Call& _call, std::span<const std::uint8_t> _answer, std::span<const std::uint64_t> _slots, const Bytes& _memory,
                    std::uint64_t _readOnlyBytes, ResultRoom _room)
{
  const std::size_t handleCount = HandleCountOf(_call, &Runtime::ListAnswerHandles, _answer).value_or(0);
  (void)CheckAnswer(_call, _answer, handleCount, _slots, _memory, _readOnlyBytes, _room);
  Require(CheckAnswer(_call, _answer, handleCount + 1, _slots, _memory, _readOnlyBytes, _room) != CallFault::None);
}

/// What the called function leaves in the room for its results: bytes from the input, and a count for each array.
void WriteResults(const Call& _call, std::span<const std::uint64_t> _slots, const Memory& _memory, Input& _input)
{
  const Bytes pattern = _input.TakeBytes();
  std::size_t slot = 0;
  for (const ValueDescription& parameter : _call.description.ParametersOf(_call.operation))
  {
    slot += parameter.shape == ValueShape::CountedArray ? 2 : 1;
  }
  for (const ValueDescription& result : _call.description.ResultsOf(_call.operation))
  {
    const bool isArray = result.shape == ValueShape::CountedArray;
    const std::uint64_t elementBytes =
      result.shape == ValueShape::One ? PCode::MemoryBytesOf(_call.description.RunsOf(result).front().kind) : result.elementBytes;
    const std::uint64_t roomBytes = elementBytes * (isArray ? _slots[slot + 1] : 1);
    for (std::uint64_t index = 0; !pattern.empty() && index < roomBytes; ++index)
    {
      *_memory.At(_slots[slot] + index) = pattern[static_cast<std::size_t>(index % pattern.size())];
    }
    if (isArray)
    {
      CoreLibrary::StoreLe32(_memory.At(_slots[slot + 2]), static_cast<std::uint32_t>(CountFrom(_input)));
    }
    slot += isArray ? 3 : 1;
  }
}

/// An answer with one more element in its first array than the call has room for, which the caller must refuse: the
/// called function is told of one more, and says it filled them all. Nothing is checked when that does not fit the
/// memory, or when what lies there is no value of the array.
void CheckAnswerPastRoom(const Call& _call, std::span<const std::uint64_t> _slots, const Bytes& _memory)
{
  std::vector<std::uint64_t> wider(_slots.begin(), _slots.end());
  std::size_t slot = 0;
  for (const ValueDescription& parameter : _call.description.ParametersOf(_call.operation))
  {
    slot += parameter.shape == ValueShape::CountedArray ? 2 : 1;
  }
  for (const ValueDescription& result : _call.description.ResultsOf(_call.operation))
  {
    if (result.shape != ValueShape::CountedArray)
    {
      ++slot;
      continue;
    }
    // The elements are read from the start of a copy and the count from its end, and the other results where they were.
    Bytes bytes = _memory;
    const Memory memory(bytes, 0);
    wider[slot] = PCode::MEMORY_BASE_ADDRESS;
    wider[slot + 1] = _slots[slot + 1] + 1;
    wider[slot + 2] = PCode::MEMORY_BASE_ADDRESS + MEMORY_BYTES - sizeof(std::uint32_t);
    CoreLibrary::StoreLe32(memory.At(wider[slot + 2]), static_cast<std::uint32_t>(wider[slot + 1]));
    Bytes answer;
    std::vector<HandleValue> handles;
    if (Runtime::EncodeAnswer(_call.description, _call.operation, wider, memory, answer, handles) == CallFault::None)
    {
      Require(CheckAnswer(_call, answer, handles.size(), _slots, _memory, 0, ResultRoom::Apart) == CallFault::ResultTooLarge);
    }
    return;
  }
}

/// Bytes with one of them changed, or their end cut off.
[[nodiscard]] Bytes Damaged(Bytes _bytes, Input& _input)
{
  const std::uint16_t place = _input.TakeU16();
  const std::uint8_t change = _input.TakeU8();
  if (_bytes.empty())
  {
    return _bytes;
  }
  if (change == 0)
  {
    _bytes.resize(place % _bytes.size());
  }
  else
  {
    _bytes[place % _bytes.size()] ^= change;
  }
  return _bytes;
}

/// Who made a call, when its message came from a caller's slots.
struct Caller
{
  std::span<const std::uint64_t> slots;
  const Bytes& memory;
  std::uint64_t readOnlyBytes = 0;
};

/// One message with `_handleCount` handles, into a component whose call area is the last `_areaBytes` of its memory;
/// and when it is taken, the called function's answer, on its way back to the caller if there is one.
CallFault CheckMessage(const Call& _call, std::span<const std::uint8_t> _message, std::size_t _handleCount, std::size_t _areaBytes,
                       const Caller* _caller, Input& _input)
{
  const Bytes before(MEMORY_BYTES, 0xA5);
  Bytes after = before;
  const Memory memory(after, 0);
  const std::vector<std::uint64_t> numbers = ReceiverNumbers(_handleCount);
  std::vector<std::uint64_t> slots(Runtime::ValueSlotCount(_call.description, _call.operation));
  std::uint64_t usedBytes = 0;
  const CallFault fault =
    Runtime::DecodeMessage(_call.description, _call.operation, _message, numbers, memory, _areaBytes, slots, usedBytes);
  if (fault != CallFault::None)
  {
    Require(fault == CallFault::BadValue || fault == CallFault::TooLarge);
    Require(usedBytes == 0 && after == before);
    return fault;
  }
  Require(usedBytes <= _areaBytes);
  const auto areaBegin = static_cast<std::ptrdiff_t>(MEMORY_BYTES - _areaBytes);
  Require(std::equal(before.begin(), before.begin() + areaBegin, after.begin()));

  std::vector<HandleValue> listed;
  Require(Runtime::ListMessageHandles(_call.description, _call.operation, _message, _handleCount, listed) == CallFault::None);
  Bytes message;
  std::vector<HandleValue> handles;
  Require(Runtime::EncodeMessage(_call.description, _call.operation, slots, memory, UINT32_MAX, message, handles) == CallFault::None);
  Require(std::ranges::equal(message, _message));
  RequireSameHandles(handles, listed, numbers);

  WriteResults(_call, slots, memory, _input);
  Require(std::equal(before.begin(), before.begin() + areaBegin, after.begin()));
  Bytes answer;
  const CallFault answerFault = Runtime::EncodeAnswer(_call.description, _call.operation, slots, memory, answer, handles);
  Require(answerFault == CallFault::None || answerFault == CallFault::BadValue || answerFault == CallFault::ResultTooLarge);
  if (answerFault == CallFault::None)
  {
    CheckAnswerPastRoom(_call, slots, after);
    // The answer fits the room it was made in, and the caller's, which the message gave the size of.
    Require(CheckAnswer(_call, answer, handles.size(), slots, before, 0, ResultRoom::Apart) == CallFault::None);
    if (_caller != nullptr)
    {
      Require(CheckAnswer(_call, answer, handles.size(), _caller->slots, _caller->memory, _caller->readOnlyBytes, ResultRoom::MayOverlap) ==
              CallFault::None);
    }
    CheckAnyAnswer(_call, Damaged(answer, _input), slots, before, 0, ResultRoom::Apart);
  }
  CheckAnyAnswer(_call, _input.TakeBytes(), slots, before, 0, ResultRoom::Apart);
  return fault;
}

/// Bytes that may be anything as a message, with the number of handles that fits them and with one that does not.
void CheckAnyMessage(const Call& _call, std::span<const std::uint8_t> _message, std::size_t _areaBytes, Input& _input)
{
  // A message's handles are listed without reading what follows its parameters, so the count alone does not accept it.
  const std::size_t handleCount = HandleCountOf(_call, &Runtime::ListMessageHandles, _message).value_or(0);
  (void)CheckMessage(_call, _message, handleCount, _areaBytes, nullptr, _input);
  Require(CheckMessage(_call, _message, handleCount + 1, _areaBytes, nullptr, _input) != CallFault::None);
}

void CheckCall(const Call& _call, Input& _input)
{
  // The area first, so that an input of zeros has the whole memory for it.
  const std::size_t areaBytes = MEMORY_BYTES - (_input.TakeU16() % (MEMORY_BYTES + 1));
  const std::uint64_t readOnlyBytes = _input.TakeU8();
  Bytes callerMemory = MemoryFrom(_input);
  const std::vector<std::uint64_t> callerSlots = CallerSlots(_call, _input);

  Bytes message;
  std::vector<HandleValue> handles;
  const Memory memory(callerMemory, readOnlyBytes);
  const CallFault fault =
    Runtime::EncodeMessage(_call.description, _call.operation, callerSlots, memory, MESSAGE_BYTES_MAX, message, handles);
  if (fault == CallFault::None)
  {
    Require(message.size() + (handles.size() * Runtime::HANDLE_VALUE_BYTES) <= MESSAGE_BYTES_MAX);
    const Caller caller{.slots = callerSlots, .memory = callerMemory, .readOnlyBytes = readOnlyBytes};
    const CallFault decoded = CheckMessage(_call, message, handles.size(), areaBytes, &caller, _input);
    Require(decoded == CallFault::None || decoded == CallFault::TooLarge);
    CheckAnyAnswer(_call, _input.TakeBytes(), callerSlots, callerMemory, readOnlyBytes, ResultRoom::MayOverlap);
    CheckAnyMessage(_call, Damaged(message, _input), areaBytes, _input);
  }
  CheckAnyMessage(_call, _input.TakeBytes(), areaBytes, _input);
}

} // namespace
} // namespace Neuron::CallValuesFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks. An input is the
// description's size in two bytes, the description, the operation's place in one byte, and what CheckCall takes.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Fuzz = Neuron::CallValuesFuzz;
  namespace PCode = Neuron::PCode;

  constexpr std::size_t SIZE_BYTES = 2;
  if (_size < SIZE_BYTES)
  {
    return 0;
  }
  const std::span<const std::uint8_t> bytes(_data, _size);
  const std::size_t descriptionBytes = Neuron::CoreLibrary::LoadLe16(_data);
  if (descriptionBytes > _size - SIZE_BYTES)
  {
    return 0;
  }
  PCode::InterfaceDescription description{};
  if (PCode::ReadInterfaceDescription(bytes.subspan(SIZE_BYTES, descriptionBytes), description) != PCode::DescriptionFault::None ||
      description.operations.empty())
  {
    return 0;
  }
  Fuzz::Input input(bytes.subspan(SIZE_BYTES + descriptionBytes));
  const PCode::OperationDescription& operation = description.operations[input.TakeU8() % description.operations.size()];
  Fuzz::CheckCall({.description = description, .operation = operation}, input);
  return 0;
}
