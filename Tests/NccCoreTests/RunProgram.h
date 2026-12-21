// Tests/NccCoreTests/RunProgram.h
//
// Compiles a program with the app's library, verifies what ncc wrote, and runs it on the interpreter, providing the
// console itself through the door the runtime has for that (Design/Compiler.md, "Tests"). The library's sources are
// read from Apps/ in this checkout, which a test suite may do (AGENTS.md R13).
#pragma once

#include "Tools/NccCore/Compiler.h"

#include "Runtime/Component.h"
#include "Runtime/Instance.h"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCoreTests
{

/// The steps a test program may run before it is taken to hang.
inline constexpr std::uint64_t PROGRAM_STEPS_MAX = 200'000'000;

/// The frame slots a test instance allows.
inline constexpr std::uint64_t TEST_FRAME_SLOTS_MAX = 1u << 20u;

enum class ProgramEnd : std::uint8_t
{
  NotCompiled, // ncc refused it: `error` says why
  NotVerified, // the verifier refused what ncc wrote, which is a defect of ncc
  NotStarted,
  Returned, // main returned: `status` is what it returned
  Ended,    // the program called exit: `status` is what `end` reported
  Faulted,  // the instance stopped: `fault` says how
  Hung      // it ran past PROGRAM_STEPS_MAX
};

struct ProgramRun
{
  ProgramEnd end = ProgramEnd::NotCompiled;
  NccCore::CompileError error;
  Runtime::VerifyError verifyError;
  std::int64_t status = 0;
  std::string output;
  std::string errorOutput;
  Runtime::FaultReport fault;
  std::vector<std::uint8_t> component;
};

/// The repository's root, from where this file is.
inline std::filesystem::path RepositoryRoot()
{
  return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
}

/// The app's library and the NeuronCore headers, as files of a source set: every header under Apps/ and the library's
/// `.c` files, which are compiled, named from the root of the checkout with `/`. A compiler test and an app are each a
/// program of their own, with a main of their own (ADR-015, ADR-027), so their `.c` files are left out; their headers
/// are offered, as ncc offers every header under an include directory.
struct LibrarySources
{
  std::vector<std::string> names;
  std::vector<std::vector<std::uint8_t>> contents;
  std::vector<bool> isCompiled;

  LibrarySources()
  {
    const std::filesystem::path root = RepositoryRoot();
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "Apps"))
    {
      const bool isHeader = entry.path().extension() == ".h";
      const bool isLibrary = entry.path().parent_path().filename() == "Libc" && entry.path().extension() == ".c";
      if (entry.is_regular_file() && (isHeader || isLibrary))
      {
        files.push_back(entry.path());
      }
    }
    std::sort(files.begin(), files.end());
    for (const std::filesystem::path& file : files)
    {
      std::ifstream stream(file, std::ios::binary);
      contents.emplace_back(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
      names.push_back(std::filesystem::relative(file, root).generic_string());
      isCompiled.push_back(file.extension() == ".c");
    }
  }
};

inline const LibrarySources& Library()
{
  static const LibrarySources LIBRARY;
  return LIBRARY;
}

inline constexpr std::string_view INCLUDE_DIRECTORIES[] = {"Apps/Libc", "Apps"};

/// Compiles `_programs` (each a name and its text) with the library.
inline std::expected<NccCore::CompileOutput, NccCore::CompileFailure>
CompileWithLibrary(const std::vector<std::pair<std::string_view, std::string_view>>& _programs,
                   const NccCore::CompileOptions& _options = {})
{
  const LibrarySources& library = Library();
  std::vector<NccCore::SourceFile> sources;
  sources.reserve(_programs.size() + library.names.size());
  for (const auto& [name, text] : _programs)
  {
    sources.push_back(NccCore::SourceFile{name, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()), true});
  }
  for (std::size_t index = 0; index < library.names.size(); ++index)
  {
    sources.push_back(NccCore::SourceFile{library.names[index], library.contents[index], library.isCompiled[index]});
  }
  NccCore::CompileOptions options = _options;
  options.includeDirectories = INCLUDE_DIRECTORIES;
  return NccCore::Compile(sources, options);
}

/// Reads one little-endian number of `_bytes` bytes.
inline std::uint64_t ReadLittle(std::span<const std::uint8_t> _bytes, std::size_t _at, std::size_t _count)
{
  std::uint64_t value = 0;
  for (std::size_t index = 0; index < _count; ++index)
  {
    value |= std::uint64_t{_bytes[_at + index]} << (8 * index);
  }
  return value;
}

/// Compiles the programs with the library and runs main with `_arguments`, each ended by a zero byte.
inline ProgramRun RunProgramFiles(const std::vector<std::pair<std::string_view, std::string_view>>& _programs,
                                  const std::vector<std::string>& _arguments = {"program"}, const NccCore::CompileOptions& _options = {})
{
  ProgramRun run;
  std::expected<NccCore::CompileOutput, NccCore::CompileFailure> compiled = CompileWithLibrary(_programs, _options);
  if (!compiled)
  {
    run.error = compiled.error().First();
    return run;
  }
  run.component = compiled->component;
  std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(run.component);
  if (!component)
  {
    run.end = ProgramEnd::NotVerified;
    run.verifyError = component.error();
    return run;
  }

  // The console is the one import a program has; NcProgram the interface it exports.
  std::vector<Runtime::ProvidedInterface> provided;
  std::vector<Runtime::ImportBinding> imports;
  std::uint32_t programIndex = 0xFFFFFFFFu;
  const std::span<const Runtime::ComponentInterface> interfaces = component->Interfaces();
  for (std::uint32_t index = 0; index < interfaces.size(); ++index)
  {
    if (interfaces[index].role == PCode::InterfaceRole::Imported)
    {
      imports.push_back(Runtime::ImportBinding{Runtime::ImportTarget::Provided, static_cast<std::uint32_t>(provided.size()), 0});
      provided.push_back(Runtime::ProvidedInterface{interfaces[index].hash, 1u << 20u});
    }
    else if (interfaces[index].role == PCode::InterfaceRole::Exported)
    {
      programIndex = index;
    }
  }
  std::vector<std::uint8_t> memory(component->Header().memoryBytes, 0);
  const Runtime::InstanceComponent member{&*component, memory, imports};
  std::expected<Runtime::Instance, Runtime::StartFault> instance =
    Runtime::Instance::Start(std::span(&member, 1), provided, Runtime::InstanceLimits{TEST_FRAME_SLOTS_MAX});
  if (!instance || programIndex == 0xFFFFFFFFu)
  {
    run.end = ProgramEnd::NotStarted;
    return run;
  }

  std::vector<std::uint8_t> message(4, 0);
  for (const std::string& argument : _arguments)
  {
    message.insert(message.end(), argument.begin(), argument.end());
    message.push_back(0);
  }
  const auto argumentBytes = static_cast<std::uint32_t>(message.size() - 4);
  for (std::size_t index = 0; index < 4; ++index)
  {
    message[index] = static_cast<std::uint8_t>(argumentBytes >> (8 * index));
  }
  PCode::Detail detail = PCode::Detail::None;
  if (instance->Call(0, programIndex, 0, message, detail) != Runtime::EnterStatus::Entered)
  {
    run.end = ProgramEnd::NotStarted;
    return run;
  }
  while (true)
  {
    const std::uint64_t left = PROGRAM_STEPS_MAX - std::min(PROGRAM_STEPS_MAX, instance->StepCount());
    if (left == 0)
    {
      run.end = ProgramEnd::Hung;
      return run;
    }
    const Runtime::RunResult result = instance->Run(left);
    switch (result.status)
    {
    case Runtime::RunStatus::CallsOut:
    {
      // NcConsoleWrite: the stream as 4 bytes, then the bytes as a count of 4 bytes and the bytes.
      const Runtime::OutgoingCall call = instance->PendingCall();
      const std::uint64_t stream = ReadLittle(call.message, 0, 4);
      const std::uint64_t count = ReadLittle(call.message, 4, 4);
      std::string& target = stream == 2 ? run.errorOutput : run.output;
      target.append(reinterpret_cast<const char*>(call.message.data()) + 8, count);
      if (instance->AnswerPending(PCode::Outcome::Done, 0, {}) != Runtime::AnswerStatus::Delivered)
      {
        run.end = ProgramEnd::NotStarted;
        return run;
      }
      continue;
    }
    case Runtime::RunStatus::Returned:
      run.end = ProgramEnd::Returned;
      run.status = static_cast<std::int32_t>(ReadLittle(instance->AnswerBytes(), 0, 4));
      return run;
    case Runtime::RunStatus::Ended:
      run.end = ProgramEnd::Ended;
      run.status = static_cast<std::int64_t>(result.value);
      return run;
    case Runtime::RunStatus::Faulted:
      run.end = ProgramEnd::Faulted;
      run.fault = result.fault;
      return run;
    case Runtime::RunStatus::Paused:
      continue;
    case Runtime::RunStatus::NotInCall:
      run.end = ProgramEnd::NotStarted;
      return run;
    }
  }
}

inline ProgramRun RunProgram(std::string_view _text, const std::vector<std::string>& _arguments = {"program"})
{
  return RunProgramFiles({{"Program.c", _text}}, _arguments);
}

} // namespace Neuron::NccCoreTests
