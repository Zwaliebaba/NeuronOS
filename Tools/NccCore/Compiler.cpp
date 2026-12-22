// Tools/NccCore/Compiler.cpp
#include "pch.h"

#include "Tools/NccCore/Compiler.h"

#include "Tools/NccCore/FunctionGenerator.h"
#include "Tools/NccCore/Parser.h"
#include "Tools/NccCore/Preprocessor.h"
#include "Tools/NccCore/ProgramLayout.h"
#include "Tools/NccCore/ProtocolCheck.h"

#include "Tools/ComponentWriter/ComponentParts.h"
#include "Tools/ComponentWriter/ConstantPool.h"
#include "Tools/ComponentWriter/InterfaceParts.h"
#include "Tools/ComponentWriter/NameWriter.h"

#include "Crypto/HashKind.h"
#include "PCode/NameObject.h"

#include <algorithm>
#include <deque>
#include <map>
#include <tuple>

namespace Neuron::NccCore
{
namespace
{

/// The most entries the constants section may hold: one for each 64-bit constant that no shorter instruction makes.
constexpr std::size_t CONSTANT_COUNT_MAX = std::size_t{1} << 20u;

std::unexpected<CompileError> Refuse(CompileFault _fault, Place _place) noexcept
{
  return std::unexpected(CompileError{_fault, _place});
}

/// A failure of one error, from a phase that stops at its first, with the warnings reading found.
std::unexpected<CompileFailure> FailWith(const CompileError& _error, WarningList& _warnings)
{
  const bool warningsTruncated = _warnings.IsTruncated();
  return std::unexpected(CompileFailure{{_error}, false, _warnings.Take(), warningsTruncated});
}

std::unexpected<CompileFailure> Fail(CompileFault _fault, Place _place, WarningList& _warnings)
{
  return FailWith(CompileError{_fault, _place}, _warnings);
}

std::expected<void, CompileError> CheckSources(std::span<const SourceFile> _sources) noexcept
{
  if (_sources.size() > SOURCE_FILES_MAX)
  {
    return Refuse(CompileFault::SourceTooLarge, Place{});
  }
  std::size_t totalBytes = 0;
  bool anyCompiled = false;
  std::map<std::string_view, std::uint32_t> names;
  for (std::uint32_t index = 0; index < _sources.size(); ++index)
  {
    const SourceFile& source = _sources[index];
    totalBytes += source.bytes.size();
    if (source.bytes.size() > SOURCE_BYTES_MAX || totalBytes > SOURCE_BYTES_MAX)
    {
      return Refuse(CompileFault::SourceTooLarge, Place{index, 1, 1});
    }
    if (!names.emplace(source.name, index).second)
    {
      return Refuse(CompileFault::DuplicateFileName, Place{index, 1, 1});
    }
    anyCompiled = anyCompiled || source.isCompiled;
  }
  if (!anyCompiled)
  {
    return Refuse(CompileFault::NoSource, Place{});
  }
  return {};
}

/// The frame slots the deepest chain of calls needs, when no function reached calls itself and none is called
/// through a pointer; else zero.
std::uint64_t DeepestFrames(const std::vector<GeneratedFunction>& _functions) noexcept
{
  // depth[n]: the frame slots function n and the deepest chain below it need. 0 is not yet known; a function on the
  // path being walked is marked so that a cycle is found.
  constexpr std::uint64_t ON_PATH = ~std::uint64_t{0};
  std::vector<std::uint64_t> depth(_functions.size() + 1, 0);
  std::uint64_t deepest = 0;
  for (std::uint32_t root = 1; root <= _functions.size(); ++root)
  {
    // An explicit stack, so that a long chain of calls can't use up the compiler's own.
    std::vector<std::pair<std::uint32_t, std::size_t>> path{{root, 0}};
    while (!path.empty())
    {
      auto& [function, next] = path.back();
      if (next == 0 && depth[function] != 0 && depth[function] != ON_PATH)
      {
        path.pop_back();
        continue;
      }
      depth[function] = ON_PATH;
      const std::vector<std::uint32_t>& callees = _functions[function - 1].callees;
      if (next < callees.size())
      {
        const std::uint32_t callee = callees[next++];
        if (callee == 0 || callee > _functions.size())
        {
          continue;
        }
        if (depth[callee] == ON_PATH)
        {
          return 0;
        }
        if (depth[callee] == 0)
        {
          path.emplace_back(callee, 0);
        }
        continue;
      }
      std::uint64_t below = 0;
      for (const std::uint32_t callee : callees)
      {
        if (callee != 0 && callee <= _functions.size())
        {
          below = std::max(below, depth[callee]);
        }
      }
      depth[function] = _functions[function - 1].slotCount + below;
      deepest = std::max(deepest, depth[function]);
      path.pop_back();
    }
  }
  return deepest;
}

/// The object of names and source lines for `_component` (ADR-098), from the notes of the compile. Words side by side
/// that were written for one line are one run; only the files a run names are listed, in the order they are first named.
std::expected<std::vector<std::uint8_t>, ComponentWriter::WriteError>
EncodeNames(const NameTable& _names, std::span<const SourceFile> _sources, std::span<const std::uint8_t> _component) noexcept
{
  PCode::NameObject object;
  object.component = Crypto::HashOf(Crypto::HashKind::Component, _component);

  std::vector<std::uint32_t> listed(_sources.size(), PCode::NO_SOURCE_FILE); // by a source's index, its place in `files`
  object.functions.reserve(_names.functions.size());
  for (const FunctionName& function : _names.functions)
  {
    PCode::NamedFunction named;
    named.name = function.name;
    named.isExportEntry = function.isExportEntry;
    named.instructionCount = static_cast<std::uint32_t>(function.places.size());
    for (std::uint32_t index = 0; index < named.instructionCount; ++index)
    {
      const Place& place = function.places[index];
      PCode::LineRun run{.firstInstruction = index, .file = PCode::NO_SOURCE_FILE, .line = 0};
      if (place.file < _sources.size() && place.line != 0)
      {
        if (listed[place.file] == PCode::NO_SOURCE_FILE)
        {
          listed[place.file] = static_cast<std::uint32_t>(object.files.size());
          object.files.push_back(_sources[place.file].name);
        }
        run.file = listed[place.file];
        run.line = place.line;
      }
      if (named.runs.empty() || named.runs.back().file != run.file || named.runs.back().line != run.line)
      {
        named.runs.push_back(run);
      }
    }
    object.functions.push_back(std::move(named));
  }

  // The data that have names: a string literal has none. A name declared in more than one translation unit is one
  // object, and is listed once.
  for (const DataName& datum : _names.data)
  {
    if (!datum.name.empty())
    {
      object.data.push_back(PCode::NamedData{datum.name, datum.address, datum.sizeBytes});
    }
  }
  const auto order = [](const PCode::NamedData& _left, const PCode::NamedData& _right) noexcept
  { return std::tie(_left.address, _left.name, _left.sizeBytes) < std::tie(_right.address, _right.name, _right.sizeBytes); };
  const auto same = [](const PCode::NamedData& _left, const PCode::NamedData& _right) noexcept
  { return _left.address == _right.address && _left.name == _right.name; };
  std::ranges::sort(object.data, order);
  object.data.erase(std::unique(object.data.begin(), object.data.end(), same), object.data.end());

  return ComponentWriter::WriteNameObject(object, PCode::NAME_OBJECT_BYTES_MAX);
}

} // namespace

std::expected<CompileOutput, CompileFailure> Compile(std::span<const SourceFile> _sources, const CompileOptions& _options) noexcept
{
  WarningList warnings;
  std::expected<void, CompileError> checked = CheckSources(_sources);
  if (!checked)
  {
    return FailWith(checked.error(), warnings);
  }

  // The preprocessor and the parser, one translation unit at a time, each read to its end past its errors. The tokens
  // stay alive while the program does: a name in it may be a spelling the preprocessor made.
  Program program;
  std::deque<TokenList> tokenLists;
  ErrorList errors;
  for (std::uint32_t index = 0; index < _sources.size() && !errors.IsStopped(); ++index)
  {
    if (!_sources[index].isCompiled)
    {
      continue;
    }
    std::expected<TokenList, CompileError> tokens = Preprocess(_sources, index, _options.includeDirectories, _options.embedDirectories);
    if (!tokens)
    {
      errors.Add(tokens.error());
      continue;
    }
    tokenLists.push_back(std::move(*tokens));
    Parse(tokenLists.back(), index, program, errors, warnings);
  }
  if (!errors.IsEmpty())
  {
    const bool isStopped = errors.IsStopped();
    const bool warningsTruncated = warnings.IsTruncated();
    return std::unexpected(CompileFailure{errors.Take(), isStopped, warnings.Take(), warningsTruncated});
  }

  // Joining, reaching and laying out.
  std::expected<ProgramLayout, CompileError> laidOut = LayOutProgram(program, _options);
  if (!laidOut)
  {
    return FailWith(laidOut.error(), warnings);
  }
  const ProgramLayout& layout = *laidOut;

  // The protocols: a call that can never be in order (ADR-026).
  std::expected<void, CompileError> protocolsChecked = CheckProtocols(program, layout);
  if (!protocolsChecked)
  {
    return FailWith(protocolsChecked.error(), warnings);
  }

  // Generating.
  ComponentWriter::ConstantPool constants(CONSTANT_COUNT_MAX);
  std::vector<GeneratedFunction> functions;
  CompileOutput output;
  for (const DeclId decl : layout.functions)
  {
    std::expected<GeneratedFunction, CompileError> generated = GenerateFunction(program, layout, constants, decl);
    if (!generated)
    {
      return FailWith(generated.error(), warnings);
    }
    functions.push_back(std::move(*generated));
    output.names.functions.push_back(FunctionName{static_cast<std::uint32_t>(functions.size()),
                                                  std::string(program.declarations[decl].name), false, functions.back().places});
  }
  for (const OperationPlace exported : layout.exports)
  {
    std::expected<GeneratedFunction, CompileError> generated = GenerateExport(program, layout, constants, exported);
    if (!generated)
    {
      return FailWith(generated.error(), warnings);
    }
    functions.push_back(std::move(*generated));
    const OperationShape& shape = layout.interfaces[exported.interfaceIndex].shape.operations[exported.operationIndex];
    output.names.functions.push_back(
      FunctionName{static_cast<std::uint32_t>(functions.size()), std::string(shape.parts.name), true, functions.back().places});
  }

  // The frame slots: as stated, or worked out, or the default.
  std::uint64_t frameSlotCount = _options.frameSlotCount;
  if (frameSlotCount == 0 && layout.frameSlotsAreBounded)
  {
    frameSlotCount = DeepestFrames(functions);
  }
  if (frameSlotCount == 0)
  {
    frameSlotCount = FRAME_SLOT_COUNT_DEFAULT;
  }

  // Describing, and writing.
  std::vector<ComponentWriter::InterfaceParts> interfaceParts;
  interfaceParts.reserve(layout.interfaces.size());
  for (const ListedInterface& listed : layout.interfaces)
  {
    interfaceParts.push_back(listed.shape.parts);
  }
  std::expected<std::vector<ComponentWriter::EncodedInterface>, ComponentWriter::WriteError> encoded =
    ComponentWriter::EncodeInterfaces(interfaceParts, COMPONENT_BYTES_MAX);
  if (!encoded)
  {
    return Fail(
      encoded.error().fault == ComponentWriter::WriteFault::TooLarge ? CompileFault::ComponentTooLarge : CompileFault::BadInterface,
      layout.interfaces.empty() ? Place{} : program.types.RecordOf(layout.interfaces[encoded.error().interfaceIndex].shape.record).place,
      warnings);
  }
  std::vector<ComponentWriter::InterfaceEntry> entries;
  entries.reserve(layout.interfaces.size());
  for (std::size_t index = 0; index < layout.interfaces.size(); ++index)
  {
    entries.push_back(
      ComponentWriter::InterfaceEntry{static_cast<std::uint32_t>(layout.interfaces[index].role), (*encoded)[index].description});
  }
  std::vector<std::uint32_t> exports;
  exports.reserve(layout.exports.size());
  for (std::size_t index = 0; index < layout.exports.size(); ++index)
  {
    exports.push_back(static_cast<std::uint32_t>(layout.functions.size() + 1 + index));
  }
  std::vector<ComponentWriter::FunctionParts> functionParts;
  functionParts.reserve(functions.size());
  for (const GeneratedFunction& function : functions)
  {
    functionParts.push_back(
      ComponentWriter::FunctionParts{function.slotCount, function.parameterCount, function.returnsValue ? 1u : 0u, function.code});
  }

  ComponentWriter::ComponentParts parts;
  parts.memoryBytes = layout.memoryBytes;
  parts.readOnlyBytes = layout.readOnlyBytes;
  parts.callAreaBytes = layout.callAreaBytes;
  parts.frameSlotCount = frameSlotCount;
  parts.interfaces = entries;
  parts.exports = exports;
  parts.functions = functionParts;
  parts.constants = constants.Entries();
  parts.memoryImage = layout.memoryImage;
  std::expected<std::vector<std::uint8_t>, ComponentWriter::WriteError> written =
    ComponentWriter::WriteComponent(parts, COMPONENT_BYTES_MAX);
  if (!written)
  {
    return Fail(written.error().fault == ComponentWriter::WriteFault::TooLarge ? CompileFault::ComponentTooLarge : CompileFault::OutOfRange,
                Place{}, warnings);
  }
  output.component = std::move(*written);
  output.warningsTruncated = warnings.IsTruncated();
  output.warnings = warnings.Take();

  // The names of the data.
  for (DeclId decl = 0; decl < program.declarations.size(); ++decl)
  {
    if (layout.objectAddresses[decl] != 0)
    {
      output.names.data.push_back(DataName{std::string(program.declarations[decl].name), layout.objectAddresses[decl],
                                           program.types.SizeOf(program.declarations[decl].type)});
    }
  }
  for (std::size_t index = 0; index < program.strings.size(); ++index)
  {
    if (layout.stringAddresses[index] != 0)
    {
      output.names.data.push_back(DataName{std::string(), layout.stringAddresses[index], program.strings[index].bytes.size()});
    }
  }
  std::expected<std::vector<std::uint8_t>, ComponentWriter::WriteError> nameObject = EncodeNames(output.names, _sources, output.component);
  if (!nameObject)
  {
    return std::unexpected(CompileFailure{{CompileError{CompileFault::ComponentTooLarge, Place{}}}, false, {}, false});
  }
  output.nameObject = std::move(*nameObject);
  return output;
}

} // namespace Neuron::NccCore
