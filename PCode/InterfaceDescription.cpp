// PCode/InterfaceDescription.cpp
#include "pch.h"
#include "PCode/InterfaceDescription.h"
#include "CoreLibrary/ByteReader.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <numeric>
#include <utility>

namespace Neuron::PCode
{

namespace
{

// What reading the values of one description carries from one run to the next.
struct ReadState
{
  std::uint8_t stateCount = 0;
  std::uint8_t namedInterfaceCount = 0;
  std::uint8_t namedInterfacesSeen = 0;
};

[[nodiscard]] DescriptionFault ReadName(CoreLibrary::ByteReader& _reader, std::span<const std::uint8_t>& _outName) noexcept
{
  std::uint8_t nameBytes = 0;
  if (!_reader.ReadU8(nameBytes))
  {
    return DescriptionFault::Truncated;
  }
  if (nameBytes == 0)
  {
    return DescriptionFault::EmptyName;
  }
  std::span<const std::uint8_t> name;
  if (!_reader.ReadBytes(nameBytes, name))
  {
    return DescriptionFault::Truncated;
  }
  if (!IsIdentifier(name))
  {
    return DescriptionFault::NameNotIdentifier;
  }
  _outName = name;
  return DescriptionFault::None;
}

[[nodiscard]] DescriptionFault ReadProtocolStep(CoreLibrary::ByteReader& _reader, const ReadState& _state, ProtocolStep& _outStep) noexcept
{
  std::uint8_t allowed = 0;
  std::uint8_t stateWhenDone = 0;
  std::uint8_t stateWhenNone = 0;
  if (!_reader.ReadU8(allowed) || !_reader.ReadU8(stateWhenDone) || !_reader.ReadU8(stateWhenNone))
  {
    return DescriptionFault::Truncated;
  }
  if (allowed > 1)
  {
    return DescriptionFault::BadProtocolAllowed;
  }
  if (allowed == 0)
  {
    if (stateWhenDone != 0 || stateWhenNone != 0)
    {
      return DescriptionFault::ProtocolNotZero;
    }
  }
  else
  {
    const bool doneIsState = stateWhenDone < _state.stateCount || stateWhenDone == STATE_CLOSED;
    const bool noneIsState = stateWhenNone < _state.stateCount || stateWhenNone == STATE_CLOSED;
    if (!doneIsState || !noneIsState)
    {
      return DescriptionFault::BadProtocolState;
    }
  }
  _outStep.allowed = allowed == 1;
  _outStep.stateWhenDone = stateWhenDone;
  _outStep.stateWhenNone = stateWhenNone;
  return DescriptionFault::None;
}

[[nodiscard]] DescriptionFault ReadRun(CoreLibrary::ByteReader& _reader, ReadState& _state, ValueRun& _outRun) noexcept
{
  std::uint8_t kind = 0;
  std::uint8_t handleMode = 0;
  std::uint16_t handleInterface = 0;
  std::uint32_t count = 0;
  std::uint32_t placeBytes = 0;
  if (!_reader.ReadU8(kind) || !_reader.ReadU8(handleMode) || !_reader.ReadU16(handleInterface) || !_reader.ReadU32(count) ||
      !_reader.ReadU32(placeBytes))
  {
    return DescriptionFault::Truncated;
  }
  if (kind < VALUE_KIND_FIRST || kind > VALUE_KIND_LAST)
  {
    return DescriptionFault::BadValueKind;
  }
  const bool isHandle = static_cast<ValueKind>(kind) == ValueKind::Handle;
  if (isHandle)
  {
    if (handleMode != static_cast<std::uint8_t>(HandleMode::Lent) && handleMode != static_cast<std::uint8_t>(HandleMode::Given))
    {
      return DescriptionFault::BadHandleMode;
    }
    if (handleInterface > _state.namedInterfaceCount)
    {
      return DescriptionFault::BadHandleInterface;
    }
    // Named interfaces are listed in the order they are first named, so the next new one is always the next number.
    if (handleInterface > static_cast<std::uint16_t>(_state.namedInterfacesSeen + 1u))
    {
      return DescriptionFault::NamedInterfaceOrder;
    }
    if (handleInterface == static_cast<std::uint16_t>(_state.namedInterfacesSeen + 1u))
    {
      _state.namedInterfacesSeen = static_cast<std::uint8_t>(handleInterface);
    }
  }
  else
  {
    if (handleMode != 0)
    {
      return DescriptionFault::BadHandleMode;
    }
    if (handleInterface != 0)
    {
      return DescriptionFault::BadHandleInterface;
    }
  }
  if (count == 0)
  {
    return DescriptionFault::BadCount;
  }
  _outRun.kind = static_cast<ValueKind>(kind);
  _outRun.handleMode = static_cast<HandleMode>(handleMode);
  _outRun.handleInterface = handleInterface;
  _outRun.count = count;
  _outRun.placeBytes = placeBytes;
  return DescriptionFault::None;
}

[[nodiscard]] DescriptionFault ReadValue(CoreLibrary::ByteReader& _reader, ReadState& _state, InterfaceDescription& _description) noexcept
{
  std::uint8_t shape = 0;
  std::uint32_t elementBytes = 0;
  std::uint16_t runCount = 0;
  if (!_reader.ReadU8(shape) || !_reader.ReadU32(elementBytes) || !_reader.ReadU16(runCount))
  {
    return DescriptionFault::Truncated;
  }
  if (shape != static_cast<std::uint8_t>(ValueShape::One) && shape != static_cast<std::uint8_t>(ValueShape::Block) &&
      shape != static_cast<std::uint8_t>(ValueShape::CountedArray))
  {
    return DescriptionFault::BadShape;
  }
  const bool isOne = static_cast<ValueShape>(shape) == ValueShape::One;
  if (isOne && elementBytes != 0)
  {
    return DescriptionFault::BadElementBytes;
  }
  if (isOne ? runCount != 1 : runCount == 0)
  {
    return DescriptionFault::BadRunCount;
  }

  ValueDescription value{};
  value.shape = static_cast<ValueShape>(shape);
  value.elementBytes = elementBytes;
  value.firstRun = static_cast<std::uint32_t>(_description.runs.size());
  value.runCount = runCount;

  // Where the run before this one ends, in bytes from the start of the element. 64 bits, so it can't wrap.
  std::uint64_t previousEndBytes = 0;
  for (std::uint32_t runIndex = 0; runIndex < runCount; ++runIndex)
  {
    ValueRun run{};
    const DescriptionFault fault = ReadRun(_reader, _state, run);
    if (fault != DescriptionFault::None)
    {
      return fault;
    }
    const std::uint64_t endBytes = run.placeBytes + static_cast<std::uint64_t>(run.count) * MemoryBytesOf(run.kind);
    if (isOne)
    {
      if (run.count != 1)
      {
        return DescriptionFault::BadCount;
      }
      if (run.placeBytes != 0)
      {
        return DescriptionFault::BadPlace;
      }
    }
    else
    {
      if (run.placeBytes < previousEndBytes)
      {
        return DescriptionFault::RunsOverlap;
      }
      if (endBytes > elementBytes)
      {
        return DescriptionFault::RunPastElement;
      }
      if (runIndex != 0 && run.placeBytes == previousEndBytes)
      {
        const ValueRun& previous = _description.runs.back();
        if (previous.kind == run.kind && previous.handleMode == run.handleMode && previous.handleInterface == run.handleInterface)
        {
          return DescriptionFault::RunsNotMerged;
        }
      }
    }
    previousEndBytes = endBytes;
    _description.runs.push_back(run);
  }
  _description.values.push_back(value);
  return DescriptionFault::None;
}

[[nodiscard]] DescriptionFault ReadOperation(CoreLibrary::ByteReader& _reader, ReadState& _state,
                                             InterfaceDescription& _description) noexcept
{
  OperationDescription operation{};
  const DescriptionFault nameFault = ReadName(_reader, operation.name);
  if (nameFault != DescriptionFault::None)
  {
    return nameFault;
  }
  std::uint8_t kind = 0;
  if (!_reader.ReadU8(kind) || !_reader.ReadU8(operation.parameterCount) || !_reader.ReadU8(operation.resultCount))
  {
    return DescriptionFault::Truncated;
  }
  if (kind != static_cast<std::uint8_t>(OperationKind::Read) && kind != static_cast<std::uint8_t>(OperationKind::Write))
  {
    return DescriptionFault::BadOperationKind;
  }
  operation.kind = static_cast<OperationKind>(kind);

  operation.firstProtocolStep = static_cast<std::uint32_t>(_description.protocolSteps.size());
  for (std::uint32_t state = 0; state < _state.stateCount; ++state)
  {
    ProtocolStep step{};
    const DescriptionFault fault = ReadProtocolStep(_reader, _state, step);
    if (fault != DescriptionFault::None)
    {
      return fault;
    }
    _description.protocolSteps.push_back(step);
  }

  operation.firstValue = static_cast<std::uint32_t>(_description.values.size());
  const std::uint32_t valueCount = static_cast<std::uint32_t>(operation.parameterCount) + operation.resultCount;
  for (std::uint32_t valueIndex = 0; valueIndex < valueCount; ++valueIndex)
  {
    const DescriptionFault fault = ReadValue(_reader, _state, _description);
    if (fault != DescriptionFault::None)
    {
      return fault;
    }
  }
  _description.operations.push_back(operation);
  return DescriptionFault::None;
}

// True when two operations have one name. The names are put in order and neighbors compared, so the work grows with
// the count and its logarithm and never with its square: a description may hold 65,535 operations. Only whether two
// are equal is asked, so the order equal names come out in does not reach the answer (AGENTS.md R21).
[[nodiscard]] bool HasRepeatedOperationName(const InterfaceDescription& _description) noexcept
{
  // As many numbers as operations were read, which the size of the description bounds (AGENTS.md R16).
  std::vector<std::uint32_t> order(_description.operations.size());
  std::iota(order.begin(), order.end(), std::uint32_t{0});
  const auto nameOf = [&_description](std::uint32_t _index) noexcept { return _description.operations[_index].name; };
  std::ranges::sort(order, [&nameOf](std::uint32_t _left, std::uint32_t _right) noexcept
                    { return std::ranges::lexicographical_compare(nameOf(_left), nameOf(_right)); });
  return std::ranges::adjacent_find(order, [&nameOf](std::uint32_t _left, std::uint32_t _right) noexcept
                                    { return std::ranges::equal(nameOf(_left), nameOf(_right)); }) != order.end();
}

} // namespace

std::span<const ProtocolStep> InterfaceDescription::ProtocolOf(const OperationDescription& _operation) const noexcept
{
  return std::span<const ProtocolStep>(protocolSteps).subspan(_operation.firstProtocolStep, stateCount);
}

std::span<const ValueDescription> InterfaceDescription::ParametersOf(const OperationDescription& _operation) const noexcept
{
  return std::span<const ValueDescription>(values).subspan(_operation.firstValue, _operation.parameterCount);
}

std::span<const ValueDescription> InterfaceDescription::ResultsOf(const OperationDescription& _operation) const noexcept
{
  return std::span<const ValueDescription>(values).subspan(static_cast<std::size_t>(_operation.firstValue) + _operation.parameterCount,
                                                           _operation.resultCount);
}

std::span<const ValueRun> InterfaceDescription::RunsOf(const ValueDescription& _value) const noexcept
{
  return std::span<const ValueRun>(runs).subspan(_value.firstRun, _value.runCount);
}

bool IsIdentifier(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.empty())
  {
    return false;
  }
  for (std::size_t index = 0; index < _bytes.size(); ++index)
  {
    const std::uint8_t byte = _bytes[index];
    const bool isLetter = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || byte == '_';
    const bool isDigit = byte >= '0' && byte <= '9';
    if (!isLetter && !(isDigit && index != 0))
    {
      return false;
    }
  }
  return true;
}

DescriptionFault ReadInterfaceDescription(std::span<const std::uint8_t> _bytes, InterfaceDescription& _outDescription) noexcept
{
  // A component file gives a description's size in 4 bytes, and every index kept below is 32 bits.
  if (_bytes.size() > std::numeric_limits<std::uint32_t>::max())
  {
    return DescriptionFault::TooLarge;
  }

  CoreLibrary::ByteReader reader(_bytes);
  std::uint32_t version = 0;
  std::uint8_t linkKind = 0;
  std::uint8_t stateCount = 0;
  std::uint16_t operationCount = 0;
  std::uint8_t namedInterfaceCount = 0;
  if (!reader.ReadU32(version))
  {
    return DescriptionFault::Truncated;
  }
  if (version != INTERFACE_ENCODING_VERSION)
  {
    return DescriptionFault::UnsupportedVersion;
  }
  if (!reader.ReadU8(linkKind) || !reader.ReadU8(stateCount) || !reader.ReadU16(operationCount) || !reader.ReadU8(namedInterfaceCount))
  {
    return DescriptionFault::Truncated;
  }
  if (linkKind != static_cast<std::uint8_t>(LinkKind::Fused) && linkKind != static_cast<std::uint8_t>(LinkKind::Splittable))
  {
    return DescriptionFault::BadLinkKind;
  }
  if (stateCount < STATE_COUNT_MIN || stateCount > STATE_COUNT_MAX)
  {
    return DescriptionFault::BadStateCount;
  }

  InterfaceDescription description{};
  description.linkKind = static_cast<LinkKind>(linkKind);
  description.stateCount = stateCount;
  description.namedInterfaceCount = namedInterfaceCount;
  const DescriptionFault nameFault = ReadName(reader, description.name);
  if (nameFault != DescriptionFault::None)
  {
    return nameFault;
  }
  if (!reader.ReadBytes(static_cast<std::size_t>(namedInterfaceCount) * INTERFACE_HASH_BYTES, description.namedInterfaceHashes))
  {
    return DescriptionFault::Truncated;
  }

  // Nothing below is sized by a count from the bytes: each table grows by what was actually read, so its size is
  // bounded by the size of the description (AGENTS.md R16).
  ReadState state{};
  state.stateCount = stateCount;
  state.namedInterfaceCount = namedInterfaceCount;
  for (std::uint32_t operationIndex = 0; operationIndex < operationCount; ++operationIndex)
  {
    const DescriptionFault fault = ReadOperation(reader, state, description);
    if (fault != DescriptionFault::None)
    {
      return fault;
    }
  }
  if (state.namedInterfacesSeen != namedInterfaceCount)
  {
    return DescriptionFault::NamedInterfaceUnused;
  }
  if (reader.RemainingBytes() != 0)
  {
    return DescriptionFault::TrailingBytes;
  }
  if (HasRepeatedOperationName(description))
  {
    return DescriptionFault::OperationNameRepeated;
  }
  _outDescription = std::move(description);
  return DescriptionFault::None;
}

} // namespace Neuron::PCode
