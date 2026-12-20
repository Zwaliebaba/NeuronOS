// Tools/NccCore/InterfaceShape.cpp
#include "pch.h"

#include "Tools/NccCore/InterfaceShape.h"

#include "PCode/InterfaceEncoding.h"

#include <algorithm>
#include <limits>

namespace Neuron::NccCore
{
namespace
{

/// The most runs one value may have: the field that counts them is 16 bits.
constexpr std::size_t VALUE_RUNS_MAX = 65535;

/// The longest name a description holds.
constexpr std::size_t NAME_BYTES_MAX = 255;

/// The most protocol states a handle may have (Design/Components.md, "The interface's encoding").
constexpr std::uint32_t STATE_COUNT_MAX = 254;

/// The state that says the handle is closed.
constexpr std::uint32_t STATE_CLOSED = 255;

std::unexpected<CompileError> Fail(CompileFault _fault, Place _place) noexcept
{
  return std::unexpected(CompileError{_fault, _place});
}

/// The kind a scalar crosses as, or zero for a type that has none.
std::uint8_t ScalarKind(const TypeTable& _types, TypeId _type) noexcept
{
  const TypeId type = _types.Unqualified(_type);
  TypeKind kind = _types.KindOf(type);
  if (kind == TypeKind::Enum)
  {
    const EnumInfo& info = _types.EnumOf(type);
    if (!info.statesUnderlying)
    {
      return 0;
    }
    return ScalarKind(_types, info.underlying);
  }
  using PCode::ValueKind;
  switch (kind)
  {
  case TypeKind::Bool:
    return static_cast<std::uint8_t>(ValueKind::Bool);
  case TypeKind::Char:
  case TypeKind::SignedChar:
    return static_cast<std::uint8_t>(ValueKind::I8);
  case TypeKind::UnsignedChar:
    return static_cast<std::uint8_t>(ValueKind::U8);
  case TypeKind::Short:
    return static_cast<std::uint8_t>(ValueKind::I16);
  case TypeKind::UnsignedShort:
    return static_cast<std::uint8_t>(ValueKind::U16);
  case TypeKind::Int:
    return static_cast<std::uint8_t>(ValueKind::I32);
  case TypeKind::UnsignedInt:
    return static_cast<std::uint8_t>(ValueKind::U32);
  case TypeKind::Long:
  case TypeKind::LongLong:
    return static_cast<std::uint8_t>(ValueKind::I64);
  case TypeKind::UnsignedLong:
  case TypeKind::UnsignedLongLong:
    return static_cast<std::uint8_t>(ValueKind::U64);
  case TypeKind::Float:
    return static_cast<std::uint8_t>(ValueKind::F32);
  case TypeKind::Double:
    return static_cast<std::uint8_t>(ValueKind::F64);
  default:
    // long double too: an interface names a float or a double (Design/Components.md, "Writing an interface"). A _BitInt
    // has no kind to cross as either.
    return 0;
  }
}

std::uint32_t KindBytes(std::uint8_t _kind) noexcept
{
  using PCode::ValueKind;
  switch (static_cast<ValueKind>(_kind))
  {
  case ValueKind::U8:
  case ValueKind::I8:
  case ValueKind::Bool:
    return 1;
  case ValueKind::U16:
  case ValueKind::I16:
    return 2;
  case ValueKind::U32:
  case ValueKind::I32:
  case ValueKind::F32:
    return 4;
  default:
    return 8;
  }
}

bool IsInterfaceRecord(const TypeTable& _types, TypeId _type) noexcept
{
  const TypeId type = _types.Unqualified(_type);
  return _types.KindOf(type) == TypeKind::Struct && _types.RecordOf(type).interfaceMarker.isInterface;
}

bool IsUnsigned32(const TypeTable& _types, TypeId _type) noexcept
{
  return ScalarKind(_types, _type) == static_cast<std::uint8_t>(PCode::ValueKind::U32);
}

/// Appends the runs of a value of `_type` lying at `_placeBytes`, joining a run to the one before when they are of one
/// kind and lie side by side (Design/Components.md: a struct has one description).
CompileFault AppendRuns(const TypeTable& _types, TypeId _type, std::uint64_t _placeBytes, std::vector<ComponentWriter::RunParts>& _runs,
                        std::uint32_t _depth) noexcept
{
  if (_depth > NESTING_DEPTH_MAX)
  {
    return CompileFault::NestedTooDeeply;
  }
  if (_placeBytes > std::numeric_limits<std::uint32_t>::max())
  {
    return CompileFault::OutOfRange;
  }
  const TypeId type = _types.Unqualified(_type);
  switch (_types.KindOf(type))
  {
  case TypeKind::Array:
  {
    const Type& array = _types.Get(type);
    const std::uint64_t elementBytes = _types.SizeOf(array.target);
    if (array.count == ARRAY_COUNT_UNKNOWN || array.count * elementBytes + _placeBytes > std::numeric_limits<std::uint32_t>::max())
    {
      return CompileFault::OutOfRange;
    }
    for (std::uint64_t index = 0; index < array.count; ++index)
    {
      const std::size_t before = _runs.size();
      const std::uint32_t countBefore = before == 0 ? 0 : _runs.back().count;
      const CompileFault fault = AppendRuns(_types, array.target, _placeBytes + (index * elementBytes), _runs, _depth + 1);
      if (fault != CompileFault::None)
      {
        return fault;
      }
      // An element that only lengthened the run before it is one run of one kind with no gap, and so is every element
      // after it: add them all at once, so that a long array is not walked element by element.
      if (_runs.size() == before && before != 0)
      {
        ComponentWriter::RunParts& last = _runs.back();
        const std::uint64_t perElement = std::uint64_t{last.count} - countBefore;
        const std::uint64_t total = std::uint64_t{last.count} + ((array.count - index - 1) * perElement);
        if (total > std::numeric_limits<std::uint32_t>::max())
        {
          return CompileFault::OutOfRange;
        }
        last.count = static_cast<std::uint32_t>(total);
        break;
      }
    }
    return CompileFault::None;
  }
  case TypeKind::Struct:
  {
    const Record& record = _types.RecordOf(type);
    if (record.interfaceMarker.isInterface)
    {
      return CompileFault::TypeCannotCross;
    }
    for (const Member& member : record.members)
    {
      const CompileFault fault = AppendRuns(_types, member.type, _placeBytes + member.offsetBytes, _runs, _depth + 1);
      if (fault != CompileFault::None)
      {
        return fault;
      }
    }
    return CompileFault::None;
  }
  case TypeKind::Pointer:
    // A handle inside a struct crosses as a run of handles; ncc does not offer it before a later stage.
    return IsInterfaceRecord(_types, _types.Get(type).target) ? CompileFault::NotSupportedYet : CompileFault::TypeCannotCross;
  default:
    break;
  }
  const std::uint8_t kind = ScalarKind(_types, type);
  if (kind == 0)
  {
    return CompileFault::TypeCannotCross;
  }
  const auto place = static_cast<std::uint32_t>(_placeBytes);
  if (!_runs.empty())
  {
    ComponentWriter::RunParts& last = _runs.back();
    if (last.kind == kind && std::uint64_t{last.placeBytes} + (std::uint64_t{last.count} * KindBytes(kind)) == place)
    {
      ++last.count;
      return CompileFault::None;
    }
  }
  if (_runs.size() >= VALUE_RUNS_MAX)
  {
    return CompileFault::OutOfRange;
  }
  ComponentWriter::RunParts run;
  run.kind = kind;
  run.handleTarget = 0;
  run.count = 1;
  run.placeBytes = place;
  _runs.push_back(run);
  return CompileFault::None;
}

/// A value of one number.
ComponentWriter::ValueParts OneNumber(std::uint8_t _kind) noexcept
{
  ComponentWriter::ValueParts value;
  value.shape = static_cast<std::uint8_t>(PCode::ValueShape::One);
  ComponentWriter::RunParts run;
  run.kind = _kind;
  run.handleTarget = 0;
  run.count = 1;
  value.runs.push_back(run);
  return value;
}

/// A value of `_shape` whose elements are of `_type`.
std::expected<ComponentWriter::ValueParts, CompileFault> Elements(const TypeTable& _types, TypeId _type, PCode::ValueShape _shape) noexcept
{
  const TypeId type = _types.Unqualified(_type);
  if (_types.IsVoid(type) || !_types.IsComplete(type) || _types.KindOf(type) == TypeKind::Function)
  {
    return std::unexpected(CompileFault::TypeCannotCross);
  }
  const std::uint64_t sizeBytes = _types.SizeOf(type);
  if (sizeBytes > std::numeric_limits<std::uint32_t>::max())
  {
    return std::unexpected(CompileFault::OutOfRange);
  }
  ComponentWriter::ValueParts value;
  value.shape = static_cast<std::uint8_t>(_shape);
  value.elementBytes = static_cast<std::uint32_t>(sizeBytes);
  const CompileFault fault = AppendRuns(_types, type, 0, value.runs, 0);
  if (fault != CompileFault::None)
  {
    return std::unexpected(fault);
  }
  return value;
}

/// The number of states the interface's handle has, and whether each enumerator is a state.
std::expected<std::uint32_t, CompileFault> StateCount(const TypeTable& _types, const InterfaceMarker& _marker) noexcept
{
  if (_marker.statesType == NO_TYPE)
  {
    return 1u;
  }
  const TypeId type = _types.Unqualified(_marker.statesType);
  if (_types.KindOf(type) != TypeKind::Enum || !_types.EnumOf(type).isComplete)
  {
    return std::unexpected(CompileFault::BadInterface);
  }
  const std::vector<EnumConstant>& constants = _types.EnumOf(type).constants;
  if (constants.empty() || constants.size() > STATE_COUNT_MAX)
  {
    return std::unexpected(CompileFault::BadInterface);
  }
  // The states are numbered from 0, one for each enumerator, so their values must be 0 to count - 1 in some order.
  std::vector<bool> seen(constants.size(), false);
  for (const EnumConstant& constant : constants)
  {
    if (constant.value < 0 || static_cast<std::uint64_t>(constant.value) >= constants.size() ||
        seen[static_cast<std::size_t>(constant.value)])
    {
      return std::unexpected(CompileFault::BadInterface);
    }
    seen[static_cast<std::size_t>(constant.value)] = true;
  }
  return static_cast<std::uint32_t>(constants.size());
}

std::expected<OperationShape, CompileError> DescribeOperation(const Program& _program, TypeId _record, bool _isSplittable,
                                                              std::uint32_t _stateCount, DeclId _declId) noexcept
{
  const TypeTable& types = _program.types;
  const Decl& decl = _program.declarations[_declId];
  const Place place = decl.place;
  if (decl.name.empty() || decl.name.size() > NAME_BYTES_MAX)
  {
    return Fail(CompileFault::BadInterface, place);
  }
  const Signature& signature = types.SignatureOf(decl.type);
  const std::vector<TypeId>& parameters = signature.parameters;
  const std::size_t parameterCount = parameters.size();
  const std::size_t firstValue = _isSplittable ? 2 : 1;
  if (signature.isVariadic || parameterCount < firstValue)
  {
    return Fail(CompileFault::BadInterface, place);
  }
  // The handle the call is made on, and on a splittable link the time to wait.
  const TypeId handleType = types.Unqualified(parameters[0]);
  if (types.KindOf(handleType) != TypeKind::Pointer || types.Unqualified(types.Get(handleType).target) != types.Unqualified(_record))
  {
    return Fail(CompileFault::BadInterface, place);
  }
  if (_isSplittable && ScalarKind(types, parameters[1]) != static_cast<std::uint8_t>(PCode::ValueKind::U64))
  {
    return Fail(CompileFault::BadInterface, place);
  }
  // It returns NcResult: 8 bytes, the outcome and the detail.
  const TypeId returns = types.Unqualified(types.Get(decl.type).target);
  if (types.KindOf(returns) != TypeKind::Struct || types.RecordOf(returns).tag != "NcResult" || types.SizeOf(returns) != 8)
  {
    return Fail(CompileFault::BadInterface, place);
  }

  // What crosses is a value, and a variably modified type is not one: how big it is, is the program's to know (ADR-023).
  for (const TypeId parameter : parameters)
  {
    if (types.IsVariablyModified(parameter))
    {
      return Fail(CompileFault::TypeCannotCross, place);
    }
  }

  std::vector<ParameterMarker> markers = decl.parameterMarkers;
  markers.resize(parameterCount);

  // Which parameters another one's marker takes: a count, a room, a place for a count.
  std::vector<bool> taken(parameterCount, false);
  for (std::size_t index = 0; index < parameterCount; ++index)
  {
    const ParameterMarker& marker = markers[index];
    const auto take = [&](std::uint32_t _other) noexcept -> bool
    {
      if (_other >= parameterCount || _other < firstValue || _other == index || taken[_other])
      {
        return false;
      }
      taken[_other] = true;
      return true;
    };
    if (marker.kind == ParameterMarkerKind::Count)
    {
      if (!take(marker.countParameter) || !IsUnsigned32(types, parameters[marker.countParameter]))
      {
        return Fail(CompileFault::BadInterface, marker.place);
      }
    }
    else if (marker.kind == ParameterMarkerKind::Room)
    {
      if (!take(marker.roomParameter) || !take(marker.outCountParameter) || !IsUnsigned32(types, parameters[marker.roomParameter]))
      {
        return Fail(CompileFault::BadInterface, marker.place);
      }
      const TypeId outCount = types.Unqualified(parameters[marker.outCountParameter]);
      if (types.KindOf(outCount) != TypeKind::Pointer || (types.Get(types.Get(outCount).target).qualifiers & QUALIFIER_CONST) != 0 ||
          !IsUnsigned32(types, types.Get(outCount).target))
      {
        return Fail(CompileFault::BadInterface, marker.place);
      }
    }
  }

  OperationShape shape;
  shape.decl = _declId;
  shape.parameterCount = static_cast<std::uint32_t>(parameterCount);
  shape.parts.name = decl.name;
  shape.parts.kind = static_cast<std::uint8_t>(decl.operation.kind);
  shape.slotParameters.push_back(0);
  if (_isSplittable)
  {
    shape.slotParameters.push_back(1);
  }

  std::vector<std::uint32_t> resultSlots;
  for (std::size_t index = firstValue; index < parameterCount; ++index)
  {
    if (taken[index])
    {
      continue;
    }
    const ParameterMarker& marker = markers[index];
    const Place markerPlace = marker.kind == ParameterMarkerKind::None ? place : marker.place;
    const auto here = static_cast<std::uint32_t>(index);
    const TypeId type = types.Unqualified(parameters[index]);
    const auto fail = [&](CompileFault _fault) noexcept { return Fail(_fault, markerPlace); };

    if (types.KindOf(type) != TypeKind::Pointer)
    {
      // A number passed by value.
      if (marker.kind != ParameterMarkerKind::None)
      {
        return fail(CompileFault::BadInterface);
      }
      const std::uint8_t kind = ScalarKind(types, type);
      if (kind == 0)
      {
        return fail(CompileFault::TypeCannotCross);
      }
      shape.parts.parameters.push_back(OneNumber(kind));
      shape.slotParameters.push_back(here);
      continue;
    }

    const TypeId target = types.Get(type).target;
    const bool isConst = (types.Get(target).qualifiers & QUALIFIER_CONST) != 0;
    if (IsInterfaceRecord(types, target))
    {
      // A handle, lent or given.
      if (marker.kind != ParameterMarkerKind::Lend && marker.kind != ParameterMarkerKind::Give)
      {
        return fail(CompileFault::BadInterface);
      }
      if (types.Unqualified(target) != types.Unqualified(_record))
      {
        return fail(CompileFault::NotSupportedYet); // a handle of another interface: named interfaces come later
      }
      ComponentWriter::ValueParts value = OneNumber(static_cast<std::uint8_t>(PCode::ValueKind::Handle));
      value.runs[0].handleMode =
        static_cast<std::uint8_t>(marker.kind == ParameterMarkerKind::Lend ? PCode::HandleMode::Lent : PCode::HandleMode::Given);
      value.runs[0].handleTarget = ComponentWriter::HANDLE_OF_ITSELF;
      shape.parts.parameters.push_back(std::move(value));
      shape.slotParameters.push_back(here);
      continue;
    }
    if (types.KindOf(types.Unqualified(target)) == TypeKind::Pointer)
    {
      // A handle that comes back is a pointer to a pointer to an interface; nothing else may be one.
      return fail(IsInterfaceRecord(types, types.Get(types.Unqualified(target)).target) ? CompileFault::NotSupportedYet
                                                                                        : CompileFault::TypeCannotCross);
    }
    if (marker.kind == ParameterMarkerKind::Lend || marker.kind == ParameterMarkerKind::Give)
    {
      return fail(CompileFault::BadInterface);
    }

    if (isConst)
    {
      // A parameter passed by address: a block, or a counted array.
      if (marker.kind == ParameterMarkerKind::Room)
      {
        return fail(CompileFault::BadInterface);
      }
      const bool isCounted = marker.kind == ParameterMarkerKind::Count;
      std::expected<ComponentWriter::ValueParts, CompileFault> value =
        Elements(types, target, isCounted ? PCode::ValueShape::CountedArray : PCode::ValueShape::Block);
      if (!value)
      {
        return fail(value.error());
      }
      shape.parts.parameters.push_back(std::move(*value));
      shape.slotParameters.push_back(here);
      if (isCounted)
      {
        shape.slotParameters.push_back(marker.countParameter);
      }
      continue;
    }

    // A result: one number, a block, or a counted array.
    if (marker.kind == ParameterMarkerKind::Count)
    {
      return fail(CompileFault::BadInterface);
    }
    if (marker.kind == ParameterMarkerKind::Room)
    {
      std::expected<ComponentWriter::ValueParts, CompileFault> value = Elements(types, target, PCode::ValueShape::CountedArray);
      if (!value)
      {
        return fail(value.error());
      }
      shape.parts.results.push_back(std::move(*value));
      resultSlots.push_back(here);
      resultSlots.push_back(marker.roomParameter);
      resultSlots.push_back(marker.outCountParameter);
      continue;
    }
    const std::uint8_t kind = ScalarKind(types, target);
    if (kind != 0)
    {
      shape.parts.results.push_back(OneNumber(kind));
    }
    else
    {
      std::expected<ComponentWriter::ValueParts, CompileFault> value = Elements(types, target, PCode::ValueShape::Block);
      if (!value)
      {
        return fail(value.error());
      }
      shape.parts.results.push_back(std::move(*value));
    }
    resultSlots.push_back(here);
  }
  shape.slotParameters.insert(shape.slotParameters.end(), resultSlots.begin(), resultSlots.end());
  if (shape.parts.parameters.size() > 255 || shape.parts.results.size() > 255)
  {
    return Fail(CompileFault::OutOfRange, place);
  }

  // The protocol: one step for each state.
  shape.parts.protocol.resize(_stateCount);
  if (decl.operation.protocol.empty())
  {
    for (std::uint32_t state = 0; state < _stateCount; ++state)
    {
      shape.parts.protocol[state] = {true, static_cast<std::uint8_t>(state), static_cast<std::uint8_t>(state)};
    }
  }
  for (const ProtocolMarker& step : decl.operation.protocol)
  {
    const auto isState = [&](std::uint32_t _state) noexcept { return _state < _stateCount || _state == STATE_CLOSED; };
    if (step.fromState >= _stateCount || !isState(step.stateWhenDone) || !isState(step.stateWhenNone) ||
        shape.parts.protocol[step.fromState].isAllowed)
    {
      return Fail(CompileFault::BadInterface, decl.operation.place);
    }
    shape.parts.protocol[step.fromState] = {true, static_cast<std::uint8_t>(step.stateWhenDone),
                                            static_cast<std::uint8_t>(step.stateWhenNone)};
  }
  return shape;
}

} // namespace

std::expected<InterfaceShape, CompileError> DescribeInterface(const Program& _program, TypeId _record,
                                                              std::span<const DeclId> _operations) noexcept
{
  const TypeTable& types = _program.types;
  const Record& record = types.RecordOf(_record);
  const Place place = record.interfaceMarker.place;
  if (record.tag.empty() || record.tag.size() > NAME_BYTES_MAX || _operations.empty() || _operations.size() > 65535)
  {
    return Fail(CompileFault::BadInterface, place);
  }
  std::expected<std::uint32_t, CompileFault> stateCount = StateCount(types, record.interfaceMarker);
  if (!stateCount)
  {
    return Fail(stateCount.error(), place);
  }

  InterfaceShape shape;
  shape.name = record.tag;
  shape.record = _record;
  shape.isSplittable = record.interfaceMarker.linkKind == PCode::LinkKind::Splittable;
  shape.parts.name = record.tag;
  shape.parts.linkKind = static_cast<std::uint8_t>(record.interfaceMarker.linkKind);
  shape.parts.stateCount = *stateCount;
  for (const DeclId operation : _operations)
  {
    std::expected<OperationShape, CompileError> described =
      DescribeOperation(_program, _record, shape.isSplittable, *stateCount, operation);
    if (!described)
    {
      return std::unexpected(described.error());
    }
    shape.parts.operations.push_back(described->parts);
    shape.operations.push_back(std::move(*described));
  }
  return shape;
}

} // namespace Neuron::NccCore
