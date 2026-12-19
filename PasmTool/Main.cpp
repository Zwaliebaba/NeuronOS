// PasmTool/Main.cpp
//
// The front of the assembler (AGENTS.md §2, R13): the one place here that reads and writes files. It hands the
// bytes of a file to the Assembler library, which touches no platform, and writes what comes back.
//
//   PasmTool assemble <text.pasm> <component>   turns P-code's text form into a component
//   PasmTool print <component> [<text.pasm>]    prints a component back as text, to the console if no file is named
//
// It ends with 0 when it did what was asked, 1 when it was asked wrongly or a file could not be read or written,
// and 2 when the assembler refused the input.
#include "pch.h"
#include "Assembler/Assembler.h"
#include "Assembler/Printer.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{

constexpr int EXIT_DONE = 0;
constexpr int EXIT_NOT_RUN = 1;
constexpr int EXIT_REFUSED = 2;

// Reads a whole file, and no more of it than `_maxBytes`. False when it can't be opened or read, or is larger.
[[nodiscard]] bool ReadFile(const char* _path, std::size_t _maxBytes, std::string& _outBytes)
{
  std::ifstream file(_path, std::ios::binary);
  if (!file)
  {
    std::cerr << "PasmTool: can't open " << _path << '\n';
    return false;
  }
  constexpr std::size_t CHUNK_BYTES = 65536;
  std::string bytes;
  while (file)
  {
    const std::size_t before = bytes.size();
    bytes.resize(before + CHUNK_BYTES);
    file.read(bytes.data() + before, static_cast<std::streamsize>(CHUNK_BYTES));
    bytes.resize(before + static_cast<std::size_t>(file.gcount()));
    if (bytes.size() > _maxBytes)
    {
      std::cerr << "PasmTool: " << _path << " is larger than the assembler takes\n";
      return false;
    }
  }
  if (!file.eof())
  {
    std::cerr << "PasmTool: can't read " << _path << '\n';
    return false;
  }
  _outBytes = std::move(bytes);
  return true;
}

[[nodiscard]] bool WriteFile(const char* _path, std::string_view _bytes)
{
  std::ofstream file(_path, std::ios::binary | std::ios::trunc);
  file.write(_bytes.data(), static_cast<std::streamsize>(_bytes.size()));
  file.close();
  if (!file)
  {
    std::cerr << "PasmTool: can't write " << _path << '\n';
    return false;
  }
  return true;
}

[[nodiscard]] std::span<const std::uint8_t> AsBytes(std::string_view _text) noexcept
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a file's characters read as the bytes they are
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

[[nodiscard]] std::string_view AsText(std::span<const std::uint8_t> _bytes) noexcept
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes written as the characters of a file
  return {reinterpret_cast<const char*>(_bytes.data()), _bytes.size()};
}

[[nodiscard]] int AssembleFile(const char* _textPath, const char* _componentPath)
{
  std::string text;
  if (!ReadFile(_textPath, Neuron::Assembler::ASSEMBLER_TEXT_BYTES_MAX, text))
  {
    return EXIT_NOT_RUN;
  }
  const auto component = Neuron::Assembler::Assemble(text);
  if (!component.has_value())
  {
    std::cerr << _textPath;
    if (component.error().line != 0)
    {
      std::cerr << '(' << component.error().line << ')';
    }
    std::cerr << ": " << Neuron::Assembler::Describe(component.error().fault) << '\n';
    return EXIT_REFUSED;
  }
  return WriteFile(_componentPath, AsText(*component)) ? EXIT_DONE : EXIT_NOT_RUN;
}

[[nodiscard]] int PrintFile(const char* _componentPath, const char* _textPath)
{
  std::string component;
  if (!ReadFile(_componentPath, Neuron::Assembler::ASSEMBLER_COMPONENT_BYTES_MAX, component))
  {
    return EXIT_NOT_RUN;
  }
  const auto text = Neuron::Assembler::Print(AsBytes(component));
  if (!text.has_value())
  {
    std::cerr << _componentPath << ": " << Neuron::Assembler::Describe(text.error()) << '\n';
    return EXIT_REFUSED;
  }
  if (_textPath == nullptr)
  {
    std::cout << *text;
  }
  else if (!WriteFile(_textPath, *text))
  {
    return EXIT_NOT_RUN;
  }

  // The test the tool runs on itself: what it printed must assemble to the bytes it was given. A component the
  // verifier accepts has one spelling, so one that fails this is one the verifier refuses.
  const auto again = Neuron::Assembler::Assemble(*text);
  if (!again.has_value() || !std::ranges::equal(*again, AsBytes(component)))
  {
    std::cerr << _componentPath << ": the text does not assemble to the same bytes, so no verifier accepts this component\n";
    return EXIT_REFUSED;
  }
  return EXIT_DONE;
}

} // namespace

int main(int _argc, char** _argv)
{
  const std::span<char*> arguments(_argv, static_cast<std::size_t>(_argc));
  const std::string_view command = arguments.size() > 1 ? arguments[1] : "";
  if (command == "assemble" && arguments.size() == 4)
  {
    return AssembleFile(arguments[2], arguments[3]);
  }
  if (command == "print" && (arguments.size() == 3 || arguments.size() == 4))
  {
    return PrintFile(arguments[2], arguments.size() == 4 ? arguments[3] : nullptr);
  }
  std::cerr << "PasmTool assemble <text.pasm> <component>\n"
               "PasmTool print <component> [<text.pasm>]\n";
  return EXIT_NOT_RUN;
}
