// CoreLibrary/CommandLine.h
//
// The words of a command line as a person types it: separated by spaces, and in double quotes where a word has spaces in
// it. A quote inside a word means nothing special, and there is no way to write one in a quoted word: Windows allows none
// in the name of a file.
#pragma once

#include <string_view>

namespace Neuron::CoreLibrary
{

/// Takes the next word out of the front of the command line, which has to begin with it. False if a quote is not closed,
/// or runs into what follows.
[[nodiscard]] bool TakeWord(std::string_view& _line, std::string_view& _outWord) noexcept;

void SkipSpaces(std::string_view& _line) noexcept;

} // namespace Neuron::CoreLibrary
