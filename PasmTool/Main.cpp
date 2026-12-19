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
#include <cstdio>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{

constexpr int EXIT_DONE = 0;
constexpr int EXIT_NOT_RUN = 1;
constexpr int EXIT_REFUSED = 2;

// Files are read and written through std::filebuf and messages through <cstdio>, and not through the stream
// classes: a stream can be told to report a failure by throwing, and nothing here throws (ADR-002).

// A file's bytes as they are, in one direction. MSVC's open modes are plain ints, so they are joined as unsigned.
[[nodiscard]] std::ios::openmode BinaryMode(std::ios::openmode _direction) noexcept
{
  return static_cast<std::ios::openmode>(static_cast<unsigned>(_direction) | static_cast<unsigned>(std::ios::binary));
}

void Say(std::string_view _what, const char* _path)
{
  std::fprintf(stderr, "PasmTool: %.*s %s\n", static_cast<int>(_what.size()), _what.data(), _path);
}

// Reads a whole file, and no more of it than `_maxBytes`. False when it can't be opened or read, or is larger.
[[nodiscard]] bool ReadFile(const char* _path, std::size_t _maxBytes, std::string& _outBytes)
{
  std::filebuf file;
  if (file.open(_path, BinaryMode(std::ios::in)) == nullptr)
  {
    Say("can't open", _path);
    return false;
  }
  // The size first, so that nothing is allocated for a file larger than the assembler takes (AGENTS.md R16).
  const std::streamoff sizeBytes = file.pubseekoff(0, std::ios::end, std::ios::in);
  if (sizeBytes < 0 || std::streamoff(file.pubseekpos(0, std::ios::in)) != 0)
  {
    Say("can't read", _path);
    return false;
  }
  if (static_cast<std::uintmax_t>(sizeBytes) > _maxBytes)
  {
    Say("is larger than the assembler takes:", _path);
    return false;
  }
  std::string bytes(static_cast<std::size_t>(sizeBytes), '\0');
  if (file.sgetn(bytes.data(), sizeBytes) != sizeBytes)
  {
    Say("can't read", _path);
    return false;
  }
  _outBytes = std::move(bytes);
  return true;
}

[[nodiscard]] bool WriteFile(const char* _path, std::string_view _bytes)
{
  std::filebuf file;
  const std::streamsize sizeBytes = static_cast<std::streamsize>(_bytes.size());
  // Each step is tried even after one failed, so that the file is closed whatever happened.
  const bool isOpen = file.open(_path, BinaryMode(std::ios::out)) != nullptr;
  const bool isWritten = isOpen && file.sputn(_bytes.data(), sizeBytes) == sizeBytes;
  const bool isClosed = isOpen && file.close() != nullptr;
  if (!isWritten || !isClosed)
  {
    Say("can't write", _path);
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
    // The file and the line as Visual Studio reads them from a tool's output: file(line): what.
    const std::string_view what = Neuron::Assembler::Describe(component.error().fault);
    if (component.error().line != 0)
    {
      std::fprintf(stderr, "%s(%u): %.*s\n", _textPath, component.error().line, static_cast<int>(what.size()), what.data());
    }
    else
    {
      std::fprintf(stderr, "%s: %.*s\n", _textPath, static_cast<int>(what.size()), what.data());
    }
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
    const std::string_view what = Neuron::Assembler::Describe(text.error());
    std::fprintf(stderr, "%s: %.*s\n", _componentPath, static_cast<int>(what.size()), what.data());
    return EXIT_REFUSED;
  }
  if (_textPath == nullptr)
  {
    (void)std::fwrite(text->data(), 1, text->size(), stdout);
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
    std::fprintf(stderr, "%s: the text does not assemble to the same bytes, so no verifier accepts this component\n", _componentPath);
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
  (void)std::fputs("PasmTool assemble <text.pasm> <component>\n"
                   "PasmTool print <component> [<text.pasm>]\n",
                   stderr);
  return EXIT_NOT_RUN;
}
