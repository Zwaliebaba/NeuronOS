// Tools/PasmTool/Main.cpp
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
#include "Tools/Assembler/Assembler.h"
#include "Tools/Assembler/Printer.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{

constexpr int EXIT_DONE = 0;
constexpr int EXIT_NOT_RUN = 1;
constexpr int EXIT_REFUSED = 2;

// Files are read and written through <cstdio>, and not through the stream classes or std::filebuf: a stream can be
// told to report a failure by throwing and a filebuf asks the locale for a facet, which throws when there is none,
// and nothing here throws (ADR-002).

constexpr std::size_t READ_CHUNK_BYTES = 65536;

void Say(std::string_view _what, const char* _path)
{
  std::fprintf(stderr, "PasmTool: %.*s %s\n", static_cast<int>(_what.size()), _what.data(), _path);
}

// Opens a file for its bytes as they are. Null when it can't be opened.
[[nodiscard]] std::FILE* OpenFile(const char* _path, const char* _mode) noexcept
{
  std::FILE* file = nullptr;
  return fopen_s(&file, _path, _mode) == 0 ? file : nullptr;
}

// Reads a whole file, and no more of it than `_maxBytes`. False when it can't be opened or read, or is larger.
[[nodiscard]] bool ReadFile(const char* _path, std::size_t _maxBytes, std::string& _outBytes)
{
  std::FILE* file = OpenFile(_path, "rb");
  if (file == nullptr)
  {
    Say("can't open", _path);
    return false;
  }
  // A chunk at a time, so that what is allocated follows what was read and never a size the file claims, and so
  // that reading stops one chunk past what the assembler takes (AGENTS.md R16).
  std::string bytes;
  bool isWhole = false;
  while (bytes.size() <= _maxBytes)
  {
    const std::size_t sizeBefore = bytes.size();
    bytes.resize(sizeBefore + READ_CHUNK_BYTES);
    const std::size_t readBytes = std::fread(bytes.data() + sizeBefore, 1, READ_CHUNK_BYTES, file);
    bytes.resize(sizeBefore + readBytes);
    if (readBytes < READ_CHUNK_BYTES)
    {
      isWhole = std::ferror(file) == 0;
      break;
    }
  }
  (void)std::fclose(file);
  if (bytes.size() > _maxBytes)
  {
    Say("is larger than the assembler takes:", _path);
    return false;
  }
  if (!isWhole)
  {
    Say("can't read", _path);
    return false;
  }
  _outBytes = std::move(bytes);
  return true;
}

[[nodiscard]] bool WriteFile(const char* _path, std::string_view _bytes)
{
  std::FILE* file = OpenFile(_path, "wb");
  if (file == nullptr)
  {
    Say("can't write", _path);
    return false;
  }
  // The file is closed whatever the write did, and a close that fails is a write that failed.
  const bool isWritten = std::fwrite(_bytes.data(), 1, _bytes.size(), file) == _bytes.size();
  const bool isClosed = std::fclose(file) == 0;
  if (!isWritten || !isClosed)
  {
    // Half a file is not left behind for a later step of a build to find and take for the whole.
    (void)std::remove(_path);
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
    const bool isWritten = std::fwrite(text->data(), 1, text->size(), stdout) == text->size();
    if (!isWritten || std::fflush(stdout) != 0)
    {
      Say("can't write", "the text to the console");
      return EXIT_NOT_RUN;
    }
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
  // Writing over what was read loses the source for good. Two spellings of one path are not told apart here: this
  // catches the slip of naming one file twice.
  if (arguments.size() == 4 && std::string_view(arguments[2]) == std::string_view(arguments[3]))
  {
    Say("would write over its own input:", arguments[2]);
    return EXIT_NOT_RUN;
  }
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
