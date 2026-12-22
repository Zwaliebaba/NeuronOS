// Tests/ComponentWriterTests/NameObjectTests.cpp
//
// The object of names and source lines (PCode/NameObject.h; ADR-098), written and read back: what each instruction's
// place is, and what the reader refuses. The first object's bytes are written out by hand, so that the writer and the
// reader are held to the layout and not only to each other.
#include "pch.h"
#include "Tools/ComponentWriter/NameWriter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ComponentWriterTests
{

namespace
{

using PCode::LineRun;
using PCode::NameObject;
using PCode::NameObjectFault;
using PCode::SourceLine;

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t BYTES_MAX = 4096;

void Put(Bytes& _bytes, std::uint64_t _value, std::size_t _byteCount)
{
  for (std::size_t index = 0; index < _byteCount; ++index)
  {
    _bytes.push_back(static_cast<std::uint8_t>(_value >> (8 * index)));
  }
}

void Put(Bytes& _bytes, std::string_view _text)
{
  _bytes.insert(_bytes.end(), _text.begin(), _text.end());
}

[[nodiscard]] NameObject Sample()
{
  NameObject names;
  names.component.fill(0xAB);
  names.files = {"A.c", "Lib/B.c"};
  names.functions.push_back({"main", false, 5, {LineRun{0, 0, 3}, LineRun{2, 1, 40}, LineRun{4, 0, 4}}});
  names.functions.push_back({"Run", true, 2, {LineRun{0, PCode::NO_SOURCE_FILE, 0}}});
  names.data.push_back({"g_count", 65536, 4});
  return names;
}

[[nodiscard]] Bytes SampleBytes()
{
  Bytes bytes{'N', 'C', 'N', 'A', 'M', 'E', 'S', 0};
  Put(bytes, 1, 4);
  Put(bytes, 0, 4);
  bytes.insert(bytes.end(), 32, 0xAB);
  Put(bytes, 2, 4);
  Put(bytes, 2, 4);
  Put(bytes, 1, 4);
  Put(bytes, 0, 4);
  Put(bytes, 3, 4);
  Put(bytes, "A.c");
  Put(bytes, 7, 4);
  Put(bytes, "Lib/B.c");
  for (const std::uint32_t value : {4u, 0u, 5u, 3u})
  {
    Put(bytes, value, 4);
  }
  Put(bytes, "main");
  for (const std::uint32_t value : {0u, 0u, 3u, 2u, 1u, 40u, 4u, 0u, 4u, 3u, 1u, 2u, 1u})
  {
    Put(bytes, value, 4);
  }
  Put(bytes, "Run");
  for (const std::uint32_t value : {0u, 0xFFFFFFFFu, 0u})
  {
    Put(bytes, value, 4);
  }
  Put(bytes, 65536, 8);
  Put(bytes, 4, 8);
  Put(bytes, 7, 4);
  Put(bytes, "g_count");
  return bytes;
}

[[nodiscard]] Bytes Written(const NameObject& _names)
{
  auto written = ComponentWriter::WriteNameObject(_names, BYTES_MAX);
  Assert::IsTrue(written.has_value());
  return *written;
}

void Refused(const Bytes& _bytes, NameObjectFault _fault)
{
  const auto read = PCode::ReadNameObject(_bytes);
  Assert::IsFalse(read.has_value());
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(read.error()));
}

void RefusedAs(const NameObject& _names, NameObjectFault _fault)
{
  Refused(Written(_names), _fault);
}

} // namespace

TEST_CLASS(NameObjectTests)
{
public:
  TEST_METHOD(TheObjectIsWrittenAsTheLayoutSaysAndReadBack)
  {
    const Bytes bytes = SampleBytes();
    Assert::IsTrue(Written(Sample()) == bytes);
    const auto read = PCode::ReadNameObject(bytes);
    Assert::IsTrue(read.has_value());
    Assert::IsTrue(read->component == Sample().component);
    Assert::AreEqual(std::size_t{1}, read->data.size());
    Assert::IsTrue(read->data[0].name == "g_count" && read->data[0].address == 65536);
    Assert::IsTrue(Written(*read) == bytes);
  }

  TEST_METHOD(AFaultsPlaceGivesItsFunctionFileAndLine)
  {
    const Bytes bytes = SampleBytes();
    const auto names = PCode::ReadNameObject(bytes);
    Assert::IsTrue(names.has_value());
    const std::vector<std::pair<std::string_view, std::uint32_t>> expected{
      {"A.c", 3}, {"A.c", 3}, {"Lib/B.c", 40}, {"Lib/B.c", 40}, {"A.c", 4}};
    for (std::uint32_t instruction = 0; instruction < expected.size(); ++instruction)
    {
      SourceLine line;
      Assert::IsTrue(PCode::FindSourceLine(*names, 1, instruction, line));
      Assert::IsTrue(line.function == "main" && !line.isExportEntry);
      Assert::IsTrue(line.file == expected[instruction].first);
      Assert::AreEqual(expected[instruction].second, line.line);
    }
    SourceLine line;
    Assert::IsTrue(PCode::FindSourceLine(*names, 2, 1, line));
    Assert::IsTrue(line.function == "Run" && line.isExportEntry && line.file.empty() && line.line == 0);
  }

  TEST_METHOD(APlaceTheObjectDoesNotHaveIsNotFound)
  {
    const NameObject names = Sample();
    SourceLine line;
    line.function = "untouched";
    Assert::IsFalse(PCode::FindSourceLine(names, 0, 0, line));
    Assert::IsFalse(PCode::FindSourceLine(names, 3, 0, line));
    Assert::IsFalse(PCode::FindSourceLine(names, 1, 5, line));
    Assert::IsTrue(line.function == "untouched");
  }

  TEST_METHOD(EveryCutIsRefused)
  {
    const Bytes bytes = SampleBytes();
    for (std::size_t length = 0; length < bytes.size(); ++length)
    {
      Assert::IsFalse(PCode::ReadNameObject(std::span(bytes).first(length)).has_value());
    }
  }

  TEST_METHOD(WhatTheLayoutDoesNotAllowIsRefused)
  {
    Bytes bytes = SampleBytes();
    bytes[0] = 'X';
    Refused(bytes, NameObjectFault::NotANameObject);
    bytes = SampleBytes();
    bytes[8] = 2;
    Refused(bytes, NameObjectFault::UnsupportedVersion);
    bytes = SampleBytes();
    bytes[12] = 1;
    Refused(bytes, NameObjectFault::NotZero);
    bytes = SampleBytes();
    bytes.push_back(0);
    Refused(bytes, NameObjectFault::TrailingBytes);

    // A count that asks for more than is there is refused before room is made for it.
    for (const std::size_t countAt : {std::size_t{48}, std::size_t{52}, std::size_t{56}})
    {
      bytes = SampleBytes();
      std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(countAt), 4, std::uint8_t{0xFF});
      Refused(bytes, NameObjectFault::Truncated);
    }
  }

  TEST_METHOD(ANameThatCannotBePrintedIsRefused)
  {
    for (const std::string_view name : {std::string_view(""), std::string_view("a\x1b[2J"), std::string_view("a\nb"),
                                        std::string_view("a\x7f"), std::string_view("a\xc2\x9b")})
    {
      NameObject names = Sample();
      names.files[0] = name;
      RefusedAs(names, NameObjectFault::BadName);
      names = Sample();
      names.functions[0].name = name;
      RefusedAs(names, NameObjectFault::BadName);
      names = Sample();
      names.data[0].name = name;
      RefusedAs(names, NameObjectFault::BadName);
    }
    NameObject names = Sample();
    names.files[0] = "Caf\xc3\xa9.c";
    Assert::IsTrue(PCode::ReadNameObject(Written(names)).has_value());
  }

  TEST_METHOD(RunsThatDoNotCoverAFunctionOnceAreRefused)
  {
    const std::vector<std::vector<LineRun>> runs{{},                                                     // no run for five instructions
                                                 {LineRun{1, 0, 3}},                                     // the first instruction has none
                                                 {LineRun{0, 0, 3}, LineRun{0, 0, 4}},                   // two begin at one instruction
                                                 {LineRun{0, 0, 3}, LineRun{3, 0, 4}, LineRun{2, 0, 5}}, // out of order
                                                 {LineRun{0, 0, 3}, LineRun{1, 0, 3}},                   // one line in two runs
                                                 {LineRun{0, 0, 3}, LineRun{5, 0, 4}},                   // past the end
                                                 {LineRun{0, 2, 3}},                                     // no such file
                                                 {LineRun{0, 0, 0}},                                     // a file and no line
                                                 {LineRun{0, PCode::NO_SOURCE_FILE, 3}}};                // a line and no file
    for (const std::vector<LineRun>& wrong : runs)
    {
      NameObject names = Sample();
      names.functions[0].runs = wrong;
      RefusedAs(names, NameObjectFault::BadRuns);
    }
  }

  TEST_METHOD(DataOutOfOrderAreRefused)
  {
    NameObject names = Sample();
    names.data.push_back({"g_before", 65535, 1});
    RefusedAs(names, NameObjectFault::BadData);
  }

  TEST_METHOD(AnObjectLargerThanItsCeilingIsNotWritten)
  {
    const auto written = ComponentWriter::WriteNameObject(Sample(), SampleBytes().size() - 1);
    Assert::IsFalse(written.has_value());
    Assert::IsTrue(written.error().fault == ComponentWriter::WriteFault::TooLarge);
  }
};

} // namespace Neuron::ComponentWriterTests
