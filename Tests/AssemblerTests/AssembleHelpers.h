// Tests/AssemblerTests/AssembleHelpers.h
//
// What the tests of the assembler do with a text: assemble it, and look into the component that comes back through
// the readers in PCode, which the assembler does not use to write it.
#pragma once

#include "CppUnitTest.h"
#include "Tools/Assembler/Assembler.h"
#include "CoreLibrary/LittleEndian.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceSection.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::AssemblerTests
{

using Bytes = std::vector<std::uint8_t>;

/// The component a text assembles to. Fails the test when the assembler refuses the text.
inline Bytes AssembleText(std::string_view _text)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto component = Assembler::Assemble(_text);
  if (!component.has_value())
  {
    Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(component.error().fault), L"the text must assemble");
    return {};
  }
  return *component;
}

/// The text is refused, with this fault, on this line.
inline void ExpectFault(Assembler::AssembleFault _expected, std::uint32_t _line, std::string_view _text)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto component = Assembler::Assemble(_text);
  Assert::IsFalse(component.has_value(), L"the text must be refused");
  if (!component.has_value())
  {
    Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(component.error().fault));
    Assert::AreEqual(_line, component.error().line);
  }
}

inline PCode::ComponentHeader HeaderOf(const Bytes& _file)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  PCode::ComponentHeader header{};
  Assert::IsTrue(PCode::ReadComponentHeader(_file, header));
  return header;
}

inline PCode::ComponentLayout LayoutOf(const Bytes& _file)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  PCode::ComponentLayout layout{};
  Assert::IsTrue(PCode::ComputeComponentLayout(HeaderOf(_file), layout));
  Assert::AreEqual(std::uint64_t{_file.size()}, layout.fileBytes);
  return layout;
}

/// The instruction at this index of the code section.
inline std::uint64_t CodeWord(const Bytes& _file, std::size_t _index)
{
  return CoreLibrary::LoadLe64(&_file[static_cast<std::size_t>(LayoutOf(_file).codeOffset) + _index * PCode::INSTRUCTION_BYTES]);
}

/// The entry at this index of the constants section.
inline std::uint64_t ConstantAt(const Bytes& _file, std::size_t _index)
{
  return CoreLibrary::LoadLe64(&_file[static_cast<std::size_t>(LayoutOf(_file).constantsOffset) + _index * PCode::CONSTANT_BYTES]);
}

inline PCode::FunctionRecord FunctionAt(const Bytes& _file, std::size_t _index)
{
  return PCode::LoadFunctionRecord(
    &_file[static_cast<std::size_t>(LayoutOf(_file).functionsOffset) + _index * PCode::FUNCTION_RECORD_BYTES]);
}

inline std::uint32_t ExportAt(const Bytes& _file, std::size_t _index)
{
  return CoreLibrary::LoadLe32(&_file[static_cast<std::size_t>(LayoutOf(_file).exportsOffset) + _index * PCode::EXPORT_ENTRY_BYTES]);
}

inline Bytes ImageOf(const Bytes& _file)
{
  const std::span<const std::uint8_t> image =
    std::span<const std::uint8_t>(_file).subspan(static_cast<std::size_t>(LayoutOf(_file).memoryImageOffset));
  return {image.begin(), image.end()};
}

/// The entries of the interface section. They are views of `_file`.
inline std::vector<PCode::InterfaceSectionEntry> InterfacesOf(const Bytes& _file)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  std::vector<PCode::InterfaceSectionEntry> entries;
  const std::span<const std::uint8_t> section = std::span<const std::uint8_t>(_file).subspan(
    static_cast<std::size_t>(LayoutOf(_file).interfaceOffset), static_cast<std::size_t>(HeaderOf(_file).interfaceBytes));
  Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(PCode::ReadInterfaceSection(section, entries)));
  return entries;
}

/// One interface's description, read back. Fails the test when the reader refuses it.
inline PCode::InterfaceDescription DescriptionOf(const PCode::InterfaceSectionEntry& _entry)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  PCode::InterfaceDescription description;
  Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(PCode::ReadInterfaceDescription(_entry.description, description)));
  return description;
}

inline std::string_view TextOf(std::span<const std::uint8_t> _bytes)
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the bytes of a name read as its characters
  return {reinterpret_cast<const char*>(_bytes.data()), _bytes.size()};
}

} // namespace Neuron::AssemblerTests
