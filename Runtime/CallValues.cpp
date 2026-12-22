// Runtime/CallValues.cpp
#include "pch.h"
#include "Runtime/CallValues.h"

#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/CheckedMath.h"
#include "CoreLibrary/LittleEndian.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceEncoding.h"
#include "Runtime/Arithmetic.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>

namespace Neuron::Runtime
{

namespace
{

using CoreLibrary::ByteReader;
using PCode::InterfaceDescription;
using PCode::OperationDescription;
using PCode::ValueDescription;
using PCode::ValueKind;
using PCode::ValueRun;
using PCode::ValueShape;

// In a call, a counted array's count and the room there is for one that comes back are 4 bytes each.
constexpr std::uint64_t CALL_COUNT_BYTES = 4;

// In a call area, every value begins at an address that is a multiple of this: enough for anything C lays out.
constexpr std::uint64_t CALL_AREA_ALIGNMENT_BYTES = 8;

[[nodiscard]] constexpr std::uint32_t Low(std::uint64_t _slot) noexcept
{
  return static_cast<std::uint32_t>(_slot);
}

// One value of an operation, as the copying needs it.
struct Element
{
  std::span<const ValueRun> runs;
  std::uint64_t memoryBytes = 0; // what one element takes in a component's memory, as C lays it out
  std::uint64_t callBytes = 0;   // what it takes in a call: its runs with nothing between them
  std::uint64_t handleCount = 0; // the handles in it, which are beside a call's bytes
  bool hasBool = false;
  bool isPlain = false; // the two are the same bytes: no gap, no handle, and no `bool` to look at
};

[[nodiscard]] Element ElementOf(const InterfaceDescription& _interface, const ValueDescription& _value) noexcept
{
  Element element;
  element.runs = _interface.RunsOf(_value);
  for (const ValueRun& run : element.runs)
  {
    element.callBytes += std::uint64_t{run.count} * PCode::CallBytesOf(run.kind);
    element.hasBool = element.hasBool || run.kind == ValueKind::Bool;
    element.handleCount += run.kind == ValueKind::Handle ? run.count : 0;
  }
  // One number or handle has no element size in its description: it is as large as its kind.
  element.memoryBytes = _value.shape == ValueShape::One ? PCode::MemoryBytesOf(element.runs.front().kind) : _value.elementBytes;
  // The runs lie in rising order and none overlaps another, so runs that fill the element are the element.
  element.isPlain = !element.hasBool && element.callBytes == element.memoryBytes;
  return element;
}

[[nodiscard]] std::size_t SlotsOfParameter(const ValueDescription& _parameter) noexcept
{
  return _parameter.shape == ValueShape::CountedArray ? 2 : 1;
}

[[nodiscard]] std::size_t SlotsOfResult(const ValueDescription& _result) noexcept
{
  return _result.shape == ValueShape::CountedArray ? 3 : 1;
}

[[nodiscard]] bool AreBools(const std::uint8_t* _bytes, std::size_t _byteCount) noexcept
{
  return std::all_of(_bytes, _bytes + _byteCount, [](std::uint8_t _byte) noexcept { return _byte <= 1; });
}

// Where the next bytes and the next handle of a call go.
struct PackCursor
{
  std::uint8_t* bytes = nullptr;
  HandleValue* handles = nullptr;
};

// Copies `_count` elements from a component's memory to a call's bytes and its list of handles, and moves `_cursor`
// past them. False when a `bool` among them is neither 0 nor 1. The caller has checked that the elements are in the
// memory and that `_count` is not zero.
[[nodiscard]] bool Pack(const Element& _element, std::uint64_t _count, const std::uint8_t* _memory, PackCursor& _cursor) noexcept
{
  if (_element.isPlain)
  {
    const std::size_t byteCount = static_cast<std::size_t>(_count * _element.memoryBytes);
    std::memcpy(_cursor.bytes, _memory, byteCount);
    _cursor.bytes += byteCount;
    return true;
  }
  for (std::uint64_t index = 0; index < _count; ++index)
  {
    const std::uint8_t* const element = _memory + (index * _element.memoryBytes);
    for (const ValueRun& run : _element.runs)
    {
      const std::uint8_t* const bytes = element + run.placeBytes;
      if (run.kind == ValueKind::Handle)
      {
        for (std::size_t place = 0; place < run.count; ++place)
        {
          *_cursor.handles = HandleValue{.number = CoreLibrary::LoadLe64(bytes + (place * HANDLE_VALUE_BYTES)),
                                         .handleInterface = run.handleInterface,
                                         .mode = run.handleMode};
          ++_cursor.handles;
        }
        continue;
      }
      const std::size_t byteCount = std::size_t{run.count} * PCode::CallBytesOf(run.kind);
      if (run.kind == ValueKind::Bool && !AreBools(bytes, byteCount))
      {
        return false;
      }
      std::memcpy(_cursor.bytes, bytes, byteCount);
      _cursor.bytes += byteCount;
    }
  }
  return true;
}

// The reverse: `_count` elements from a call's bytes, and the numbers of its handles, to a component's memory. Only the
// bytes a run covers are written, and `_handles` moves past the numbers that were. The caller has checked everything,
// and that `_count` is not zero.
void Unpack(const Element& _element, std::uint64_t _count, const std::uint8_t* _packed, const std::uint64_t*& _handles,
            std::uint8_t* _memory) noexcept
{
  if (_element.isPlain)
  {
    std::memcpy(_memory, _packed, static_cast<std::size_t>(_count * _element.memoryBytes));
    return;
  }
  for (std::uint64_t index = 0; index < _count; ++index)
  {
    std::uint8_t* const element = _memory + (index * _element.memoryBytes);
    for (const ValueRun& run : _element.runs)
    {
      if (run.kind == ValueKind::Handle)
      {
        for (std::size_t place = 0; place < run.count; ++place)
        {
          CoreLibrary::StoreLe64(element + run.placeBytes + (place * HANDLE_VALUE_BYTES), *_handles);
          ++_handles;
        }
        continue;
      }
      const std::size_t byteCount = std::size_t{run.count} * PCode::CallBytesOf(run.kind);
      std::memcpy(element + run.placeBytes, _packed, byteCount);
      _packed += byteCount;
    }
  }
}

// True when every `bool` among `_count` elements in a call's bytes is 0 or 1.
[[nodiscard]] bool ArePackedBoolsValid(const Element& _element, std::uint64_t _count, const std::uint8_t* _packed) noexcept
{
  if (!_element.hasBool)
  {
    return true;
  }
  for (std::uint64_t index = 0; index < _count; ++index)
  {
    for (const ValueRun& run : _element.runs)
    {
      const std::size_t byteCount = std::size_t{run.count} * PCode::CallBytesOf(run.kind);
      if (run.kind == ValueKind::Bool && !AreBools(_packed, byteCount))
      {
        return false;
      }
      _packed += byteCount;
    }
  }
  return true;
}

// A number as it arrives in a slot: widened as the load instructions widen what they read (ADR-009).
[[nodiscard]] std::uint64_t SlotOfNumber(ValueKind _kind, const std::uint8_t* _bytes) noexcept
{
  switch (_kind)
  {
  case ValueKind::U8:
  case ValueKind::Bool:
    return _bytes[0];
  case ValueKind::U16:
    return CoreLibrary::LoadLe16(_bytes);
  case ValueKind::U32:
  case ValueKind::F32:
    return CoreLibrary::LoadLe32(_bytes);
  case ValueKind::U64:
  case ValueKind::I64:
  case ValueKind::F64:
    return CoreLibrary::LoadLe64(_bytes);
  case ValueKind::I8:
    return SignExtend<std::uint64_t, std::uint8_t>(_bytes[0]);
  case ValueKind::I16:
    return SignExtend<std::uint64_t, std::uint16_t>(CoreLibrary::LoadLe16(_bytes));
  case ValueKind::I32:
    return SignExtend<std::uint64_t, std::uint32_t>(CoreLibrary::LoadLe32(_bytes));
  case ValueKind::Handle:
    break; // not in the bytes
  }
  return 0;
}

// An address the caller gave for something the call writes: in its memory, and where it can write.
[[nodiscard]] CallFault ResultAddressFault(const Memory& _memory, std::uint64_t _address, std::uint64_t _byteCount) noexcept
{
  if (!_memory.Contains(_address, _byteCount))
  {
    return CallFault::OutsideMemory;
  }
  return _memory.IsWritable(_address) ? CallFault::None : CallFault::ReadOnlyMemory;
}

// Where the next value goes in a call area.
class CallArea
{
public:
  CallArea(std::uint64_t _address, std::uint64_t _byteCount) noexcept
    : m_address(_address),
      m_byteCount(_byteCount)
  {
  }

  // Sets aside `_byteCount` bytes at the next address that is a multiple of 8. False when the area has no such
  // address left, or not that many bytes after it.
  [[nodiscard]] bool Place(std::uint64_t _byteCount, std::uint64_t& _outAddress) noexcept
  {
    const std::uint64_t paddingBytes =
      (CALL_AREA_ALIGNMENT_BYTES - ((m_address + m_usedBytes) % CALL_AREA_ALIGNMENT_BYTES)) % CALL_AREA_ALIGNMENT_BYTES;
    const std::uint64_t freeBytes = m_byteCount - m_usedBytes;
    if (paddingBytes > freeBytes || _byteCount > freeBytes - paddingBytes)
    {
      return false;
    }
    m_usedBytes += paddingBytes;
    _outAddress = m_address + m_usedBytes;
    m_usedBytes += _byteCount;
    return true;
  }

private:
  std::uint64_t m_address;
  std::uint64_t m_byteCount;
  std::uint64_t m_usedBytes = 0;
};

// The handles of these values in a call's bytes, of which only the counts of the arrays are looked at.
[[nodiscard]] CallFault ListHandles(const InterfaceDescription& _interface, std::span<const ValueDescription> _values,
                                    std::span<const std::uint8_t> _bytes, std::size_t _handleCount,
                                    std::vector<HandleValue>& _outHandles) noexcept
{
  _outHandles.clear();
  ByteReader reader(_bytes);
  std::size_t room = _handleCount;
  for (const ValueDescription& value : _values)
  {
    const Element element = ElementOf(_interface, value);
    std::uint64_t count = 1;
    if (value.shape == ValueShape::CountedArray)
    {
      std::uint32_t countInCall = 0;
      if (!reader.ReadU32(countInCall))
      {
        return CallFault::BadValue;
      }
      count = countInCall;
    }
    std::span<const std::uint8_t> packed;
    if (!reader.ReadBytes(static_cast<std::size_t>(count * element.callBytes), packed) || count * element.handleCount > room)
    {
      return CallFault::BadValue;
    }
    if (element.handleCount == 0)
    {
      continue;
    }
    room -= static_cast<std::size_t>(count * element.handleCount);
    for (std::uint64_t index = 0; index < count; ++index)
    {
      for (const ValueRun& run : element.runs)
      {
        if (run.kind == ValueKind::Handle)
        {
          _outHandles.insert(_outHandles.end(), run.count, HandleValue{.handleInterface = run.handleInterface, .mode = run.handleMode});
        }
      }
    }
  }
  return room == 0 ? CallFault::None : CallFault::BadValue;
}

[[nodiscard]] std::size_t ParameterSlotCount(const InterfaceDescription& _interface, const OperationDescription& _operation) noexcept
{
  std::size_t slotCount = 0;
  for (const ValueDescription& parameter : _interface.ParametersOf(_operation))
  {
    slotCount += SlotsOfParameter(parameter);
  }
  return slotCount;
}

} // namespace

std::uint32_t ValueSlotCount(const InterfaceDescription& _interface, const OperationDescription& _operation) noexcept
{
  std::size_t slotCount = ParameterSlotCount(_interface, _operation);
  for (const ValueDescription& result : _interface.ResultsOf(_operation))
  {
    slotCount += SlotsOfResult(result);
  }
  // At most 255 parameters of two slots and 255 results of three.
  return static_cast<std::uint32_t>(slotCount);
}

CallFault EncodeMessage(const InterfaceDescription& _interface, const OperationDescription& _operation,
                        std::span<const std::uint64_t> _slots, const Memory& _memory, std::uint64_t _messageBytesMax,
                        std::vector<std::uint8_t>& _outMessage, std::vector<HandleValue>& _outHandles) noexcept
{
  _outMessage.clear();
  _outHandles.clear();
  if (_slots.size() != ValueSlotCount(_interface, _operation))
  {
    return CallFault::BadValue;
  }
  const std::span<const ValueDescription> parameters = _interface.ParametersOf(_operation);
  const std::span<const ValueDescription> results = _interface.ResultsOf(_operation);

  // First every address, and how large the message is. Nothing is read through an address yet, and nothing is
  // allocated. An array of no elements has no address to check, as a block instruction of no bytes has none.
  std::uint64_t messageBytes = 0;
  std::uint64_t handleCount = 0;
  bool isCountable = true;
  std::size_t slot = 0;
  for (const ValueDescription& parameter : parameters)
  {
    const Element element = ElementOf(_interface, parameter);
    std::uint64_t count = 1;
    std::uint64_t valueBytes = element.callBytes;
    if (parameter.shape == ValueShape::CountedArray)
    {
      // A count is 32 bits, so it is the low half of its slot, as a 32-bit instruction would read it.
      count = Low(_slots[slot + 1]);
      valueBytes = CALL_COUNT_BYTES + (count * element.callBytes);
    }
    if (parameter.shape != ValueShape::One && count != 0 && !_memory.Contains(_slots[slot], count * element.memoryBytes))
    {
      return CallFault::OutsideMemory;
    }
    isCountable = CoreLibrary::CheckedAdd(messageBytes, valueBytes, messageBytes) &&
                  CoreLibrary::CheckedAdd(handleCount, count * element.handleCount, handleCount) && isCountable;
    slot += SlotsOfParameter(parameter);
  }
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    CallFault fault = CallFault::None;
    if (result.shape == ValueShape::CountedArray)
    {
      const std::uint64_t room = Low(_slots[slot + 1]);
      if (room != 0)
      {
        fault = ResultAddressFault(_memory, _slots[slot], room * element.memoryBytes);
      }
      if (fault == CallFault::None)
      {
        fault = ResultAddressFault(_memory, _slots[slot + 2], CALL_COUNT_BYTES);
      }
      isCountable = CoreLibrary::CheckedAdd(messageBytes, CALL_COUNT_BYTES, messageBytes) && isCountable;
    }
    else
    {
      fault = ResultAddressFault(_memory, _slots[slot], element.memoryBytes);
    }
    if (fault != CallFault::None)
    {
      return fault;
    }
    slot += SlotsOfResult(result);
  }
  if (!isCountable || messageBytes > _messageBytesMax || handleCount > (_messageBytesMax - messageBytes) / HANDLE_VALUE_BYTES)
  {
    return CallFault::TooLarge;
  }

  _outMessage.resize(static_cast<std::size_t>(messageBytes));
  _outHandles.resize(static_cast<std::size_t>(handleCount));
  PackCursor cursor{.bytes = _outMessage.data(), .handles = _outHandles.data()};
  bool isValid = true;
  slot = 0;
  for (const ValueDescription& parameter : parameters)
  {
    const Element element = ElementOf(_interface, parameter);
    switch (parameter.shape)
    {
    case ValueShape::One:
    {
      // The number is the low bytes of its slot, as a store instruction would write them.
      std::array<std::uint8_t, sizeof(std::uint64_t)> number{};
      CoreLibrary::StoreLe64(number.data(), _slots[slot]);
      isValid = Pack(element, 1, number.data(), cursor);
      break;
    }
    case ValueShape::Block:
      isValid = Pack(element, 1, _memory.At(_slots[slot]), cursor);
      break;
    case ValueShape::CountedArray:
    {
      const std::uint32_t count = Low(_slots[slot + 1]);
      CoreLibrary::StoreLe32(cursor.bytes, count);
      cursor.bytes += CALL_COUNT_BYTES;
      isValid = count == 0 || Pack(element, count, _memory.At(_slots[slot]), cursor);
      break;
    }
    }
    if (!isValid)
    {
      // The buffer keeps its length: the work was done, and whoever counts steps counts it.
      return CallFault::BadValue;
    }
    slot += SlotsOfParameter(parameter);
  }
  for (const ValueDescription& result : results)
  {
    if (result.shape == ValueShape::CountedArray)
    {
      CoreLibrary::StoreLe32(cursor.bytes, Low(_slots[slot + 1]));
      cursor.bytes += CALL_COUNT_BYTES;
    }
    slot += SlotsOfResult(result);
  }
  return CallFault::None;
}

CallFault ListMessageHandles(const InterfaceDescription& _interface, const OperationDescription& _operation,
                             std::span<const std::uint8_t> _message, std::size_t _handleCount,
                             std::vector<HandleValue>& _outHandles) noexcept
{
  return ListHandles(_interface, _interface.ParametersOf(_operation), _message, _handleCount, _outHandles);
}

CallFault ListAnswerHandles(const InterfaceDescription& _interface, const OperationDescription& _operation,
                            std::span<const std::uint8_t> _answer, std::size_t _handleCount, std::vector<HandleValue>& _outHandles) noexcept
{
  return ListHandles(_interface, _interface.ResultsOf(_operation), _answer, _handleCount, _outHandles);
}

std::uint64_t ResultHandleCountMax(const InterfaceDescription& _interface, const OperationDescription& _operation,
                                   std::span<const std::uint64_t> _slots) noexcept
{
  // At most 255 results, each of fewer than 2^32 elements in a memory no larger than an address can say: only the sum
  // over arrays that do not fit any memory could wrap, so it is held at the top.
  std::uint64_t handleCount = 0;
  std::size_t slot = ParameterSlotCount(_interface, _operation);
  for (const ValueDescription& result : _interface.ResultsOf(_operation))
  {
    const std::uint64_t room = result.shape == ValueShape::CountedArray ? Low(_slots[slot + 1]) : 1;
    if (!CoreLibrary::CheckedAdd(handleCount, room * ElementOf(_interface, result).handleCount, handleCount))
    {
      return std::numeric_limits<std::uint64_t>::max();
    }
    slot += SlotsOfResult(result);
  }
  return handleCount;
}

CallFault DecodeMessage(const InterfaceDescription& _interface, const OperationDescription& _operation,
                        std::span<const std::uint8_t> _message, std::span<const std::uint64_t> _handleNumbers, const Memory& _memory,
                        std::uint64_t _callAreaBytes, std::span<std::uint64_t> _outSlots, std::uint64_t& _outAreaBytes) noexcept
{
  _outAreaBytes = 0;
  if (_outSlots.size() != ValueSlotCount(_interface, _operation))
  {
    return CallFault::BadValue;
  }
  if (_callAreaBytes > _memory.ByteCount())
  {
    return CallFault::TooLarge;
  }
  const std::span<const ValueDescription> parameters = _interface.ParametersOf(_operation);
  const std::span<const ValueDescription> results = _interface.ResultsOf(_operation);

  // First the message is read through and the call area laid out, into the slots. No memory is written yet.
  CallArea area(PCode::MEMORY_BASE_ADDRESS + (_memory.ByteCount() - _callAreaBytes), _callAreaBytes);
  ByteReader reader(_message);
  std::uint64_t handlesLeft = _handleNumbers.size();
  std::size_t slot = 0;
  for (const ValueDescription& parameter : parameters)
  {
    const Element element = ElementOf(_interface, parameter);
    std::uint64_t count = 1;
    if (parameter.shape == ValueShape::CountedArray)
    {
      std::uint32_t countInCall = 0;
      if (!reader.ReadU32(countInCall))
      {
        return CallFault::BadValue;
      }
      count = countInCall;
    }
    std::span<const std::uint8_t> packed;
    if (!reader.ReadBytes(static_cast<std::size_t>(count * element.callBytes), packed) || count * element.handleCount > handlesLeft ||
        !ArePackedBoolsValid(element, count, packed.data()))
    {
      return CallFault::BadValue;
    }
    if (parameter.shape == ValueShape::One)
    {
      _outSlots[slot] = element.handleCount != 0 ? _handleNumbers[_handleNumbers.size() - static_cast<std::size_t>(handlesLeft)]
                                                 : SlotOfNumber(element.runs.front().kind, packed.data());
    }
    else if (!area.Place(count * element.memoryBytes, _outSlots[slot]))
    {
      return CallFault::TooLarge;
    }
    if (parameter.shape == ValueShape::CountedArray)
    {
      _outSlots[slot + 1] = count;
    }
    handlesLeft -= count * element.handleCount;
    slot += SlotsOfParameter(parameter);
  }
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    std::uint64_t room = 1;
    if (result.shape == ValueShape::CountedArray)
    {
      std::uint32_t roomInCall = 0;
      if (!reader.ReadU32(roomInCall))
      {
        return CallFault::BadValue;
      }
      room = roomInCall;
    }
    if (!area.Place(room * element.memoryBytes, _outSlots[slot]))
    {
      return CallFault::TooLarge;
    }
    if (result.shape == ValueShape::CountedArray)
    {
      _outSlots[slot + 1] = room;
      if (!area.Place(CALL_COUNT_BYTES, _outSlots[slot + 2]))
      {
        return CallFault::TooLarge;
      }
    }
    slot += SlotsOfResult(result);
  }
  if (reader.RemainingBytes() != 0 || handlesLeft != 0)
  {
    return CallFault::BadValue;
  }

  // Everything is checked. What arrives is written whole: the bytes of a block that no run covers are zero. The
  // bytes written are counted, and are never more than the call area.
  std::uint64_t areaBytes = 0;
  const std::uint8_t* packed = _message.data();
  const std::uint64_t* handles = _handleNumbers.data();
  slot = 0;
  for (const ValueDescription& parameter : parameters)
  {
    const Element element = ElementOf(_interface, parameter);
    std::uint64_t count = 1;
    if (parameter.shape == ValueShape::CountedArray)
    {
      count = _outSlots[slot + 1];
      packed += CALL_COUNT_BYTES;
    }
    if (parameter.shape != ValueShape::One && count != 0)
    {
      std::uint8_t* const to = _memory.At(_outSlots[slot]);
      std::memset(to, 0, static_cast<std::size_t>(count * element.memoryBytes));
      Unpack(element, count, packed, handles, to);
      areaBytes += count * element.memoryBytes;
    }
    else
    {
      handles += count * element.handleCount; // one handle, which is in its slot already
    }
    packed += count * element.callBytes;
    slot += SlotsOfParameter(parameter);
  }
  // The room for each result is zero before the called function runs, whatever an earlier call left there.
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    const std::uint64_t room = result.shape == ValueShape::CountedArray ? _outSlots[slot + 1] : 1;
    if (room != 0)
    {
      std::memset(_memory.At(_outSlots[slot]), 0, static_cast<std::size_t>(room * element.memoryBytes));
      areaBytes += room * element.memoryBytes;
    }
    if (result.shape == ValueShape::CountedArray)
    {
      std::memset(_memory.At(_outSlots[slot + 2]), 0, CALL_COUNT_BYTES);
      areaBytes += CALL_COUNT_BYTES;
    }
    slot += SlotsOfResult(result);
  }
  _outAreaBytes = areaBytes;
  return CallFault::None;
}

CallFault EncodeAnswer(const InterfaceDescription& _interface, const OperationDescription& _operation,
                       std::span<const std::uint64_t> _slots, const Memory& _memory, std::vector<std::uint8_t>& _outAnswer,
                       std::vector<HandleValue>& _outHandles) noexcept
{
  _outAnswer.clear();
  _outHandles.clear();
  if (_slots.size() != ValueSlotCount(_interface, _operation))
  {
    return CallFault::BadValue;
  }
  const std::span<const ValueDescription> results = _interface.ResultsOf(_operation);
  const std::size_t firstResultSlot = ParameterSlotCount(_interface, _operation);

  // How large the answer is. Every result lies in the component's memory, in room the runtime set aside, so the
  // answer is no larger than that room and a count for each array.
  std::uint64_t answerBytes = 0;
  std::uint64_t handleCount = 0;
  bool isCountable = true;
  std::size_t slot = firstResultSlot;
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    std::uint64_t count = 1;
    std::uint64_t valueBytes = element.callBytes;
    if (result.shape == ValueShape::CountedArray)
    {
      if (!_memory.Contains(_slots[slot + 2], CALL_COUNT_BYTES))
      {
        return CallFault::OutsideMemory;
      }
      // The count is the called component's word for how much it returns, and is held against the room it was told.
      count = CoreLibrary::LoadLe32(_memory.At(_slots[slot + 2]));
      if (count > Low(_slots[slot + 1]))
      {
        return CallFault::ResultTooLarge;
      }
      valueBytes = CALL_COUNT_BYTES + (count * element.callBytes);
    }
    if (count != 0 && !_memory.Contains(_slots[slot], count * element.memoryBytes))
    {
      return CallFault::OutsideMemory;
    }
    isCountable = CoreLibrary::CheckedAdd(answerBytes, valueBytes, answerBytes) &&
                  CoreLibrary::CheckedAdd(handleCount, count * element.handleCount, handleCount) && isCountable;
    slot += SlotsOfResult(result);
  }
  if (!isCountable)
  {
    return CallFault::TooLarge;
  }

  _outAnswer.resize(static_cast<std::size_t>(answerBytes));
  _outHandles.resize(static_cast<std::size_t>(handleCount));
  PackCursor cursor{.bytes = _outAnswer.data(), .handles = _outHandles.data()};
  slot = firstResultSlot;
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    std::uint64_t count = 1;
    if (result.shape == ValueShape::CountedArray)
    {
      count = CoreLibrary::LoadLe32(_memory.At(_slots[slot + 2]));
      CoreLibrary::StoreLe32(cursor.bytes, static_cast<std::uint32_t>(count));
      cursor.bytes += CALL_COUNT_BYTES;
    }
    if (count != 0 && !Pack(element, count, _memory.At(_slots[slot]), cursor))
    {
      _outAnswer.clear();
      _outHandles.clear();
      return CallFault::BadValue;
    }
    slot += SlotsOfResult(result);
  }
  return CallFault::None;
}

CallFault DecodeAnswer(const InterfaceDescription& _interface, const OperationDescription& _operation,
                       std::span<const std::uint8_t> _answer, std::span<const std::uint64_t> _handleNumbers,
                       std::span<const std::uint64_t> _slots, const Memory& _memory) noexcept
{
  if (_slots.size() != ValueSlotCount(_interface, _operation))
  {
    return CallFault::BadValue;
  }
  const std::span<const ValueDescription> results = _interface.ResultsOf(_operation);
  const std::size_t firstResultSlot = ParameterSlotCount(_interface, _operation);

  // First the answer is read through and held against the room the caller made. No memory is written yet.
  ByteReader reader(_answer);
  std::uint64_t handlesLeft = _handleNumbers.size();
  std::size_t slot = firstResultSlot;
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    std::uint64_t count = 1;
    CallFault fault = CallFault::None;
    if (result.shape == ValueShape::CountedArray)
    {
      // The addresses are held to what they were held to when the call was made.
      const std::uint64_t room = Low(_slots[slot + 1]);
      if (room != 0)
      {
        fault = ResultAddressFault(_memory, _slots[slot], room * element.memoryBytes);
      }
      if (fault == CallFault::None)
      {
        fault = ResultAddressFault(_memory, _slots[slot + 2], CALL_COUNT_BYTES);
      }
      if (fault != CallFault::None)
      {
        return fault;
      }
      std::uint32_t countInCall = 0;
      if (!reader.ReadU32(countInCall))
      {
        return CallFault::BadValue;
      }
      if (countInCall > room)
      {
        return CallFault::ResultTooLarge;
      }
      count = countInCall;
    }
    else
    {
      fault = ResultAddressFault(_memory, _slots[slot], element.memoryBytes);
      if (fault != CallFault::None)
      {
        return fault;
      }
    }
    std::span<const std::uint8_t> packed;
    if (!reader.ReadBytes(static_cast<std::size_t>(count * element.callBytes), packed) || count * element.handleCount > handlesLeft ||
        !ArePackedBoolsValid(element, count, packed.data()))
    {
      return CallFault::BadValue;
    }
    handlesLeft -= count * element.handleCount;
    slot += SlotsOfResult(result);
  }
  if (reader.RemainingBytes() != 0 || handlesLeft != 0)
  {
    return CallFault::BadValue;
  }

  const std::uint8_t* packed = _answer.data();
  const std::uint64_t* handles = _handleNumbers.data();
  slot = firstResultSlot;
  for (const ValueDescription& result : results)
  {
    const Element element = ElementOf(_interface, result);
    std::uint64_t count = 1;
    if (result.shape == ValueShape::CountedArray)
    {
      count = CoreLibrary::LoadLe32(packed);
      packed += CALL_COUNT_BYTES;
    }
    if (count != 0)
    {
      Unpack(element, count, packed, handles, _memory.At(_slots[slot]));
    }
    packed += count * element.callBytes;
    if (result.shape == ValueShape::CountedArray)
    {
      CoreLibrary::StoreLe32(_memory.At(_slots[slot + 2]), static_cast<std::uint32_t>(count));
    }
    slot += SlotsOfResult(result);
  }
  return CallFault::None;
}

} // namespace Neuron::Runtime
