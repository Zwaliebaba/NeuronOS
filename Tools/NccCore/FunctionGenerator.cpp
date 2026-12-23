// Tools/NccCore/FunctionGenerator.cpp
#include "pch.h"

#include "Tools/NccCore/FunctionGenerator.h"

#include "Tools/NccCore/Parser.h"

#include "PCode/Instruction.h"
#include "PCode/Opcode.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <map>
#include <string_view>

namespace Neuron::NccCore
{
namespace
{

using PCode::Opcode;

/// No slot: an expression evaluated only for what it does.
constexpr std::uint32_t NO_SLOT = 0xFFFFFFFFu;

/// Slot 0 of every function holds the stack's address (Design/Compiler.md, "Slots").
constexpr std::uint16_t STACK_SLOT = 0;

/// How deeply the generator calls itself: the parser's ceiling, with room for the nodes it adds (a Load, a Convert).
constexpr std::uint32_t GENERATOR_DEPTH_MAX = 8 * NESTING_DEPTH_MAX;

/// A status of `end` is reported modulo this many (ADR-012).
constexpr std::uint32_t END_STATUS_COUNT = 256;

std::uint64_t RoundUp(std::uint64_t _value, std::uint64_t _alignment) noexcept
{
  return (_value + (_alignment - 1)) & ~(_alignment - 1);
}

/// Where an object of a function lives.
struct Home
{
  enum class Kind : std::uint8_t
  {
    Slot,        // its value is in `slot`
    Frame,       // it is at `offset` above the stack's address
    AddressSlot, // it is at the address `slot` holds: a struct passed by value
    Static       // it has static storage, at `offset`, an address
  };
  Kind kind = Kind::Slot;
  std::uint16_t slot = 0;
  std::uint64_t offset = 0;
};

/// How many bytes an element of a pointer's target is: a constant, or for a variable length array the slot that holds it.
struct ElementSize
{
  std::uint64_t bytes = 0;
  std::uint16_t slot = 0;
  bool isVariable = false;
};

/// An address: what a slot holds, plus a number.
struct Location
{
  std::uint16_t base = 0;
  std::uint64_t offset = 0;
  std::uint8_t bitOffset = 0; // a bit-field: its first bit in the unit of its type at the address
  std::uint8_t bitWidth = 0;  // a bit-field: its width; zero for a location that is not one
};

class Generator
{
public:
  Generator(const Program& _program, const ProgramLayout& _layout, ComponentWriter::ConstantPool& _constants) noexcept
    : m_program(_program),
      m_types(_program.types),
      m_layout(_layout),
      m_constants(_constants)
  {
  }

  std::expected<GeneratedFunction, CompileError> Function(DeclId _decl) noexcept
  {
    const Decl& decl = m_program.declarations[_decl];
    m_place = decl.definitionPlace;
    const TypeId returns = m_types.Unqualified(m_types.Get(decl.type).target);
    m_returnsRecord = m_types.IsRecord(returns);
    m_output.returnsValue = !m_types.IsVoid(returns) && !m_returnsRecord;

    // The slots: the stack's address, where a struct result goes, the parameters, then the locals that live in slots.
    m_nextSlot = 1;
    if (m_returnsRecord)
    {
      m_resultSlot = AllocateSlot();
    }
    std::vector<std::pair<std::uint16_t, DeclId>> spilled; // parameters whose address is taken: stored to the frame
    for (std::uint32_t index = 0; index < decl.parameterCount; ++index)
    {
      const DeclId parameter = m_program.parameters[decl.parameterFirst + index];
      const std::uint16_t slot = AllocateSlot();
      const TypeId type = m_program.declarations[parameter].type;
      if (m_types.IsRecord(type))
      {
        m_homes[parameter] = Home{Home::Kind::AddressSlot, slot, 0};
      }
      else if (m_program.declarations[parameter].isAddressTaken)
      {
        m_homes[parameter] = Home{Home::Kind::Frame, 0, AllocateFrame(type)};
        spilled.emplace_back(slot, parameter);
      }
      else
      {
        m_homes[parameter] = Home{Home::Kind::Slot, slot, 0};
      }
    }
    // A function that takes a varying number of arguments has one more: the address of the block that holds them.
    m_varargsSlot = m_types.SignatureOf(decl.type).isVariadic ? AllocateSlot() : 0;
    m_output.parameterCount = m_nextSlot;
    for (std::uint32_t index = 0; index < decl.localCount; ++index)
    {
      const DeclId local = m_program.locals[decl.localFirst + index];
      const Decl& localDecl = m_program.declarations[local];
      const TypeId type = localDecl.type;
      const bool inMemory =
        localDecl.isAddressTaken || m_types.KindOf(m_types.Unqualified(type)) == TypeKind::Array || m_types.IsRecord(type);
      m_homes[local] = inMemory || localDecl.alignBytes != 0 ? Home{Home::Kind::Frame, 0, AllocateFrame(type, localDecl.alignBytes)}
                                                             : Home{Home::Kind::Slot, AllocateSlot(), 0};
    }
    m_labels.resize(decl.labelCount);
    for (std::uint32_t& label : m_labels)
    {
      label = NewLabel();
    }

    // The first word makes room on the stack for the frame; how much is known only at the end.
    Emit(0);
    for (const auto& [slot, parameter] : spilled)
    {
      Store(slot, Location{STACK_SLOT, m_homes[parameter].offset}, m_program.declarations[parameter].type);
    }
    m_frameLocalBytes = m_frameBytes;

    Statement(decl.body, 0);

    // Running off the end returns zero, or nothing (Design/Compiler.md, "Instructions").
    m_place = decl.definitionPlace;
    if (m_output.returnsValue)
    {
      const std::uint16_t zero = AllocateSlot();
      EmitK(Opcode::Const32, zero, 0);
      EmitF(Opcode::Ret, zero, 0, 0);
    }
    else
    {
      EmitF(Opcode::RetV, 0, 0, 0);
    }

    const std::uint64_t frameBytes = RoundUp(m_frameLocalBytes + m_temporaryBytesMax, 16);
    if (frameBytes > 0x7FFFFFFFull)
    {
      Fault(CompileFault::OutOfRange, decl.definitionPlace);
    }
    m_output.code[0] =
      PCode::MakeConstantWord(Opcode::AddI64, STACK_SLOT, static_cast<std::uint32_t>(-static_cast<std::int64_t>(frameBytes)));
    m_output.places[0] = decl.definitionPlace;
    return Finish();
  }

  std::expected<GeneratedFunction, CompileError> Export(OperationPlace _operation) noexcept
  {
    const ListedInterface& listed = m_layout.interfaces[_operation.interfaceIndex];
    const OperationShape& shape = listed.shape.operations[_operation.operationIndex];
    const DeclId definition = m_layout.definitions[shape.decl];
    const Decl& decl = m_program.declarations[definition];
    m_place = decl.definitionPlace;

    // The slots the runtime passes are those of `calli`, less the time to wait.
    std::vector<std::uint32_t> incoming;
    for (std::size_t index = 0; index < shape.slotParameters.size(); ++index)
    {
      if (!(listed.shape.isSplittable && index == 1))
      {
        incoming.push_back(shape.slotParameters[index]);
      }
    }
    m_nextSlot = static_cast<std::uint32_t>(incoming.size());
    m_output.parameterCount = m_nextSlot;
    m_output.returnsValue = true;

    // The top of the stack, less room for the NcResult the C function writes.
    const std::uint16_t stack = AllocateSlot();
    EmitConstant(stack, m_layout.stackTop, true);
    EmitK(Opcode::AddI64, stack, static_cast<std::uint32_t>(-16));

    const std::uint16_t run = AllocateSlots(2 + shape.parameterCount);
    EmitF(Opcode::Mov, run, stack, 0);
    EmitF(Opcode::Mov, static_cast<std::uint16_t>(run + 1), stack, 0);
    for (std::uint32_t parameter = 0; parameter < shape.parameterCount; ++parameter)
    {
      const auto target = static_cast<std::uint16_t>(run + 2 + parameter);
      const auto found = std::find(incoming.begin(), incoming.end(), parameter);
      if (found == incoming.end())
      {
        EmitK(Opcode::Const32, target, 0); // the time to wait, which the runtime keeps
      }
      else
      {
        EmitF(Opcode::Mov, target, static_cast<std::uint16_t>(found - incoming.begin()), 0);
      }
    }
    const std::uint32_t number = m_layout.functionNumbers[definition];
    EmitF(Opcode::Call, static_cast<std::uint16_t>(number), run, 0);
    m_output.callees.push_back(number);
    const std::uint16_t result = AllocateSlot();
    EmitF(Opcode::Ld64, result, stack, 0);
    EmitF(Opcode::Ret, result, 0, 0);
    return Finish();
  }

private:
  // ---- What is built up ----

  std::expected<GeneratedFunction, CompileError> Finish() noexcept
  {
    if (m_error.fault != CompileFault::None)
    {
      return std::unexpected(m_error);
    }
    for (const auto& [word, label] : m_fixups)
    {
      m_output.code[word] |= std::uint64_t{m_labelTargets[label]} << 32u;
    }
    m_output.slotCount = std::max<std::uint32_t>(m_slotCountMax, std::max<std::uint32_t>(m_output.parameterCount, 1));
    return std::move(m_output);
  }

  void Fault(CompileFault _fault, Place _place) noexcept
  {
    if (m_error.fault == CompileFault::None)
    {
      m_error = CompileError{_fault, _place};
    }
  }

  void Emit(std::uint64_t _word) noexcept
  {
    m_output.code.push_back(_word);
    m_output.places.push_back(m_place);
  }

  void EmitF(Opcode _opcode, std::uint16_t _a, std::uint16_t _b, std::uint16_t _c) noexcept
  {
    Emit(PCode::MakeFieldsWord(_opcode, _a, _b, _c));
  }

  void EmitK(Opcode _opcode, std::uint16_t _a, std::uint32_t _k) noexcept
  {
    Emit(PCode::MakeConstantWord(_opcode, _a, _k));
  }

  std::uint32_t NewLabel() noexcept
  {
    m_labelTargets.push_back(0);
    return static_cast<std::uint32_t>(m_labelTargets.size() - 1);
  }

  void Bind(std::uint32_t _label) noexcept
  {
    m_labelTargets[_label] = static_cast<std::uint32_t>(m_output.code.size());
  }

  /// A jump whose target is filled in when the function ends.
  void Jump(Opcode _opcode, std::uint16_t _slot, std::uint32_t _label) noexcept
  {
    m_fixups.emplace_back(m_output.code.size(), _label);
    EmitK(_opcode, _slot, 0);
  }

  std::uint16_t AllocateSlot() noexcept
  {
    return AllocateSlots(1);
  }

  /// A run of slots side by side, as `call` and `calli` read them.
  std::uint16_t AllocateSlots(std::uint32_t _count) noexcept
  {
    const std::uint32_t first = m_nextSlot;
    m_nextSlot += _count;
    if (m_nextSlot > FUNCTION_SLOTS_MAX)
    {
      Fault(CompileFault::TooManySlots, m_place);
      m_nextSlot = first;
      return 0;
    }
    m_slotCountMax = std::max(m_slotCountMax, m_nextSlot);
    return static_cast<std::uint16_t>(first);
  }

  std::uint64_t AllocateFrame(TypeId _type, std::uint64_t _alignBytes = 0) noexcept
  {
    // The frame is aligned to 16, so an object asks for no more than that (ADR-018).
    const std::uint64_t alignment = std::max<std::uint64_t>({m_types.AlignOf(_type), _alignBytes, 1});
    m_frameBytes = RoundUp(m_frameBytes, alignment);
    const std::uint64_t offset = m_frameBytes;
    m_frameBytes += std::max<std::uint64_t>(m_types.SizeOf(_type), 1);
    return offset;
  }

  /// Room in the frame for the rest of one statement: a struct passed or returned, an NcResult.
  std::uint64_t AllocateTemporary(std::uint64_t _sizeBytes) noexcept
  {
    m_temporaryBytes = RoundUp(m_temporaryBytes, 8);
    const std::uint64_t offset = m_frameLocalBytes + m_temporaryBytes;
    m_temporaryBytes += std::max<std::uint64_t>(_sizeBytes, 1);
    m_temporaryBytesMax = std::max(m_temporaryBytesMax, m_temporaryBytes);
    return offset;
  }

  // ---- Types ----

  /// The type an operation reads a value of: an enum as its underlying type, a pointer as unsigned long, and a `_BitInt`
  /// as the integer whose slot it lives in: int or unsigned int up to 32 bits, long long or unsigned long long above.
  TypeKind BasicKind(TypeId _type) const noexcept
  {
    const TypeId type = m_types.Unqualified(_type);
    switch (m_types.KindOf(type))
    {
    case TypeKind::Enum:
      return BasicKind(m_types.EnumOf(type).underlying);
    case TypeKind::BitInt:
      return m_types.BitWidthOf(type) <= 32 ? TypeKind::Int : TypeKind::LongLong;
    case TypeKind::UnsignedBitInt:
      return m_types.BitWidthOf(type) <= 32 ? TypeKind::UnsignedInt : TypeKind::UnsignedLongLong;
    case TypeKind::Pointer:
    case TypeKind::Nullptr:
    case TypeKind::Function:
    case TypeKind::Array:
      return TypeKind::UnsignedLong;
    default:
      return m_types.KindOf(type);
    }
  }

  bool Is64(TypeId _type) const noexcept
  {
    switch (BasicKind(_type))
    {
    case TypeKind::Long:
    case TypeKind::UnsignedLong:
    case TypeKind::LongLong:
    case TypeKind::UnsignedLongLong:
    case TypeKind::Double:
    case TypeKind::LongDouble:
      return true;
    default:
      return false;
    }
  }

  bool IsSigned(TypeId _type) const noexcept
  {
    switch (BasicKind(_type))
    {
    case TypeKind::Char:
    case TypeKind::SignedChar:
    case TypeKind::Short:
    case TypeKind::Int:
    case TypeKind::Long:
    case TypeKind::LongLong:
      return true;
    default:
      return false;
    }
  }

  /// Whether a value of `_type` is a floating number in its slot; and whether it is binary32.
  bool IsFloatingValue(TypeId _type) const noexcept
  {
    const TypeKind kind = BasicKind(_type);
    return kind == TypeKind::Float || kind == TypeKind::Double || kind == TypeKind::LongDouble;
  }

  bool IsSingle(TypeId _type) const noexcept
  {
    return BasicKind(_type) == TypeKind::Float;
  }

  /// What a pointer moves by for one element. When the target is a variable length array that is worked out here, in a
  /// slot, from the counts its hidden locals hold (ADR-023).
  ElementSize PointeeSize(TypeId _pointer) noexcept
  {
    const TypeId target = m_types.Get(m_types.Unqualified(_pointer)).target;
    if (!m_types.IsVariableLength(target))
    {
      return ElementSize{m_types.SizeOf(target), 0, false};
    }
    const std::uint16_t slot = AllocateSlot();
    VariableBytes(target, slot);
    return ElementSize{0, slot, true};
  }

  /// The size in bytes of a type that is, or holds, a variable length array, into `_target`: the product of the counts
  /// of its arrays and the size of what they hold.
  void VariableBytes(TypeId _type, std::uint16_t _target) noexcept
  {
    const Type type = m_types.Get(m_types.Unqualified(_type));
    if (type.kind != TypeKind::Array || !m_types.IsVariableLength(_type))
    {
      EmitConstant(_target, m_types.SizeOf(_type), true);
      return;
    }
    if (type.count != ARRAY_COUNT_VARIABLE)
    {
      EmitConstant(_target, type.count, true);
    }
    else
    {
      const Home count = type.index == NO_NODE ? Home{Home::Kind::Static, 0, 0} : HomeOf(type.index);
      if (count.kind != Home::Kind::Slot)
      {
        Fault(CompileFault::NotSupportedYet, m_place); // `[*]` names no count, and the count of another is never out of a slot
        return;
      }
      Move(_target, count.slot);
    }
    const std::uint16_t element = AllocateSlot();
    VariableBytes(type.target, element);
    EmitF(Opcode::Mul64, _target, _target, element);
  }

  // ---- Constants and addresses ----

  void EmitConstant(std::uint16_t _slot, std::uint64_t _value, bool _is64) noexcept
  {
    if (!_is64 || _value <= 0xFFFFFFFFull)
    {
      EmitK(Opcode::Const32, _slot, static_cast<std::uint32_t>(_value));
      return;
    }
    const auto signedValue = static_cast<std::int64_t>(_value);
    if (signedValue >= std::numeric_limits<std::int32_t>::min() && signedValue <= std::numeric_limits<std::int32_t>::max())
    {
      EmitK(Opcode::Const64, _slot, static_cast<std::uint32_t>(_value));
      return;
    }
    std::uint32_t index = 0;
    if (!m_constants.IndexOf(_value, index))
    {
      Fault(CompileFault::OutOfRange, m_place);
    }
    EmitK(Opcode::ConstW, _slot, index);
  }

  /// Adds a number to a slot that holds an address.
  void AddOffset(std::uint16_t _slot, std::uint64_t _offset) noexcept
  {
    if (_offset == 0)
    {
      return;
    }
    if (_offset <= 0x7FFFFFFFull)
    {
      EmitK(Opcode::AddI64, _slot, static_cast<std::uint32_t>(_offset));
      return;
    }
    const std::uint16_t number = AllocateSlot();
    EmitConstant(number, _offset, true);
    EmitF(Opcode::Add64, _slot, _slot, number);
  }

  /// The address as one slot.
  void Materialize(Location _location, std::uint16_t _slot) noexcept
  {
    if (_slot != _location.base)
    {
      EmitF(Opcode::Mov, _slot, _location.base, 0);
    }
    AddOffset(_slot, _location.offset);
  }

  /// A location whose number fits the `n` of a load or a store.
  Location Near(Location _location) noexcept
  {
    if (_location.offset <= 0xFFFF)
    {
      return _location;
    }
    const std::uint16_t slot = AllocateSlot();
    Materialize(_location, slot);
    return Location{slot, 0, _location.bitOffset, _location.bitWidth};
  }

  /// The load of a whole unit of `_type`, zero-extended, that a bit-field is read and written through.
  Opcode UnitLoad(TypeId _type) const noexcept
  {
    switch (m_types.SizeOf(_type))
    {
    case 1:
      return Opcode::Ld8U;
    case 2:
      return Opcode::Ld16U;
    case 4:
      return Opcode::Ld32U;
    default:
      return Opcode::Ld64;
    }
  }

  /// A bit-field's value: its unit, moved so that its bits are the top ones, and moved back down extending its sign
  /// if its type is signed.
  void LoadBits(std::uint16_t _slot, Location _near, TypeId _type) noexcept
  {
    EmitF(UnitLoad(_type), _slot, _near.base, static_cast<std::uint16_t>(_near.offset));
    const std::uint16_t amount = AllocateSlot();
    EmitK(Opcode::Const32, amount, 64u - _near.bitOffset - _near.bitWidth);
    EmitF(Opcode::Shl64, _slot, _slot, amount);
    EmitK(Opcode::Const32, amount, 64u - _near.bitWidth);
    EmitF(m_types.IsSigned(_type) ? Opcode::ShrS64 : Opcode::ShrU64, _slot, _slot, amount);
  }

  /// Writes the low bits of `_slot` into a bit-field, keeping the rest of its unit.
  void StoreBits(std::uint16_t _slot, Location _near, TypeId _type) noexcept
  {
    const std::uint64_t fieldMask = (_near.bitWidth == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << _near.bitWidth) - 1)
                                    << _near.bitOffset;
    const std::uint16_t unit = AllocateSlot();
    const std::uint16_t bits = AllocateSlot();
    const std::uint16_t number = AllocateSlot();
    EmitF(UnitLoad(_type), unit, _near.base, static_cast<std::uint16_t>(_near.offset));
    EmitK(Opcode::Const32, number, _near.bitOffset);
    EmitF(Opcode::Shl64, bits, _slot, number);
    EmitConstant(number, fieldMask, true);
    EmitF(Opcode::And64, bits, bits, number);
    EmitConstant(number, ~fieldMask, true);
    EmitF(Opcode::And64, unit, unit, number);
    EmitF(Opcode::Or64, unit, unit, bits);
    StoreUnit(unit, _near, _type);
  }

  void StoreUnit(std::uint16_t _slot, Location _near, TypeId _type) noexcept
  {
    Opcode opcode = Opcode::St64;
    switch (m_types.SizeOf(_type))
    {
    case 1:
      opcode = Opcode::St8;
      break;
    case 2:
      opcode = Opcode::St16;
      break;
    case 4:
      opcode = Opcode::St32;
      break;
    default:
      break;
    }
    EmitF(opcode, _slot, _near.base, static_cast<std::uint16_t>(_near.offset));
  }

  /// Brings the value in `_slot`, if its type is a `_BitInt` narrower than its slot, back to what its width holds: a
  /// signed one sign-extended from its top bit and an unsigned one with nothing above it, as every value of the type
  /// lives in a slot (ADR-023). Any other type is left as it is.
  void NormalizeBits(std::uint16_t _slot, TypeId _type) noexcept
  {
    if (!m_types.IsBitInt(_type))
    {
      return;
    }
    const std::uint32_t width = m_types.BitWidthOf(_type);
    const bool is64 = width > 32;
    const std::uint32_t slotBits = is64 ? 64u : 32u;
    if (width == slotBits)
    {
      return;
    }
    const bool isSigned = m_types.IsSigned(_type);
    if (!is64 && (width == 8 || width == 16))
    {
      EmitF(isSigned ? (width == 8 ? Opcode::SExt8To32 : Opcode::SExt16To32) : (width == 8 ? Opcode::ZExt8 : Opcode::ZExt16), _slot, _slot,
            0);
      return;
    }
    const std::uint16_t number = AllocateSlot();
    if (isSigned)
    {
      EmitK(Opcode::Const32, number, slotBits - width);
      EmitF(is64 ? Opcode::Shl64 : Opcode::Shl32, _slot, _slot, number);
      EmitF(is64 ? Opcode::ShrS64 : Opcode::ShrS32, _slot, _slot, number);
      return;
    }
    EmitConstant(number, (std::uint64_t{1} << width) - 1, is64);
    EmitF(is64 ? Opcode::And64 : Opcode::And32, _slot, _slot, number);
  }

  void Load(std::uint16_t _slot, Location _location, TypeId _type) noexcept
  {
    const Location near = Near(_location);
    if (near.bitWidth != 0)
    {
      LoadBits(_slot, near, _type);
      return;
    }
    if (m_types.IsBitInt(_type))
    {
      // The bytes it takes, extended as its type says; bytes of memory may hold anything, so a width that is not the
      // bytes' is then cut to.
      const bool isSigned = m_types.IsSigned(_type);
      const std::uint64_t bytes = m_types.SizeOf(_type);
      const Opcode opcode = bytes == 1   ? (isSigned ? Opcode::Ld8S : Opcode::Ld8U)
                            : bytes == 2 ? (isSigned ? Opcode::Ld16S : Opcode::Ld16U)
                            : bytes == 4 ? (isSigned ? Opcode::Ld32S : Opcode::Ld32U)
                                         : Opcode::Ld64;
      EmitF(opcode, _slot, near.base, static_cast<std::uint16_t>(near.offset));
      if (m_types.BitWidthOf(_type) != 8 * bytes)
      {
        NormalizeBits(_slot, _type);
      }
      return;
    }
    Opcode opcode = Opcode::Ld64;
    switch (BasicKind(_type))
    {
    case TypeKind::Bool:
    case TypeKind::UnsignedChar:
      opcode = Opcode::Ld8U;
      break;
    case TypeKind::Char:
    case TypeKind::SignedChar:
      opcode = Opcode::Ld8S;
      break;
    case TypeKind::Short:
      opcode = Opcode::Ld16S;
      break;
    case TypeKind::UnsignedShort:
      opcode = Opcode::Ld16U;
      break;
    case TypeKind::Int:
      opcode = Opcode::Ld32S;
      break;
    case TypeKind::UnsignedInt:
    case TypeKind::Float:
      opcode = Opcode::Ld32U;
      break;
    default:
      break;
    }
    EmitF(opcode, _slot, near.base, static_cast<std::uint16_t>(near.offset));
  }

  void Store(std::uint16_t _slot, Location _location, TypeId _type) noexcept
  {
    const Location near = Near(_location);
    if (near.bitWidth != 0)
    {
      StoreBits(_slot, near, _type);
      return;
    }
    StoreUnit(_slot, near, _type);
  }

  /// Copies `_sizeBytes` from the address in `_source` to `_target`.
  void CopyBytes(Location _target, std::uint16_t _source, std::uint64_t _sizeBytes) noexcept
  {
    const std::uint16_t target = AllocateSlot();
    Materialize(_target, target);
    const std::uint16_t size = AllocateSlot();
    EmitConstant(size, _sizeBytes, true);
    EmitF(Opcode::Copy, target, _source, size);
  }

  // ---- Conversions ----

  /// Converts the value in `_source`, of type `_from`, to `_to`, into `_target` (Design/Compiler.md, "Slots"). To a
  /// `_BitInt` it is converted as the integer of its slot, and then cut to its width.
  void Convert(std::uint16_t _target, std::uint16_t _source, TypeId _from, TypeId _to) noexcept
  {
    ConvertToSlot(_target, _source, _from, _to);
    NormalizeBits(_target, _to);
  }

  void ConvertToSlot(std::uint16_t _target, std::uint16_t _source, TypeId _from, TypeId _to) noexcept
  {
    const TypeKind to = BasicKind(_to);
    const auto move = [&]() noexcept
    {
      if (_target != _source)
      {
        EmitF(Opcode::Mov, _target, _source, 0);
      }
    };
    if (to == TypeKind::Void)
    {
      return;
    }
    if (to == TypeKind::Bool)
    {
      if (BasicKind(_from) == TypeKind::Bool)
      {
        move();
        return;
      }
      const std::uint16_t zero = AllocateSlot();
      EmitK(Opcode::Const32, zero, 0);
      if (IsFloatingValue(_from))
      {
        // Zero is zero whatever its sign, and what is not a number is not zero: `fne` against the zero bits.
        EmitF(IsSingle(_from) ? Opcode::FNe32 : Opcode::FNe64, _target, _source, zero);
        return;
      }
      EmitF(Is64(_from) ? Opcode::Ne64 : Opcode::Ne32, _target, _source, zero);
      return;
    }
    if (IsFloatingValue(_to) || IsFloatingValue(_from))
    {
      ConvertFloating(_target, _source, _from, _to);
      return;
    }
    if (Is64(_to))
    {
      if (Is64(_from))
      {
        move();
      }
      else
      {
        EmitF(IsSigned(_from) ? Opcode::SExt32To64 : Opcode::ZExt32, _target, _source, 0);
      }
      return;
    }
    switch (to)
    {
    case TypeKind::Char:
    case TypeKind::SignedChar:
      EmitF(Opcode::SExt8To32, _target, _source, 0);
      return;
    case TypeKind::UnsignedChar:
      EmitF(Opcode::ZExt8, _target, _source, 0);
      return;
    case TypeKind::Short:
      EmitF(Opcode::SExt16To32, _target, _source, 0);
      return;
    case TypeKind::UnsignedShort:
      EmitF(Opcode::ZExt16, _target, _source, 0);
      return;
    default:
      break;
    }
    // To int or unsigned int: a narrower value is already widened as its type says, and a 64-bit one is cut to its low
    // half with the upper half zero.
    if (Is64(_from))
    {
      EmitF(Opcode::ZExt32, _target, _source, 0);
    }
    else
    {
      move();
    }
  }

  /// A conversion to or from a floating type (Design/Compiler.md, "Instructions"). An integer narrower than int is
  /// converted through int, which its slot already holds it as; a floating number becomes one narrower than int through
  /// a signed 32-bit integer, which is then narrowed as an integer would be.
  void ConvertFloating(std::uint16_t _target, std::uint16_t _source, TypeId _from, TypeId _to) noexcept
  {
    const TypeKind from = BasicKind(_from);
    const TypeKind to = BasicKind(_to);
    if (IsFloatingValue(_from) && IsFloatingValue(_to))
    {
      if (IsSingle(_from) == IsSingle(_to))
      {
        if (_target != _source)
        {
          EmitF(Opcode::Mov, _target, _source, 0);
        }
        return;
      }
      EmitF(IsSingle(_from) ? Opcode::F32To64 : Opcode::F64To32, _target, _source, 0);
      return;
    }
    if (IsFloatingValue(_to))
    {
      const bool single = IsSingle(_to);
      Opcode opcode = single ? Opcode::I32SToF32 : Opcode::I32SToF64;
      if (Is64(_from))
      {
        opcode = IsSigned(_from) ? (single ? Opcode::I64SToF32 : Opcode::I64SToF64) : (single ? Opcode::I64UToF32 : Opcode::I64UToF64);
      }
      else if (from == TypeKind::UnsignedInt)
      {
        opcode = single ? Opcode::I32UToF32 : Opcode::I32UToF64;
      }
      EmitF(opcode, _target, _source, 0);
      return;
    }
    const bool single = IsSingle(_from);
    switch (to)
    {
    case TypeKind::Long:
    case TypeKind::LongLong:
      EmitF(single ? Opcode::F32ToI64S : Opcode::F64ToI64S, _target, _source, 0);
      return;
    case TypeKind::UnsignedLong:
    case TypeKind::UnsignedLongLong:
      EmitF(single ? Opcode::F32ToI64U : Opcode::F64ToI64U, _target, _source, 0);
      return;
    case TypeKind::UnsignedInt:
      EmitF(single ? Opcode::F32ToI32U : Opcode::F64ToI32U, _target, _source, 0);
      return;
    default:
      break;
    }
    EmitF(single ? Opcode::F32ToI32S : Opcode::F64ToI32S, _target, _source, 0);
    if (to != TypeKind::Int)
    {
      Convert(_target, _target, m_types.Basic(TypeKind::Int), _to); // a char or a short is narrowed again
    }
  }

  // ---- Operators ----

  void Arithmetic(Operator _op, std::uint16_t _target, std::uint16_t _left, std::uint16_t _right, TypeId _type) noexcept
  {
    if (IsFloatingValue(_type))
    {
      FloatingArithmetic(_op, _target, _left, _right, IsSingle(_type));
      return;
    }
    const bool is64 = Is64(_type);
    const bool isSigned = IsSigned(_type);
    const auto pick = [&](Opcode _op32, Opcode _op64) noexcept { return is64 ? _op64 : _op32; };
    std::uint16_t left = _left;
    std::uint16_t right = _right;
    Opcode opcode = Opcode::Add32;
    switch (_op)
    {
    case Operator::Add:
      opcode = pick(Opcode::Add32, Opcode::Add64);
      break;
    case Operator::Subtract:
      opcode = pick(Opcode::Sub32, Opcode::Sub64);
      break;
    case Operator::Multiply:
      opcode = pick(Opcode::Mul32, Opcode::Mul64);
      break;
    case Operator::Divide:
      opcode = isSigned ? pick(Opcode::DivS32, Opcode::DivS64) : pick(Opcode::DivU32, Opcode::DivU64);
      break;
    case Operator::Remainder:
      opcode = isSigned ? pick(Opcode::RemS32, Opcode::RemS64) : pick(Opcode::RemU32, Opcode::RemU64);
      break;
    case Operator::ShiftLeft:
      opcode = pick(Opcode::Shl32, Opcode::Shl64);
      break;
    case Operator::ShiftRight:
      opcode = isSigned ? pick(Opcode::ShrS32, Opcode::ShrS64) : pick(Opcode::ShrU32, Opcode::ShrU64);
      break;
    case Operator::BitAnd:
      opcode = pick(Opcode::And32, Opcode::And64);
      break;
    case Operator::BitOr:
      opcode = pick(Opcode::Or32, Opcode::Or64);
      break;
    case Operator::BitXor:
      opcode = pick(Opcode::Xor32, Opcode::Xor64);
      break;
    case Operator::Equal:
      opcode = pick(Opcode::Eq32, Opcode::Eq64);
      break;
    case Operator::NotEqual:
      opcode = pick(Opcode::Ne32, Opcode::Ne64);
      break;
    case Operator::Less:
      opcode = isSigned ? pick(Opcode::LtS32, Opcode::LtS64) : pick(Opcode::LtU32, Opcode::LtU64);
      break;
    case Operator::LessEqual:
      opcode = isSigned ? pick(Opcode::LeS32, Opcode::LeS64) : pick(Opcode::LeU32, Opcode::LeU64);
      break;
    case Operator::Greater:
      opcode = isSigned ? pick(Opcode::LtS32, Opcode::LtS64) : pick(Opcode::LtU32, Opcode::LtU64);
      std::swap(left, right);
      break;
    case Operator::GreaterEqual:
      opcode = isSigned ? pick(Opcode::LeS32, Opcode::LeS64) : pick(Opcode::LeU32, Opcode::LeU64);
      std::swap(left, right);
      break;
    case Operator::None:
      break;
    }
    EmitF(opcode, _target, left, right);
  }

  void FloatingArithmetic(Operator _op, std::uint16_t _target, std::uint16_t _left, std::uint16_t _right, bool _single) noexcept
  {
    const auto pick = [&](Opcode _op32, Opcode _op64) noexcept { return _single ? _op32 : _op64; };
    std::uint16_t left = _left;
    std::uint16_t right = _right;
    Opcode opcode = Opcode::FAdd64;
    switch (_op)
    {
    case Operator::Add:
      opcode = pick(Opcode::FAdd32, Opcode::FAdd64);
      break;
    case Operator::Subtract:
      opcode = pick(Opcode::FSub32, Opcode::FSub64);
      break;
    case Operator::Multiply:
      opcode = pick(Opcode::FMul32, Opcode::FMul64);
      break;
    case Operator::Divide:
      opcode = pick(Opcode::FDiv32, Opcode::FDiv64);
      break;
    case Operator::Equal:
      opcode = pick(Opcode::FEq32, Opcode::FEq64);
      break;
    case Operator::NotEqual:
      opcode = pick(Opcode::FNe32, Opcode::FNe64);
      break;
    case Operator::Less:
      opcode = pick(Opcode::FLt32, Opcode::FLt64);
      break;
    case Operator::LessEqual:
      opcode = pick(Opcode::FLe32, Opcode::FLe64);
      break;
    case Operator::Greater:
      opcode = pick(Opcode::FLt32, Opcode::FLt64);
      std::swap(left, right);
      break;
    case Operator::GreaterEqual:
      opcode = pick(Opcode::FLe32, Opcode::FLe64);
      std::swap(left, right);
      break;
    default:
      // The parser gives a floating type to no other operator.
      Fault(CompileFault::NotSupportedYet, m_place);
      return;
    }
    EmitF(opcode, _target, left, right);
  }

  /// `_pointer` moved by `_index` elements of `_element`, into `_target`.
  void MovePointer(std::uint16_t _target, std::uint16_t _pointer, std::uint16_t _index, const ElementSize& _element) noexcept
  {
    if (_element.isVariable)
    {
      const std::uint16_t scaled = AllocateSlot();
      EmitF(Opcode::Mul64, scaled, _index, _element.slot);
      EmitF(Opcode::Add64, _target, _pointer, scaled);
      return;
    }
    const std::uint64_t elementBytes = _element.bytes;
    if (elementBytes == 1)
    {
      EmitF(Opcode::Add64, _target, _pointer, _index);
      return;
    }
    const std::uint16_t scaled = AllocateSlot();
    const std::uint16_t size = AllocateSlot();
    if (std::has_single_bit(elementBytes))
    {
      EmitK(Opcode::Const32, size, static_cast<std::uint32_t>(std::countr_zero(elementBytes)));
      EmitF(Opcode::Shl64, scaled, _index, size);
    }
    else
    {
      EmitConstant(size, elementBytes, true);
      EmitF(Opcode::Mul64, scaled, _index, size);
    }
    EmitF(Opcode::Add64, _target, _pointer, scaled);
  }

  // ---- Expressions ----

  const Expr& ExprOf(ExprId _expr) const noexcept
  {
    return m_program.expressions[_expr];
  }

  Home HomeOf(DeclId _decl) noexcept
  {
    const DeclId definition = m_layout.definitions[_decl];
    const Decl& decl = m_program.declarations[definition];
    if (decl.hasStaticStorage)
    {
      return Home{Home::Kind::Static, 0, m_layout.objectAddresses[definition]};
    }
    const auto found = m_homes.find(_decl);
    if (found == m_homes.end())
    {
      Fault(CompileFault::UndeclaredName, m_place); // a local of another function: the parser never gives one
      return Home{};
    }
    return found->second;
  }

  /// The slot that holds a local, when the expression is one read straight out of its slot, else NO_SLOT.
  std::uint32_t SlotOfRead(ExprId _expr) noexcept
  {
    const Expr& expr = ExprOf(_expr);
    if (expr.kind != ExprKind::Load || ExprOf(expr.first).kind != ExprKind::Object)
    {
      return NO_SLOT;
    }
    const Home home = HomeOf(ExprOf(expr.first).decl);
    return home.kind == Home::Kind::Slot ? home.slot : NO_SLOT;
  }

  /// The slot of a local the lvalue names, if it lives in one, else NO_SLOT.
  std::uint32_t SlotOfLvalue(ExprId _expr) noexcept
  {
    const Expr& expr = ExprOf(_expr);
    if (expr.kind != ExprKind::Object)
    {
      return NO_SLOT;
    }
    const Home home = HomeOf(expr.decl);
    return home.kind == Home::Kind::Slot ? home.slot : NO_SLOT;
  }

  /// The value of an expression in some slot: the local's own, if it is one read from its slot.
  std::uint16_t Operand(ExprId _expr, std::uint32_t _depth) noexcept
  {
    const std::uint32_t slot = SlotOfRead(_expr);
    if (slot != NO_SLOT)
    {
      return static_cast<std::uint16_t>(slot);
    }
    const std::uint16_t temporary = AllocateSlot();
    Value(_expr, temporary, _depth + 1);
    return temporary;
  }

  /// A scalar as `jz` and `jnz` test it, which is whether its slot is zero. A floating number is compared with zero
  /// first, so that minus zero is false and what is not a number is true.
  std::uint16_t Condition(ExprId _expr, std::uint32_t _depth) noexcept
  {
    const TypeId type = ExprOf(_expr).type;
    const std::uint16_t value = Operand(_expr, _depth);
    if (!IsFloatingValue(type))
    {
      return value;
    }
    const std::uint16_t zero = AllocateSlot();
    const std::uint16_t test = AllocateSlot();
    EmitK(Opcode::Const32, zero, 0);
    EmitF(IsSingle(type) ? Opcode::FNe32 : Opcode::FNe64, test, value, zero);
    return test;
  }

  /// Where an lvalue, or a value of struct type, is.
  Location LocationOf(ExprId _expr, std::uint32_t _depth) noexcept
  {
    const Expr& expr = ExprOf(_expr);
    if (_depth > GENERATOR_DEPTH_MAX)
    {
      Fault(CompileFault::NestedTooDeeply, expr.place);
      return Location{};
    }
    switch (expr.kind)
    {
    case ExprKind::Object:
    {
      const Home home = HomeOf(expr.decl);
      switch (home.kind)
      {
      case Home::Kind::Frame:
        return Location{STACK_SLOT, home.offset};
      case Home::Kind::AddressSlot:
        return Location{home.slot, 0};
      case Home::Kind::Static:
      {
        const std::uint16_t slot = AllocateSlot();
        EmitConstant(slot, home.offset, true);
        return Location{slot, 0};
      }
      case Home::Kind::Slot:
        break;
      }
      Fault(CompileFault::NotAnLvalue, expr.place); // a local in a slot has no address: the parser marks those it takes
      return Location{};
    }
    case ExprKind::String:
    {
      const std::uint16_t slot = AllocateSlot();
      EmitConstant(slot, m_layout.stringAddresses[expr.value], true);
      return Location{slot, 0};
    }
    case ExprKind::CompoundLiteral:
    {
      // Initialized where it is evaluated, every time; the parser keeps it in the frame.
      const DeclId decl = expr.decl;
      Declaration(decl, _depth + 1);
      return Location{STACK_SLOT, HomeOf(decl).offset};
    }
    case ExprKind::Dereference:
      return Location{Operand(expr.first, _depth), 0};
    case ExprKind::Member:
    {
      Location location = ExprOf(expr.first).isLvalue ? LocationOf(expr.first, _depth + 1) : Location{Operand(expr.first, _depth), 0};
      location.offset += expr.value;
      location.bitOffset = expr.bitOffset;
      location.bitWidth = expr.bitWidth;
      return location;
    }
    default:
      // A value of struct type: its address.
      return Location{Operand(_expr, _depth), 0};
    }
  }

  void Move(std::uint32_t _target, std::uint16_t _source) noexcept
  {
    if (_target != NO_SLOT && _target != _source)
    {
      EmitF(Opcode::Mov, static_cast<std::uint16_t>(_target), _source, 0);
    }
  }

  /// Evaluates an expression into `_target`, or for what it does when `_target` is NO_SLOT.
  void Value(ExprId _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const Expr& expr = ExprOf(_expr);
    if (_depth > GENERATOR_DEPTH_MAX)
    {
      Fault(CompileFault::NestedTooDeeply, expr.place);
      return;
    }
    const Place outer = m_place;
    m_place = expr.place;
    const std::uint32_t mark = m_nextSlot;
    switch (expr.kind)
    {
    case ExprKind::Assign:
      Assign(expr, _target, _depth);
      break;
    case ExprKind::CompoundAssign:
      CompoundAssign(expr, _target, _depth);
      break;
    case ExprKind::PreIncrement:
    case ExprKind::PreDecrement:
    case ExprKind::PostIncrement:
    case ExprKind::PostDecrement:
      Step(expr, _target, _depth);
      break;
    case ExprKind::Call:
      Call(expr, _target, _depth);
      break;
    case ExprKind::VaArg:
      VaArg(expr, _target, _depth); // moves the list on whether or not its value is wanted
      break;
    case ExprKind::Comma:
      Value(expr.first, NO_SLOT, _depth + 1);
      m_nextSlot = mark;
      Value(expr.second, _target, _depth + 1);
      break;
    case ExprKind::Conditional:
      Conditional(expr, _target, _depth);
      break;
    case ExprKind::LogicalAnd:
    case ExprKind::LogicalOr:
      Logical(expr, _target, _depth);
      break;
    case ExprKind::Convert:
      if (m_types.IsVoid(expr.type) || _target == NO_SLOT)
      {
        Value(expr.first, NO_SLOT, _depth + 1);
      }
      else
      {
        const std::uint16_t source = Operand(expr.first, _depth);
        Convert(static_cast<std::uint16_t>(_target), source, ExprOf(expr.first).type, expr.type);
      }
      break;
    default:
    {
      // Everything else only gives a value: what it does is evaluating its operands.
      const std::uint16_t target = _target == NO_SLOT ? AllocateSlot() : static_cast<std::uint16_t>(_target);
      Plain(_expr, expr, target, _depth);
      break;
    }
    }
    m_nextSlot = mark;
    m_place = outer;
  }

  void Plain(ExprId _id, const Expr& _expr, std::uint16_t _target, std::uint32_t _depth) noexcept
  {
    switch (_expr.kind)
    {
    case ExprKind::Integer:
    case ExprKind::Floating:
      EmitConstant(_target, _expr.value, Is64(_expr.type));
      return;
    case ExprKind::Load:
    {
      if (m_types.IsRecord(_expr.type))
      {
        Materialize(LocationOf(_expr.first, _depth + 1), _target);
        return;
      }
      const std::uint32_t slot = SlotOfLvalue(_expr.first);
      if (slot != NO_SLOT)
      {
        Move(_target, static_cast<std::uint16_t>(slot));
        return;
      }
      Load(_target, LocationOf(_expr.first, _depth + 1), _expr.type);
      return;
    }
    case ExprKind::ArrayToPointer:
    case ExprKind::AddressOf:
      Materialize(LocationOf(_expr.first, _depth + 1), _target);
      return;
    case ExprKind::Object:
    case ExprKind::String:
    case ExprKind::CompoundLiteral:
    case ExprKind::Dereference:
    case ExprKind::Member:
      // An lvalue asked for as a value is only ever one of struct type, whose value is its address.
      Materialize(LocationOf(_id, _depth + 1), _target);
      return;
    case ExprKind::FunctionAddress:
    {
      const std::uint32_t number = m_layout.functionNumbers[m_layout.definitions[_expr.decl]];
      if (number == 0)
      {
        Fault(CompileFault::BadBuiltIn, _expr.place);
      }
      EmitK(Opcode::Const32, _target, number);
      return;
    }
    case ExprKind::VaArg:
      VaArg(_expr, _target, _depth);
      return;
    case ExprKind::VariableSize:
      VariableBytes(_expr.operationType, _target);
      return;
    case ExprKind::ImportHandle:
    {
      const std::string_view name = m_types.RecordOf(m_types.Unqualified(_expr.operationType)).tag;
      for (const ListedInterface& listed : m_layout.interfaces)
      {
        if (listed.role == PCode::InterfaceRole::Imported && listed.shape.name == name)
        {
          EmitK(Opcode::Const32, _target, listed.handleNumber);
          return;
        }
      }
      Fault(CompileFault::NotImported, _expr.place);
      return;
    }
    case ExprKind::Negate:
    {
      const std::uint16_t value = Operand(_expr.first, _depth);
      if (IsFloatingValue(_expr.type))
      {
        // The sign bit flipped, and nothing else (Design/Compiler.md, "Instructions").
        const std::uint16_t sign = AllocateSlot();
        const bool single = IsSingle(_expr.type);
        EmitConstant(sign, single ? 0x80000000ull : 0x8000000000000000ull, !single);
        EmitF(single ? Opcode::Xor32 : Opcode::Xor64, _target, value, sign);
        return;
      }
      const std::uint16_t zero = AllocateSlot();
      EmitK(Opcode::Const32, zero, 0);
      EmitF(Is64(_expr.type) ? Opcode::Sub64 : Opcode::Sub32, _target, zero, value);
      NormalizeBits(_target, _expr.type);
      return;
    }
    case ExprKind::BitNot:
    {
      const std::uint16_t value = Operand(_expr.first, _depth);
      const std::uint16_t ones = AllocateSlot();
      const bool is64 = Is64(_expr.type);
      if (is64)
      {
        EmitK(Opcode::Const64, ones, 0xFFFFFFFFu);
      }
      else
      {
        EmitK(Opcode::Const32, ones, 0xFFFFFFFFu);
      }
      EmitF(is64 ? Opcode::Xor64 : Opcode::Xor32, _target, value, ones);
      NormalizeBits(_target, _expr.type);
      return;
    }
    case ExprKind::LogicalNot:
    {
      const TypeId operandType = ExprOf(_expr.first).type;
      const std::uint16_t value = Operand(_expr.first, _depth);
      const std::uint16_t zero = AllocateSlot();
      EmitK(Opcode::Const32, zero, 0);
      if (IsFloatingValue(operandType))
      {
        EmitF(IsSingle(operandType) ? Opcode::FEq32 : Opcode::FEq64, _target, value, zero);
        return;
      }
      EmitF(Is64(operandType) ? Opcode::Eq64 : Opcode::Eq32, _target, value, zero);
      return;
    }
    case ExprKind::Binary:
    {
      const std::uint16_t left = Operand(_expr.first, _depth);
      const std::uint16_t right = Operand(_expr.second, _depth);
      Arithmetic(_expr.op, _target, left, right, ExprOf(_expr.first).type);
      NormalizeBits(_target, _expr.type);
      return;
    }
    case ExprKind::PointerAdd:
    {
      const std::uint16_t pointer = Operand(_expr.first, _depth);
      const std::uint16_t index = Operand(_expr.second, _depth);
      MovePointer(_target, pointer, index, PointeeSize(ExprOf(_expr.first).type));
      return;
    }
    case ExprKind::PointerDifference:
    {
      const std::uint16_t left = Operand(_expr.first, _depth);
      const std::uint16_t right = Operand(_expr.second, _depth);
      const ElementSize element = PointeeSize(ExprOf(_expr.first).type);
      if (!element.isVariable && element.bytes == 1)
      {
        EmitF(Opcode::Sub64, _target, left, right);
        return;
      }
      const std::uint16_t bytes = AllocateSlot();
      EmitF(Opcode::Sub64, bytes, left, right);
      if (element.isVariable)
      {
        EmitF(Opcode::DivS64, _target, bytes, element.slot);
        return;
      }
      const std::uint16_t size = AllocateSlot();
      EmitConstant(size, element.bytes, true);
      EmitF(Opcode::DivS64, _target, bytes, size);
      return;
    }
    default:
      Fault(CompileFault::NotSupportedYet, _expr.place);
      return;
    }
  }

  void Assign(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const TypeId type = ExprOf(_expr.first).type;
    if (m_types.IsRecord(type))
    {
      const Location target = LocationOf(_expr.first, _depth + 1);
      const std::uint16_t address = AllocateSlot();
      Materialize(target, address);
      const std::uint16_t source = Operand(_expr.second, _depth);
      CopyBytes(Location{address, 0}, source, m_types.SizeOf(type));
      Move(_target, address);
      return;
    }
    const std::uint32_t slot = SlotOfLvalue(_expr.first);
    if (slot != NO_SLOT)
    {
      Value(_expr.second, slot, _depth + 1);
      Move(_target, static_cast<std::uint16_t>(slot));
      return;
    }
    const Location target = LocationOf(_expr.first, _depth + 1);
    const std::uint16_t value = Operand(_expr.second, _depth);
    Store(value, target, type);
    if (target.bitWidth != 0 && _target != NO_SLOT)
    {
      // The value of an assignment is what the object holds after it: for a bit-field, what its width kept.
      const std::uint16_t stored = AllocateSlot();
      Load(stored, target, type);
      Move(_target, stored);
      return;
    }
    Move(_target, value);
  }

  void CompoundAssign(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const TypeId type = ExprOf(_expr.first).type;
    const TypeId operationType = _expr.operationType;
    const std::uint32_t slot = SlotOfLvalue(_expr.first);
    Location target;
    std::uint16_t old = 0;
    if (slot != NO_SLOT)
    {
      old = static_cast<std::uint16_t>(slot);
    }
    else
    {
      target = LocationOf(_expr.first, _depth + 1);
      old = AllocateSlot();
      Load(old, target, type);
    }
    const std::uint16_t work = AllocateSlot();
    const std::uint16_t right = Operand(_expr.second, _depth);
    if (m_types.IsPointer(operationType))
    {
      std::uint16_t index = right;
      if (_expr.op == Operator::Subtract)
      {
        index = AllocateSlot();
        const std::uint16_t zero = AllocateSlot();
        EmitK(Opcode::Const32, zero, 0);
        EmitF(Opcode::Sub64, index, zero, right);
      }
      MovePointer(work, old, index, PointeeSize(operationType));
    }
    else
    {
      Convert(work, old, type, operationType);
      Arithmetic(_expr.op, work, work, right, operationType);
      NormalizeBits(work, operationType);
    }
    const std::uint16_t result = slot != NO_SLOT ? static_cast<std::uint16_t>(slot) : AllocateSlot();
    Convert(result, work, operationType, type);
    if (slot == NO_SLOT)
    {
      Store(result, target, type);
      if (target.bitWidth != 0)
      {
        Load(result, target, type);
      }
    }
    Move(_target, result);
  }

  /// `++` and `--`, before and after.
  void Step(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const TypeId type = ExprOf(_expr.first).type;
    const bool isIncrement = _expr.kind == ExprKind::PreIncrement || _expr.kind == ExprKind::PostIncrement;
    const bool isPost = _expr.kind == ExprKind::PostIncrement || _expr.kind == ExprKind::PostDecrement;
    const std::uint32_t slot = SlotOfLvalue(_expr.first);
    Location target;
    std::uint16_t value = 0;
    if (slot != NO_SLOT)
    {
      value = static_cast<std::uint16_t>(slot);
    }
    else
    {
      target = LocationOf(_expr.first, _depth + 1);
      value = AllocateSlot();
      Load(value, target, type);
    }
    if (isPost)
    {
      Move(_target, value);
    }
    if (m_types.IsPointer(type))
    {
      const ElementSize element = PointeeSize(type);
      if (element.isVariable)
      {
        EmitF(isIncrement ? Opcode::Add64 : Opcode::Sub64, value, value, element.slot);
      }
      else
      {
        if (element.bytes > 0x7FFFFFFFull)
        {
          Fault(CompileFault::OutOfRange, _expr.place);
        }
        const std::int64_t delta = isIncrement ? static_cast<std::int64_t>(element.bytes) : -static_cast<std::int64_t>(element.bytes);
        EmitK(Opcode::AddI64, value, static_cast<std::uint32_t>(delta));
      }
    }
    else if (BasicKind(type) == TypeKind::Bool)
    {
      // C computes `b + 1` or `b - 1` and converts back to bool: an increment gives 1, a decrement flips 0 and 1.
      if (isIncrement)
      {
        EmitK(Opcode::Const32, value, 1);
      }
      else
      {
        const std::uint16_t one = AllocateSlot();
        EmitK(Opcode::Const32, one, 1);
        EmitF(Opcode::Xor32, value, value, one);
      }
    }
    else if (IsFloatingValue(type))
    {
      // One added or taken away as a floating number of the type: 1.0f is 0x3F800000, 1.0 is 0x3FF0000000000000.
      const bool single = IsSingle(type);
      const std::uint16_t one = AllocateSlot();
      EmitConstant(one, single ? 0x3F800000ull : 0x3FF0000000000000ull, !single);
      FloatingArithmetic(isIncrement ? Operator::Add : Operator::Subtract, value, value, one, single);
    }
    else
    {
      EmitK(Is64(type) ? Opcode::AddI64 : Opcode::AddI32, value, isIncrement ? 1u : 0xFFFFFFFFu);
      if (m_types.IsBitInt(type))
      {
        NormalizeBits(value, type);
      }
      else if (!Is64(type))
      {
        Convert(value, value, m_types.Basic(TypeKind::Int), type); // a char or a short is narrowed again
      }
    }
    if (slot == NO_SLOT)
    {
      Store(value, target, type);
      if (target.bitWidth != 0 && !isPost)
      {
        Load(value, target, type);
      }
    }
    if (!isPost)
    {
      Move(_target, value);
    }
  }

  void Conditional(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const std::uint32_t otherwise = NewLabel();
    const std::uint32_t done = NewLabel();
    const std::uint16_t condition = Condition(_expr.first, _depth);
    Jump(Opcode::Jz, condition, otherwise);
    const bool hasValue = _target != NO_SLOT && !m_types.IsVoid(_expr.type);
    const std::uint32_t result = hasValue ? AllocateSlot() : NO_SLOT;
    const std::uint32_t mark = m_nextSlot;
    Value(_expr.second, result, _depth + 1);
    m_nextSlot = mark;
    Jump(Opcode::Jmp, 0, done);
    Bind(otherwise);
    Value(_expr.third, result, _depth + 1);
    m_nextSlot = mark;
    Bind(done);
    if (hasValue)
    {
      Move(_target, static_cast<std::uint16_t>(result));
    }
  }

  void Logical(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const bool isAnd = _expr.kind == ExprKind::LogicalAnd;
    const std::uint32_t decided = NewLabel();
    const std::uint32_t done = NewLabel();
    const Opcode test = isAnd ? Opcode::Jz : Opcode::Jnz;
    const std::uint32_t mark = m_nextSlot;
    Jump(test, Condition(_expr.first, _depth), decided);
    m_nextSlot = mark;
    Jump(test, Condition(_expr.second, _depth), decided);
    m_nextSlot = mark;
    const std::uint16_t result = _target == NO_SLOT ? AllocateSlot() : static_cast<std::uint16_t>(_target);
    EmitK(Opcode::Const32, result, isAnd ? 1u : 0u);
    Jump(Opcode::Jmp, 0, done);
    Bind(decided);
    EmitK(Opcode::Const32, result, isAnd ? 0u : 1u);
    Bind(done);
  }

  // ---- Calls ----

  void Call(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const Expr& callee = ExprOf(_expr.first);
    if (callee.kind == ExprKind::FunctionAddress)
    {
      const DeclId definition = m_layout.definitions[callee.decl];
      if (m_program.declarations[definition].isBuiltIn)
      {
        BuiltIn(_expr, m_program.declarations[definition].name, _target, _depth);
        return;
      }
      if (m_layout.operationPlaces[callee.decl].interfaceIndex != NO_NODE)
      {
        InterfaceCall(_expr, m_layout.operationPlaces[callee.decl], _target, _depth);
        return;
      }
    }
    const TypeId functionType = m_types.Get(m_types.Unqualified(callee.type)).target;
    const TypeId returns = m_types.Unqualified(m_types.Get(functionType).target);
    const bool returnsRecord = m_types.IsRecord(returns);
    const bool returnsValue = !returnsRecord && !m_types.IsVoid(returns);
    const bool isDirect = callee.kind == ExprKind::FunctionAddress;

    // The run of slots: the function's number for a call through a pointer, the stack's address, where a struct
    // result goes, the arguments, and for a function that takes a varying number of them, the address of a block on
    // this function's stack that holds the further ones, 8 bytes each (Design/Compiler.md, "Calls").
    const Signature& signature = m_types.SignatureOf(functionType);
    const auto namedCount = static_cast<std::uint32_t>(signature.parameters.size());
    const std::uint32_t parameterCount = 1 + (returnsRecord ? 1 : 0) + namedCount + (signature.isVariadic ? 1 : 0);
    const std::uint16_t base = AllocateSlots(parameterCount + (isDirect ? 0 : 1));
    if (!isDirect)
    {
      Value(_expr.first, base, _depth + 1);
    }
    const auto run = static_cast<std::uint16_t>(isDirect ? base : base + 1);
    EmitF(Opcode::Mov, run, STACK_SLOT, 0);
    std::uint16_t next = static_cast<std::uint16_t>(run + 1);
    std::uint16_t result = 0;
    if (returnsRecord)
    {
      result = next++;
      Materialize(Location{STACK_SLOT, AllocateTemporary(m_types.SizeOf(returns))}, result);
    }
    for (std::uint32_t index = 0; index < namedCount; ++index)
    {
      const ExprId argument = m_program.arguments[_expr.argumentFirst + index];
      const TypeId type = ExprOf(argument).type;
      const auto slot = static_cast<std::uint16_t>(next + index);
      if (m_types.IsRecord(type))
      {
        // A struct passed by value is copied by the caller, and the copy's address is the argument.
        const std::uint32_t mark = m_nextSlot;
        const std::uint16_t source = Operand(argument, _depth);
        const Location copy{STACK_SLOT, AllocateTemporary(m_types.SizeOf(type))};
        CopyBytes(copy, source, m_types.SizeOf(type));
        Materialize(copy, slot);
        m_nextSlot = mark;
      }
      else
      {
        Value(argument, slot, _depth + 1);
      }
    }
    if (signature.isVariadic)
    {
      FurtherArguments(_expr, namedCount, static_cast<std::uint16_t>(next + namedCount), _depth);
    }
    std::uint16_t valueSlot = 0;
    if (returnsValue)
    {
      valueSlot = _target == NO_SLOT ? AllocateSlot() : static_cast<std::uint16_t>(_target);
    }
    if (isDirect)
    {
      const std::uint32_t number = m_layout.functionNumbers[m_layout.definitions[callee.decl]];
      if (number == 0)
      {
        Fault(CompileFault::UndefinedName, callee.place);
      }
      EmitF(Opcode::Call, static_cast<std::uint16_t>(number), run, valueSlot);
      m_output.callees.push_back(number);
    }
    else if (returnsValue)
    {
      EmitF(Opcode::CallP, base, static_cast<std::uint16_t>(parameterCount), valueSlot);
    }
    else
    {
      EmitF(Opcode::CallPV, base, static_cast<std::uint16_t>(parameterCount), 0);
    }
    if (returnsRecord)
    {
      Move(_target, result);
    }
  }

  /// The block of a call's further arguments, 8 bytes each, and its address in `_slot`. A struct or a union is copied,
  /// and the copy's address is what the block holds.
  void FurtherArguments(const Expr& _expr, std::uint32_t _namedCount, std::uint16_t _slot, std::uint32_t _depth) noexcept
  {
    const std::uint32_t furtherCount = _expr.argumentCount - _namedCount;
    const std::uint64_t block = AllocateTemporary(std::uint64_t{8} * furtherCount);
    const TypeId word = m_types.Basic(TypeKind::UnsignedLong);
    for (std::uint32_t index = 0; index < furtherCount; ++index)
    {
      const std::uint32_t mark = m_nextSlot;
      const ExprId argument = m_program.arguments[_expr.argumentFirst + _namedCount + index];
      const TypeId type = ExprOf(argument).type;
      const std::uint16_t value = AllocateSlot();
      if (m_types.IsRecord(type))
      {
        const std::uint16_t source = Operand(argument, _depth);
        const Location copy{STACK_SLOT, AllocateTemporary(m_types.SizeOf(type))};
        CopyBytes(copy, source, m_types.SizeOf(type));
        Materialize(copy, value);
      }
      else
      {
        Value(argument, value, _depth + 1);
      }
      Store(value, Location{STACK_SLOT, block + std::uint64_t{8} * index}, word);
      m_nextSlot = mark;
    }
    Materialize(Location{STACK_SLOT, block}, _slot);
  }

  /// `va_arg`: the value where the list points, then the list moved on by 8.
  void VaArg(const Expr& _expr, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const TypeId listType = m_types.Unqualified(ExprOf(_expr.first).type);
    const std::uint32_t slot = SlotOfLvalue(_expr.first);
    Location list;
    std::uint16_t pointer = 0;
    if (slot != NO_SLOT)
    {
      pointer = static_cast<std::uint16_t>(slot);
    }
    else
    {
      list = LocationOf(_expr.first, _depth + 1);
      pointer = AllocateSlot();
      Load(pointer, list, listType);
    }
    const std::uint16_t result = _target == NO_SLOT ? AllocateSlot() : static_cast<std::uint16_t>(_target);
    // A struct's value is its address, which is what the block holds for one.
    Load(result, Location{pointer, 0}, m_types.IsRecord(_expr.type) ? listType : _expr.type);
    EmitK(Opcode::AddI64, pointer, 8);
    if (slot == NO_SLOT)
    {
      Store(pointer, list, listType);
    }
  }

  [[nodiscard]] static Opcode OpcodeOfAttempt(PCode::CallAttempt _attempt) noexcept
  {
    switch (_attempt)
    {
    case PCode::CallAttempt::First:
      break;
    case PCode::CallAttempt::Retry:
      return Opcode::RetryI;
    case PCode::CallAttempt::LookUp:
      return Opcode::LookUpI;
    }
    return Opcode::CallI;
  }

  /// A call of an operation of an import: `calli` in place, or `retryi` or `lookupi`, which read the same slots
  /// (Design/Compiler.md, "Interfaces").
  void InterfaceCall(const Expr& _expr, OperationPlace _place, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const OperationShape& shape = m_layout.interfaces[_place.interfaceIndex].shape.operations[_place.operationIndex];
    // The arguments are evaluated in their C order, then placed in the order the interface reads them.
    std::vector<std::uint16_t> arguments;
    arguments.reserve(_expr.argumentCount);
    for (std::uint32_t index = 0; index < _expr.argumentCount; ++index)
    {
      arguments.push_back(Operand(m_program.arguments[_expr.argumentFirst + index], _depth));
    }
    const std::uint16_t answer = AllocateSlots(1 + static_cast<std::uint32_t>(shape.slotParameters.size()));
    for (std::size_t index = 0; index < shape.slotParameters.size(); ++index)
    {
      EmitF(Opcode::Mov, static_cast<std::uint16_t>(answer + 1 + index), arguments[shape.slotParameters[index]], 0);
    }
    EmitK(OpcodeOfAttempt(_expr.attempt), answer, (_place.interfaceIndex << 16u) | _place.operationIndex);
    // The outcome and its detail are the 8 bytes of the NcResult the call gives.
    const Location result{STACK_SLOT, AllocateTemporary(8)};
    Store(answer, result, m_types.Basic(TypeKind::UnsignedLong));
    if (_target != NO_SLOT)
    {
      Materialize(result, static_cast<std::uint16_t>(_target));
    }
  }

  void BuiltIn(const Expr& _expr, std::string_view _name, std::uint32_t _target, std::uint32_t _depth) noexcept
  {
    const auto argument = [&](std::uint32_t _index) noexcept { return m_program.arguments[_expr.argumentFirst + _index]; };
    if (_name == "__nc_end" || _name == "__nc_stop")
    {
      std::uint64_t status = 0;
      const bool isEnd = _name == "__nc_end";
      if (EvaluateInteger(m_program, argument(0), status) == ConstantStatus::Constant)
      {
        if (!isEnd)
        {
          EmitK(Opcode::Stop, 0, static_cast<std::uint32_t>(status));
          return;
        }
        // `end` reports the low 32 bits of a slot (ADR-014), and a status is reported modulo 256 (ADR-012).
        const std::uint16_t constant = AllocateSlot();
        EmitK(Opcode::Const32, constant, static_cast<std::uint32_t>(status) & (END_STATUS_COUNT - 1));
        EmitF(Opcode::End, constant, 0, 0);
        return;
      }
      if (!isEnd)
      {
        Fault(CompileFault::BadBuiltIn, ExprOf(argument(0)).place);
        return;
      }
      // A status that is not a constant is reported modulo 256, as ADR-012 has it.
      const std::uint16_t value = Operand(argument(0), _depth);
      const std::uint16_t mask = AllocateSlot();
      const std::uint16_t reduced = AllocateSlot();
      EmitK(Opcode::Const32, mask, END_STATUS_COUNT - 1);
      EmitF(Opcode::And32, reduced, value, mask);
      EmitF(Opcode::End, reduced, 0, 0);
      return;
    }
    if (_name == "__nc_va_start")
    {
      // The address of the further arguments, which only a function that takes them has.
      if (m_varargsSlot == 0)
      {
        Fault(CompileFault::BadBuiltIn, _expr.place);
        return;
      }
      Move(_target, m_varargsSlot);
      return;
    }
    if (_name == "__nc_heap_begin" || _name == "__nc_heap_end")
    {
      // Two addresses the compiler knows (ADR-017).
      if (_target != NO_SLOT)
      {
        EmitConstant(static_cast<std::uint16_t>(_target), _name == "__nc_heap_begin" ? m_layout.heapBegin : m_layout.heapEnd, true);
      }
      return;
    }
    if (_name == "__nc_sqrt" || _name == "__nc_sqrtf")
    {
      // `fsqrt64` and `fsqrt32`, for a declaration of the type NcLibc.h gives each: one argument and a result of the type.
      const TypeKind kind = _name == "__nc_sqrt" ? TypeKind::Double : TypeKind::Float;
      if (_expr.argumentCount != 1 || BasicKind(_expr.type) != kind || BasicKind(ExprOf(argument(0)).type) != kind)
      {
        Fault(CompileFault::BadBuiltIn, _expr.place);
        return;
      }
      const std::uint16_t value = Operand(argument(0), _depth);
      const std::uint16_t result = _target == NO_SLOT ? AllocateSlot() : static_cast<std::uint16_t>(_target);
      EmitF(kind == TypeKind::Double ? Opcode::FSqrt64 : Opcode::FSqrt32, result, value, 0);
      return;
    }
    // The block routines: their three arguments side by side.
    const std::uint16_t run = AllocateSlots(3);
    for (std::uint32_t index = 0; index < 3; ++index)
    {
      Value(argument(index), static_cast<std::uint16_t>(run + index), _depth + 1);
    }
    const auto first = run;
    const auto second = static_cast<std::uint16_t>(run + 1);
    const auto third = static_cast<std::uint16_t>(run + 2);
    if (_name == "memcmp")
    {
      const std::uint16_t result = _target == NO_SLOT ? AllocateSlot() : static_cast<std::uint16_t>(_target);
      EmitF(Opcode::Compare, result, first, third);
      return;
    }
    EmitF(_name == "memset" ? Opcode::Fill : Opcode::Copy, first, second, third);
    Move(_target, first);
  }

  // ---- Statements ----

  struct Targets
  {
    std::uint32_t breakLabel = 0;
    std::uint32_t continueLabel = 0;
  };

  void Statement(StmtId _stmt, std::uint32_t _depth) noexcept
  {
    if (_stmt == NO_NODE)
    {
      return;
    }
    const Stmt& stmt = m_program.statements[_stmt];
    if (_depth > GENERATOR_DEPTH_MAX)
    {
      Fault(CompileFault::NestedTooDeeply, stmt.place);
      return;
    }
    const Place outer = m_place;
    m_place = stmt.place;
    const std::uint32_t mark = m_nextSlot;
    const std::uint64_t temporaryMark = m_temporaryBytes;
    switch (stmt.kind)
    {
    case StmtKind::Null:
      break;
    case StmtKind::Expression:
      Value(stmt.expr, NO_SLOT, _depth + 1);
      break;
    case StmtKind::Compound:
      for (std::uint32_t index = 0; index < stmt.childCount; ++index)
      {
        Statement(m_program.children[stmt.childFirst + index], _depth + 1);
      }
      break;
    case StmtKind::If:
    {
      const std::uint32_t otherwise = NewLabel();
      Jump(Opcode::Jz, Condition(stmt.expr, _depth), otherwise);
      m_nextSlot = mark;
      Statement(stmt.body, _depth + 1);
      if (stmt.otherwise == NO_NODE)
      {
        Bind(otherwise);
        break;
      }
      const std::uint32_t done = NewLabel();
      Jump(Opcode::Jmp, 0, done);
      Bind(otherwise);
      Statement(stmt.otherwise, _depth + 1);
      Bind(done);
      break;
    }
    case StmtKind::While:
    {
      const Targets targets{NewLabel(), NewLabel()};
      m_targets[_stmt] = targets;
      Bind(targets.continueLabel);
      Jump(Opcode::Jz, Condition(stmt.expr, _depth), targets.breakLabel);
      m_nextSlot = mark;
      Statement(stmt.body, _depth + 1);
      Jump(Opcode::Jmp, 0, targets.continueLabel);
      Bind(targets.breakLabel);
      break;
    }
    case StmtKind::DoWhile:
    {
      const Targets targets{NewLabel(), NewLabel()};
      m_targets[_stmt] = targets;
      const std::uint32_t top = NewLabel();
      Bind(top);
      Statement(stmt.body, _depth + 1);
      Bind(targets.continueLabel);
      Jump(Opcode::Jnz, Condition(stmt.expr, _depth), top);
      Bind(targets.breakLabel);
      break;
    }
    case StmtKind::For:
    {
      const Targets targets{NewLabel(), NewLabel()};
      m_targets[_stmt] = targets;
      Statement(stmt.init, _depth + 1);
      const std::uint32_t loopMark = m_nextSlot;
      const std::uint32_t top = NewLabel();
      Bind(top);
      if (stmt.expr != NO_NODE)
      {
        Jump(Opcode::Jz, Condition(stmt.expr, _depth), targets.breakLabel);
        m_nextSlot = loopMark;
      }
      Statement(stmt.body, _depth + 1);
      Bind(targets.continueLabel);
      if (stmt.step != NO_NODE)
      {
        Value(stmt.step, NO_SLOT, _depth + 1);
        m_nextSlot = loopMark;
      }
      Jump(Opcode::Jmp, 0, top);
      Bind(targets.breakLabel);
      break;
    }
    case StmtKind::Switch:
      Switch(_stmt, stmt, _depth);
      break;
    case StmtKind::Case:
    case StmtKind::Default:
    {
      const auto found = m_caseLabels.find(_stmt);
      if (found != m_caseLabels.end())
      {
        Bind(found->second);
      }
      Statement(stmt.body, _depth + 1);
      break;
    }
    case StmtKind::Break:
      Jump(Opcode::Jmp, 0, m_targets[stmt.target].breakLabel);
      break;
    case StmtKind::Continue:
      Jump(Opcode::Jmp, 0, m_targets[stmt.target].continueLabel);
      break;
    case StmtKind::Return:
      Return(stmt, _depth);
      break;
    case StmtKind::Goto:
      Jump(Opcode::Jmp, 0, m_labels[stmt.label]);
      break;
    case StmtKind::Label:
      Bind(m_labels[stmt.label]);
      Statement(stmt.body, _depth + 1);
      break;
    case StmtKind::Declaration:
      Declaration(stmt.decl, _depth);
      break;
    }
    m_nextSlot = mark;
    m_temporaryBytes = temporaryMark;
    m_place = outer;
  }

  void Switch(StmtId _stmt, const Stmt& _switch, std::uint32_t _depth) noexcept
  {
    const Targets targets{NewLabel(), 0};
    m_targets[_stmt] = targets;
    const std::uint16_t value = Operand(_switch.expr, _depth);
    const bool is64 = Is64(ExprOf(_switch.expr).type);
    const std::uint16_t number = AllocateSlot();
    const std::uint16_t equal = AllocateSlot();
    std::uint32_t otherwise = targets.breakLabel;
    for (std::uint32_t index = 0; index < _switch.childCount; ++index)
    {
      const StmtId child = m_program.children[_switch.childFirst + index];
      const std::uint32_t label = NewLabel();
      m_caseLabels[child] = label;
      const Stmt& stmt = m_program.statements[child];
      if (stmt.kind == StmtKind::Default)
      {
        otherwise = label;
        continue;
      }
      EmitConstant(number, stmt.value, is64);
      EmitF(is64 ? Opcode::Eq64 : Opcode::Eq32, equal, value, number);
      Jump(Opcode::Jnz, equal, label);
    }
    Jump(Opcode::Jmp, 0, otherwise);
    Statement(_switch.body, _depth + 1);
    Bind(targets.breakLabel);
  }

  void Return(const Stmt& _stmt, std::uint32_t _depth) noexcept
  {
    if (_stmt.expr == NO_NODE)
    {
      EmitF(Opcode::RetV, 0, 0, 0);
      return;
    }
    if (m_returnsRecord)
    {
      const std::uint16_t source = Operand(_stmt.expr, _depth);
      CopyBytes(Location{m_resultSlot, 0}, source, m_types.SizeOf(ExprOf(_stmt.expr).type));
      EmitF(Opcode::RetV, 0, 0, 0);
      return;
    }
    if (!m_output.returnsValue)
    {
      Value(_stmt.expr, NO_SLOT, _depth + 1);
      EmitF(Opcode::RetV, 0, 0, 0);
      return;
    }
    EmitF(Opcode::Ret, Operand(_stmt.expr, _depth), 0, 0);
  }

  void Declaration(DeclId _decl, std::uint32_t _depth) noexcept
  {
    const Decl& decl = m_program.declarations[_decl];
    if (decl.initializer == NO_NODE)
    {
      return;
    }
    const Initializer& initializer = m_program.initializers[decl.initializer];
    const Home home = HomeOf(_decl);
    if (home.kind == Home::Kind::Slot)
    {
      if (initializer.pieceCount == 0)
      {
        EmitK(Opcode::Const32, home.slot, 0);
        return;
      }
      Value(m_program.pieces[initializer.pieceFirst].value, home.slot, _depth + 1);
      return;
    }
    const Location base{STACK_SLOT, home.offset};
    if (initializer.isBraced || m_types.KindOf(m_types.Unqualified(decl.type)) == TypeKind::Array)
    {
      const std::uint16_t address = AllocateSlot();
      const std::uint16_t zero = AllocateSlot();
      const std::uint16_t size = AllocateSlot();
      Materialize(base, address);
      EmitK(Opcode::Const32, zero, 0);
      EmitConstant(size, m_types.SizeOf(decl.type), true);
      EmitF(Opcode::Fill, address, zero, size);
    }
    for (std::uint32_t index = 0; index < initializer.pieceCount; ++index)
    {
      const std::uint32_t mark = m_nextSlot;
      const InitPiece& piece = m_program.pieces[initializer.pieceFirst + index];
      const Location target{STACK_SLOT, home.offset + piece.offsetBytes, piece.bitOffset, piece.bitWidth};
      if (piece.kind == PieceKind::Zero)
      {
        const std::uint16_t address = AllocateSlot();
        const std::uint16_t zero = AllocateSlot();
        const std::uint16_t size = AllocateSlot();
        Materialize(target, address);
        EmitK(Opcode::Const32, zero, 0);
        EmitConstant(size, piece.byteCount, true);
        EmitF(Opcode::Fill, address, zero, size);
      }
      else if (piece.kind == PieceKind::Bytes)
      {
        const std::uint16_t source = AllocateSlot();
        EmitConstant(source, m_layout.stringAddresses[piece.stringIndex], true);
        CopyBytes(target, source, piece.byteCount);
      }
      else if (m_types.IsRecord(piece.type))
      {
        CopyBytes(target, Operand(piece.value, _depth), m_types.SizeOf(piece.type));
      }
      else
      {
        Store(Operand(piece.value, _depth), target, piece.type);
      }
      m_nextSlot = mark;
    }
  }

  const Program& m_program;
  const TypeTable& m_types;
  const ProgramLayout& m_layout;
  ComponentWriter::ConstantPool& m_constants;
  GeneratedFunction m_output;
  CompileError m_error;
  Place m_place;

  std::map<DeclId, Home> m_homes;
  std::uint32_t m_nextSlot = 1;
  std::uint32_t m_slotCountMax = 1;
  std::uint16_t m_resultSlot = 0;
  std::uint16_t m_varargsSlot = 0; // the slot of the further arguments' address, in a function that has them; else 0
  bool m_returnsRecord = false;

  std::uint64_t m_frameBytes = 0;      // the locals that live in memory
  std::uint64_t m_frameLocalBytes = 0; // the same, once they are all placed
  std::uint64_t m_temporaryBytes = 0;
  std::uint64_t m_temporaryBytesMax = 0;

  std::vector<std::uint32_t> m_labelTargets;
  std::vector<std::pair<std::size_t, std::uint32_t>> m_fixups;
  std::vector<std::uint32_t> m_labels; // the function's C labels
  std::map<StmtId, Targets> m_targets;
  std::map<StmtId, std::uint32_t> m_caseLabels;
};

} // namespace

std::expected<GeneratedFunction, CompileError> GenerateFunction(const Program& _program, const ProgramLayout& _layout,
                                                                ComponentWriter::ConstantPool& _constants, DeclId _decl) noexcept
{
  Generator generator(_program, _layout, _constants);
  return generator.Function(_decl);
}

std::expected<GeneratedFunction, CompileError> GenerateExport(const Program& _program, const ProgramLayout& _layout,
                                                              ComponentWriter::ConstantPool& _constants, OperationPlace _operation) noexcept
{
  Generator generator(_program, _layout, _constants);
  return generator.Export(_operation);
}

} // namespace Neuron::NccCore
