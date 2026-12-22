// Tools/FixtureCore/FixtureOptions.cpp
#include "pch.h"
#include "Tools/FixtureCore/FixtureOptions.h"

#include <optional>

namespace Neuron::FixtureCore
{

namespace
{

/// A decimal number that fits 64 bits.
[[nodiscard]] std::optional<std::uint64_t> ReadNumber(std::string_view _text) noexcept
{
  if (_text.empty())
  {
    return std::nullopt;
  }
  std::uint64_t number = 0;
  for (const char character : _text)
  {
    if (character < '0' || character > '9')
    {
      return std::nullopt;
    }
    const auto digit = static_cast<std::uint64_t>(character - '0');
    if (number > (UINT64_MAX - digit) / 10)
    {
      return std::nullopt;
    }
    number = number * 10 + digit;
  }
  return number;
}

/// Takes the next word out of the front of the command line. False if a quote is not closed, or runs into what follows.
[[nodiscard]] bool TakeWord(std::string_view& _line, std::string_view& _outWord) noexcept
{
  if (_line.front() == '"')
  {
    const std::size_t end = _line.find('"', 1);
    if (end == std::string_view::npos || (end + 1 < _line.size() && _line[end + 1] != ' '))
    {
      return false;
    }
    _outWord = _line.substr(1, end - 1);
    _line.remove_prefix(end + 1);
    return true;
  }
  _outWord = _line.substr(0, _line.find(' '));
  _line.remove_prefix(_outWord.size());
  return true;
}

void SkipSpaces(std::string_view& _line) noexcept
{
  while (!_line.empty() && _line.front() == ' ')
  {
    _line.remove_prefix(1);
  }
}

} // namespace

std::expected<FixtureOptions, std::string_view> ReadFixtureOptions(std::string_view _commandLine) noexcept
{
  FixtureOptions options;
  std::optional<std::uint64_t> seed;
  std::optional<std::uint64_t> issuedAt;
  for (SkipSpaces(_commandLine); !_commandLine.empty(); SkipSpaces(_commandLine))
  {
    std::string_view option;
    std::string_view value;
    if (!TakeWord(_commandLine, option))
    {
      return std::unexpected("a double quote is not closed, or something follows it at once");
    }
    SkipSpaces(_commandLine);
    if (_commandLine.empty() || !TakeWord(_commandLine, value) || value.empty())
    {
      return std::unexpected("each option is followed by its value");
    }
    if (option == "--seed" || option == "--time")
    {
      std::optional<std::uint64_t>& number = option == "--seed" ? seed : issuedAt;
      const auto read = ReadNumber(value);
      if (number || !read || (option == "--time" && *read == 0))
      {
        return std::unexpected("--seed and --time are each given once, as a number; a time is never 0");
      }
      number = read;
      continue;
    }
    std::string* const path = option == "--center"    ? &options.centerFolder
                              : option == "--edge"    ? &options.edgeFolder
                              : option == "--merge"   ? &options.mergeComponent
                              : option == "--central" ? &options.centralComponent
                              : option == "--caller"  ? &options.callerComponent
                                                      : nullptr;
    if (path == nullptr || !path->empty())
    {
      return std::unexpected("there is an option that is unknown, or given twice");
    }
    *path = value;
  }
  if (!seed || options.centerFolder.empty() || options.edgeFolder.empty() || options.mergeComponent.empty() ||
      options.centralComponent.empty())
  {
    return std::unexpected("--seed, --center, --edge, --merge and --central are needed");
  }
  if (options.centerFolder == options.edgeFolder)
  {
    return std::unexpected("--center and --edge are two folders");
  }
  options.seed = *seed;
  options.issuedAtSeconds = issuedAt.value_or(0);
  return options;
}

} // namespace Neuron::FixtureCore
