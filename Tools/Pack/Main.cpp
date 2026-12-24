// Tools/Pack/Main.cpp
//
// Packs the components of an app into the one file that `HandIn` brings into an installation (ADR-142). It is the one
// place of the packing that reads and writes files (AGENTS.md R13).
//
//   Pack <package> <name> <version> <mark> <component>...
//
// <mark> is 64 hexadecimal digits, the same for every version of the app, or `new` for its first one: then a random one
// is made and printed, to be used from then on. The package is signed by nobody, so whoever brings a later version in
// has to say which app it is a version of.
//
// It ends with 0 when the package was written, 1 when it was asked wrongly or a file could not be read or written, and
// 2 when the components make no app.
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Tools/PackCore/PackApp.h"

#include <charconv>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{

using Neuron::Crypto::Hash256;
using Neuron::PackCore::PackFault;

constexpr int EXIT_DONE = 0;
constexpr int EXIT_NOT_RUN = 1;
constexpr int EXIT_REFUSED = 2;
constexpr int ARGUMENTS_MIN = 6;

constexpr std::size_t READ_CHUNK_BYTES = 65536;

void Say(std::string_view _what, std::string_view _subject = {})
{
  std::fprintf(stderr, "Pack: %.*s %.*s\n", static_cast<int>(_what.size()), _what.data(), static_cast<int>(_subject.size()),
               _subject.data());
}

/// The path is a narrow string as the C library reads one. Null when it can't be opened.
[[nodiscard]] std::FILE* OpenFile(const char* _path, const char* _mode) noexcept
{
  std::FILE* file = nullptr;
  return fopen_s(&file, _path, _mode) == 0 ? file : nullptr;
}

/// Reads a whole file, no larger than a package may be, a chunk at a time (AGENTS.md R16).
[[nodiscard]] std::optional<std::vector<std::uint8_t>> ReadFile(const char* _path)
{
  std::FILE* file = OpenFile(_path, "rb");
  if (file == nullptr)
  {
    Say("can't open", _path);
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes;
  std::size_t readBytes = READ_CHUNK_BYTES;
  while (readBytes == READ_CHUNK_BYTES && bytes.size() <= Neuron::AppPackage::PACKAGE_BYTES_MAX)
  {
    const std::size_t sizeBefore = bytes.size();
    bytes.resize(sizeBefore + READ_CHUNK_BYTES);
    readBytes = std::fread(bytes.data() + sizeBefore, 1, READ_CHUNK_BYTES, file);
    bytes.resize(sizeBefore + readBytes);
  }
  const bool isRead = std::ferror(file) == 0 && bytes.size() <= Neuron::AppPackage::PACKAGE_BYTES_MAX;
  static_cast<void>(std::fclose(file));
  if (!isRead)
  {
    Say("can't read, or is too large:", _path);
    return std::nullopt;
  }
  return bytes;
}

[[nodiscard]] bool WriteFile(const char* _path, std::span<const std::uint8_t> _bytes)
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
    static_cast<void>(std::remove(_path)); // so that nobody takes half a package for one
    Say("can't write", _path);
    return false;
  }
  return true;
}

[[nodiscard]] std::optional<Hash256> MakeMark()
{
  Hash256 mark{};
  const auto port = Neuron::Platform::OpenPort();
  if (!port || !(*port)->FillRandom(mark))
  {
    Say("can't make a mark");
    return std::nullopt;
  }
  std::printf("The app's mark, for its later versions: ");
  for (const std::uint8_t byte : mark)
  {
    std::printf("%02x", byte);
  }
  std::printf("\n");
  return mark;
}

[[nodiscard]] std::optional<Hash256> ReadMark(std::string_view _text)
{
  Hash256 mark{};
  if (_text.size() != mark.size() * 2)
  {
    return std::nullopt;
  }
  for (std::size_t index = 0; index < mark.size(); ++index)
  {
    const std::string_view digits = _text.substr(index * 2, 2);
    const auto [end, fault] = std::from_chars(digits.data(), digits.data() + digits.size(), mark[index], 16);
    if (fault != std::errc{} || end != digits.data() + digits.size())
    {
      return std::nullopt;
    }
  }
  return mark;
}

[[nodiscard]] std::string_view Describe(PackFault _fault) noexcept
{
  switch (_fault)
  {
  case PackFault::NoComponent:
    return "there is no component";
  case PackFault::ComponentRefused:
    return "this is no component that can run:";
  case PackFault::WrongLinks:
    return "a component calls something that none of the others and nothing in NeuronCore offers, or that two of them do";
  case PackFault::NotWritten:
    break;
  }
  return "it is more than a package can hold, or its name is no name";
}

} // namespace

int main(int _argumentCount, char** _arguments)
{
  const std::span<char*> arguments(_arguments, static_cast<std::size_t>(_argumentCount));
  if (_argumentCount < ARGUMENTS_MIN)
  {
    Say("usage: Pack <package> <name> <version> <mark, or new> <component>...");
    return EXIT_NOT_RUN;
  }
  const std::string_view versionText = arguments[3];
  std::uint64_t version = 0;
  const auto [end, fault] = std::from_chars(versionText.data(), versionText.data() + versionText.size(), version);
  if (fault != std::errc{} || end != versionText.data() + versionText.size())
  {
    Say("this is no version:", versionText);
    return EXIT_NOT_RUN;
  }
  std::vector<std::vector<std::uint8_t>> files;
  for (const char* const path : arguments.subspan(ARGUMENTS_MIN - 1))
  {
    auto file = ReadFile(path);
    if (!file)
    {
      return EXIT_NOT_RUN;
    }
    files.push_back(std::move(*file));
  }
  const std::string_view markText = arguments[4];
  const std::optional<Hash256> mark = markText == "new" ? MakeMark() : ReadMark(markText);
  if (!mark)
  {
    Say("there is no mark:", markText);
    return EXIT_NOT_RUN;
  }
  const auto package = Neuron::PackCore::PackApp({.name = arguments[2], .mark = *mark, .version = version}, files);
  if (!package)
  {
    const bool isOne = package.error().fault == PackFault::ComponentRefused;
    Say(Describe(package.error().fault), isOne ? arguments[ARGUMENTS_MIN - 1 + package.error().componentIndex] : "");
    return EXIT_REFUSED;
  }
  return WriteFile(arguments[1], *package) ? EXIT_DONE : EXIT_NOT_RUN;
}
