// CoreLibrary/CommandLine.cpp
#include "pch.h"
#include "CoreLibrary/CommandLine.h"

#include <cstddef>

namespace Neuron::CoreLibrary
{

bool TakeWord(std::string_view& _line, std::string_view& _outWord) noexcept
{
  if (_line.front() == '"')
  {
    _line.remove_prefix(1);
    const std::size_t quote = _line.find('"');
    _outWord = _line.substr(0, quote);
    _line.remove_prefix(quote == std::string_view::npos ? _line.size() : quote + 1);
    return quote != std::string_view::npos && (_line.empty() || _line.front() == ' ');
  }
  const std::size_t end = _line.find(' ');
  _outWord = _line.substr(0, end);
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

} // namespace Neuron::CoreLibrary
