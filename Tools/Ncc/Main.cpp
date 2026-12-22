// Tools/Ncc/Main.cpp
//
// The front of the compiler, the `ncc` command (AGENTS.md §2, R13): the one place here that reads and writes files.
// It hands the bytes of the sources to the NccCore library, which touches no platform, and writes what comes back.
//
//   Ncc <component> <source.c>... [-I <directory>]... [--embed-dir <directory>]...
//
// Beside the component it writes the object of its names and source lines (ADR-098), under the component's name with
// `.component` replaced by `.names`, or with `.names` added when the name does not end so.
//
// Each source named is a translation unit. Every `.h` file under an include directory is offered to `#include`,
// and the directories are searched in the order given. Every file under an embed directory, whatever it is called, is
// offered to `#embed` as bytes and never to `#include`; a file already offered as a header stays one. A file is named by
// its path as written, with `/` between its parts, so a directory is a prefix of the names of the files under it
// ([`Design/Compiler.md`]).
//
// It ends with 0 when it did what was asked, 1 when it was asked wrongly or a file could not be read or written,
// and 2 when the compiler refused the sources. Each error and each warning is written in the form MSBuild reads (ADR-028,
// ADR-029), and a warning does not change the status.
#include "pch.h"
#include "Tools/NccCore/Compiler.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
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
// through a std::error_code, and a path is never converted between the narrow and the wide character sets, which
// throws when a character has no counterpart: an include directory, and each file found in one, has a name in ASCII,
// which is the same in both.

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

// A path as the compiler names a file: lexically normal, with `/` between its parts and no `/` at the end, as
// std::filesystem::path::lexically_normal would make it, but without converting it to the wide character set. A name
// stays in the narrow character set that the command line and fopen_s use, so that a name opens the file it names.
[[nodiscard]] std::string NameOf(std::string_view _path)
{
  std::string text(_path);
  for (char& c : text)
  {
    if (c == '\\')
    {
      c = '/';
    }
  }
  // The root: a drive, `C:`, then a `/`; or the two `/` of a network name with the server's name.
  std::string root;
  std::size_t position = 0;
  if (text.size() >= 2 && text[1] == ':')
  {
    position = 2;
  }
  else if (text.starts_with("//") && !text.starts_with("///"))
  {
    position = text.find('/', 2);
    position = position == std::string::npos ? text.size() : position;
  }
  root = text.substr(0, position);
  const bool isAbsolute = position < text.size() && text[position] == '/';
  if (isAbsolute)
  {
    root += '/';
  }
  std::vector<std::string_view> parts;
  const std::string_view rest = std::string_view(text).substr(position);
  std::size_t start = 0;
  while (start <= rest.size())
  {
    std::size_t end = rest.find('/', start);
    end = end == std::string_view::npos ? rest.size() : end;
    const std::string_view part = rest.substr(start, end - start);
    if (part == "..")
    {
      if (!parts.empty() && parts.back() != "..")
      {
        parts.pop_back();
      }
      else if (!isAbsolute)
      {
        parts.push_back(part);
      }
    }
    else if (!part.empty() && part != ".")
    {
      parts.push_back(part);
    }
    start = end + 1;
  }
  std::string name = root;
  for (std::size_t index = 0; index < parts.size(); ++index)
  {
    if (index > 0)
    {
      name += '/';
    }
    name += parts[index];
  }
  return name.empty() ? std::string(".") : name;
}

// `_name` in the platform's own character set, when every character of it is ASCII.
[[nodiscard]] bool NativeOf(std::string_view _name, std::filesystem::path::string_type& _outNative)
{
  _outNative.clear();
  for (const char c : _name)
  {
    const auto code = static_cast<unsigned char>(c);
    if (code >= 0x80u)
    {
      return false;
    }
    _outNative.push_back(static_cast<std::filesystem::path::value_type>(code));
  }
  return true;
}

// `_native` in the narrow character set, when every character of it is ASCII.
[[nodiscard]] bool NarrowOf(const std::filesystem::path::string_type& _native, std::string& _outName)
{
  _outName.clear();
  for (const auto c : _native)
  {
    if (static_cast<std::uint32_t>(c) >= 0x80u)
    {
      return false;
    }
    _outName.push_back(static_cast<char>(c));
  }
  return true;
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
[[nodiscard]] bool AddFile(SourceSet& _set, const std::string& _path, std::string _name, bool _isCompiled, bool _isResource)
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
  _set.files.push_back(Neuron::NccCore::SourceFile{_set.names.back(), AsBytes(_set.contents.back()), _isCompiled, _isResource});
  return true;
}

// Adds every `.h` file under `_directory`, named from it; or, for a resource directory, every regular file.
[[nodiscard]] bool AddDirectory(SourceSet& _set, const std::string& _directory, bool _isResource)
{
  std::filesystem::path::string_type native;
  if (!NativeOf(_directory, native))
  {
    Say("has a name outside ASCII:", _directory);
    return false;
  }
  std::error_code error;
  std::filesystem::recursive_directory_iterator entry(std::filesystem::path(std::move(native)), error);
  if (error)
  {
    Say("can't list", _directory);
    return false;
  }
  std::string found;
  for (; entry != std::filesystem::recursive_directory_iterator(); entry.increment(error))
  {
    if (error)
    {
      Say("can't list", _directory);
      return false;
    }
    const std::filesystem::path::string_type& foundNative = entry->path().native();
    const std::size_t length = foundNative.size();
    const bool isHeader = length >= 2 && foundNative[length - 2] == '.' && foundNative[length - 1] == 'h';
    if (!entry->is_regular_file(error) || !(_isResource || isHeader))
    {
      continue;
    }
    if (!NarrowOf(foundNative, found))
    {
      Say("holds a file whose name is outside ASCII:", _directory);
      return false;
    }
    const std::string name = NameOf(found);
    if (!AddFile(_set, name, name, false, _isResource))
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

// The name of a file as an error shows it: absolute, so that Visual Studio finds it from MSBuild's log whatever directory
// it takes a relative name from. The name as it is when the directory's name is outside ASCII.
[[nodiscard]] std::string PathForError(std::string_view _name)
{
  const char separator = static_cast<char>(std::filesystem::path::preferred_separator);
  std::string path;
  const bool isAbsolute = _name.starts_with('/') || (_name.size() >= 2 && _name[1] == ':');
  if (!isAbsolute)
  {
    std::error_code error;
    const std::filesystem::path directory = std::filesystem::current_path(error);
    if (error || !NarrowOf(directory.native(), path))
    {
      return std::string(_name);
    }
    if (!path.empty() && path.back() != separator && path.back() != '/')
    {
      path += separator;
    }
  }
  for (const char c : _name)
  {
    path += c == '/' ? separator : c;
  }
  return path;
}

// One error or warning, in the form MSBuild reads from a tool's output and Visual Studio lists (ADR-028, ADR-029):
// `file(line,column): error NCE0701: what`, or `ncc : error NCE0101: what` for one that belongs to no file; and the
// same with `warning NCW` for a warning.
struct Diagnostic
{
  Neuron::NccCore::Place place;
  bool isError = false;
  std::uint32_t code = 0;
  std::string_view what;
};

void SayDiagnostic(const SourceSet& _set, const Diagnostic& _diagnostic)
{
  const char* category = _diagnostic.isError ? "error NCE" : "warning NCW";
  if (_diagnostic.place.file < _set.files.size())
  {
    const std::string path = PathForError(_set.files[_diagnostic.place.file].name);
    std::fprintf(stderr, "%s(%u,%u): %s%04u: %.*s\n", path.c_str(), _diagnostic.place.line, _diagnostic.place.column, category,
                 _diagnostic.code, static_cast<int>(_diagnostic.what.size()), _diagnostic.what.data());
  }
  else
  {
    std::fprintf(stderr, "ncc : %s%04u: %.*s\n", category, _diagnostic.code, static_cast<int>(_diagnostic.what.size()),
                 _diagnostic.what.data());
  }
}

// Every error and warning of a compile, in the order of their places, each kind in the order it was found where two
// share one.
void SayAll(const SourceSet& _set, std::span<const Neuron::NccCore::CompileError> _errors,
            std::span<const Neuron::NccCore::CompileWarning> _warnings)
{
  std::vector<Diagnostic> all;
  all.reserve(_errors.size() + _warnings.size());
  for (const Neuron::NccCore::CompileError& error : _errors)
  {
    all.push_back(Diagnostic{error.place, true, static_cast<std::uint32_t>(error.fault), Neuron::NccCore::Describe(error.fault)});
  }
  for (const Neuron::NccCore::CompileWarning& warning : _warnings)
  {
    all.push_back(Diagnostic{warning.place, false, static_cast<std::uint32_t>(warning.kind), Neuron::NccCore::Describe(warning.kind)});
  }
  std::ranges::stable_sort(all,
                           [](const Diagnostic& _left, const Diagnostic& _right)
                           {
                             if (_left.place.file != _right.place.file)
                             {
                               return _left.place.file < _right.place.file;
                             }
                             if (_left.place.line != _right.place.line)
                             {
                               return _left.place.line < _right.place.line;
                             }
                             return _left.place.column < _right.place.column;
                           });
  for (const Diagnostic& diagnostic : all)
  {
    SayDiagnostic(_set, diagnostic);
  }
}

// The name of the object of names and source lines that stands beside `_componentPath`.
[[nodiscard]] std::string NamesPathOf(std::string_view _componentPath)
{
  constexpr std::string_view ENDING = ".component";
  if (_componentPath.ends_with(ENDING))
  {
    _componentPath.remove_suffix(ENDING.size());
  }
  return std::string(_componentPath) + ".names";
}

void SayUsage()
{
  std::fputs("usage: ncc <component> <source.c>... [-I <directory>]... [--embed-dir <directory>]...\n", stderr);
}

[[nodiscard]] int CompileFiles(std::span<char*> _arguments)
{
  const char* componentPath = _arguments[0];
  std::vector<std::string> compiledPaths;
  std::deque<std::string> directoryNames;
  std::deque<std::string> embedDirectoryNames;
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
      directoryNames.push_back(NameOf(_arguments[++index]));
    }
    else if (argument == "--embed-dir")
    {
      if (index + 1 == _arguments.size())
      {
        SayUsage();
        return EXIT_NOT_RUN;
      }
      embedDirectoryNames.push_back(NameOf(_arguments[++index]));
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
    if (!AddFile(set, path, NameOf(path), true, false))
    {
      return EXIT_NOT_RUN;
    }
  }
  for (const std::string& directory : directoryNames)
  {
    if (!AddDirectory(set, directory, false))
    {
      return EXIT_NOT_RUN;
    }
  }
  // After the include directories, so that a header found under both stays a header.
  for (const std::string& directory : embedDirectoryNames)
  {
    if (!AddDirectory(set, directory, true))
    {
      return EXIT_NOT_RUN;
    }
  }

  const std::vector<std::string_view> includeDirectories(directoryNames.begin(), directoryNames.end());
  Neuron::NccCore::CompileOptions options;
  const std::vector<std::string_view> embedDirectories(embedDirectoryNames.begin(), embedDirectoryNames.end());
  options.includeDirectories = includeDirectories;
  options.embedDirectories = embedDirectories;
  const auto output = Neuron::NccCore::Compile(set.files, options);
  if (!output.has_value())
  {
    SayAll(set, output.error().errors, output.error().warnings);
    if (output.error().warningsTruncated)
    {
      std::fprintf(stderr, "ncc: stopped reporting warnings after %zu\n", output.error().warnings.size());
    }
    if (output.error().isStopped)
    {
      std::fprintf(stderr, "ncc: stopped after %zu errors\n", output.error().errors.size());
    }
    return EXIT_REFUSED;
  }
  SayAll(set, {}, output->warnings);
  if (output->warningsTruncated)
  {
    std::fprintf(stderr, "ncc: stopped reporting warnings after %zu\n", output->warnings.size());
  }
  // The names first: a build looks for the component, so one that stands there has its names beside it.
  const std::string namesPath = NamesPathOf(componentPath);
  return WriteFile(namesPath.c_str(), output->nameObject) && WriteFile(componentPath, output->component) ? EXIT_DONE : EXIT_NOT_RUN;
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
