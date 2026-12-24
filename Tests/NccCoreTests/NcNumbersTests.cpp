// Tests/NccCoreTests/NcNumbersTests.cpp
//
// Apps/Nc/Nc.h names in C the outcomes and details that PCode/Outcome.h names in C++, because neither can include the
// other (ADR-001). Both are read here as text and compared as whole lists, so that a number that is changed, added or
// left out on one side only is found. A list of equalities would miss the last two.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include "PCode/InterfaceEncoding.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <system_error>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

using Numbers = std::map<std::string, std::uint32_t, std::less<>>;

void Fail(const std::string& _why)
{
  Assert::Fail(std::wstring(_why.begin(), _why.end()).c_str());
}

/// A header without its comments.
std::string ReadCode(const std::filesystem::path& _path)
{
  std::ifstream stream(_path, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
  Assert::IsFalse(text.empty(), L"the header could not be read");
  std::string code;
  std::size_t place = 0;
  while (place < text.size())
  {
    if (text.compare(place, 2, "//") == 0)
    {
      place = std::min(text.find('\n', place), text.size());
      continue;
    }
    if (text.compare(place, 2, "/*") == 0)
    {
      const std::size_t end = text.find("*/", place + 2);
      place = end == std::string::npos ? text.size() : end + 2;
      continue;
    }
    code += text[place];
    ++place;
  }
  return code;
}

std::string_view Trimmed(std::string_view _text)
{
  constexpr std::string_view BLANKS = " \t\r\n";
  const std::size_t first = _text.find_first_not_of(BLANKS);
  return first == std::string_view::npos ? std::string_view{} : _text.substr(first, _text.find_last_not_of(BLANKS) - first + 1);
}

std::uint32_t NumberIn(std::string_view _text)
{
  const std::string_view digits = Trimmed(_text);
  std::uint32_t number = 0;
  const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size())
  {
    Fail("not a plain number: " + std::string(digits));
  }
  return number;
}

/// The enumerators between the braces that follow `_opening`, less `_prefix`, which each has to begin with. Each has to
/// say its number: one that leaves it to the compiler fails here, and so does a second one of the same name.
Numbers EnumeratorsOf(std::string_view _code, std::string_view _opening, std::string_view _prefix)
{
  const std::size_t opening = _code.find(_opening);
  if (opening == std::string_view::npos || _code.find(_opening, opening + 1) != std::string_view::npos)
  {
    Fail("not there exactly once: " + std::string(_opening));
  }
  const std::size_t open = _code.find('{', opening);
  const std::size_t close = _code.find('}', opening);
  if (open == std::string_view::npos || close == std::string_view::npos || close < open)
  {
    Fail("no braces after: " + std::string(_opening));
  }
  std::string_view body = Trimmed(_code.substr(open + 1, close - open - 1));
  Numbers found;
  while (!body.empty())
  {
    const std::size_t comma = std::min(body.find(','), body.size());
    const std::string_view enumerator = body.substr(0, comma);
    const std::size_t equals = enumerator.find('=');
    const std::string_view name = Trimmed(enumerator.substr(0, equals));
    if (equals == std::string_view::npos || !name.starts_with(_prefix) || name.size() == _prefix.size())
    {
      Fail("not an enumerator with its prefix and its number: " + std::string(Trimmed(enumerator)));
    }
    if (!found.emplace(name.substr(_prefix.size()), NumberIn(enumerator.substr(equals + 1))).second)
    {
      Fail("named twice: " + std::string(name));
    }
    body = Trimmed(body.substr(std::min(comma + 1, body.size())));
  }
  return found;
}

/// The number of `constexpr uint32_t _name = number;`.
std::uint32_t ConstantIn(std::string_view _code, std::string_view _name)
{
  const std::string opening = "constexpr uint32_t " + std::string(_name) + " = ";
  const std::size_t start = _code.find(opening);
  if (start == std::string_view::npos)
  {
    Fail("not there: " + opening);
  }
  const std::string_view rest = _code.substr(start + opening.size());
  return NumberIn(rest.substr(0, rest.find(';')));
}

/// Every name that is on one side only, or that has two numbers.
std::string Differences(const Numbers& _inC, const Numbers& _inPCode)
{
  std::string found;
  for (const auto& [name, number] : _inC)
  {
    const auto other = _inPCode.find(name);
    if (other == _inPCode.end())
    {
      found += name + " is only in Nc.h\n";
    }
    else if (other->second != number)
    {
      found += name + " is " + std::to_string(number) + " in Nc.h and " + std::to_string(other->second) + " in PCode\n";
    }
  }
  for (const auto& [name, number] : _inPCode)
  {
    if (!_inC.contains(name))
    {
      found += name + ", " + std::to_string(number) + ", is only in PCode\n";
    }
  }
  return found;
}

} // namespace

TEST_CLASS(NcNumbersTests)
{
public:
  TEST_METHOD(AnAppsHeaderHasTheNumbersOfPCodeAndNoOthers)
  {
    const std::string inC = ReadCode(RepositoryRoot() / "Apps" / "Nc" / "Nc.h");
    const std::string inPCode = ReadCode(RepositoryRoot() / "PCode" / "Outcome.h");

    const Numbers outcomes = EnumeratorsOf(inPCode, "enum class Outcome :", "");
    const Numbers details = EnumeratorsOf(inPCode, "enum class Detail :", "");
    // What was read is what is compiled, by the first and last of each.
    Assert::AreEqual<std::size_t>(PCode::OUTCOME_LAST - PCode::OUTCOME_FIRST + 1, outcomes.size());
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::Outcome::NeedsChecking), outcomes.at("NeedsChecking"));
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::Detail::RestsOnItsWord), details.at("RestsOnItsWord"));

    const std::string differences = Differences(EnumeratorsOf(inC, "enum NcOutcome :", "NcOutcome"), outcomes) +
                                    Differences(EnumeratorsOf(inC, "enum NcDetail :", "NcDetail"), details);
    Logger::WriteMessage(differences.c_str());
    Assert::IsTrue(differences.empty());

    Assert::AreEqual(PCode::DETAIL_FIRST_OF_AN_INTERFACE, ConstantIn(inC, "NC_DETAIL_FIRST"));
    Assert::AreEqual<std::uint32_t>(PCode::STATE_CLOSED, ConstantIn(inC, "NC_STATE_CLOSED"));
  }

  TEST_METHOD(AChangedAnAddedAndAMissingNumberAreEachFound)
  {
    const Numbers all{{"Done", 1}, {"Busy", 8}};
    Assert::AreEqual(std::string(), Differences(all, all));
    Assert::AreEqual(std::string("Busy is 9 in Nc.h and 8 in PCode\n"), Differences({{"Done", 1}, {"Busy", 9}}, all));
    Assert::AreEqual(std::string("Busy, 8, is only in PCode\n"), Differences({{"Done", 1}}, all));
    Assert::AreEqual(std::string("More is only in Nc.h\n"), Differences({{"Done", 1}, {"Busy", 8}, {"More", 9}}, all));
  }
};

} // namespace Neuron::NccCoreTests
