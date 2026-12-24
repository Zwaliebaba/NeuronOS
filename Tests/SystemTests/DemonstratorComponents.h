// Tests/SystemTests/DemonstratorComponents.h
//
// The demonstrator's components, compiled by ncc's library from Apps/ in this checkout, as the solution compiles
// them (ADR-027). They are compiled here and not read from the build's output, because Asan builds no app.
#pragma once

#include "CppUnitTest.h"

#include "Tools/NccCore/Compiler.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::SystemTests
{

/// R8: a public aggregate, so plain fields.
struct DemonstratorComponents
{
  std::vector<std::uint8_t> tally;
  std::vector<std::uint8_t> ledger;
  std::vector<std::uint8_t> caller;
  std::vector<std::uint8_t> board; // the tally's view, which takes the caller's place
};

/// A source file that is in no directory: one a test has written.
/// R8: a public aggregate, so plain fields.
struct WrittenSource
{
  std::string_view name; // from the root of the checkout, with `/`
  std::string_view text;
  bool isCompiled = true;
};

/// Compiles the one `.c` file of an app with the library and every header under Apps/, each named from the root of the
/// checkout with `/`. An app that has no directory is made of the sources written for it alone.
inline std::vector<std::uint8_t> CompileApp(std::string_view _app, std::span<const WrittenSource> _written = {})
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const std::filesystem::path root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "Apps"))
  {
    const std::filesystem::path& file = entry.path();
    const bool isCompiled =
      file.extension() == ".c" && (file.parent_path() == root / "Apps" / "Libc" || file.parent_path() == root / "Apps" / _app);
    if (entry.is_regular_file() && (isCompiled || file.extension() == ".h"))
    {
      files.push_back(file);
    }
  }
  std::ranges::sort(files);

  std::vector<std::string> names;
  std::vector<std::vector<std::uint8_t>> contents;
  names.reserve(files.size());
  contents.reserve(files.size());
  for (const std::filesystem::path& file : files)
  {
    std::ifstream stream(file, std::ios::binary);
    names.push_back(std::filesystem::relative(file, root).generic_string());
    contents.emplace_back(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
  }
  std::vector<NccCore::SourceFile> sources;
  sources.reserve(files.size());
  for (std::size_t index = 0; index < files.size(); ++index)
  {
    sources.push_back(NccCore::SourceFile{names[index], contents[index], files[index].extension() == ".c"});
  }
  std::vector<std::vector<std::uint8_t>> written;
  written.reserve(_written.size());
  for (const WrittenSource& source : _written)
  {
    written.emplace_back(source.text.begin(), source.text.end());
    sources.push_back(NccCore::SourceFile{source.name, written.back(), source.isCompiled});
  }
  constexpr std::string_view INCLUDE_DIRECTORIES[] = {"Apps/Libc", "Apps"};
  NccCore::CompileOptions options;
  options.includeDirectories = INCLUDE_DIRECTORIES;
  const auto compiled = NccCore::Compile(sources, options);
  Assert::IsTrue(compiled.has_value(), L"ncc must build the app");
  return compiled ? compiled->component : std::vector<std::uint8_t>{};
}

inline const DemonstratorComponents& Demonstrator()
{
  static const DemonstratorComponents COMPONENTS{
    .tally = CompileApp("Tally"), .ledger = CompileApp("Ledger"), .caller = CompileApp("Caller"), .board = CompileApp("Board")};
  return COMPONENTS;
}

} // namespace Neuron::SystemTests
