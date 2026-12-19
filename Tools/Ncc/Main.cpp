// Tools/Ncc/Main.cpp
//
// The front of the compiler, the `ncc` command (AGENTS.md §2, R13): the one place here that reads and writes files.
// It hands the bytes of the sources to the NccCore library, which touches no platform, and writes what comes back.
//
//   Ncc <component> <source.c>... [-I <directory>]...
//
// Each source named is a translation unit. Every `.h` file under an include directory is offered to `#include`,
// and the directories are searched in the order given. A file is named by its path as written, with `/` between
// its parts, so an include directory is a prefix of the names of the files under it ([`Design/Compiler.md`]).
//
// It ends with 0 when it did what was asked, 1 when it was asked wrongly or a file could not be read or written,
// and 2 when the compiler refused the sources.
#include "pch.h"
#include "Tools/NccCore/Compiler.h"

#include <cstddef>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

constexpr int EXIT_DONE = 0;
constexpr int EXIT_NOT_RUN = 1;
constexpr int EXIT_REFUSED = 2;

// Files are read and written through <cstdio>, and not through the stream classes or std::filebuf: a stream can be
// told to report a failure by throwing and a filebuf asks the locale for a facet, which throws when there is none,
// and nothing here throws (ADR-002). Directories are listed through <filesystem> with its overloads that report
// through a std::error_code.

constexpr std::size_t READ_CHUNK_BYTES = 65536;

void Say(std::string_view _what, std::string_view _path)
{
  std::fprintf(stderr, "ncc: %.*s %.*s\n", static_cast<int>(_what.size()), _what.data(), static_cast<int>(_path.size()), _path.data());
}

// Opens a file for its bytes as they are. Null when it can't be opened.
[[nodiscard]] std::FILE* OpenFile(const char* _path, const char* _mode) noexcept
{
  std::FILE* file = nullptr;
  return fopen_s(&file, _path, _mode) == 0 ? file : nullptr;
}

// Reads a whole file, and no more of it than `_maxBytes`. False when it can't be opened or read, or is larger.
[[nodiscard]] bool ReadFile(const std::string& _path, std::size_t _maxBytes, std::string& _outBytes)
{
  std::FILE* file = OpenFile(_path.c_str(), "rb");
  if (file == nullptr)
  {
    Say("can't open", _path);
    return false;
  }
  // A chunk at a time, so that what is allocated follows what was read and never a size the file claims, and so
  // that reading stops one chunk past what the compiler takes (AGENTS.md R16).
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
    Say("is larger than the compiler takes:", _path);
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
    // Half a file is not left behind for a later step of a build to find and take for the whole.
    (void)std::remove(_path);
    Say("can't write", _path);
    return false;
  }
  return true;
}

// A path as the compiler names a file: lexically normal, with `/` between its parts and no `/` at the end. A name
// stays in the narrow character set that the command line and fopen_s use, so that a name opens the file it names.
[[nodiscard]] std::string NameOf(const std::filesystem::path& _path)
{
  std::string name = _path.lexically_normal().generic_string();
  while (name.size() > 1 && name.back() == '/')
  {
    name.pop_back();
  }
  return name;
}

[[nodiscard]] std::span<const std::uint8_t> AsBytes(std::string_view _text) noexcept
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a file's characters read as the bytes they are
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

// The files of one compilation. A deque, so that a name or the bytes already handed out as a view stay where they
// are while more files are added.
struct SourceSet
{
  std::deque<std::string> names;
  std::deque<std::string> contents;
  std::vector<Neuron::NccCore::SourceFile> files;
  std::set<std::string, std::less<>> seen;
  std::size_t totalBytes = 0;
};

// Reads one file into the set under `_name`. A name already in it is not read twice.
[[nodiscard]] bool AddFile(SourceSet& _set, const std::string& _path, std::string _name, bool _isCompiled)
{
  if (_set.seen.contains(_name))
  {
    if (_isCompiled)
    {
      Say("is named twice:", _path);
      return false;
    }
    return true;
  }
  if (_set.files.size() >= Neuron::NccCore::SOURCE_FILES_MAX)
  {
    Say("has more files than the compiler takes:", _path);
    return false;
  }
  std::string bytes;
  if (!ReadFile(_path, Neuron::NccCore::SOURCE_BYTES_MAX - _set.totalBytes, bytes))
  {
    return false;
  }
  _set.totalBytes += bytes.size();
  _set.seen.insert(_name);
  _set.names.push_back(std::move(_name));
  _set.contents.push_back(std::move(bytes));
  _set.files.push_back(Neuron::NccCore::SourceFile{_set.names.back(), AsBytes(_set.contents.back()), _isCompiled});
  return true;
}

// Adds every `.h` file under `_directory`, named from it.
[[nodiscard]] bool AddDirectory(SourceSet& _set, const std::string& _directory)
{
  std::error_code error;
  std::filesystem::recursive_directory_iterator entry(std::filesystem::path(_directory), error);
  if (error)
  {
    Say("can't list", _directory);
    return false;
  }
  for (; entry != std::filesystem::recursive_directory_iterator(); entry.increment(error))
  {
    if (error)
    {
      Say("can't list", _directory);
      return false;
    }
    if (!entry->is_regular_file(error) || entry->path().extension() != ".h")
    {
      continue;
    }
    const std::string name = NameOf(entry->path());
    if (!AddFile(_set, name, name, false))
    {
      return false;
    }
  }
  if (error)
  {
    Say("can't list", _directory);
    return false;
  }
  return true;
}

void SayUsage()
{
  std::fputs("usage: ncc <component> <source.c>... [-I <directory>]...\n", stderr);
}

[[nodiscard]] int CompileFiles(std::span<char*> _arguments)
{
  const char* componentPath = _arguments[0];
  std::vector<std::string> compiledPaths;
  std::deque<std::string> directoryNames;
  for (std::size_t index = 1; index < _arguments.size(); ++index)
  {
    const std::string_view argument = _arguments[index];
    if (argument == "-I")
    {
      if (index + 1 == _arguments.size())
      {
        SayUsage();
        return EXIT_NOT_RUN;
      }
      directoryNames.push_back(NameOf(std::filesystem::path(_arguments[++index])));
    }
    else if (argument.starts_with('-'))
    {
      SayUsage();
      return EXIT_NOT_RUN;
    }
    else
    {
      compiledPaths.emplace_back(argument);
    }
  }
  if (compiledPaths.empty())
  {
    SayUsage();
    return EXIT_NOT_RUN;
  }

  SourceSet set;
  for (const std::string& path : compiledPaths)
  {
    if (!AddFile(set, path, NameOf(std::filesystem::path(path)), true))
    {
      return EXIT_NOT_RUN;
    }
  }
  for (const std::string& directory : directoryNames)
  {
    if (!AddDirectory(set, directory))
    {
      return EXIT_NOT_RUN;
    }
  }

  const std::vector<std::string_view> includeDirectories(directoryNames.begin(), directoryNames.end());
  Neuron::NccCore::CompileOptions options;
  options.includeDirectories = includeDirectories;
  const auto output = Neuron::NccCore::Compile(set.files, options);
  if (!output.has_value())
  {
    // The file, the line and the column as Visual Studio reads them from a tool's output: file(line,column): what.
    const Neuron::NccCore::CompileError& error = output.error();
    const std::string_view what = Neuron::NccCore::Describe(error.fault);
    if (error.place.file < set.files.size())
    {
      const std::string_view file = set.files[error.place.file].name;
      std::fprintf(stderr, "%.*s(%u,%u): %.*s\n", static_cast<int>(file.size()), file.data(), error.place.line, error.place.column,
                   static_cast<int>(what.size()), what.data());
    }
    else
    {
      std::fprintf(stderr, "ncc: %.*s\n", static_cast<int>(what.size()), what.data());
    }
    return EXIT_REFUSED;
  }
  return WriteFile(componentPath, output->component) ? EXIT_DONE : EXIT_NOT_RUN;
}

} // namespace

int main(int _argc, char** _argv)
{
  const std::span<char*> arguments(_argv, static_cast<std::size_t>(_argc));
  if (arguments.size() < 3)
  {
    SayUsage();
    return EXIT_NOT_RUN;
  }
  return CompileFiles(arguments.subspan(1));
}
