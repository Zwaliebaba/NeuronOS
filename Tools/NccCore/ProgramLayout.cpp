// Tools/NccCore/ProgramLayout.cpp
#include "pch.h"

#include "Tools/NccCore/ProgramLayout.h"

#include "Tools/NccCore/Parser.h"

#include "PCode/ComponentFile.h"

#include <algorithm>
#include <limits>
#include <map>
#include <string_view>

namespace Neuron::NccCore
{
namespace
{

/// The most functions a component may have: a function's number is 16 bits, and 0 is no function.
constexpr std::size_t FUNCTION_COUNT_MAX = 65535;

/// The interface every program exports, and the function whose definition makes a source a program
/// (Design/Compiler.md, "Interfaces").
constexpr std::string_view PROGRAM_INTERFACE_NAME = "NcProgram";
constexpr std::string_view MAIN_NAME = "main";

std::unexpected<CompileError> Fail(CompileFault _fault, Place _place) noexcept
{
  return std::unexpected(CompileError{_fault, _place});
}

std::uint64_t RoundUp(std::uint64_t _value, std::uint64_t _alignment) noexcept
{
  return (_value + (_alignment - 1)) & ~(_alignment - 1);
}

/// Whether two types that two translation units gave one name agree, as C's compatible types across translation units
/// have it (C23 6.2.7): structs by their tags and members, the rest by their shapes. A struct reached through a pointer
/// is compared by its tag only, so that a list that points to itself ends.
bool Agree(const TypeTable& _types, TypeId _left, TypeId _right, bool _shallow, std::uint32_t _depth) noexcept
{
  if (_left == _right)
  {
    return true;
  }
  if (_depth > NESTING_DEPTH_MAX)
  {
    return false;
  }
  const Type& left = _types.Get(_left);
  const Type& right = _types.Get(_right);
  if (left.qualifiers != right.qualifiers)
  {
    return false;
  }
  const TypeId leftType = left.unqualified;
  const TypeId rightType = right.unqualified;
  TypeKind leftKind = left.kind;
  TypeKind rightKind = right.kind;
  if (leftKind == TypeKind::Enum && rightKind != TypeKind::Enum)
  {
    return Agree(_types, _types.EnumOf(leftType).underlying, rightType, _shallow, _depth + 1);
  }
  if (rightKind == TypeKind::Enum && leftKind != TypeKind::Enum)
  {
    return Agree(_types, leftType, _types.EnumOf(rightType).underlying, _shallow, _depth + 1);
  }
  if (leftKind != rightKind)
  {
    return false;
  }
  switch (leftKind)
  {
  case TypeKind::Enum:
  {
    const EnumInfo& a = _types.EnumOf(leftType);
    const EnumInfo& b = _types.EnumOf(rightType);
    return a.tag == b.tag && a.underlying != NO_TYPE && b.underlying != NO_TYPE &&
           Agree(_types, a.underlying, b.underlying, _shallow, _depth + 1);
  }
  case TypeKind::Pointer:
    return Agree(_types, left.target, right.target, true, _depth + 1);
  case TypeKind::Array:
    return (left.count == right.count || left.count == ARRAY_COUNT_UNKNOWN || right.count == ARRAY_COUNT_UNKNOWN ||
            left.count == ARRAY_COUNT_VARIABLE || right.count == ARRAY_COUNT_VARIABLE) &&
           Agree(_types, left.target, right.target, _shallow, _depth + 1);
  case TypeKind::Function:
  {
    const Signature& a = _types.SignatureOf(leftType);
    const Signature& b = _types.SignatureOf(rightType);
    if (a.isVariadic != b.isVariadic || a.parameters.size() != b.parameters.size() ||
        !Agree(_types, left.target, right.target, _shallow, _depth + 1))
    {
      return false;
    }
    for (std::size_t index = 0; index < a.parameters.size(); ++index)
    {
      if (!Agree(_types, _types.Unqualified(a.parameters[index]), _types.Unqualified(b.parameters[index]), _shallow, _depth + 1))
      {
        return false;
      }
    }
    return true;
  }
  case TypeKind::Struct:
  case TypeKind::Union:
  {
    const Record& a = _types.RecordOf(leftType);
    const Record& b = _types.RecordOf(rightType);
    if (a.tag != b.tag)
    {
      return false;
    }
    if (_shallow || !a.isComplete || !b.isComplete)
    {
      return true;
    }
    if (a.members.size() != b.members.size())
    {
      return false;
    }
    for (std::size_t index = 0; index < a.members.size(); ++index)
    {
      const Member& m = a.members[index];
      const Member& n = b.members[index];
      if (m.name != n.name || m.offsetBytes != n.offsetBytes || !Agree(_types, m.type, n.type, false, _depth + 1))
      {
        return false;
      }
    }
    return true;
  }
  case TypeKind::BitInt:
  case TypeKind::UnsignedBitInt:
    return left.count == right.count;
  default:
    return true; // the same kind of basic type
  }
}

/// Whether an object of this type is never written: const itself, or an array of const elements.
bool IsReadOnly(const TypeTable& _types, TypeId _type) noexcept
{
  TypeId type = _type;
  while (_types.KindOf(type) == TypeKind::Array && (_types.Get(type).qualifiers & QUALIFIER_CONST) == 0)
  {
    type = _types.Get(type).target;
  }
  return (_types.Get(type).qualifiers & QUALIFIER_CONST) != 0;
}

struct FoundInterface
{
  std::string_view name;
  TypeId record = NO_TYPE;
  std::vector<DeclId> operations; // from the first translation unit that declares any
  std::uint32_t operationsUnit = NO_NODE;
  std::uint32_t definedCount = 0;
  bool isUsed = false; // an operation of it is called, or its handle is asked for, where something is reached
  bool isProgram = false;
  PCode::InterfaceRole role = PCode::InterfaceRole::Named; // Named here means: neither imported nor exported
};

class Layout
{
public:
  Layout(const Program& _program, const CompileOptions& _options) noexcept
    : m_program(_program),
      m_types(_program.types),
      m_options(_options)
  {
  }

  std::expected<ProgramLayout, CompileError> Run() noexcept
  {
    const std::size_t declarationCount = m_program.declarations.size();
    m_layout.definitions.resize(declarationCount);
    m_layout.functionNumbers.assign(declarationCount, 0);
    m_layout.objectAddresses.assign(declarationCount, 0);
    m_layout.stringAddresses.assign(m_program.strings.size(), 0);
    m_layout.operationPlaces.assign(declarationCount, OperationPlace{});
    m_reachedDeclarations.assign(declarationCount, false);
    m_reachedStrings.assign(m_program.strings.size(), false);
    for (DeclId index = 0; index < declarationCount; ++index)
    {
      m_layout.definitions[index] = index;
    }

    std::expected<void, CompileError> step = Join();
    if (step)
    {
      step = FindInterfaces();
    }
    if (step)
    {
      step = Reach();
    }
    if (step)
    {
      step = ListInterfaces();
    }
    if (step)
    {
      step = NumberFunctions();
    }
    if (step)
    {
      step = LayOutMemory();
    }
    if (!step)
    {
      return std::unexpected(step.error());
    }
    return std::move(m_layout);
  }

private:
  const Decl& DeclOf(DeclId _decl) const noexcept
  {
    return m_program.declarations[_decl];
  }

  /// Joins each external name to its one definition.
  std::expected<void, CompileError> Join() noexcept
  {
    std::map<std::string_view, std::vector<DeclId>> externals;
    for (const TranslationUnit& unit : m_program.units)
    {
      for (const DeclId decl : unit.declarations)
      {
        const Decl& declaration = DeclOf(decl);
        if (declaration.linkage == Linkage::External && (declaration.kind == DeclKind::Object || declaration.kind == DeclKind::Function))
        {
          externals[declaration.name].push_back(decl);
        }
      }
    }
    for (const auto& [name, decls] : externals)
    {
      const Decl& first = DeclOf(decls.front());
      DeclId definition = NO_NODE;
      for (const DeclId decl : decls)
      {
        const Decl& declaration = DeclOf(decl);
        if (declaration.kind != first.kind)
        {
          return Fail(CompileFault::ConflictingDeclarations, declaration.place);
        }
        // main may be declared by the library with the parameters a program may give it, and defined without them.
        const bool isMain = name == MAIN_NAME && declaration.kind == DeclKind::Function;
        if (!isMain && !Agree(m_types, first.type, declaration.type, false, 0))
        {
          return Fail(CompileFault::ConflictingDeclarations, declaration.place);
        }
        if (declaration.isDefined)
        {
          if (definition != NO_NODE)
          {
            return Fail(CompileFault::Redefined, declaration.definitionPlace);
          }
          definition = decl;
        }
      }
      if (name == MAIN_NAME && definition != NO_NODE && first.kind == DeclKind::Function)
      {
        m_mainIsDefined = true;
      }
      for (const DeclId decl : decls)
      {
        m_layout.definitions[decl] = definition == NO_NODE ? decls.front() : definition;
      }
    }
    return {};
  }

  /// Finds every interface declared, and its operations, in the order of the first declaration of each.
  std::expected<void, CompileError> FindInterfaces() noexcept
  {
    std::map<std::string_view, std::size_t> byName;
    for (TypeId type = 0; type < m_types.Count(); ++type)
    {
      const Type& entry = m_types.Get(type);
      if (entry.kind != TypeKind::Struct || entry.unqualified != type)
      {
        continue;
      }
      const Record& record = m_types.RecordOf(type);
      if (!record.interfaceMarker.isInterface || byName.contains(record.tag))
      {
        continue;
      }
      byName[record.tag] = m_interfaces.size();
      FoundInterface found;
      found.name = record.tag;
      found.record = type;
      found.isProgram = record.tag == PROGRAM_INTERFACE_NAME;
      m_interfaces.push_back(std::move(found));
    }
    for (std::uint32_t unitIndex = 0; unitIndex < m_program.units.size(); ++unitIndex)
    {
      std::map<std::string_view, std::vector<DeclId>> operations;
      for (const DeclId decl : m_program.units[unitIndex].declarations)
      {
        const Decl& declaration = DeclOf(decl);
        if (declaration.kind != DeclKind::Function || !declaration.operation.isOperation)
        {
          continue;
        }
        const Signature& signature = m_types.SignatureOf(declaration.type);
        const TypeId handle = m_types.Get(m_types.Unqualified(signature.parameters.front())).target;
        operations[m_types.RecordOf(m_types.Unqualified(handle)).tag].push_back(decl);
      }
      for (auto& [name, decls] : operations)
      {
        FoundInterface& found = m_interfaces[byName.at(name)];
        if (found.operationsUnit == NO_NODE)
        {
          found.operations = std::move(decls);
          found.operationsUnit = unitIndex;
          // The record that describes it is the one this unit's operations point to.
          const Signature& signature = m_types.SignatureOf(DeclOf(found.operations.front()).type);
          found.record = m_types.Unqualified(m_types.Get(m_types.Unqualified(signature.parameters.front())).target);
          continue;
        }
        // Another translation unit: the same operations, by name, in the same order.
        if (decls.size() != found.operations.size())
        {
          return Fail(CompileFault::ConflictingDeclarations, DeclOf(decls.front()).place);
        }
        for (std::size_t index = 0; index < decls.size(); ++index)
        {
          const Decl& mine = DeclOf(decls[index]);
          const Decl& theirs = DeclOf(found.operations[index]);
          if (mine.name != theirs.name || mine.operation.kind != theirs.operation.kind ||
              mine.operation.protocol.size() != theirs.operation.protocol.size() ||
              mine.parameterMarkers.size() != theirs.parameterMarkers.size())
          {
            return Fail(CompileFault::ConflictingDeclarations, mine.place);
          }
        }
      }
    }
    for (std::size_t index = 0; index < m_interfaces.size(); ++index)
    {
      FoundInterface& found = m_interfaces[index];
      for (const DeclId operation : found.operations)
      {
        m_operationOf[DeclOf(operation).name] = index;
        if (DeclOf(m_layout.definitions[operation]).isDefined)
        {
          ++found.definedCount;
        }
      }
      if (found.operations.empty())
      {
        continue;
      }
      if (found.definedCount != 0 && found.definedCount != found.operations.size())
      {
        for (const DeclId operation : found.operations)
        {
          if (!DeclOf(m_layout.definitions[operation]).isDefined)
          {
            return Fail(CompileFault::PartlyDefined, DeclOf(operation).place);
          }
        }
      }
      // A program's interface is exported only when main is defined (Design/Compiler.md, "Interfaces").
      if (found.definedCount == found.operations.size() && (!found.isProgram || m_mainIsDefined))
      {
        found.role = PCode::InterfaceRole::Exported;
      }
    }
    return {};
  }

  /// The interface an undefined function is an operation of, or NO_NODE.
  std::size_t InterfaceOfOperation(DeclId _decl) const noexcept
  {
    const Decl& declaration = DeclOf(_decl);
    if (declaration.kind != DeclKind::Function || !declaration.operation.isOperation)
    {
      return NO_NODE;
    }
    const auto found = m_operationOf.find(declaration.name);
    return found == m_operationOf.end() ? NO_NODE : found->second;
  }

  std::expected<void, CompileError> Reach() noexcept
  {
    for (const FoundInterface& found : m_interfaces)
    {
      if (found.role == PCode::InterfaceRole::Exported)
      {
        for (const DeclId operation : found.operations)
        {
          MarkReached(m_layout.definitions[operation]);
        }
      }
    }
    while (!m_work.empty())
    {
      const DeclId decl = m_work.back();
      m_work.pop_back();
      const Decl& declaration = DeclOf(decl);
      std::expected<void, CompileError> walked;
      if (declaration.kind == DeclKind::Function)
      {
        walked = WalkStatement(declaration.body, 0);
      }
      else if (declaration.initializer != NO_NODE)
      {
        walked = WalkInitializer(declaration.initializer, declaration.hasStaticStorage, 0);
      }
      if (!walked)
      {
        return walked;
      }
    }
    return {};
  }

  void MarkReached(DeclId _decl) noexcept
  {
    if (!m_reachedDeclarations[_decl])
    {
      m_reachedDeclarations[_decl] = true;
      m_work.push_back(_decl);
    }
  }

  std::expected<void, CompileError> WalkInitializer(std::uint32_t _initializer, bool _isStatic, std::uint32_t _depth) noexcept
  {
    const Initializer& initializer = m_program.initializers[_initializer];
    for (std::uint32_t index = 0; index < initializer.pieceCount; ++index)
    {
      const InitPiece& piece = m_program.pieces[initializer.pieceFirst + index];
      if (piece.kind == PieceKind::Zero)
      {
        continue;
      }
      if (piece.kind == PieceKind::Bytes)
      {
        // A static object's bytes are copied into the memory image; a local's are copied from the literal when it runs.
        if (!_isStatic)
        {
          m_reachedStrings[piece.stringIndex] = true;
        }
        continue;
      }
      std::expected<void, CompileError> walked = WalkExpression(piece.value, _depth + 1);
      if (!walked)
      {
        return walked;
      }
    }
    return {};
  }

  std::expected<void, CompileError> WalkStatement(StmtId _stmt, std::uint32_t _depth) noexcept
  {
    if (_stmt == NO_NODE)
    {
      return {};
    }
    if (_depth > 4 * NESTING_DEPTH_MAX)
    {
      return Fail(CompileFault::NestedTooDeeply, m_program.statements[_stmt].place);
    }
    const Stmt& statement = m_program.statements[_stmt];
    std::expected<void, CompileError> walked = WalkExpression(statement.expr, _depth + 1);
    if (walked)
    {
      walked = WalkExpression(statement.step, _depth + 1);
    }
    if (walked)
    {
      walked = WalkStatement(statement.init, _depth + 1);
    }
    if (walked)
    {
      walked = WalkStatement(statement.body, _depth + 1);
    }
    if (walked)
    {
      walked = WalkStatement(statement.otherwise, _depth + 1);
    }
    if (walked && statement.kind == StmtKind::Compound)
    {
      for (std::uint32_t index = 0; walked && index < statement.childCount; ++index)
      {
        walked = WalkStatement(m_program.children[statement.childFirst + index], _depth + 1);
      }
    }
    if (walked && statement.kind == StmtKind::Declaration && statement.decl != NO_NODE && DeclOf(statement.decl).initializer != NO_NODE)
    {
      walked = WalkInitializer(DeclOf(statement.decl).initializer, false, _depth + 1);
    }
    return walked;
  }

  std::expected<void, CompileError> WalkFunctionName(DeclId _decl, Place _place, bool _isCalled) noexcept
  {
    const DeclId definition = m_layout.definitions[_decl];
    const Decl& declaration = DeclOf(definition);
    if (declaration.isBuiltIn)
    {
      // The heap's bounds are asked for only by an allocator, so reaching them is what gives a component a heap.
      m_layout.reachesHeap = m_layout.reachesHeap || declaration.name == "__nc_heap_begin" || declaration.name == "__nc_heap_end";
      return {};
    }
    if (declaration.isDefined)
    {
      MarkReached(definition);
      if (!_isCalled)
      {
        m_layout.frameSlotsAreBounded = false; // its address is taken, so it may be called through a pointer
      }
      return {};
    }
    const std::size_t interfaceIndex = InterfaceOfOperation(_decl);
    if (interfaceIndex == NO_NODE)
    {
      return Fail(CompileFault::UndefinedName, _place);
    }
    if (!_isCalled)
    {
      return Fail(CompileFault::BadCall, _place); // an operation of an import is called through its handle, never a pointer
    }
    m_interfaces[interfaceIndex].isUsed = true;
    return {};
  }

  std::expected<void, CompileError> WalkExpression(ExprId _expr, std::uint32_t _depth) noexcept
  {
    if (_expr == NO_NODE)
    {
      return {};
    }
    const Expr& expression = m_program.expressions[_expr];
    if (_depth > 4 * NESTING_DEPTH_MAX)
    {
      return Fail(CompileFault::NestedTooDeeply, expression.place);
    }
    switch (expression.kind)
    {
    case ExprKind::Object:
    {
      const DeclId definition = m_layout.definitions[expression.decl];
      const Decl& declaration = DeclOf(definition);
      if (declaration.hasStaticStorage)
      {
        if (declaration.linkage == Linkage::External && !declaration.isDefined)
        {
          return Fail(CompileFault::UndefinedName, expression.place);
        }
        MarkReached(definition);
      }
      return {};
    }
    case ExprKind::FunctionAddress:
      return WalkFunctionName(expression.decl, expression.place, false);
    case ExprKind::String:
      m_reachedStrings[expression.value] = true;
      return {};
    case ExprKind::VaArg:
      return WalkExpression(expression.first, _depth + 1);
    case ExprKind::CompoundLiteral:
    {
      const std::uint32_t initializer = DeclOf(expression.decl).initializer;
      return initializer == NO_NODE ? std::expected<void, CompileError>{} : WalkInitializer(initializer, false, _depth + 1);
    }
    case ExprKind::ImportHandle:
    {
      const auto found = std::find_if(m_interfaces.begin(), m_interfaces.end(), [&](const FoundInterface& _found)
                                      { return _found.name == m_types.RecordOf(m_types.Unqualified(expression.operationType)).tag; });
      if (found == m_interfaces.end() || found->role == PCode::InterfaceRole::Exported || found->definedCount != 0)
      {
        return Fail(CompileFault::NotImported, expression.place);
      }
      found->isUsed = true;
      return {};
    }
    case ExprKind::Call:
    {
      const Expr& callee = m_program.expressions[expression.first];
      if (expression.attempt != PCode::CallAttempt::First && DeclOf(m_layout.definitions[callee.decl]).isDefined)
      {
        return Fail(CompileFault::BadRetry, expression.place); // the component's own export: a call of a function, not of an import
      }
      std::expected<void, CompileError> walked = callee.kind == ExprKind::FunctionAddress
                                                   ? WalkFunctionName(callee.decl, callee.place, true)
                                                   : WalkExpression(expression.first, _depth + 1);
      if (callee.kind != ExprKind::FunctionAddress)
      {
        m_layout.frameSlotsAreBounded = false;
      }
      for (std::uint32_t index = 0; walked && index < expression.argumentCount; ++index)
      {
        walked = WalkExpression(m_program.arguments[expression.argumentFirst + index], _depth + 1);
      }
      return walked;
    }
    default:
      break;
    }
    std::expected<void, CompileError> walked = WalkExpression(expression.first, _depth + 1);
    if (walked)
    {
      walked = WalkExpression(expression.second, _depth + 1);
    }
    if (walked)
    {
      walked = WalkExpression(expression.third, _depth + 1);
    }
    return walked;
  }

  /// The component's interfaces: the imports, numbered from 1 for their handles, then the exports.
  std::expected<void, CompileError> ListInterfaces() noexcept
  {
    for (const PCode::InterfaceRole role : {PCode::InterfaceRole::Imported, PCode::InterfaceRole::Exported})
    {
      for (FoundInterface& found : m_interfaces)
      {
        const bool isImport = found.definedCount == 0 && found.isUsed;
        if ((role == PCode::InterfaceRole::Imported) != isImport || (!isImport && found.role != PCode::InterfaceRole::Exported))
        {
          continue;
        }
        if (found.operations.empty())
        {
          return Fail(CompileFault::BadInterface, m_types.RecordOf(found.record).interfaceMarker.place);
        }
        std::expected<InterfaceShape, CompileError> shape = DescribeInterface(m_program, found.record, found.operations);
        if (!shape)
        {
          return std::unexpected(shape.error());
        }
        const auto interfaceIndex = static_cast<std::uint32_t>(m_layout.interfaces.size());
        if (interfaceIndex > 65535)
        {
          return Fail(CompileFault::OutOfRange, m_types.RecordOf(found.record).interfaceMarker.place);
        }
        ListedInterface listed;
        listed.shape = std::move(*shape);
        listed.role = role;
        if (isImport)
        {
          listed.handleNumber = ++m_importCount;
        }
        m_layout.interfaces.push_back(std::move(listed));
        found.role = role;
        for (std::uint32_t operation = 0; operation < found.operations.size(); ++operation)
        {
          if (!isImport)
          {
            m_layout.exports.push_back(OperationPlace{interfaceIndex, operation});
            continue;
          }
          // Every declaration of the operation, in every translation unit, calls it through the handle.
          for (DeclId decl = 0; decl < m_program.declarations.size(); ++decl)
          {
            const Decl& declaration = DeclOf(decl);
            if (declaration.kind == DeclKind::Function && declaration.linkage == Linkage::External &&
                declaration.name == DeclOf(found.operations[operation]).name)
            {
              m_layout.operationPlaces[decl] = OperationPlace{interfaceIndex, operation};
            }
          }
        }
      }
    }
    return {};
  }

  /// Numbers the functions reached in the order of their definitions, which is the order their bodies were read in.
  std::expected<void, CompileError> NumberFunctions() noexcept
  {
    for (DeclId decl = 0; decl < m_program.declarations.size(); ++decl)
    {
      if (m_reachedDeclarations[decl] && DeclOf(decl).kind == DeclKind::Function)
      {
        m_layout.functions.push_back(decl);
      }
    }
    std::sort(m_layout.functions.begin(), m_layout.functions.end(),
              [&](DeclId _left, DeclId _right) { return DeclOf(_left).body < DeclOf(_right).body; });
    if (m_layout.functions.size() + m_layout.exports.size() > FUNCTION_COUNT_MAX)
    {
      return Fail(CompileFault::TooManyFunctions, Place{});
    }
    for (std::size_t index = 0; index < m_layout.functions.size(); ++index)
    {
      m_layout.functionNumbers[m_layout.functions[index]] = static_cast<std::uint32_t>(index + 1);
    }
    return {};
  }

  /// The objects with static storage that were reached, in the order of the translation units and of their
  /// declarations in each.
  std::vector<DeclId> ReachedObjects() const noexcept
  {
    std::vector<DeclId> objects;
    for (const TranslationUnit& unit : m_program.units)
    {
      for (const DeclId decl : unit.declarations)
      {
        if (m_reachedDeclarations[decl] && DeclOf(decl).kind == DeclKind::Object && DeclOf(decl).hasStaticStorage)
        {
          objects.push_back(decl);
        }
      }
    }
    return objects;
  }

  /// The room an exported operation's values take in the call area, or 0 when a counted array makes it unknown.
  std::uint64_t CallAreaBytesOf(const ComponentWriter::OperationParts& _operation) const noexcept
  {
    std::uint64_t total = 0;
    for (const auto* values : {&_operation.parameters, &_operation.results})
    {
      for (const ComponentWriter::ValueParts& value : *values)
      {
        if (value.shape == static_cast<std::uint8_t>(PCode::ValueShape::CountedArray))
        {
          return 0;
        }
        if (value.shape == static_cast<std::uint8_t>(PCode::ValueShape::Block))
        {
          total += RoundUp(value.elementBytes, 8);
        }
        else if (values == &_operation.results)
        {
          total += 8;
        }
      }
    }
    return total;
  }

  std::expected<void, CompileError> LayOutMemory() noexcept
  {
    const std::vector<DeclId> objects = ReachedObjects();
    std::uint64_t address = PCode::MEMORY_BASE_ADDRESS;
    const auto place = [&](DeclId _decl) noexcept
    {
      const TypeId type = DeclOf(_decl).type;
      address = RoundUp(address, std::max<std::uint64_t>({m_types.AlignOf(type), DeclOf(_decl).alignBytes, 1}));
      m_layout.objectAddresses[_decl] = address;
      address += std::max<std::uint64_t>(m_types.SizeOf(type), 1);
    };
    const auto tooLarge = [&]() noexcept { return address - PCode::MEMORY_BASE_ADDRESS > MEMORY_BYTES_MAX; };

    // The part that can't be written: const objects, then the string literals reached.
    for (const DeclId decl : objects)
    {
      if (IsReadOnly(m_types, DeclOf(decl).type) && !tooLarge())
      {
        place(decl);
      }
    }
    for (std::size_t index = 0; index < m_program.strings.size(); ++index)
    {
      if (m_reachedStrings[index] && !tooLarge())
      {
        address = RoundUp(address, m_types.AlignOf(m_program.strings[index].type)); // a wide one's units are aligned
        m_layout.stringAddresses[index] = address;
        address += m_program.strings[index].bytes.size();
      }
    }
    m_layout.readOnlyBytes = address - PCode::MEMORY_BASE_ADDRESS;

    // The stack, directly above, growing down towards it.
    address = RoundUp(address, 16);
    address += m_options.stackBytes != 0 ? RoundUp(m_options.stackBytes, 16) : STACK_BYTES_DEFAULT;
    m_layout.stackTop = address;

    // The data that begins as something, then the data that begins as zero.
    for (const bool hasInitializer : {true, false})
    {
      for (const DeclId decl : objects)
      {
        if (!IsReadOnly(m_types, DeclOf(decl).type) && (DeclOf(decl).initializer != NO_NODE) == hasInitializer && !tooLarge())
        {
          place(decl);
        }
      }
      if (hasInitializer)
      {
        m_dataEnd = address;
      }
    }

    // The heap, and the call area at the end.
    std::uint64_t heapBytes = m_options.heapBytes;
    if (heapBytes == 0 && m_layout.reachesHeap)
    {
      heapBytes = HEAP_BYTES_DEFAULT;
    }
    if (heapBytes > MEMORY_BYTES_MAX)
    {
      return Fail(CompileFault::ComponentTooLarge, Place{});
    }
    m_layout.heapBegin = RoundUp(address, 16);
    m_layout.heapEnd = m_layout.heapBegin + RoundUp(heapBytes, 16);
    address = m_layout.heapEnd;
    std::uint64_t callAreaBytes = m_options.callAreaBytes;
    if (callAreaBytes == 0)
    {
      for (const OperationPlace& exported : m_layout.exports)
      {
        const std::uint64_t needs =
          CallAreaBytesOf(m_layout.interfaces[exported.interfaceIndex].shape.operations[exported.operationIndex].parts);
        callAreaBytes = std::max(callAreaBytes, needs == 0 ? CALL_AREA_BYTES_DEFAULT : needs);
      }
    }
    m_layout.callAreaBytes = RoundUp(callAreaBytes, 8);
    if (tooLarge() || m_layout.callAreaBytes > MEMORY_BYTES_MAX)
    {
      return Fail(CompileFault::ComponentTooLarge, Place{});
    }
    m_layout.memoryBytes = RoundUp(address - PCode::MEMORY_BASE_ADDRESS + m_layout.callAreaBytes, MEMORY_GRANULE_BYTES);
    if (m_layout.memoryBytes > MEMORY_BYTES_MAX)
    {
      return Fail(CompileFault::ComponentTooLarge, Place{});
    }
    return WriteImage(objects);
  }

  std::expected<void, CompileError> WriteImage(const std::vector<DeclId>& _objects) noexcept
  {
    std::vector<std::uint8_t>& image = m_layout.memoryImage;
    image.assign(m_dataEnd - PCode::MEMORY_BASE_ADDRESS, 0);
    for (std::size_t index = 0; index < m_program.strings.size(); ++index)
    {
      if (m_reachedStrings[index])
      {
        const std::string& bytes = m_program.strings[index].bytes;
        std::copy(bytes.begin(), bytes.end(),
                  image.begin() + static_cast<std::ptrdiff_t>(m_layout.stringAddresses[index] - PCode::MEMORY_BASE_ADDRESS));
      }
    }
    for (const DeclId decl : _objects)
    {
      const Decl& declaration = DeclOf(decl);
      if (declaration.initializer == NO_NODE)
      {
        continue;
      }
      const std::uint64_t base = m_layout.objectAddresses[decl] - PCode::MEMORY_BASE_ADDRESS;
      const Initializer& initializer = m_program.initializers[declaration.initializer];
      for (std::uint32_t index = 0; index < initializer.pieceCount; ++index)
      {
        const InitPiece& piece = m_program.pieces[initializer.pieceFirst + index];
        if (piece.kind == PieceKind::Zero)
        {
          std::fill_n(image.begin() + static_cast<std::ptrdiff_t>(base + piece.offsetBytes), piece.byteCount, std::uint8_t{0});
          continue;
        }
        if (piece.kind == PieceKind::Bytes)
        {
          const std::string& bytes = m_program.strings[piece.stringIndex].bytes;
          const std::uint64_t count = std::min<std::uint64_t>(piece.byteCount, bytes.size());
          std::copy_n(bytes.begin(), count, image.begin() + static_cast<std::ptrdiff_t>(base + piece.offsetBytes));
          continue;
        }
        std::expected<std::uint64_t, CompileError> value = ConstantOf(piece.value, 0);
        if (!value)
        {
          return std::unexpected(value.error());
        }
        const std::uint64_t sizeBytes = m_types.SizeOf(piece.type);
        std::uint64_t bytes = *value;
        if (piece.bitWidth != 0)
        {
          // A bit-field shares its unit: the unit as it stands, with the field's bits replaced.
          std::uint64_t unit = 0;
          for (std::uint64_t byte = 0; byte < sizeBytes && byte < 8; ++byte)
          {
            unit |= std::uint64_t{image[base + piece.offsetBytes + byte]} << (8 * byte);
          }
          const std::uint64_t fieldMask = (piece.bitWidth == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << piece.bitWidth) - 1)
                                          << piece.bitOffset;
          bytes = (unit & ~fieldMask) | ((*value << piece.bitOffset) & fieldMask);
        }
        for (std::uint64_t byte = 0; byte < sizeBytes && byte < 8; ++byte)
        {
          image[base + piece.offsetBytes + byte] = static_cast<std::uint8_t>(bytes >> (8 * byte));
        }
      }
    }
    // The image ends at its last byte that is not zero, and never before the part that can't be written.
    std::size_t used = image.size();
    while (used > m_layout.readOnlyBytes && image[used - 1] == 0)
    {
      --used;
    }
    image.resize(std::max<std::size_t>(used, m_layout.readOnlyBytes));
    return {};
  }

  /// The value a static object's initializer gives: an arithmetic constant, as its bits, or an address constant now
  /// that every address and function number is known.
  std::expected<std::uint64_t, CompileError> ConstantOf(ExprId _expr, std::uint32_t _depth) const noexcept
  {
    const Expr& expression = m_program.expressions[_expr];
    if (_depth > NESTING_DEPTH_MAX)
    {
      return Fail(CompileFault::NestedTooDeeply, expression.place);
    }
    std::uint64_t value = 0;
    switch (EvaluateArithmetic(m_program, _expr, value))
    {
    case ConstantStatus::Constant:
      return value;
    case ConstantStatus::DividesByZero:
      return Fail(CompileFault::ConstantDividesByZero, expression.place);
    default:
      break;
    }
    switch (expression.kind)
    {
    case ExprKind::FunctionAddress:
      return m_layout.functionNumbers[m_layout.definitions[expression.decl]];
    case ExprKind::AddressOf:
    case ExprKind::ArrayToPointer:
      return AddressOf(expression.first, _depth + 1);
    case ExprKind::Convert:
    {
      std::expected<std::uint64_t, CompileError> inner = ConstantOf(expression.first, _depth + 1);
      const std::uint64_t sizeBytes = m_types.SizeOf(expression.type);
      if (inner && sizeBytes < 8 && m_types.IsInteger(expression.type))
      {
        return *inner & ((std::uint64_t{1} << (8 * sizeBytes)) - 1);
      }
      return inner;
    }
    case ExprKind::PointerAdd:
    {
      std::expected<std::uint64_t, CompileError> pointer = ConstantOf(expression.first, _depth + 1);
      std::uint64_t index = 0;
      if (!pointer || EvaluateInteger(m_program, expression.second, index) != ConstantStatus::Constant)
      {
        return pointer ? Fail(CompileFault::NotConstant, expression.place) : pointer;
      }
      const TypeId pointerType = m_types.Unqualified(m_program.expressions[expression.first].type);
      if (m_types.IsVariableLength(m_types.Get(pointerType).target))
      {
        return Fail(CompileFault::NotConstant, expression.place); // its element's size is the program's to work out
      }
      return *pointer + (index * m_types.SizeOf(m_types.Get(pointerType).target));
    }
    default:
      return Fail(CompileFault::NotConstant, expression.place);
    }
  }

  std::expected<std::uint64_t, CompileError> AddressOf(ExprId _lvalue, std::uint32_t _depth) const noexcept
  {
    const Expr& expression = m_program.expressions[_lvalue];
    if (_depth > NESTING_DEPTH_MAX)
    {
      return Fail(CompileFault::NestedTooDeeply, expression.place);
    }
    switch (expression.kind)
    {
    case ExprKind::Object:
      return m_layout.objectAddresses[m_layout.definitions[expression.decl]];
    case ExprKind::String:
      return m_layout.stringAddresses[expression.value];
    case ExprKind::Member:
    {
      std::expected<std::uint64_t, CompileError> base = AddressOf(expression.first, _depth + 1);
      return base ? *base + expression.value : base;
    }
    case ExprKind::Dereference:
      return ConstantOf(expression.first, _depth + 1);
    default:
      return Fail(CompileFault::NotConstant, expression.place);
    }
  }

  const Program& m_program;
  const TypeTable& m_types;
  const CompileOptions& m_options;
  ProgramLayout m_layout;
  std::vector<FoundInterface> m_interfaces;
  std::map<std::string_view, std::size_t> m_operationOf; // an operation's name: its interface
  std::vector<bool> m_reachedDeclarations;
  std::vector<bool> m_reachedStrings;
  std::vector<DeclId> m_work;
  std::uint32_t m_importCount = 0;
  std::uint64_t m_dataEnd = PCode::MEMORY_BASE_ADDRESS;
  bool m_mainIsDefined = false;
};

} // namespace

std::expected<ProgramLayout, CompileError> LayOutProgram(const Program& _program, const CompileOptions& _options) noexcept
{
  Layout layout(_program, _options);
  return layout.Run();
}

} // namespace Neuron::NccCore
