// Tests/NccCoreTests/CompilerTest.h
//
// A compiler test as a file: a program in Apps/CompilerTests/ whose leading comment says what it prints and the status
// it ends with (ADR-015). Build/RunReferenceTests.py reads the same lines and builds the same file with the reference
// compiler; this reads them for ncc's side, so ncc and the reference agree through them. The grammar is the one that
// script's docstring states, and the two readers keep to it.
#pragma once

#include "Tests/NccCoreTests/RunProgram.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCoreTests
{

/// Where the compiler tests are, from the root of the checkout.
inline constexpr std::string_view COMPILER_TESTS_DIRECTORY = "Apps/CompilerTests";

/// The largest status a compiler test may expect: a process on the reference machine reports eight bits.
inline constexpr std::int64_t COMPILER_TEST_STATUS_MAX = 255;

struct CompilerTest
{
  std::string name; // from the root of the checkout, with `/`
  std::string text;
  std::vector<std::string> arguments{"program"}; // the program's own name first, as the reference script passes it
  std::int64_t status = -1;
  std::string output;
  std::string problem; // what is wrong with the leading comment; empty when nothing is
};

/// Reads one `// expect key: value` line into `_test`, or says what is wrong with it.
inline void ReadExpectation(std::string_view _line, CompilerTest& _test)
{
  constexpr std::string_view PREFIX = "// expect ";
  const std::string_view rest = _line.substr(PREFIX.size());
  const std::size_t colon = rest.find(':');
  const std::string_view key = rest.substr(0, colon == std::string_view::npos ? rest.size() : colon);
  std::string_view value = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
  const bool wellFormed = colon != std::string_view::npos && (value.empty() || value.front() == ' ');
  if (!value.empty())
  {
    value.remove_prefix(1);
  }
  if (!wellFormed)
  {
    _test.problem = "an expectation it cannot read: " + std::string(_line);
    return;
  }
  if (key == "arguments")
  {
    std::size_t start = 0;
    while (start < value.size())
    {
      const std::size_t space = std::min(value.find(' ', start), value.size());
      _test.arguments.emplace_back(value.substr(start, space - start));
      start = space + 1;
    }
  }
  else if (key == "status")
  {
    std::int64_t status = 0;
    const bool digits =
      !value.empty() && value.size() <= 3 && std::all_of(value.begin(), value.end(), [](char _c) { return _c >= '0' && _c <= '9'; });
    for (const char c : value)
    {
      status = status * 10 + (c - '0');
    }
    if (!digits || status > COMPILER_TEST_STATUS_MAX || _test.status >= 0)
    {
      _test.problem = "a status that is missing a number from 0 to 255, or given twice";
      return;
    }
    _test.status = status;
  }
  else if (key == "output")
  {
    _test.output.append(value);
    _test.output.push_back('\n');
  }
  else
  {
    _test.problem = "an expectation it cannot read: " + std::string(_line);
  }
}

/// Reads a compiler test: the program, and what its leading comment expects.
inline CompilerTest ReadCompilerTest(const std::filesystem::path& _file)
{
  CompilerTest test;
  test.name = std::filesystem::relative(_file, RepositoryRoot()).generic_string();
  std::ifstream stream(_file, std::ios::binary);
  test.text.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
  std::size_t start = 0;
  while (start < test.text.size() && test.problem.empty())
  {
    const std::size_t end = std::min(test.text.find('\n', start), test.text.size());
    const std::string_view line = std::string_view(test.text).substr(start, end - start);
    if (!line.starts_with("//"))
    {
      break;
    }
    if (line.starts_with("// expect"))
    {
      ReadExpectation(line, test);
    }
    start = end + 1;
  }
  if (test.problem.empty() && test.status < 0)
  {
    test.problem = "no status";
  }
  return test;
}

/// Every compiler test, in the order of their names.
inline std::vector<CompilerTest> CompilerTests()
{
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::directory_iterator(RepositoryRoot() / COMPILER_TESTS_DIRECTORY))
  {
    if (entry.is_regular_file() && entry.path().extension() == ".c")
    {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  std::vector<CompilerTest> tests;
  tests.reserve(files.size());
  for (const std::filesystem::path& file : files)
  {
    tests.push_back(ReadCompilerTest(file));
  }
  return tests;
}

} // namespace Neuron::NccCoreTests
