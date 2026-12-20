// Tests/NccCoreTests/PreprocessorTests.cpp
//
// The C23 preprocessor (Design/Compiler.md, "The preprocessor"). Most tests preprocess a text and compare the tokens
// that come out as spelled: both sides are read as tokens, so a test says what it expects without caring how the
// white space between two tokens is written. The examples of C23 6.10.5.5 and 6.10.5.2 are here as the standard
// has them.
#include "pch.h"
#include "Tools/NccCore/Preprocessor.h"

#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

using NccCore::CompileError;
using NccCore::CompileFault;
using NccCore::Place;
using NccCore::Punctuator;
using NccCore::SourceFile;
using NccCore::Token;
using NccCore::TokenKind;
using NccCore::TokenList;

std::wstring Wide(std::string_view _text)
{
  return std::wstring(_text.begin(), _text.end());
}

/// A set of files, each a name and its text, that lives as long as the set does.
class SourceSet
{
public:
  SourceSet& Add(std::string_view _name, std::string_view _text)
  {
    m_names.emplace_back(_name);
    m_texts.emplace_back(_text);
    m_isResource.push_back(false);
    return *this;
  }

  /// A file that is bytes for an `#embed`, and nothing an `#include` finds.
  SourceSet& AddResource(std::string_view _name, std::string_view _bytes)
  {
    Add(_name, _bytes);
    m_isResource.back() = true;
    return *this;
  }

  [[nodiscard]] std::expected<TokenList, CompileError> Preprocess(std::string_view _main, std::vector<std::string_view> _directories = {},
                                                                  std::vector<std::string_view> _embedDirectories = {}) const
  {
    std::vector<SourceFile> files;
    std::uint32_t mainIndex = NccCore::NO_FILE;
    for (std::size_t i = 0; i < m_names.size(); ++i)
    {
      SourceFile file;
      file.name = m_names[i];
      file.bytes = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(m_texts[i].data()), m_texts[i].size());
      file.isCompiled = m_names[i] == _main;
      file.isResource = m_isResource[i];
      files.push_back(file);
      if (m_names[i] == _main)
      {
        mainIndex = static_cast<std::uint32_t>(i);
      }
    }
    return NccCore::Preprocess(files, mainIndex, _directories, _embedDirectories);
  }

  [[nodiscard]] std::uint32_t IndexOf(std::string_view _name) const
  {
    for (std::size_t i = 0; i < m_names.size(); ++i)
    {
      if (m_names[i] == _name)
      {
        return static_cast<std::uint32_t>(i);
      }
    }
    return NccCore::NO_FILE;
  }

private:
  std::deque<std::string> m_names;
  std::deque<std::string> m_texts;
  std::vector<bool> m_isResource;
};

/// A token list that keeps the files it was made from, since the texts of its tokens point into them.
struct Listing : TokenList
{
  std::shared_ptr<SourceSet> source;
};

std::expected<Listing, CompileError> PreprocessText(std::string_view _text)
{
  auto set = std::make_shared<SourceSet>();
  set->Add("main.c", _text);
  auto result = set->Preprocess("main.c");
  if (!result.has_value())
  {
    return std::unexpected(result.error());
  }
  Listing listing;
  static_cast<TokenList&>(listing) = std::move(*result);
  listing.source = std::move(set);
  return listing;
}

std::string Describe(const CompileError& _error)
{
  return "fault " + std::to_string(static_cast<std::uint32_t>(_error.fault)) + " at " + std::to_string(_error.place.line) + ":" +
         std::to_string(_error.place.column);
}

/// The spelled tokens, End left out, with one space between two.
std::string Spell(const TokenList& _list)
{
  std::string spelled;
  for (const Token& token : _list.tokens)
  {
    if (token.kind == TokenKind::End)
    {
      continue;
    }
    if (!spelled.empty())
    {
      spelled.push_back(' ');
    }
    spelled.append(token.text);
  }
  return spelled;
}

/// What a text preprocesses to, spelled; or what went wrong, in words a failed test shows.
std::string Pp(std::string_view _text)
{
  const auto result = PreprocessText(_text);
  if (!result.has_value())
  {
    return "!" + Describe(result.error());
  }
  return Spell(*result);
}

/// The text read as tokens and nothing more: there is no macro in it that expands.
std::string Spelled(std::string_view _text)
{
  const std::string spelled = Pp(_text);
  Assert::IsTrue(spelled.empty() || spelled[0] != '!', Wide("the expected text must read: " + std::string(_text) + " " + spelled).c_str());
  return spelled;
}

void ExpectPp(std::string_view _source, std::string_view _expected)
{
  Assert::AreEqual(Spelled(_expected), Pp(_source), Wide("source: " + std::string(_source)).c_str());
}

CompileError FaultOf(std::string_view _source)
{
  const auto result = PreprocessText(_source);
  if (result.has_value())
  {
    Assert::Fail(Wide("this must fault, and gave: " + Spell(*result) + " from: " + std::string(_source)).c_str());
  }
  return result.error();
}

void ExpectFault(std::string_view _source, CompileFault _fault, std::uint32_t _line, std::uint32_t _column = 0)
{
  const CompileError error = FaultOf(_source);
  const std::wstring message = Wide(Describe(error) + " for: " + std::string(_source));
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(error.fault), message.c_str());
  Assert::AreEqual(_line, error.place.line, message.c_str());
  if (_column != 0)
  {
    Assert::AreEqual(_column, error.place.column, message.c_str());
  }
}

/// The list of a text that must preprocess.
Listing Listed(std::string_view _text)
{
  auto result = PreprocessText(_text);
  if (!result.has_value())
  {
    Assert::Fail(Wide("this must preprocess, and gave " + Describe(result.error()) + " for: " + std::string(_text)).c_str());
  }
  return std::move(*result);
}

std::string PpSet(const SourceSet& _set, std::string_view _main, std::vector<std::string_view> _directories = {},
                  std::vector<std::string_view> _embedDirectories = {})
{
  const auto result = _set.Preprocess(_main, std::move(_directories), std::move(_embedDirectories));
  if (!result.has_value())
  {
    return "!" + Describe(result.error());
  }
  return Spell(*result);
}

CompileError FaultOfSet(const SourceSet& _set, std::string_view _main, std::vector<std::string_view> _directories = {},
                        std::vector<std::string_view> _embedDirectories = {})
{
  const auto result = _set.Preprocess(_main, std::move(_directories), std::move(_embedDirectories));
  if (result.has_value())
  {
    Assert::Fail(Wide("this must fault, and gave: " + Spell(*result)).c_str());
  }
  return result.error();
}

/// What `_text` preprocesses to when `data` is the bytes 1, 2, 3, `empty` has none and `text` is the bytes of "hi", all
/// resources, with the top of the set an embed directory.
std::string PpEmbed(std::string_view _text)
{
  SourceSet set;
  set.Add("main.c", _text)
    .AddResource("data", std::string_view("\x01\x02\x03", 3))
    .AddResource("empty", std::string_view())
    .AddResource("text", "hi")
    .AddResource("dir/inner.bin", std::string_view("\xFF\x00\x80", 3));
  return PpSet(set, "main.c", {}, {""});
}

void ExpectSetFault(const SourceSet& _set, std::string_view _main, CompileFault _fault, std::vector<std::string_view> _directories = {},
                    std::vector<std::string_view> _embedDirectories = {})
{
  const CompileError error = FaultOfSet(_set, _main, std::move(_directories), std::move(_embedDirectories));
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(error.fault), Wide(Describe(error)).c_str());
}

void ExpectEmbedFault(std::string_view _text, CompileFault _fault)
{
  SourceSet set;
  set.Add("main.c", _text).AddResource("data", std::string_view("\x01\x02\x03", 3)).AddResource("empty", std::string_view());
  const CompileError error = FaultOfSet(set, "main.c", {}, {""});
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(error.fault),
                   Wide(Describe(error) + " for: " + std::string(_text)).c_str());
  Assert::AreEqual(std::uint32_t{1}, error.place.line, Wide(std::string(_text)).c_str());
}

/// A condition's answer: `yes` when the group after the `#if` is taken.
bool IfTaken(std::string_view _condition)
{
  const std::string output = Pp("#if " + std::string(_condition) + "\nyes\n#else\nno\n#endif\n");
  Assert::IsTrue(output == "yes" || output == "no", Wide("the condition must be one: " + std::string(_condition) + " " + output).c_str());
  return output == "yes";
}

void ExpectIf(std::string_view _condition, bool _expected)
{
  Assert::AreEqual(_expected, IfTaken(_condition), Wide("#if " + std::string(_condition)).c_str());
}

std::string Repeat(std::string_view _unit, std::size_t _count)
{
  std::string text;
  text.reserve(_unit.size() * _count);
  for (std::size_t i = 0; i < _count; ++i)
  {
    text.append(_unit);
  }
  return text;
}

} // namespace

TEST_CLASS(PreprocessorTests)
{
public:
  // ---- Reading: tokens, places, white space ------------------------------------------------------------------------

  TEST_METHOD(TokensAndPlacesOfASmallText)
  {
    const Listing list = Listed("int x = 42;\n  y\n");
    Assert::AreEqual(std::size_t{7}, list.tokens.size());
    const TokenKind kinds[] = {TokenKind::Identifier, TokenKind::Identifier, TokenKind::Punctuator, TokenKind::Number,
                               TokenKind::Punctuator, TokenKind::Identifier, TokenKind::End};
    const std::uint32_t lines[] = {1, 1, 1, 1, 1, 2, 3};
    const std::uint32_t columns[] = {1, 5, 7, 9, 11, 3, 1};
    for (std::size_t i = 0; i < list.tokens.size(); ++i)
    {
      Assert::IsTrue(kinds[i] == list.tokens[i].kind, Wide("kind of " + std::to_string(i)).c_str());
      Assert::AreEqual(lines[i], list.tokens[i].place.line, Wide("line of " + std::to_string(i)).c_str());
      Assert::AreEqual(columns[i], list.tokens[i].place.column, Wide("column of " + std::to_string(i)).c_str());
      Assert::AreEqual(std::uint32_t{0}, list.tokens[i].place.file);
    }
    Assert::IsTrue(list.tokens[2].punctuator == Punctuator::Equal);
    Assert::IsTrue(list.tokens[4].punctuator == Punctuator::Semicolon);
    Assert::AreEqual(std::string("42"), std::string(list.tokens[3].text));
  }

  TEST_METHOD(AnEmptyFileIsOnlyEnd)
  {
    const Listing list = Listed("");
    Assert::AreEqual(std::size_t{1}, list.tokens.size());
    Assert::IsTrue(list.tokens[0].kind == TokenKind::End);
    Assert::AreEqual(std::uint32_t{1}, list.tokens[0].place.line);
    Assert::AreEqual(std::uint32_t{1}, list.tokens[0].place.column);
    Assert::IsTrue(list.tokens[0].text.empty());
  }

  TEST_METHOD(EndStandsAtTheEndOfTheFile)
  {
    const Listing list = Listed("a\nbc");
    Assert::AreEqual(std::uint32_t{2}, list.tokens.back().place.line);
    Assert::AreEqual(std::uint32_t{3}, list.tokens.back().place.column);
    const Listing newline = Listed("a\n");
    Assert::AreEqual(std::uint32_t{2}, newline.tokens.back().place.line);
    Assert::AreEqual(std::uint32_t{1}, newline.tokens.back().place.column);
  }

  TEST_METHOD(EveryPunctuatorIsRead)
  {
    struct Case
    {
      const char* spelling;
      Punctuator punctuator;
    };
    const Case cases[] = {
      {"[", Punctuator::LeftBracket},
      {"]", Punctuator::RightBracket},
      {"(", Punctuator::LeftParenthesis},
      {")", Punctuator::RightParenthesis},
      {"{", Punctuator::LeftBrace},
      {"}", Punctuator::RightBrace},
      {".", Punctuator::Dot},
      {"->", Punctuator::Arrow},
      {"++", Punctuator::PlusPlus},
      {"--", Punctuator::MinusMinus},
      {"&", Punctuator::Ampersand},
      {"*", Punctuator::Star},
      {"+", Punctuator::Plus},
      {"-", Punctuator::Minus},
      {"~", Punctuator::Tilde},
      {"!", Punctuator::Exclamation},
      {"/", Punctuator::Slash},
      {"%", Punctuator::Percent},
      {"<<", Punctuator::LessLess},
      {">>", Punctuator::GreaterGreater},
      {"<", Punctuator::Less},
      {">", Punctuator::Greater},
      {"<=", Punctuator::LessEqual},
      {">=", Punctuator::GreaterEqual},
      {"==", Punctuator::EqualEqual},
      {"!=", Punctuator::ExclamationEqual},
      {"^", Punctuator::Caret},
      {"|", Punctuator::Bar},
      {"&&", Punctuator::AmpersandAmpersand},
      {"||", Punctuator::BarBar},
      {"?", Punctuator::Question},
      {":", Punctuator::Colon},
      {"::", Punctuator::ColonColon},
      {";", Punctuator::Semicolon},
      {"...", Punctuator::Ellipsis},
      {"=", Punctuator::Equal},
      {"*=", Punctuator::StarEqual},
      {"/=", Punctuator::SlashEqual},
      {"%=", Punctuator::PercentEqual},
      {"+=", Punctuator::PlusEqual},
      {"-=", Punctuator::MinusEqual},
      {"<<=", Punctuator::LessLessEqual},
      {">>=", Punctuator::GreaterGreaterEqual},
      {"&=", Punctuator::AmpersandEqual},
      {"^=", Punctuator::CaretEqual},
      {"|=", Punctuator::BarEqual},
      {",", Punctuator::Comma},
      {"#", Punctuator::Hash},
      {"##", Punctuator::HashHash},
    };
    for (const Case& c : cases)
    {
      // Each stands after a name, so that a `#` is not the start of a directive.
      const Listing list = Listed(std::string("a ") + c.spelling + " b");
      Assert::AreEqual(std::size_t{4}, list.tokens.size(), Wide(c.spelling).c_str());
      Assert::IsTrue(list.tokens[1].kind == TokenKind::Punctuator, Wide(c.spelling).c_str());
      Assert::IsTrue(list.tokens[1].punctuator == c.punctuator, Wide(c.spelling).c_str());
      Assert::AreEqual(std::string(c.spelling), std::string(list.tokens[1].text));
    }
  }

  TEST_METHOD(TheLongestPunctuatorIsTaken)
  {
    Assert::AreEqual(std::string("<<= >>= ... -> ++ - - ++ +="), Pp("<<=>>=...->++- - +++="));
    Assert::AreEqual(std::string("a ++ + b"), Pp("a+++b"));
    Assert::AreEqual(std::string(". . ."), Pp(". . ."));
    Assert::AreEqual(std::string(". . ."), Pp(". .."));
  }

  TEST_METHOD(DigraphsAreThePunctuatorsTheyStandFor)
  {
    const Listing list = Listed("a <: :> <% %> %: %:%: b");
    const Punctuator expected[] = {Punctuator::LeftBracket, Punctuator::RightBracket, Punctuator::LeftBrace,
                                   Punctuator::RightBrace,  Punctuator::Hash,         Punctuator::HashHash};
    const char* const spellings[] = {"<:", ":>", "<%", "%>", "%:", "%:%:"};
    for (std::size_t i = 0; i < 6; ++i)
    {
      Assert::IsTrue(list.tokens[i + 1].punctuator == expected[i], Wide(spellings[i]).c_str());
      Assert::AreEqual(std::string(spellings[i]), std::string(list.tokens[i + 1].text));
    }
  }

  TEST_METHOD(ADigraphHashStartsADirective)
  {
    Assert::AreEqual(std::string("1"), Pp("%:define A 1\nA"));
    Assert::AreEqual(std::string("yes"), Pp("%:if 1\nyes\n%:endif\n"));
  }

  TEST_METHOD(ColonColonIsOneToken)
  {
    const Listing list = Listed("[[nc::lend]] a:b ::");
    Assert::AreEqual(std::string("[ [ nc :: lend ] ] a : b ::"), Spell(list));
    Assert::IsTrue(list.tokens[3].punctuator == Punctuator::ColonColon);
  }

  TEST_METHOD(TrigraphsAreNotRead)
  {
    Assert::AreEqual(std::string("? ? = ? ? / a"), Pp("?\?= ?\?/ a"));
  }

  TEST_METHOD(ABackslashAndANewlineJoinTheLines)
  {
    const Listing list = Listed("ab\\\ncd ef\\\n\\\ngh\nij");
    Assert::AreEqual(std::string("abcd efgh ij"), Spell(list));
    Assert::AreEqual(std::uint32_t{1}, list.tokens[0].place.line);
    Assert::AreEqual(std::uint32_t{1}, list.tokens[0].place.column);
    Assert::AreEqual(std::uint32_t{2}, list.tokens[1].place.line);
    Assert::AreEqual(std::uint32_t{4}, list.tokens[1].place.column);
    Assert::AreEqual(std::uint32_t{5}, list.tokens[2].place.line);
    Assert::AreEqual(std::uint32_t{1}, list.tokens[2].place.column);
  }

  TEST_METHOD(ASplicedTokenIsSpelledWithoutTheSplice)
  {
    const std::string text = "plain sp\\\nlit \"a\\\nb\" 1\\\n2";
    const Listing list = Listed(text);
    Assert::AreEqual(std::string("plain split \"ab\" 12"), Spell(list));
    // A token that has no splice points into the source, and one that has points into the spellings.
    const auto inSpellings = [&list](const Token& _token)
    {
      for (const std::string& spelling : list.spellings)
      {
        if (_token.text.data() == spelling.data())
        {
          return true;
        }
      }
      return false;
    };
    Assert::IsFalse(inSpellings(list.tokens[0]));
    Assert::IsTrue(inSpellings(list.tokens[1]));
    Assert::IsTrue(inSpellings(list.tokens[2]));
    Assert::IsTrue(inSpellings(list.tokens[3]));
  }

  TEST_METHOD(AnUnsplicedTokenPointsIntoTheSource)
  {
    const Listing list = Listed("alpha beta");
    Assert::AreEqual(std::string("alpha beta"), Spell(list));
    for (const std::string& spelling : list.spellings)
    {
      Assert::IsTrue(list.tokens[0].text.data() != spelling.data());
      Assert::IsTrue(list.tokens[1].text.data() != spelling.data());
    }
  }

  TEST_METHOD(ACarriageReturnAndALineFeedAreOneNewline)
  {
    const Listing list = Listed("a\r\nb\\\r\nc\r\nd");
    Assert::AreEqual(std::string("a bc d"), Spell(list));
    Assert::AreEqual(std::uint32_t{2}, list.tokens[1].place.line);
    Assert::AreEqual(std::uint32_t{4}, list.tokens[2].place.line);
    Assert::AreEqual(std::string("1"), Pp("#define A 1\r\nA\r\n"));
  }

  TEST_METHOD(CommentsAreWhiteSpace)
  {
    Assert::AreEqual(std::string("a b c"), Pp("a/* x */b // y\nc"));
    Assert::AreEqual(std::string("a b"), Pp("a /* multi\nline\ncomment */ b"));
    Assert::AreEqual(std::string("a / b"), Pp("a / b"));
    Assert::AreEqual(std::string("a"), Pp("a // comment \\\nstill the comment\n"));
    const Listing list = Listed("a/**/b /* x\ny */ c\nd");
    Assert::IsTrue(list.tokens[1].hasSpaceBefore);
    Assert::AreEqual(std::uint32_t{2}, list.tokens[2].place.line);
    Assert::AreEqual(std::uint32_t{6}, list.tokens[2].place.column);
  }

  TEST_METHOD(AnUnterminatedBlockCommentIsAFaultAtItsStart)
  {
    ExpectFault("a\n  /* never ends", CompileFault::UnterminatedComment, 2, 3);
    ExpectFault("/*", CompileFault::UnterminatedComment, 1, 1);
    ExpectFault("/* *", CompileFault::UnterminatedComment, 1, 1);
  }

  TEST_METHOD(AnUnterminatedCommentIsAFaultInASkippedGroupToo)
  {
    ExpectFault("#if 0\n/* x\n#endif\n", CompileFault::UnterminatedComment, 2, 1);
  }

  TEST_METHOD(WhiteSpaceBeforeATokenIsRecorded)
  {
    const Listing list = Listed("a b\tc/**/d\ne(f)\n");
    const bool expected[] = {false, true, true, true, true, false, false, false, false};
    Assert::AreEqual(std::size_t{9}, list.tokens.size());
    for (std::size_t i = 0; i < 9; ++i)
    {
      Assert::AreEqual(expected[i], list.tokens[i].hasSpaceBefore, Wide("token " + std::to_string(i)).c_str());
    }
  }

  TEST_METHOD(PreprocessingNumbers)
  {
    Assert::AreEqual(std::string("1.5e+3 0x1p-3 12ab .5 1e+ 0xe+1 1.2.3 1_000"), Pp("1.5e+3 0x1p-3 12ab .5 1e+ 0xe+1 1.2.3 1_000"));
    const Listing list = Listed("1.5e+3 x+1 0x1p-3-1 1'000 0b1'0 1'a");
    Assert::AreEqual(std::string("1.5e+3 x + 1 0x1p-3 - 1 1'000 0b1'0 1'a"), Spell(list));
    Assert::IsTrue(list.tokens[0].kind == TokenKind::Number);
    Assert::IsTrue(list.tokens[4].kind == TokenKind::Number);
    Assert::IsTrue(list.tokens[7].kind == TokenKind::Number);
    Assert::IsTrue(list.tokens[9].kind == TokenKind::Number);
  }

  TEST_METHOD(ADigitSeparatorNeedsADigitOrANondigitAfterIt)
  {
    Assert::AreEqual(std::string("1'000'000 0xFF'FF 1'a"), Pp("1'000'000 0xFF'FF 1'a"));
    ExpectFault("1'", CompileFault::UnterminatedCharacter, 1, 2);
  }

  TEST_METHOD(IdentifiersMayHoldCharactersOutsideAscii)
  {
    const Listing list = Listed("caf\xC3\xA9 _a1 \xE2\x82\xAC\x78 b2");
    Assert::AreEqual(std::size_t{5}, list.tokens.size());
    for (std::size_t i = 0; i < 4; ++i)
    {
      Assert::IsTrue(list.tokens[i].kind == TokenKind::Identifier);
    }
    Assert::AreEqual(std::string("caf\xC3\xA9"), std::string(list.tokens[0].text));
    Assert::AreEqual(std::uint32_t{7}, list.tokens[1].place.column); // after the two bytes of the accent
  }

  TEST_METHOD(StringsAndCharactersWithTheirPrefixes)
  {
    const Listing list = Listed("\"a\" u8\"a\" u\"a\" U\"a\" L\"a\" 'a' u8'a' u'a' U'a' L'a' u8 L u L \"x\"");
    Assert::AreEqual(std::size_t{16}, list.tokens.size());
    for (std::size_t i = 0; i < 5; ++i)
    {
      Assert::IsTrue(list.tokens[i].kind == TokenKind::String, Wide(std::to_string(i)).c_str());
      Assert::IsTrue(list.tokens[i + 5].kind == TokenKind::Character, Wide(std::to_string(i)).c_str());
    }
    for (std::size_t i = 10; i < 14; ++i)
    {
      Assert::IsTrue(list.tokens[i].kind == TokenKind::Identifier, Wide(std::to_string(i)).c_str());
    }
    Assert::IsTrue(list.tokens[14].kind == TokenKind::String);
    Assert::AreEqual(std::string("u8\"a\""), std::string(list.tokens[1].text));
    Assert::AreEqual(std::string("L'a'"), std::string(list.tokens[9].text));
  }

  TEST_METHOD(AStringHoldsAnEscapedQuote)
  {
    const Listing list = Listed("\"a\\\"b\" 'c' '\\'' \"\\\\\" x");
    Assert::AreEqual(std::size_t{6}, list.tokens.size());
    Assert::IsTrue(list.tokens[0].kind == TokenKind::String);
    Assert::AreEqual(std::string("\"a\\\"b\""), std::string(list.tokens[0].text));
    Assert::IsTrue(list.tokens[1].kind == TokenKind::Character);
    Assert::IsTrue(list.tokens[2].kind == TokenKind::Character);
    Assert::IsTrue(list.tokens[3].kind == TokenKind::String);
    Assert::AreEqual(std::string("x"), std::string(list.tokens[4].text));
  }

  TEST_METHOD(AQuoteThatDoesNotEndIsAFault)
  {
    ExpectFault("a \"abc\nd", CompileFault::UnterminatedString, 1, 3);
    ExpectFault("a 'x", CompileFault::UnterminatedCharacter, 1, 3);
    ExpectFault("u8\"x", CompileFault::UnterminatedString, 1, 1);
    ExpectFault("\"x\\", CompileFault::UnterminatedString, 1, 1);
    ExpectFault("''", CompileFault::EmptyCharacter, 1, 1);
    ExpectFault("x L''", CompileFault::EmptyCharacter, 1, 3);
  }

  TEST_METHOD(ACharacterThatBeginsNoTokenIsAFault)
  {
    ExpectFault("a @ b", CompileFault::StrayCharacter, 1, 3);
    ExpectFault("a\n$x", CompileFault::StrayCharacter, 2, 1);
    ExpectFault("`", CompileFault::StrayCharacter, 1, 1);
    ExpectFault("a \x01 b", CompileFault::StrayCharacter, 1, 3);
    ExpectFault("a \\ b", CompileFault::StrayCharacter, 1, 3);
  }

  TEST_METHOD(AStrayCharacterIsNoFaultWhereNothingReadsIt)
  {
    Assert::AreEqual(std::string("a b"), Pp("a\n#if 0\n@ don't $ `\n#else\nb\n#endif\n"));
    // Only stringized, it is not a token that reaches the output.
    Assert::AreEqual(std::string("\"@\""), Pp("#define s(x) #x\ns(@)"));
    // Or dropped by a macro that does not use it.
    Assert::AreEqual(std::string("1"), Pp("#define f(x) 1\nf(@)"));
    // It is a token the macro produced, and so it stands where the macro was used.
    ExpectFault("#define f(x) x\nf(@)", CompileFault::StrayCharacter, 2, 1);
  }

  TEST_METHOD(AStrayCharacterInAMacroIsAFaultWhereItIsUsed)
  {
    ExpectFault("#define A @\nA\n", CompileFault::StrayCharacter, 2, 1);
    Assert::AreEqual(std::string("ok"), Pp("#define A @\nok\n"));
  }

  TEST_METHOD(BytesThatAreNotUtf8AreAFaultAtTheirPlace)
  {
    ExpectFault("ab\n  c\xFF", CompileFault::BadEncoding, 2, 4);
    ExpectFault("\xC0\x80", CompileFault::BadEncoding, 1, 1);         // overlong
    ExpectFault("a\xE0\x80\x80", CompileFault::BadEncoding, 1, 2);    // overlong
    ExpectFault("\xED\xA0\x80", CompileFault::BadEncoding, 1, 1);     // a surrogate
    ExpectFault("\xF4\x90\x80\x80", CompileFault::BadEncoding, 1, 1); // above U+10FFFF
    ExpectFault("x\xC3", CompileFault::BadEncoding, 1, 2);            // cut short
    ExpectFault("\x80", CompileFault::BadEncoding, 1, 1);             // a continuation byte alone
    ExpectFault("\"\xC3(\"", CompileFault::BadEncoding, 1, 2);
    Assert::AreEqual(std::string("\xF0\x9F\x98\x80"), Pp("\xF0\x9F\x98\x80"));
  }

  TEST_METHOD(BadEncodingIsAFaultInASkippedGroupToo)
  {
    ExpectFault("#if 0\n\xFF\n#endif\n", CompileFault::BadEncoding, 2, 1);
  }

  TEST_METHOD(ALeadingByteOrderMarkIsNotText)
  {
    Assert::AreEqual(std::string("a"), Pp("\xEF\xBB\xBF"
                                          "a"));
    const Listing list = Listed("\xEF\xBB\xBF"
                                "a");
    Assert::AreEqual(std::uint32_t{4}, list.tokens[0].place.column);
  }

  TEST_METHOD(AHeaderNameIsReadOnlyAfterInclude)
  {
    Assert::AreEqual(std::string("a < b . h >"), Pp("a <b.h>"));
    SourceSet set;
    set.Add("main.c", "#include <x/y.h>\nafter").Add("x/y.h", "inside");
    Assert::AreEqual(std::string("inside after"), PpSet(set, "main.c"));
    SourceSet spaced;
    spaced.Add("main.c", "#  include   <y.h>  // c\nafter").Add("y.h", "inside");
    Assert::AreEqual(std::string("inside after"), PpSet(spaced, "main.c"));
  }

  // ---- Conditionals and the other directives -----------------------------------------------------------------------

  TEST_METHOD(TheNullDirectiveDoesNothing)
  {
    Assert::AreEqual(std::string("a b"), Pp("a\n#\n# /* c */\nb\n"));
  }

  TEST_METHOD(OnlyTheFirstTrueGroupIsTaken)
  {
    Assert::AreEqual(std::string("one"), Pp("#if 1\none\n#elif 1\ntwo\n#else\nthree\n#endif"));
    Assert::AreEqual(std::string("two"), Pp("#if 0\none\n#elif 1\ntwo\n#elif 1\ntwo again\n#else\nthree\n#endif"));
    Assert::AreEqual(std::string("three"), Pp("#if 0\none\n#elif 0\ntwo\n#else\nthree\n#endif"));
    Assert::AreEqual(std::string(""), Pp("#if 0\none\n#elif 0\ntwo\n#endif"));
  }

  TEST_METHOD(IfdefAndIfndef)
  {
    Assert::AreEqual(std::string("a c"), Pp("#define X\n#ifdef X\na\n#else\nb\n#endif\n#ifndef X\nb\n#else\nc\n#endif"));
    Assert::AreEqual(std::string("yes yes"), Pp("#ifdef __STDC__\nyes\n#endif\n#ifndef NOT_DEFINED\nyes\n#endif"));
    Assert::AreEqual(std::string("yes"), Pp("#define X 0\n#ifdef X\nyes\n#endif"));
    ExpectFault("#ifdef\n#endif", CompileFault::BadDirective, 1);
    ExpectFault("#ifdef 3\n#endif", CompileFault::BadDirective, 1);
    ExpectFault("#ifdef X Y\n#endif", CompileFault::BadDirective, 1);
  }

  TEST_METHOD(ElifdefAndElifndef)
  {
    Assert::AreEqual(std::string("b"), Pp("#define B\n#ifdef A\na\n#elifdef B\nb\n#else\nc\n#endif"));
    Assert::AreEqual(std::string("c"), Pp("#define B\n#ifdef A\na\n#elifndef B\nb\n#else\nc\n#endif"));
    Assert::AreEqual(std::string("b"), Pp("#ifdef A\na\n#elifndef B\nb\n#else\nc\n#endif"));
    Assert::AreEqual(std::string("a"), Pp("#define A\n#ifdef A\na\n#elifdef A\nb\n#endif"));
  }

  TEST_METHOD(ConditionalsNest)
  {
    Assert::AreEqual(std::string("x z"),
                     Pp("#if 1\n#if 0\ny\n#else\nx\n#endif\n#else\nw\n#endif\n#if 0\n#if 1\nv\n#endif\n#else\nz\n#endif"));
    // A group that is skipped does not look at the conditions inside it.
    Assert::AreEqual(std::string("ok"), Pp("#if 0\n#if 1/0\n#elif\n#else\n#endif\n#elif 1\nok\n#endif"));
  }

  TEST_METHOD(AnElifAfterAGroupWasTakenIsNotEvaluated)
  {
    Assert::AreEqual(std::string("a"), Pp("#if 1\na\n#elif 1/0\nb\n#elif @\n#endif"));
    ExpectFault("#if 0\n#elif 1/0\n#endif", CompileFault::ConditionDividesByZero, 2);
  }

  TEST_METHOD(DirectivesInASkippedGroupAreOnlyTrackedForNesting)
  {
    Assert::AreEqual(std::string("ok"),
                     Pp("#if 0\n#unknown thing\n#define A 1\n#include <nothing>\n#error no\n#pragma wrong\n#line 0\n#endif\nok"));
    Assert::AreEqual(std::string("A"), Pp("#if 0\n#define A 1\n#endif\nA"));
    ExpectFault("#unknown\n", CompileFault::UnknownDirective, 1, 2);
    ExpectFault("a\n#if 1\n  #  frobnicate x\n#endif", CompileFault::UnknownDirective, 3, 6);
    ExpectFault("#42\n", CompileFault::UnknownDirective, 1, 2);
  }

  TEST_METHOD(ConditionalsThatDoNotBalanceAreAFault)
  {
    ExpectFault("a\n#if 1\nb\n", CompileFault::ConditionalUnbalanced, 2, 2);
    ExpectFault("#if 1\n#if 1\n#endif\n", CompileFault::ConditionalUnbalanced, 1, 2);
    ExpectFault("#endif\n", CompileFault::ConditionalUnbalanced, 1, 2);
    ExpectFault("a\n#else\n", CompileFault::ConditionalUnbalanced, 2, 2);
    ExpectFault("#elif 1\n", CompileFault::ConditionalUnbalanced, 1, 2);
    ExpectFault("#if 1\n#else\n#else\n#endif", CompileFault::ConditionalUnbalanced, 3, 2);
    ExpectFault("#if 1\n#else\n#elif 1\n#endif", CompileFault::ConditionalUnbalanced, 3, 2);
    ExpectFault("#if 0\n#if 1\n#endif\n", CompileFault::ConditionalUnbalanced, 1, 2);
  }

  TEST_METHOD(AnElseAndAnEndifTakeNothingMore)
  {
    ExpectFault("#if 1\n#else junk\n#endif", CompileFault::BadDirective, 2, 7);
    ExpectFault("#if 1\n#endif junk", CompileFault::BadDirective, 2, 8);
    Assert::AreEqual(std::string("a"), Pp("#if 1\na\n#else /* c */ \n#endif // c\n"));
    Assert::AreEqual(std::string(""), Pp("#if 0\n#if 1\n#else junk in a skipped group is not read\n#endif junk\n#endif"));
  }

  TEST_METHOD(AnErrorDirectiveIsAFault)
  {
    ExpectFault("a\n#error stop here", CompileFault::ErrorDirective, 2, 2);
    Assert::AreEqual(std::string("a"), Pp("#if 0\n#error no\n#endif\na"));
    Assert::AreEqual(std::string("a"), Pp("#ifdef NOT\n#error no\n#endif\na"));
  }

  TEST_METHOD(AWarningDirectiveHasNoEffect)
  {
    Assert::AreEqual(std::string("a b"), Pp("a\n#warning be careful don't\nb"));
  }

  TEST_METHOD(OnlyPragmaOnceIsKnown)
  {
    ExpectFault("#pragma omp parallel", CompileFault::UnknownPragma, 1, 2);
    ExpectFault("#pragma", CompileFault::UnknownPragma, 1, 2);
    ExpectFault("#pragma STDC FP_CONTRACT ON", CompileFault::UnknownPragma, 1, 2);
    ExpectFault("#pragma once extra", CompileFault::BadDirective, 1, 14);
    Assert::AreEqual(std::string("a"), Pp("#pragma once\na"));
    Assert::AreEqual(std::string("a"), Pp("#if 0\n#pragma wrong\n#endif\na"));
  }

  TEST_METHOD(PragmaOnceKeepsAFileFromBeingIncludedAgain)
  {
    SourceSet set;
    set.Add("main.c", "#include \"once.h\"\n#include \"once.h\"\n#include <once.h>\n#include \"twice.h\"\n#include \"twice.h\"\nend")
      .Add("once.h", "#pragma once\nonce")
      .Add("twice.h", "twice");
    Assert::AreEqual(std::string("once twice twice end"), PpSet(set, "main.c"));
  }

  TEST_METHOD(PragmaOnceIsPerFileAndNotPerName)
  {
    SourceSet set;
    set.Add("main.c", "#include \"a/x.h\"\n#include \"a/../a/x.h\"\n#include \"a/./x.h\"\n#include \"a/y.h\"\nend")
      .Add("a/x.h", "#pragma once\nx")
      .Add("a/y.h", "#include \"x.h\"\ny");
    Assert::AreEqual(std::string("x y end"), PpSet(set, "main.c"));
  }

  TEST_METHOD(ThePragmaOperatorTakesThePlaceOfAPragmaDirective)
  {
    SourceSet set;
    set.Add("main.c", "#include \"h.h\"\n#include \"h.h\"\nend").Add("h.h", "_Pragma(\"once\") h");
    Assert::AreEqual(std::string("h end"), PpSet(set, "main.c"));
    ExpectFault("a _Pragma(\"omp parallel\") b", CompileFault::UnknownPragma, 1, 3);
    ExpectFault("_Pragma(once)", CompileFault::BadDirective, 1, 1);
    ExpectFault("_Pragma(", CompileFault::BadDirective, 1, 1);
    ExpectFault("#define P(x) _Pragma(#x)\nP(frob 1)", CompileFault::UnknownPragma, 2, 1);
    Assert::AreEqual(std::string("a b"), Pp("#define P(x) _Pragma(#x)\na P(once) b"));
  }

  TEST_METHOD(TheLineDirectiveChangesLineAndFileNames)
  {
    Assert::AreEqual(std::string("1 \"main.c\" 100 \"main.c\" 101"), Pp("__LINE__ __FILE__\n#line 100\n__LINE__ __FILE__\n__LINE__"));
    Assert::AreEqual(std::string("100 \"main.c\" 101 200 \"new.c\" 201"),
                     Pp("#line 100\n__LINE__ __FILE__\n__LINE__\n#line 200 \"new.c\"\n__LINE__ __FILE__\n__LINE__"));
    Assert::AreEqual(std::string("\"a\\\"b\\\\c\""), Pp("#line 5 \"a\\\"b\\\\c\"\n__FILE__"));
  }

  TEST_METHOD(ALineDirectiveDoesNotMoveThePlaceOfATokenInTheFile)
  {
    const Listing list = Listed("a\n#line 100\nb");
    Assert::AreEqual(std::uint32_t{3}, list.tokens[1].place.line);
  }

  TEST_METHOD(ALineDirectiveMayNameItsNumberByAMacro)
  {
    Assert::AreEqual(std::string("40"), Pp("#define N 40\n#line N\n__LINE__"));
    Assert::AreEqual(std::string("\"x.c\" 8"), Pp("#define F \"x.c\"\n#define N 8\n#line N F\n__FILE__ __LINE__"));
  }

  TEST_METHOD(ABadLineDirectiveIsAFault)
  {
    ExpectFault("#line", CompileFault::BadLineDirective, 1, 2);
    ExpectFault("#line 0", CompileFault::BadLineDirective, 1);
    ExpectFault("#line 2147483648", CompileFault::BadLineDirective, 1);
    ExpectFault("#line 12ab", CompileFault::BadLineDirective, 1);
    ExpectFault("#line x", CompileFault::BadLineDirective, 1);
    ExpectFault("#line 5 6", CompileFault::BadLineDirective, 1);
    ExpectFault("#line 5 L\"x\"", CompileFault::BadLineDirective, 1);
    ExpectFault("#line 5 \"x\" y", CompileFault::BadLineDirective, 1, 2);
    Assert::AreEqual(std::string("2147483647"), Pp("#line 2147483647\n__LINE__"));
  }

  // ---- Embed --------------------------------------------------------------------------------------------------------

  TEST_METHOD(AnEmbedIsTheBytesOfTheResourceAsNumbers)
  {
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#embed \"data\""));
    Assert::AreEqual(std::string("{ 1 , 2 , 3 }"), PpEmbed("{\n#embed \"data\"\n}"));
    Assert::AreEqual(std::string("104 , 105"), PpEmbed("#embed \"text\""));
    Assert::AreEqual(std::string("255 , 0 , 128"), PpEmbed("#embed \"dir/inner.bin\""));
    Assert::AreEqual(std::string("a"), PpEmbed("#embed \"empty\"\na"));
    Assert::AreEqual(std::string("1 , 2 , 3 1 , 2 , 3"), PpEmbed("#embed <data>\n#embed \"data\""));
  }

  TEST_METHOD(AnEmbedsTokensAreNumbersAndCommasAtTheDirectivesPlace)
  {
    SourceSet set;
    set.Add("main.c", "\n  #  embed \"data\"").AddResource("data", std::string_view("\x07\x80", 2));
    const auto result = set.Preprocess("main.c", {}, {""});
    Assert::IsTrue(result.has_value());
    Assert::AreEqual(std::size_t{4}, result->tokens.size());
    Assert::IsTrue(result->tokens[0].kind == TokenKind::Number && result->tokens[0].text == "7");
    Assert::IsTrue(result->tokens[1].kind == TokenKind::Punctuator && result->tokens[1].punctuator == Punctuator::Comma);
    Assert::IsTrue(result->tokens[2].kind == TokenKind::Number && result->tokens[2].text == "128");
    for (std::size_t i = 0; i < 3; ++i)
    {
      Assert::AreEqual(std::uint32_t{2}, result->tokens[i].place.line);
      Assert::AreEqual(std::uint32_t{6}, result->tokens[i].place.column);
    }
  }

  TEST_METHOD(AnEmbedLimitCapsTheBytes)
  {
    Assert::AreEqual(std::string("1 , 2"), PpEmbed("#embed \"data\" limit(2)"));
    Assert::AreEqual(std::string("1 , 2"), PpEmbed("#embed \"data\" __limit__(1 + 1)"));
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#embed \"data\" limit(100)"));
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#embed \"data\" limit(0xFFFFFFFFFFFFFFFFu)"));
    Assert::AreEqual(std::string("x"), PpEmbed("#embed \"data\" limit(0)\nx"));
    Assert::AreEqual(std::string("1"), PpEmbed("#define N 1\n#embed \"data\" limit(N)"));
    Assert::AreEqual(std::string("1 , 2"), PpEmbed("#define N 2\n#embed \"data\" limit(defined(N) + defined N)"));
  }

  TEST_METHOD(AnEmbedLimitMustBeAConstantExpressionThatIsNotBelowZero)
  {
    ExpectEmbedFault("#embed \"data\" limit(-1)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit()", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit(x y)", CompileFault::BadCondition);
    ExpectEmbedFault("#embed \"data\" limit(1/0)", CompileFault::ConditionDividesByZero);
    Assert::AreEqual(std::string("1"), PpEmbed("#embed \"data\" limit(-1 + 2)"));
  }

  TEST_METHOD(AnEmbedPrefixAndSuffixComeOnlyWithBytes)
  {
    Assert::AreEqual(std::string("{ 1 , 2 , 3 }"), PpEmbed("#embed \"data\" prefix({) suffix(})"));
    Assert::AreEqual(std::string("{ 1 } ;"), PpEmbed("#embed \"data\" limit(1) suffix(}) prefix({)\n;"));
    Assert::AreEqual(std::string("( ) 1"), PpEmbed("#embed \"data\" limit(1) prefix(())"));
    Assert::AreEqual(std::string("a"), PpEmbed("#embed \"empty\" prefix(p) suffix(s)\na"));
    Assert::AreEqual(std::string("a"), PpEmbed("#embed \"data\" limit(0) prefix(p) suffix(s)\na"));
    Assert::AreEqual(std::string("p ( q ) 1 s"), PpEmbed("#embed \"data\" limit(1) prefix(p(q)) __suffix__(s)"));
  }

  TEST_METHOD(AnEmbedIfEmptyComesOnlyWithoutBytes)
  {
    Assert::AreEqual(std::string("0"), PpEmbed("#embed \"empty\" if_empty(0)"));
    Assert::AreEqual(std::string("0"), PpEmbed("#embed \"data\" limit(0) __if_empty__(0)"));
    Assert::AreEqual(std::string("0 1"), PpEmbed("#embed \"data\" limit(0) if_empty(0) suffix(s)\n1"));
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#embed \"data\" if_empty(0)"));
    Assert::AreEqual(std::string("a"), PpEmbed("#embed \"empty\" if_empty()\na"));
  }

  TEST_METHOD(AnEmbedsPrefixSuffixAndIfEmptyAreExpandedWhereTheyLand)
  {
    Assert::AreEqual(std::string("7 1 , 2 , 3 9"), PpEmbed("#define P 7\n#define S 9\n#embed \"data\" prefix(P) suffix(S)"));
    Assert::AreEqual(std::string("5"), PpEmbed("#define E 5\n#embed \"empty\" if_empty(E)"));
  }

  TEST_METHOD(AnEmbedMayNameItsResourceByAMacro)
  {
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#define R \"data\"\n#embed R"));
    Assert::AreEqual(std::string("1 , 2"), PpEmbed("#define R \"data\"\n#embed R limit(2)"));
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#define D data\n#define H < D >\n#embed H"));
    Assert::AreEqual(std::string("1 , 2 , 3"), PpEmbed("#define R <data>\n#embed R"));
  }

  TEST_METHOD(AnEmbedParameterGivenTwiceIsAFault)
  {
    ExpectEmbedFault("#embed \"data\" limit(1) limit(2)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit(1) __limit__(2)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" prefix(a) prefix(b)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" suffix(a) __suffix__(b)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" if_empty(a) if_empty(b)", CompileFault::BadDirective);
  }

  TEST_METHOD(AnEmbedParameterThatIsNotStandardIsAFault)
  {
    ExpectEmbedFault("#embed \"data\" other(1)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" clang::offset(1)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit(1) vendor::thing", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" __other__", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" 3", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit(1),", CompileFault::BadDirective);
  }

  TEST_METHOD(AnEmbedWithParenthesesThatDoNotBalanceIsAFault)
  {
    ExpectEmbedFault("#embed \"data\" prefix((", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" prefix((a)", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" limit(1", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" suffix(a) )", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data\" prefix", CompileFault::BadDirective);
  }

  TEST_METHOD(AnEmbedThatIsNotWrittenAsADirectiveIsAFault)
  {
    ExpectEmbedFault("#embed", CompileFault::BadDirective);
    ExpectEmbedFault("#embed 3", CompileFault::BadDirective);
    ExpectEmbedFault("#embed data", CompileFault::BadDirective);
    ExpectEmbedFault("#embed <data", CompileFault::BadDirective);
    ExpectEmbedFault("#embed \"data", CompileFault::UnterminatedString);
    ExpectEmbedFault("#embed L\"data\"", CompileFault::BadDirective);
    SourceSet unclosed;
    unclosed.Add("main.c", "#define H <data\n#embed H").AddResource("data", "x");
    ExpectSetFault(unclosed, "main.c", CompileFault::BadDirective, {}, {""});
  }

  TEST_METHOD(AnEmbedOfWhatIsNotThereIsAFaultAtTheDirective)
  {
    ExpectEmbedFault("#embed \"nothing\"", CompileFault::IncludeNotFound);
    ExpectEmbedFault("#embed <nothing>", CompileFault::IncludeNotFound);
    ExpectEmbedFault("#embed \"/data\"", CompileFault::IncludeNotFound);
    ExpectEmbedFault("#embed \"../data\"", CompileFault::IncludeNotFound);
    ExpectEmbedFault("#embed \"\"", CompileFault::IncludeNotFound);
  }

  TEST_METHOD(AnEmbedInAGroupThatIsSkippedIsNotRead)
  {
    Assert::AreEqual(std::string("a"), PpEmbed("#if 0\n#embed \"nothing\" garbage(\n#endif\na"));
  }

  TEST_METHOD(AnEmbedLooksWhereTheQuotedFormAndTheAngleFormSay)
  {
    SourceSet set;
    set.Add("src/main.c", "#embed \"one\"\n#embed \"two\"\n#embed <three>\n#embed \"three\"")
      .AddResource("src/one", "a")
      .AddResource("res/one", "b")
      .AddResource("res/two", "c")
      .AddResource("one", "d")
      .AddResource("three", "e")
      .AddResource("res/three", "f");
    Assert::AreEqual(std::string("97 99 102 102"), PpSet(set, "src/main.c", {}, {"res"}));
    Assert::AreEqual(std::string("97 99 102 102"), PpSet(set, "src/main.c", {"res"}, {"res"}));
    Assert::AreEqual(std::string("97 99 101 101"), PpSet(set, "src/main.c", {}, {"", "res"}));
    SourceSet angled;
    angled.Add("main.c", "#embed <x>").AddResource("x", "q");
    ExpectSetFault(angled, "main.c", CompileFault::IncludeNotFound);
    ExpectSetFault(angled, "main.c", CompileFault::IncludeNotFound, {""});
    Assert::AreEqual(std::string("113"), PpSet(angled, "main.c", {}, {""}));
  }

  TEST_METHOD(AnEmbedFindsAHeaderToo)
  {
    SourceSet set;
    set.Add("main.c", "#embed \"a.h\"").Add("a.h", "AB");
    Assert::AreEqual(std::string("65 , 66"), PpSet(set, "main.c"));
    Assert::AreEqual(std::string("65 , 66"), PpSet(set, "main.c", {}, {""}));
  }

  TEST_METHOD(AResourceIsNeverFoundByInclude)
  {
    SourceSet set;
    set.Add("main.c", "#include \"data.h\"\nx").AddResource("data.h", "int a;");
    ExpectSetFault(set, "main.c", CompileFault::IncludeNotFound, {}, {""});
    SourceSet angled;
    angled.Add("main.c", "#include <data.h>\nx").AddResource("lib/data.h", "int a;");
    ExpectSetFault(angled, "main.c", CompileFault::IncludeNotFound, {"lib"}, {"lib"});
    SourceSet probe;
    probe.Add("main.c", "#if __has_include(\"data.h\")\nyes\n#else\nno\n#endif").AddResource("data.h", "x");
    Assert::AreEqual(std::string("no"), PpSet(probe, "main.c", {}, {""}));
    // A resource of one name does not hide a header of another, nor a later directory's header.
    SourceSet later;
    later.Add("main.c", "#include <h.h>").AddResource("one/h.h", "bytes").Add("two/h.h", "from_two");
    Assert::AreEqual(std::string("from_two"), PpSet(later, "main.c", {"one", "two"}, {"one"}));
  }

  TEST_METHOD(AResourceMayHoldAnyBytes)
  {
    SourceSet set;
    set.Add("main.c", "#embed \"blob\" limit(8)").AddResource("blob", std::string_view("\xFF\xFE\x00\xC0\x80\xED\xA0\x80\x01", 9));
    Assert::AreEqual(std::string("255 , 254 , 0 , 192 , 128 , 237 , 160 , 128"), PpSet(set, "main.c", {}, {""}));
    // The same bytes are not a header or a program.
    SourceSet asHeader;
    asHeader.Add("main.c", "#include \"blob\"").Add("blob", std::string_view("\xFF\xFE", 2));
    ExpectSetFault(asHeader, "main.c", CompileFault::BadEncoding);
  }

  TEST_METHOD(AResourceIsNotATranslationUnit)
  {
    SourceSet set;
    set.AddResource("main.c", "int a;");
    ExpectSetFault(set, "main.c", CompileFault::NoSource);
  }

  TEST_METHOD(AnEmbedMakesNoMoreThanItsCeiling)
  {
    SourceSet over;
    over.Add("main.c", "#embed \"big\"").AddResource("big", std::string(NccCore::EMBED_BYTES_MAX + 1, 'z'));
    ExpectSetFault(over, "main.c", CompileFault::ExpansionTooLarge, {}, {""});
    SourceSet capped;
    capped.Add("main.c", "#embed \"big\" limit(2)").AddResource("big", std::string(NccCore::EMBED_BYTES_MAX + 1, 'z'));
    Assert::AreEqual(std::string("122 , 122"), PpSet(capped, "main.c", {}, {""}));
    SourceSet exact;
    exact.Add("main.c", "#embed \"big\"").AddResource("big", std::string(NccCore::EMBED_BYTES_MAX, 'z'));
    const auto result = exact.Preprocess("main.c", {}, {""});
    Assert::IsTrue(result.has_value());
    Assert::AreEqual(NccCore::EMBED_BYTES_MAX * 2, result->tokens.size()); // a number and a comma for each byte, less one, and End
    SourceSet padded;
    padded.Add("main.c", "#embed \"big\" suffix(a b)").AddResource("big", std::string(NccCore::EMBED_BYTES_MAX, 'z'));
    ExpectSetFault(padded, "main.c", CompileFault::ExpansionTooLarge, {}, {""});
  }

  // ---- __has_embed --------------------------------------------------------------------------------------------------

  TEST_METHOD(HasEmbedSaysNotFoundFoundOrEmpty)
  {
    Assert::AreEqual(std::string("0 1 2"), PpEmbed("#if __has_embed(\"nothing\") == 0\n0\n#endif\n"
                                                   "#if __has_embed(\"data\") == 1\n1\n#endif\n"
                                                   "#if __has_embed(\"empty\") == 2\n2\n#endif"));
    Assert::AreEqual(std::string("0 1 2"), PpEmbed("#if __has_embed(\"nothing\") == __STDC_EMBED_NOT_FOUND__\n0\n#endif\n"
                                                   "#if __has_embed(<data>) == __STDC_EMBED_FOUND__\n1\n#endif\n"
                                                   "#if __has_embed(<empty>) == __STDC_EMBED_EMPTY__\n2\n#endif"));
    Assert::AreEqual(std::string("yes"), PpEmbed("#ifdef __has_embed\nyes\n#endif"));
    Assert::AreEqual(std::string("no"), PpEmbed("#if __has_embed(\"nothing\")\nyes\n#else\nno\n#endif"));
  }

  TEST_METHOD(HasEmbedCountsTheBytesAfterTheLimit)
  {
    Assert::AreEqual(std::string("1"), PpEmbed("#if __has_embed(\"data\" limit(1)) == 1\n1\n#endif"));
    Assert::AreEqual(std::string("2"), PpEmbed("#if __has_embed(\"data\" limit(0)) == 2\n2\n#endif"));
    Assert::AreEqual(std::string("2"), PpEmbed("#if __has_embed(\"data\" __limit__(0)) == __STDC_EMBED_EMPTY__\n2\n#endif"));
    Assert::AreEqual(std::string("1"), PpEmbed("#if __has_embed(\"data\" limit(9) prefix(x) suffix(y) if_empty(z)) == 1\n1\n#endif"));
    Assert::AreEqual(std::string("2"), PpEmbed("#if __has_embed(\"data\" if_empty(z) limit(0)) == 2\n2\n#endif"));
  }

  TEST_METHOD(HasEmbedIsNotFoundForAParameterThatIsNotStandard)
  {
    Assert::AreEqual(std::string("0"), PpEmbed("#if __has_embed(\"data\" clang::offset(1)) == 0\n0\n#endif"));
    Assert::AreEqual(std::string("0"), PpEmbed("#if __has_embed(\"data\" limit(1) other) == 0\n0\n#endif"));
    Assert::AreEqual(std::string("0"), PpEmbed("#if __has_embed(\"data\" vendor::p(1, (2))) == 0\n0\n#endif"));
  }

  TEST_METHOD(HasEmbedNamesItsResourceAsAnEmbedDoes)
  {
    Assert::AreEqual(std::string("1"), PpEmbed("#define R \"data\"\n#if __has_embed(R) == 1\n1\n#endif"));
    Assert::AreEqual(std::string("1"), PpEmbed("#define R <data>\n#define L 2\n#if __has_embed(R limit(L)) == 1\n1\n#endif"));
    Assert::AreEqual(std::string("0"), PpEmbed("#if __has_embed(\"/data\") == 0\n0\n#endif"));
    SourceSet set;
    set.Add("main.c", "#if __has_embed(<x>)\nyes\n#else\nno\n#endif").AddResource("x", "q");
    Assert::AreEqual(std::string("no"), PpSet(set, "main.c"));
    Assert::AreEqual(std::string("yes"), PpSet(set, "main.c", {}, {""}));
  }

  TEST_METHOD(HasEmbedMustBeWrittenAsItIs)
  {
    for (const char* const text : {"#if __has_embed\n#endif", "#if __has_embed()\n#endif", "#if __has_embed(3)\n#endif",
                                   "#if __has_embed(\"data\" limit(1)\n#endif", "#if __has_embed(\"data\" limit(1) limit(1))\n#endif",
                                   "#if __has_embed(\"data\" limit(-1))\n#endif", "#if __has_embed(\"data\" limit)\n#endif"})
    {
      ExpectEmbedFault(text, CompileFault::BadCondition);
    }
  }

  TEST_METHOD(TheEmbedMacrosAreDefined)
  {
    Assert::AreEqual(std::string("0 1 2"), Pp("__STDC_EMBED_NOT_FOUND__ __STDC_EMBED_FOUND__ __STDC_EMBED_EMPTY__"));
  }

  // ---- Include ------------------------------------------------------------------------------------------------------

  TEST_METHOD(AQuotedIncludeLooksBesideTheFileThatIncludesIt)
  {
    SourceSet set;
    set.Add("main.c", "#include \"inc/a.h\"\nmain").Add("inc/a.h", "#include \"b.h\"\na").Add("inc/b.h", "inside_inc").Add("b.h", "top");
    Assert::AreEqual(std::string("inside_inc a main"), PpSet(set, "main.c"));
  }

  TEST_METHOD(AQuotedIncludeThenTriesTheDirectoriesAndTheTop)
  {
    SourceSet set;
    set.Add("src/main.c", "#include \"one.h\"\n#include \"two.h\"\n#include \"three.h\"\n#include \"dir/four.h\"\n#include \"own.h\"")
      .Add("one.h", "top_one")
      .Add("first/one.h", "first_one")
      .Add("first/two.h", "first_two")
      .Add("second/two.h", "second_two")
      .Add("second/three.h", "second_three")
      .Add("first/dir/four.h", "first_four")
      .Add("dir/four.h", "top_four")
      .Add("src/own.h", "src_own")
      .Add("own.h", "top_own");
    // Beside the includer first, then each directory in the order given, then the top of the set.
    Assert::AreEqual(std::string("first_one first_two second_three first_four src_own"), PpSet(set, "src/main.c", {"first", "second"}));
    Assert::AreEqual(std::string("first_one second_two second_three first_four src_own"), PpSet(set, "src/main.c", {"second", "first"}));
    SourceSet top;
    top.Add("src/main.c", "#include \"one.h\"\n#include \"two.h\"")
      .Add("one.h", "top_one")
      .Add("two.h", "top_two")
      .Add("first/one.h", "first_one");
    Assert::AreEqual(std::string("top_one top_two"), PpSet(top, "src/main.c"));
    Assert::AreEqual(std::string("first_one top_two"), PpSet(top, "src/main.c", {"first"}));
  }

  TEST_METHOD(AnAngleIncludeDoesNotLookBesideTheFile)
  {
    SourceSet set;
    set.Add("main.c", "#include \"d/a.h\"")
      .Add("d/a.h", "#include <b.h>\na")
      .Add("d/b.h", "beside")
      .Add("lib/b.h", "in_lib")
      .Add("b.h", "top");
    Assert::AreEqual(std::string("in_lib a"), PpSet(set, "main.c", {"lib"}));
    Assert::AreEqual(std::string("top a"), PpSet(set, "main.c", {}));
    Assert::AreEqual(std::string("top a"), PpSet(set, "main.c", {"nowhere"}));
  }

  TEST_METHOD(AnEmptyDirectoryIsTheTopOfTheSet)
  {
    SourceSet set;
    set.Add("main.c", "#include <x.h>").Add("x.h", "x").Add("lib/x.h", "lib_x");
    Assert::AreEqual(std::string("x"), PpSet(set, "main.c", {""}));
    Assert::AreEqual(std::string("lib_x"), PpSet(set, "main.c", {"lib", ""}));
    Assert::AreEqual(std::string("x"), PpSet(set, "main.c", {"", "lib"}));
  }

  TEST_METHOD(DotAndDotDotSegmentsAreResolvedLikeAPath)
  {
    SourceSet set;
    set.Add("main.c", "#include \"inc/sub/a.h\"\nend")
      .Add("inc/sub/a.h", "#include \"../up.h\"\n#include \"./same.h\"\n#include \"x/../y.h\"\na")
      .Add("inc/up.h", "up")
      .Add("inc/sub/same.h", "same")
      .Add("inc/sub/y.h", "y");
    Assert::AreEqual(std::string("up same y a end"), PpSet(set, "main.c"));
  }

  TEST_METHOD(ADotDotAboveTheTopFindsNothing)
  {
    SourceSet set;
    set.Add("main.c", "#include \"../x.h\"").Add("x.h", "x");
    const CompileError error = FaultOfSet(set, "main.c");
    Assert::IsTrue(error.fault == CompileFault::IncludeNotFound);
    SourceSet below;
    below.Add("main.c", "#include \"a/../../x.h\"").Add("x.h", "x");
    Assert::IsTrue(FaultOfSet(below, "main.c").fault == CompileFault::IncludeNotFound);
    SourceSet absolute;
    absolute.Add("main.c", "#include \"/x.h\"").Add("x.h", "x");
    Assert::IsTrue(FaultOfSet(absolute, "main.c").fault == CompileFault::IncludeNotFound);
  }

  TEST_METHOD(AFileThatIsNotInTheSetIsAFaultAtTheDirective)
  {
    SourceSet set;
    set.Add("main.c", "a\n  #  include \"missing.h\"\n");
    const CompileError error = FaultOfSet(set, "main.c");
    Assert::IsTrue(error.fault == CompileFault::IncludeNotFound);
    Assert::AreEqual(std::uint32_t{2}, error.place.line);
    Assert::AreEqual(std::uint32_t{6}, error.place.column);
    Assert::IsTrue(FaultOfSet(SourceSet().Add("main.c", "#include <missing.h>"), "main.c").fault == CompileFault::IncludeNotFound);
  }

  TEST_METHOD(NamesAreComparedExactly)
  {
    SourceSet set;
    set.Add("main.c", "#include \"Lib.h\"").Add("lib.h", "lower");
    Assert::IsTrue(FaultOfSet(set, "main.c").fault == CompileFault::IncludeNotFound);
    SourceSet both;
    both.Add("main.c", "#include \"Lib.h\"\n#include \"lib.h\"").Add("lib.h", "lower").Add("Lib.h", "upper");
    Assert::AreEqual(std::string("upper lower"), PpSet(both, "main.c"));
  }

  TEST_METHOD(AnIncludeNamedByMacros)
  {
    SourceSet set;
    set
      .Add("main.c", "#define HEADER \"a.h\"\n#include HEADER\n#define NAME b\n#define ANGLE <NAME.h>\n#include ANGLE\n"
                     "#define str(x) #x\n#define xstr(x) str(x)\n#define INCFILE(n) vers ## n\n#include xstr(INCFILE(2).h)\nend")
      .Add("a.h", "a")
      .Add("b.h", "b")
      .Add("vers2.h", "v2");
    Assert::AreEqual(std::string("a b v2 end"), PpSet(set, "main.c"));
    SourceSet bad;
    bad.Add("main.c", "#define X 3\n#include X").Add("a.h", "a");
    Assert::IsTrue(FaultOfSet(bad, "main.c").fault == CompileFault::BadDirective);
    SourceSet extra;
    extra.Add("main.c", "#include \"a.h\" junk").Add("a.h", "a");
    Assert::IsTrue(FaultOfSet(extra, "main.c").fault == CompileFault::BadDirective);
    SourceSet nothing;
    nothing.Add("main.c", "#include\n").Add("a.h", "a");
    Assert::IsTrue(FaultOfSet(nothing, "main.c").fault == CompileFault::BadDirective);
  }

  TEST_METHOD(FilesThatIncludeEachOtherTooDeeplyAreAFault)
  {
    SourceSet loop;
    loop.Add("main.c", "#include \"main.c\"\nx");
    const CompileError error = FaultOfSet(loop, "main.c");
    Assert::IsTrue(error.fault == CompileFault::IncludeTooDeep);
    Assert::AreEqual(std::uint32_t{1}, error.place.line);
  }

  TEST_METHOD(TheIncludeDepthCeilingIsExact)
  {
    for (const std::uint32_t depth : {NccCore::INCLUDE_DEPTH_MAX, NccCore::INCLUDE_DEPTH_MAX + 1})
    {
      SourceSet set;
      for (std::uint32_t i = 1; i <= depth; ++i)
      {
        const std::string name = i == 1 ? "main.c" : "f" + std::to_string(i) + ".h";
        const std::string next = "f" + std::to_string(i + 1) + ".h";
        set.Add(name, i < depth ? "#include \"" + next + "\"\nlevel" + std::to_string(i) : "deepest");
      }
      const auto result = set.Preprocess("main.c");
      if (depth == NccCore::INCLUDE_DEPTH_MAX)
      {
        Assert::IsTrue(result.has_value());
        Assert::AreEqual(std::string("deepest"), Spell(*result).substr(0, 7));
      }
      else
      {
        Assert::IsFalse(result.has_value());
        Assert::IsTrue(result.error().fault == CompileFault::IncludeTooDeep);
      }
    }
  }

  TEST_METHOD(ATokenOfAnIncludedFileHasThatFilesIndexAndPlace)
  {
    SourceSet set;
    set.Add("main.c", "a\n#include \"h.h\"\nb").Add("h.h", "\n  inner");
    const auto result = set.Preprocess("main.c");
    Assert::IsTrue(result.has_value());
    Assert::AreEqual(std::string("a inner b"), Spell(*result));
    Assert::AreEqual(set.IndexOf("main.c"), result->tokens[0].place.file);
    Assert::AreEqual(set.IndexOf("h.h"), result->tokens[1].place.file);
    Assert::AreEqual(std::uint32_t{2}, result->tokens[1].place.line);
    Assert::AreEqual(std::uint32_t{3}, result->tokens[1].place.column);
    Assert::AreEqual(set.IndexOf("main.c"), result->tokens[2].place.file);
    Assert::AreEqual(std::uint32_t{3}, result->tokens[2].place.line);
    Assert::AreEqual(set.IndexOf("main.c"), result->tokens[3].place.file);
  }

  TEST_METHOD(AFaultInAnIncludedFileHasThatFilesIndex)
  {
    SourceSet set;
    set.Add("main.c", "#include \"h.h\"").Add("h.h", "x\n y @");
    const CompileError error = FaultOfSet(set, "main.c");
    Assert::IsTrue(error.fault == CompileFault::StrayCharacter);
    Assert::AreEqual(set.IndexOf("h.h"), error.place.file);
    Assert::AreEqual(std::uint32_t{2}, error.place.line);
    Assert::AreEqual(std::uint32_t{4}, error.place.column);
  }

  TEST_METHOD(AMacroDefinedInAHeaderIsKnownAfterwards)
  {
    SourceSet set;
    set.Add("main.c", "#include \"h.h\"\nTWICE(3) __FILE__").Add("h.h", "#define TWICE(x) x x\n__FILE__");
    Assert::AreEqual(std::string("\"h.h\" 3 3 \"main.c\""), PpSet(set, "main.c"));
  }

  TEST_METHOD(AConditionalMustEndInTheFileItBeganIn)
  {
    SourceSet set;
    set.Add("main.c", "#include \"h.h\"\n#endif").Add("h.h", "#if 1\nx");
    const CompileError error = FaultOfSet(set, "main.c");
    Assert::IsTrue(error.fault == CompileFault::ConditionalUnbalanced);
    Assert::AreEqual(set.IndexOf("h.h"), error.place.file);
    Assert::AreEqual(std::uint32_t{1}, error.place.line);
    SourceSet closing;
    closing.Add("main.c", "#if 1\n#include \"h.h\"\n#endif").Add("h.h", "#endif");
    const CompileError second = FaultOfSet(closing, "main.c");
    Assert::IsTrue(second.fault == CompileFault::ConditionalUnbalanced);
    Assert::AreEqual(closing.IndexOf("h.h"), second.place.file);
  }

  TEST_METHOD(AMacroCallDoesNotReachIntoAnotherFile)
  {
    SourceSet set;
    set.Add("main.c", "#define f(x) [x]\n#include \"h.h\"\n(1)").Add("h.h", "f");
    Assert::AreEqual(std::string("f ( 1 )"), PpSet(set, "main.c"));
    SourceSet open;
    open.Add("main.c", "#define f(x) [x]\n#include \"h.h\"\n1)").Add("h.h", "f(");
    const CompileError error = FaultOfSet(open, "main.c");
    Assert::IsTrue(error.fault == CompileFault::BadMacroCall);
    Assert::AreEqual(open.IndexOf("h.h"), error.place.file);
  }

  TEST_METHOD(ASourceFileThatIsNotInTheSetIsNoSource)
  {
    const auto result = NccCore::Preprocess(std::span<const SourceFile>(), 0, {});
    Assert::IsFalse(result.has_value());
    Assert::IsTrue(result.error().fault == CompileFault::NoSource);
  }

  // ---- Macros -------------------------------------------------------------------------------------------------------

  TEST_METHOD(ObjectLikeMacrosAreRescanned)
  {
    ExpectPp("#define A B + 1\n#define B C\n#define C 2\nA A", "2 + 1 2 + 1");
    ExpectPp("#define EMPTY\na EMPTY b", "a b");
    ExpectPp("#define A 1\n#undef A\nA #define A 2\nA", "A #define A 2 A");
    ExpectPp("#define A 1\n#undef A\n#define A 2\nA", "2");
    ExpectPp("#undef NOT_DEFINED\nx", "x");
  }

  TEST_METHOD(AFunctionLikeMacroNeedsItsArguments)
  {
    ExpectPp("#define f(x) <x>\nf ( 1 ) f\n(2) f /* c */ (3) f", "<1> <2> <3> f");
    ExpectPp("#define f(x) <x>\n#define g f\ng(1) g", "<1> f");
    ExpectPp("#define f(x) <x>\nf\n#define Z 9\n(Z)", "<9>");
    ExpectPp("#define f(x) [x]\nf(f)", "[f]");
    ExpectPp("#define f() 7\nf() f( ) f(/**/)", "7 7 7");
  }

  TEST_METHOD(ArgumentsAreSplitAtCommasOutsideParentheses)
  {
    ExpectPp("#define f(a,b) <a|b>\nf((1,2),3) f(g(1,2),(3,4))", "<(1,2)|3> <g(1,2)|(3,4)>");
    ExpectPp("#define f(a,b) <a|b>\nf(,) f( , x ) f(x,)", "<|> <|x> <x|>");
    ExpectPp("#define f(a,b) <a|b>\nf(1\n,\n2)", "<1|2>");
    // Brackets and braces do not hold a comma together, as parentheses do.
    ExpectFault("#define f(a,b) <a|b>\nf([1,2],3)", CompileFault::BadMacroCall, 2, 1);
  }

  TEST_METHOD(TheArgumentsOfAMacroMustMatchItsParameters)
  {
    ExpectFault("#define f(a,b) a\nf(1)", CompileFault::BadMacroCall, 2, 1);
    ExpectFault("#define f(a,b) a\nf(1,2,3)", CompileFault::BadMacroCall, 2, 1);
    ExpectFault("#define f() a\nf(1)", CompileFault::BadMacroCall, 2, 1);
    ExpectFault("#define f(a) a\nf(1,2)", CompileFault::BadMacroCall, 2, 1);
    ExpectFault("#define f(a) a\nf(1", CompileFault::BadMacroCall, 2, 1);
    ExpectFault("#define f(a) a\nx f((1)", CompileFault::BadMacroCall, 2, 3);
    ExpectFault("#define f(a,b,...) a\nf(1)", CompileFault::BadMacroCall, 2, 1);
    ExpectPp("#define f(a) <a>\nf()", "<>");
    ExpectPp("#define f(a,...) <a|__VA_ARGS__>\nf(1) f(1,) f(1,2,3)", "<1|> <1|> <1|2,3>");
  }

  TEST_METHOD(ACallMayRunOverSeveralLines)
  {
    ExpectPp("#define f(a,b) a+b\nf(\n1,\n2\n)", "1+2");
    const Listing list = Listed("#define f(a,b) a+b\nx f(\n1,\n2\n) y");
    // The tokens of an expansion stand where the macro's name stood.
    for (std::size_t i = 1; i <= 3; ++i)
    {
      Assert::AreEqual(std::uint32_t{2}, list.tokens[i].place.line);
      Assert::AreEqual(std::uint32_t{3}, list.tokens[i].place.column);
    }
    Assert::AreEqual(std::uint32_t{5}, list.tokens[4].place.line);
  }

  TEST_METHOD(AnExpansionHasThePlaceOfTheOutermostName)
  {
    const Listing list = Listed("#define A B C\n#define B 1\n#define C D(2)\n#define D(x) x x\n  A\n\nA");
    Assert::AreEqual(std::string("1 2 2 1 2 2"), Spell(list));
    for (std::size_t i = 0; i < 3; ++i)
    {
      Assert::AreEqual(std::uint32_t{5}, list.tokens[i].place.line);
      Assert::AreEqual(std::uint32_t{3}, list.tokens[i].place.column);
    }
    for (std::size_t i = 3; i < 6; ++i)
    {
      Assert::AreEqual(std::uint32_t{7}, list.tokens[i].place.line);
    }
  }

  TEST_METHOD(AnArgumentKeepsItsPlaceUntilItIsSubstituted)
  {
    const Listing list = Listed("#define f(x) x\nf(\n a\n)");
    Assert::AreEqual(std::uint32_t{2}, list.tokens[0].place.line);
  }

  TEST_METHOD(LineIsTheLineOfTheOutermostName)
  {
    ExpectPp("#define L __LINE__\n#define f(x) x L\nL f(__LINE__) \n\n f(\n__LINE__)", "3 3 3 6 5");
  }

  TEST_METHOD(ExampleSixteenOneObjectLikeRedefinitions)
  {
    // 6.10.5.5 EXAMPLE 1: the definitions that agree.
    Assert::AreEqual(
      std::string("x"),
      Pp("#define OBJ_LIKE (1-1)\n#define OBJ_LIKE /* white space */ (1-1) /* other */\n"
         "#define FUNC_LIKE(a) ( a )\n#define FUNC_LIKE( a )( /* note the white space */ \\\na /* other stuff on this line\n */ )\nx"));
    // And the ones that do not.
    ExpectFault("#define OBJ_LIKE (0)\n#define OBJ_LIKE (1 - 1)", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define FUNC_LIKE(a) ( a )\n#define FUNC_LIKE(b) ( b )", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define FUNC_LIKE(b) ( a )\n#define FUNC_LIKE(b) ( b )", CompileFault::MacroRedefined, 2, 9);
  }

  TEST_METHOD(ARedefinitionMustBeTheSameAtEveryToken)
  {
    Assert::AreEqual(std::string("a"), Pp("#define A 1 + 2\n#define A  1   +\t2 \na"));
    ExpectFault("#define A 1+2\n#define A 1 + 2", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A 1\n#define A", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A\n#define A 1", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A(x) x\n#define A x", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A(x) x\n#define A (x) x", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A(x) x\n#define A(x,y) x", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A(x,...) x\n#define A(x) x", CompileFault::MacroRedefined, 2, 9);
    ExpectFault("#define A(x) x\n#define A(y) y", CompileFault::MacroRedefined, 2, 9);
    Assert::AreEqual(std::string("b"), Pp("#define A 1\n#undef A\n#define A 2\nb"));
  }

  TEST_METHOD(ExampleSixteenTwoNestedCallsAndPaintedNames)
  {
    // 6.10.5.5 EXAMPLE 3.
    const char* const source = "#define x 3\n#define f(a) f(x * (a))\n#undef x\n#define x 2\n#define g f\n#define z z[0]\n"
                               "#define h g(~\n#define m(a) a(w)\n#define w 0,1\n#define t(a) a\n#define p() int\n#define q(x) x\n"
                               "#define r(x,y) x ## y\n#define str(x) # x\n"
                               "f(y+1) + f(f(z)) % t(t(g)(0) + t)(1);\n"
                               "g(x+(3,4)-w) | h 5) & m\n(f)^m(m);\n"
                               "p() i[q()] = { q(1), r(2,3), r(4,), r(,5), r(,) };\n"
                               "char c[2][6] = { str(hello), str() };";
    ExpectPp(source, "f(2 * (y+1)) + f(2 * (f(2 * (z[0])))) % f(2 * (0)) + t(1);\n"
                     "f(2 * (2+(3,4)-0,1)) | f(2 * (~ 5)) & f(2 * (0,1))^m(0,1);\n"
                     "int i[] = { 1, 23, 4, 5, };\n"
                     "char c[2][6] = { \"hello\", \"\" };");
  }

  TEST_METHOD(ExampleSixteenThreeStringizingAndPasting)
  {
    // 6.10.5.5 EXAMPLE 4, with the `#include` of the example left to its own test.
    const char* const source = "#define str(s) # s\n#define xstr(s) str(s)\n"
                               "#define debug(s, t) printf(\"x\" # s \"= %d, x\" # t \"= %s\", \\\n x ## s, x ## t)\n"
                               "#define INCFILE(n) vers ## n\n#define glue(a, b) a ## b\n#define xglue(a, b) glue(a, b)\n"
                               "#define HIGHLOW \"hello\"\n#define LOW LOW \", world\"\n"
                               "debug(1, 2);\n"
                               "fputs(str(strncmp(\"abc\\0d\", \"abc\", '\\4') // this goes away\n == 0) str(: @\\n), s);\n"
                               "xstr(INCFILE(2).h)\n"
                               "glue(HIGH, LOW);\n"
                               "xglue(HIGH, LOW)\n";
    ExpectPp(source, "printf(\"x\" \"1\" \"= %d, x\" \"2\" \"= %s\", x1, x2);\n"
                     "fputs(\"strncmp(\\\"abc\\\\0d\\\", \\\"abc\\\", '\\\\4') == 0\" \": @\\n\", s);\n"
                     "\"vers2.h\"\n"
                     "\"hello\";\n"
                     "\"hello\" \", world\"");
  }

  TEST_METHOD(ExampleSixteenFourThePasteOfTwoHashes)
  {
    // 6.10.5.5 EXAMPLE 5.
    ExpectPp("#define hash_hash # ## #\n#define mkstr(a) # a\n#define in_between(a) mkstr(a)\n"
             "#define join(c, d) in_between(c hash_hash d)\nchar p[] = join(x, y);",
             "char p[] = \"x ## y\";");
  }

  TEST_METHOD(ExampleSixteenFivePlacemarkers)
  {
    // 6.10.5.5 EXAMPLE 6.
    ExpectPp("#define t(x,y,z) x ## y ## z\nint j[] = { t(1,2,3), t(,4,5), t(6,,7), t(8,9,), t(10,,), t(,11,), t(,,12), t(,,) };",
             "int j[] = { 123, 45, 67, 89, 10, 11, 12, };");
  }

  TEST_METHOD(ExampleSixteenSixVariadicMacros)
  {
    // 6.10.5.5 EXAMPLE 7.
    ExpectPp("#define debug(...) fprintf(stderr, __VA_ARGS__)\n#define showlist(...) puts(#__VA_ARGS__)\n"
             "#define report(test, ...) ((test)?puts(#test): printf(__VA_ARGS__))\n"
             "debug(\"Flag\");\ndebug(\"X = %d\\n\", x);\nshowlist(The first, second, and third items.);\n"
             "report(x>y, \"x is %d but y is %d\", x, y);",
             "fprintf(stderr, \"Flag\");\nfprintf(stderr, \"X = %d\\n\", x);\nputs(\"The first, second, and third items.\");\n"
             "((x>y)?puts(\"x>y\"): printf(\"x is %d but y is %d\", x, y));");
  }

  TEST_METHOD(AMacroNameInItsOwnExpansionIsNotExpandedAgain)
  {
    ExpectPp("#define foo foo\nfoo", "foo");
    ExpectPp("#define a b\n#define b a\na b", "a b");
    ExpectPp("#define f(x) x f\nf(1)(2) f(f)(3)", "1 f (2) f f (3)");
    ExpectPp("#define EXPR 1 + EXPR\nEXPR", "1 + EXPR");
    ExpectPp("#define foo(x) bar x\nfoo(foo) (2)", "bar foo (2)");
  }

  TEST_METHOD(ANameThatWasMarkedStaysMarked)
  {
    // The `f` that the first rescan found inside its own expansion is never expanded, wherever it ends up.
    ExpectPp("#define f(x) x g(x)\n#define g(x) f(x)\nf(1)", "1 f(1)");
    ExpectPp("#define id(x) x\n#define a id(a)\nid(a) a", "a a");
    ExpectPp("#define NIL(xxx) xxx\n#define G_0(arg) NIL(G_1)(arg)\n#define G_1(arg) NIL(arg)\nG_0(42)", "42");
  }

  TEST_METHOD(AFunctionLikeNameAtTheEndOfAnExpansionTakesItsArgumentsFromWhatFollows)
  {
    // 6.10.5.3: either result is allowed, and this one is the usual one.
    ExpectPp("#define f(a) a*g\n#define g(a) f(a)\nf(2)(9)", "2*9*g");
    ExpectPp("#define obj f\n#define f(x) <x>\nobj(1)", "<1>");
  }

  TEST_METHOD(StringizingMakesOneStringOfTheArgument)
  {
    ExpectPp("#define s(x) #x\ns(a   +\n  b) s( a ) s() s(a/**/b) s( /* c */ ) s(\"x\")",
             "\"a + b\" \"a\" \"\" \"a b\" \"\" \"\\\"x\\\"\"");
    ExpectPp("#define s(x) #x\ns('a') s('\\n') s(\"a\\n\\\\\") s(L\"w\") s(u8'c')",
             "\"'a'\" \"'\\\\n'\" \"\\\"a\\\\n\\\\\\\\\\\"\" \"L\\\"w\\\"\" \"u8'c'\"");
    ExpectPp("#define s(x) #x\ns(a\\b) s(-> <: %:) s(1.5e+3)", "\"a\\b\" \"-> <: %:\" \"1.5e+3\"");
    ExpectPp("#define s(x) #x\n#define A 1\ns(A) s(f(A, B))", "\"A\" \"f(A, B)\"");
    ExpectPp("#define s(x,y) #x #y\ns(1,2) s(,)", "\"1\" \"2\" \"\" \"\"");
  }

  TEST_METHOD(TheArgumentOfAStringizeIsNotExpandedFirst)
  {
    ExpectPp("#define s(x) #x\n#define xs(x) s(x)\n#define V 5\ns(V) xs(V) xs(xs(V))", "\"V\" \"5\" \"\\\"5\\\"\"");
  }

  TEST_METHOD(PastingMakesOneToken)
  {
    ExpectPp("#define c(a,b) a ## b\nc(x,y) c(x,1) c(1,x) c(1,2) c(+,=) c(<<,=) c(%:,%:) c(1.,5) c(L,\"w\") c(.,1x)",
             "xy x1 1x 12 += <<= %:%: 1.5 L\"w\" .1x");
  }

  TEST_METHOD(APastedNameIsExpandedWhenItIsRescanned)
  {
    ExpectPp("#define c(a,b) a ## b\n#define xy 42\nc(x,y)", "42");
    ExpectPp("#define c(a,b) a ## b\n#define f(x) <x>\nc(f,)(1)", "<1>");
    ExpectPp("#define OBJ a ## b\n#define ab 7\nOBJ", "7");
  }

  TEST_METHOD(PastingTokensThatDoNotMakeOneIsAFault)
  {
    ExpectFault("#define c(a,b) a ## b\nc(+,-)", CompileFault::BadPaste, 2, 1);
    ExpectFault("#define c(a,b) a ## b\nc(/,/)", CompileFault::BadPaste, 2, 1);
    ExpectFault("#define c(a,b) a ## b\nc(/,*)", CompileFault::BadPaste, 2, 1);
    ExpectFault("#define c(a,b) a ## b\nc(+ +,- -)", CompileFault::BadPaste, 2, 1);
    ExpectFault("#define c(a,b) a ## b\nc(\"a\",\"b\")", CompileFault::BadPaste, 2, 1);
    ExpectFault("#define c(a,b) a ## b\nc(.,.)", CompileFault::BadPaste, 2, 1);
  }

  TEST_METHOD(PastingToAnArgumentThatHasSeveralTokensJoinsTheEnds)
  {
    ExpectPp("#define c(a,b) a ## b\nc(1 2,3 4)", "1 23 4");
  }

  TEST_METHOD(AnEmptyArgumentIsAPlacemarkerThatPastesToNothing)
  {
    ExpectPp("#define c(a,b) a ## b\nc(,) c(x,) c(,y) [c(,)]", "x y [ ]");
    ExpectPp("#define c3(a,b,c) a ## b ## c\nc3(,,) c3(x,,) c3(,y,) c3(,,z) c3(x,y,z)", "x y z xyz");
    ExpectPp("#define c(a,b) <a ## b>\nc(,) c(x,)", "<> <x>");
    ExpectPp("#define EMPTY\n#define c(a,b) a ## b\nc(EMPTY,y) c(x,EMPTY)", "EMPTYy xEMPTY");
  }

  TEST_METHOD(TheOperandsOfPasteAreNotExpandedFirst)
  {
    ExpectPp("#define c(a,b) a ## b\n#define x 1\n#define y 2\n#define xy 3\nc(x,y)", "3");
    ExpectPp("#define c(a,b) a ## b\n#define xc(a,b) c(a,b)\n#define x 1\n#define y 2\n#define xy 3\nxc(x,y)", "12");
  }

  TEST_METHOD(AnObjectLikeMacroCanPaste)
  {
    ExpectPp("#define A x ## y\nA", "xy");
    ExpectPp("#define H # ## #\nH", "##");
  }

  TEST_METHOD(ExampleOfVaOptOptionalArguments)
  {
    // 6.10.5.2.
    const char* const defines = "#define F(...) f(0 __VA_OPT__(,) __VA_ARGS__)\n#define G(X, ...) f(0, X __VA_OPT__(,) __VA_ARGS__)\n"
                                "#define SDEF(sname, ...) S sname __VA_OPT__(= { __VA_ARGS__ })\n#define EMP\n";
    const std::string d = defines;
    ExpectPp(d + "F(a,b,c)", "f(0 , a,b,c)");
    ExpectPp(d + "F()", "f(0 )");
    ExpectPp(d + "F(EMP)", "f(0 )");
    ExpectPp(d + "G(a,b,c)", "f(0, a , b,c)");
    ExpectPp(d + "G(a,)", "f(0, a )");
    ExpectPp(d + "G(a)", "f(0, a )");
    ExpectPp(d + "SDEF(foo);", "S foo ;");
    ExpectPp(d + "SDEF(bar, 1, 2);", "S bar = { 1, 2 };");
  }

  TEST_METHOD(ExampleOfVaOptWithPastingAndStringizing)
  {
    // 6.10.5.2.
    ExpectPp("#define H2(X, Y, ...) __VA_OPT__(X ## Y,) __VA_ARGS__\nH2(a, b, c, d)", "ab, c, d");
    ExpectPp("#define H2(X, Y, ...) __VA_OPT__(X ## Y,) __VA_ARGS__\nH2(a, b)", "");
    ExpectPp("#define H3(X, ...) #__VA_OPT__(X##X X##X)\nH3(, 0)", "\"\"");
    ExpectPp("#define H3(X, ...) #__VA_OPT__(X##X X##X)\nH3(, )", "\"\"");
    ExpectPp("#define H3(X, ...) #__VA_OPT__(X##X X##X)\nH3(a, 0)", "\"aa aa\"");
    ExpectPp("#define H4(X, ...) __VA_OPT__(a X ## X) ## b\nH4(, 1)", "a b");
    ExpectPp("#define H4(X, ...) __VA_OPT__(a X ## X) ## b\nH4(, )", "b");
    ExpectPp("#define H5A(...) __VA_OPT__()/**/__VA_OPT__()\n#define H5B(X) a ## X ## b\n#define H5C(X) H5B(X)\nH5C(H5A())", "ab");
  }

  TEST_METHOD(VaOptLooksAtTheArgumentAfterItIsExpanded)
  {
    ExpectPp("#define EMP\n#define F(...) [__VA_OPT__(yes) no]\nF(EMP) F(1) F() F(,)", "[ no] [yes no] [ no] [yes no]");
    ExpectPp("#define F(a,...) __VA_OPT__(<a>)\nF(1) F(1,2)", "<1>");
  }

  TEST_METHOD(VaOptMayHoldMacrosAndParentheses)
  {
    ExpectPp("#define A 7\n#define F(...) __VA_OPT__((A) + (1,2)) end\nF(x) F()", "(7) + (1,2) end end");
  }

  TEST_METHOD(VaOptWhereItMayNotStandIsAFault)
  {
    ExpectFault("#define F(x) __VA_OPT__(x)", CompileFault::BadVaOpt, 1, 14);
    ExpectFault("#define F __VA_OPT__(x)", CompileFault::BadVaOpt, 1, 11);
    ExpectFault("#define F(...) __VA_OPT__", CompileFault::BadVaOpt, 1, 16);
    ExpectFault("#define F(...) __VA_OPT__ x", CompileFault::BadVaOpt, 1, 16);
    ExpectFault("#define F(...) __VA_OPT__(x", CompileFault::BadVaOpt, 1, 16);
    ExpectFault("#define F(...) __VA_OPT__(a __VA_OPT__(b))", CompileFault::BadVaOpt, 1, 29);
    ExpectFault("#define F(...) __VA_OPT__(## a)", CompileFault::BadPaste, 1, 27);
    ExpectFault("#define F(...) __VA_OPT__(a ##)", CompileFault::BadPaste, 1, 29);
  }

  TEST_METHOD(VaArgsMayStandOnlyInAVariadicMacro)
  {
    ExpectFault("#define F(x) __VA_ARGS__", CompileFault::BadMacroDefinition, 1, 14);
    ExpectFault("#define F __VA_ARGS__", CompileFault::BadMacroDefinition, 1, 11);
    ExpectFault("#define F(__VA_ARGS__) x", CompileFault::BadMacroDefinition, 1, 11);
    ExpectFault("#define F(x, __VA_ARGS__) x", CompileFault::BadMacroDefinition, 1, 14);
    Assert::AreEqual(std::string("__VA_ARGS__ __VA_OPT__"), Pp("__VA_ARGS__ __VA_OPT__"));
  }

  TEST_METHOD(ABadDefinitionIsAFault)
  {
    ExpectFault("#define", CompileFault::BadMacroDefinition, 1, 2);
    ExpectFault("#define 3 x", CompileFault::BadMacroDefinition, 1, 9);
    ExpectFault("#define \"s\" x", CompileFault::BadMacroDefinition, 1, 9);
    ExpectFault("#define f(", CompileFault::BadMacroDefinition, 1);
    ExpectFault("#define f(x", CompileFault::BadMacroDefinition, 1);
    ExpectFault("#define f(x,) x", CompileFault::BadMacroDefinition, 1, 13);
    ExpectFault("#define f(,x) x", CompileFault::BadMacroDefinition, 1, 11);
    ExpectFault("#define f(x,x) x", CompileFault::BadMacroDefinition, 1, 13);
    ExpectFault("#define f(1) x", CompileFault::BadMacroDefinition, 1, 11);
    ExpectFault("#define f(x y) x", CompileFault::BadMacroDefinition, 1, 13);
    ExpectFault("#define f(..., x) x", CompileFault::BadMacroDefinition, 1, 11);
    ExpectFault("#define f(x...) x", CompileFault::BadMacroDefinition, 1, 12);
    Assert::AreEqual(std::string("( x )"), Pp("#define f (x)\nf"));
  }

  TEST_METHOD(ReservedAndPredefinedNamesCannotBeDefinedOrUndefined)
  {
    for (const char* const name : {"defined", "__VA_ARGS__", "__VA_OPT__", "__STDC__", "__STDC_VERSION__", "__STDC_HOSTED__",
                                   "__STDC_UTF_16__", "__STDC_UTF_32__", "__STDC_NO_ATOMICS__", "__STDC_NO_COMPLEX__",
                                   "__STDC_NO_THREADS__", "__STDC_NO_VLA__", "__NCC__", "__FILE__", "__LINE__", "__DATE__", "__TIME__"})
    {
      ExpectFault(std::string("#define ") + name + " 1", CompileFault::BadMacroDefinition, 1, 9);
      ExpectFault(std::string("#undef ") + name, CompileFault::BadMacroDefinition, 1, 8);
    }
  }

  TEST_METHOD(UndefTakesOneName)
  {
    ExpectFault("#undef", CompileFault::BadDirective, 1, 2);
    ExpectFault("#undef 3", CompileFault::BadDirective, 1, 8);
    ExpectFault("#undef A B", CompileFault::BadDirective, 1, 10);
  }

  TEST_METHOD(AHashInAFunctionLikeMacroNeedsAParameter)
  {
    ExpectFault("#define f(x) #y", CompileFault::BadStringize, 1, 14);
    ExpectFault("#define f(x) x #", CompileFault::BadStringize, 1, 16);
    ExpectFault("#define f(x) # 1", CompileFault::BadStringize, 1, 14);
    ExpectFault("#define f(x) # ## x", CompileFault::BadStringize, 1, 14);
    Assert::AreEqual(std::string("# x"), Pp("#define o # x\no"));
    Assert::AreEqual(std::string("#"), Pp("#define o #\no"));
  }

  TEST_METHOD(APasteAtEitherEndOfAReplacementListIsAFault)
  {
    ExpectFault("#define a ## b", CompileFault::BadPaste, 1, 11);
    ExpectFault("#define a b ##", CompileFault::BadPaste, 1, 13);
    ExpectFault("#define f(x) ## x", CompileFault::BadPaste, 1, 14);
    ExpectFault("#define f(x) x ##", CompileFault::BadPaste, 1, 16);
    Assert::AreEqual(std::string("bc"), Pp("#define a b ## c\na"));
  }

  TEST_METHOD(TheHashAndHashHashPunctuatorsMayReachTheOutput)
  {
    const Listing list = Listed("#define H #\n#define HH # ## #\na H b HH");
    Assert::AreEqual(std::string("a # b ##"), Spell(list));
    Assert::IsTrue(list.tokens[1].punctuator == Punctuator::Hash);
    Assert::IsTrue(list.tokens[3].punctuator == Punctuator::HashHash);
  }

  TEST_METHOD(AMacroProducedDirectiveIsNotADirective)
  {
    Assert::AreEqual(std::string("# define X 1 X"), Pp("#define H #\nH define X 1 X"));
  }

  TEST_METHOD(HasSpaceBeforeOfAnExpansionIsThatOfTheName)
  {
    const Listing list = Listed("#define A x y\n#define F(a) a\n1 A\n2 F(z)w A");
    Assert::AreEqual(std::string("1 x y 2 z w x y"), Spell(list));
    Assert::IsTrue(list.tokens[1].hasSpaceBefore);
    Assert::IsTrue(list.tokens[2].hasSpaceBefore);
    Assert::IsTrue(list.tokens[4].hasSpaceBefore);
    Assert::IsFalse(list.tokens[5].hasSpaceBefore);
    const Listing tight = Listed("#define A x\na+A+A");
    Assert::AreEqual(std::string("a + x + x"), Spell(tight));
    Assert::IsFalse(tight.tokens[2].hasSpaceBefore);
    Assert::IsFalse(tight.tokens[4].hasSpaceBefore);
  }

  TEST_METHOD(ThePredefinedMacros)
  {
    Assert::AreEqual(std::string("1 202311L 1 1 1 1 1 1 1 1"),
                     Pp("__STDC__ __STDC_VERSION__ __STDC_HOSTED__ __STDC_UTF_16__ __STDC_UTF_32__ __STDC_NO_ATOMICS__ "
                        "__STDC_NO_COMPLEX__ __STDC_NO_THREADS__ __STDC_NO_VLA__ __NCC__"));
    const Listing list = Listed("__STDC_VERSION__ __DATE__ __TIME__ __FILE__ __LINE__");
    Assert::IsTrue(list.tokens[0].kind == TokenKind::Number);
    Assert::IsTrue(list.tokens[1].kind == TokenKind::String);
    Assert::IsTrue(list.tokens[2].kind == TokenKind::String);
    Assert::IsTrue(list.tokens[3].kind == TokenKind::String);
    Assert::IsTrue(list.tokens[4].kind == TokenKind::Number);
  }

  TEST_METHOD(DateAndTimeAreTheFixedTexts)
  {
    Assert::AreEqual(std::string("\"") + std::string(NccCore::FIXED_DATE) + "\" \"" + std::string(NccCore::FIXED_TIME) + "\"",
                     Pp("__DATE__ __TIME__"));
    Assert::AreEqual(std::string("\"Jan  1 1970\" \"00:00:00\""), Pp("__DATE__ __TIME__"));
  }

  TEST_METHOD(FileIsTheNameInTheSetAndLineTheLineOfTheName)
  {
    SourceSet set;
    set.Add("main.c", "#include \"sub/h.h\"\n__FILE__ __LINE__").Add("sub/h.h", "\n\n__FILE__ __LINE__");
    Assert::AreEqual(std::string("\"sub/h.h\" 3 \"main.c\" 2"), PpSet(set, "main.c"));
    SourceSet quoted;
    quoted.Add("odd\"name\\.c", "__FILE__");
    Assert::AreEqual(std::string("\"odd\\\"name\\\\.c\""), PpSet(quoted, "odd\"name\\.c"));
  }

  TEST_METHOD(AMacroOfTheSameNameAsAKeywordIsAMacro)
  {
    ExpectPp("#define int long\nint x; unsigned int", "long x; unsigned long");
    ExpectPp("#define true 1\n#if true\nyes\n#endif", "yes");
  }

  // ---- Ceilings and hostile input ----------------------------------------------------------------------------------

  TEST_METHOD(AMacroThatExpandsToTooMuchIsAFault)
  {
    const std::string ten = "#define T1 x x x x x x x x x x\n";
    std::string text = ten;
    for (int level = 2; level <= 7; ++level)
    {
      text += "#define T" + std::to_string(level) + " " + Repeat("T" + std::to_string(level - 1) + " ", 10) + "\n";
    }
    text += "ok\nT7\n";
    const CompileError error = FaultOf(text);
    Assert::IsTrue(error.fault == CompileFault::ExpansionTooLarge);
    Assert::AreEqual(std::uint32_t{9}, error.place.line);
    // A little less than the ceiling is fine.
    const std::string fine =
      ten + "#define T2 " + Repeat("T1 ", 10) + "\n#define T3 " + Repeat("T2 ", 10) + "\n#define T4 " + Repeat("T3 ", 10) + "\nT4\n";
    Assert::AreEqual(std::size_t{10000}, Listed(fine).tokens.size() - 1);
  }

  TEST_METHOD(ATranslationUnitOfTooManyTokensIsAFault)
  {
    // About nine hundred thousand tokens for each call, which is under the ceiling of one macro call, and five of them.
    std::string text =
      "#define L1 " + Repeat("x ", 100) + "\n#define L2 " + Repeat("L1 ", 100) + "\n#define L3 " + Repeat("L2 ", 90) + "\n";
    text += "L3\nL3\nL3\nL3\nL3\n";
    const CompileError error = FaultOf(text);
    Assert::IsTrue(error.fault == CompileFault::ExpansionTooLarge);
    Assert::AreEqual(std::uint32_t{8}, error.place.line);
  }

  TEST_METHOD(ALongChainOfMacrosIsExpanded)
  {
    std::string text = "#define A0 end\n";
    for (int i = 1; i < 20000; ++i)
    {
      text += "#define A" + std::to_string(i) + " A" + std::to_string(i - 1) + "\n";
    }
    text += "A19999\n";
    Assert::AreEqual(std::string("end"), Pp(text));
  }

  TEST_METHOD(ALongChainOfFunctionLikeMacrosIsExpanded)
  {
    std::string text = "#define F0(x) x\n";
    for (int i = 1; i < 5000; ++i)
    {
      text += "#define F" + std::to_string(i) + "(x) F" + std::to_string(i - 1) + "(x)\n";
    }
    text += "F4999(end)\n";
    Assert::AreEqual(std::string("end"), Pp(text));
  }

  TEST_METHOD(DeeplyNestedParenthesesInAnIfEndInAFault)
  {
    const std::string deep = "#if " + Repeat("(", 100000) + "1" + Repeat(")", 100000) + "\nx\n#endif\n";
    ExpectFault(deep, CompileFault::NestedTooDeeply, 1);
    const std::string unary = "#if " + Repeat("- ", 100000) + "1\nx\n#endif\n";
    ExpectFault(unary, CompileFault::NestedTooDeeply, 1);
    const std::string ternary = "#if " + Repeat("1 ? 1 : ", 100000) + "1\nx\n#endif\n";
    ExpectFault(ternary, CompileFault::NestedTooDeeply, 1);
  }

  TEST_METHOD(TheConditionDepthCeilingIsExact)
  {
    const std::uint32_t depth = NccCore::CONDITION_DEPTH_MAX;
    Assert::AreEqual(std::string("yes"), Pp("#if " + Repeat("(", depth) + "1" + Repeat(")", depth) + "\nyes\n#endif"));
    ExpectFault("#if " + Repeat("(", depth + 1) + "1" + Repeat(")", depth + 1) + "\nyes\n#endif", CompileFault::NestedTooDeeply, 1);
  }

  TEST_METHOD(DeepNestingInAMacroArgumentIsNoTrouble)
  {
    const std::string text = "#define f(x) x\nf(" + Repeat("(", 100000) + Repeat(")", 100000) + ")\n";
    const Listing list = Listed(text);
    Assert::AreEqual(std::size_t{200001}, list.tokens.size());
    const std::string commas = "#define f(x) x\nf(" + Repeat("(1,", 50000) + Repeat(")", 50000) + ")\n";
    Assert::AreEqual(std::size_t{200001}, Listed(commas).tokens.size());
  }

  TEST_METHOD(DeeplyNestedMacroCallsEndInAFault)
  {
    const std::string text = "#define f(x) x\n" + Repeat("f(", 10000) + "1" + Repeat(")", 10000) + "\n";
    ExpectFault(text, CompileFault::NestedTooDeeply, 2);
    // A reasonable nesting is fine.
    Assert::AreEqual(std::string("1"), Pp("#define f(x) x\n" + Repeat("f(", 40) + "1" + Repeat(")", 40) + "\n"));
  }

  TEST_METHOD(DeeplyNestedConditionalsAndFilesAreNoTrouble)
  {
    const std::string text = Repeat("#if 1\n", 20000) + "x\n" + Repeat("#endif\n", 20000);
    Assert::AreEqual(std::string("x"), Pp(text));
    const std::string skipped = "#if 0\n" + Repeat("#if 1\n", 20000) + "x\n" + Repeat("#endif\n", 20000) + "#endif\ny";
    Assert::AreEqual(std::string("y"), Pp(skipped));
  }

  TEST_METHOD(AnUnbalancedParenthesisInAnArgumentIsAFaultAndNoCrash)
  {
    ExpectFault("#define f(x) x\nf(" + Repeat("(", 100000), CompileFault::BadMacroCall, 2);
  }

  TEST_METHOD(SpellingsThatGrowWithoutEndAreAFault)
  {
    // Every paste makes a spelling of the whole token so far: a long name pasted again and again is a lot of bytes.
    const std::string name(50000, 'a');
    const std::string text = "#define P(x) " + Repeat("x ## ", 2000) + "x\nP(" + name + ")\n";
    ExpectFault(text, CompileFault::ExpansionTooLarge, 2, 1);
    // And a stringized argument used over and over.
    const std::string many = "#define S(x) " + Repeat("#x ", 2000) + "\nS(" + Repeat("a ", 30000) + ")\n";
    ExpectFault(many, CompileFault::ExpansionTooLarge, 2, 1);
  }

  TEST_METHOD(ManyOutputTokensFromManyCallsAreFine)
  {
    const std::string text = "#define f(x) x x\n" + Repeat("f(a)\n", 20000);
    Assert::AreEqual(std::size_t{40001}, Listed(text).tokens.size());
  }

  // ---- #if ---------------------------------------------------------------------------------------------------------

  TEST_METHOD(IfArithmeticFollowsThePrecedenceOfC)
  {
    ExpectIf("1 + 2 * 3 == 7", true);
    ExpectIf("(1 + 2) * 3 == 9", true);
    ExpectIf("10 - 2 - 3 == 5", true);
    ExpectIf("100 / 10 / 5 == 2", true);
    ExpectIf("7 % 4 == 3 && 7 / 2 == 3", true);
    ExpectIf("1 << 2 + 1 == 8", true);
    ExpectIf("(1 << 4) >> 2 == 4", true);
    ExpectIf("1 < 2 == 1", true);
    ExpectIf("3 > 2 > 1", false);
    ExpectIf("(0xF0 | 0x0F) == 255 && (0xFF & 0x0F) == 15 && (0xFF ^ 0x0F) == 0xF0", true);
    ExpectIf("1 | 2 & 3 ^ 4 == 1", true);
    ExpectIf("1 || 0 && 0", true);
    ExpectIf("(1 || 0) && 0", false);
    ExpectIf("0 ? 1 : 2 ? 3 : 4", true);
    ExpectIf("1 ? 0 : 1", false);
    ExpectIf("1 ? 2 ? 0 : 1 : 1", false);
    ExpectIf("2 >= 2 && 2 <= 2 && 2 != 3", true);
    ExpectIf("-2 * -3 == 6 && - -1 == 1 && +4 == 4", true);
    ExpectIf("!0 && !!5 && ~0 == -1 && ~5 == -6", true);
    ExpectIf("!5", false);
  }

  TEST_METHOD(IfUnsignedAndSignedValuesFollowTheUsualConversions)
  {
    ExpectIf("-1 < 0", true);
    ExpectIf("-1 < 0u", false);
    ExpectIf("-1 > 0u", true);
    ExpectIf("0u - 1 > 0", true);
    ExpectIf("-1 == 18446744073709551615u", true);
    ExpectIf("-1 == 18446744073709551615", true);
    ExpectIf("1u << 63 > 0", true);
    ExpectIf("(-1 < 0u) == 0", true);
    ExpectIf("(0 ? 1u : -1) > 0", true);
    ExpectIf("(1 ? -1 : 1u) > 0", true);
    ExpectIf("(1 ? -1 : 1) < 0", true);
    ExpectIf("-1 / 2u > 0", true);
    ExpectIf("-7 / 2 == -3", true);
    ExpectIf("-7 % 2 == -1", true);
    ExpectIf("9223372036854775808 > 0 && 9223372036854775808 / 2 == 4611686018427387904", true);
    ExpectIf("0xFFFFFFFFFFFFFFFF > 0", true);
    ExpectIf("(1 ? 2u : 3) == 2", true);
    ExpectIf("!1u == 0 && ((!1u) - 1) < 0", true);
    ExpectIf("-0u == 0 && ~0u > 0", true);
  }

  TEST_METHOD(IfArithmeticWrapsAndNeverTraps)
  {
    ExpectIf("9223372036854775807 + 1 < 0", true);
    ExpectIf("-9223372036854775807 - 1 < 0", true);
    ExpectIf("(-9223372036854775807 - 1) / -1 < 0", true);
    ExpectIf("(-9223372036854775807 - 1) % -1 == 0", true);
    ExpectIf("-(-9223372036854775807 - 1) < 0", true);
    ExpectIf("4611686018427387904 * 2 < 0", true);
    ExpectIf("4611686018427387904 * 4 == 0", true);
    ExpectIf("1 << 63 < 0", true);
    ExpectIf("1 << 64 == 0", true);
    ExpectIf("1 << 1000 == 0", true);
    ExpectIf("-1 >> 63 == -1 && -1 >> 70 == -1", true);
    ExpectIf("1 >> 64 == 0", true);
    ExpectIf("-8 >> 1 == -4", true);
    ExpectIf("8 << -1 == 4 && 8 >> -1 == 16", true);
    ExpectIf("-1u >> 63 == 1 && -1u >> 64 == 0", true);
    ExpectIf("1u << -1 == 0", true);
    ExpectIf("0 << -9223372036854775807 - 1 == 0", true);
  }

  TEST_METHOD(DividingByZeroInAnEvaluatedGroupIsAFault)
  {
    ExpectFault("#if 1 / 0\n#endif", CompileFault::ConditionDividesByZero, 1, 7);
    ExpectFault("#if 1 % 0\n#endif", CompileFault::ConditionDividesByZero, 1, 7);
    ExpectFault("x\n#if 2 + (3 / (1 - 1))\n#endif", CompileFault::ConditionDividesByZero, 2, 12);
    ExpectFault("#if 1u / 0u\n#endif", CompileFault::ConditionDividesByZero, 1, 8);
    ExpectFault("#if 1 && 1 / 0\n#endif", CompileFault::ConditionDividesByZero, 1, 12);
    ExpectFault("#if 0 || 1 % 0\n#endif", CompileFault::ConditionDividesByZero, 1, 12);
    ExpectFault("#if 1 ? 1 / 0 : 2\n#endif", CompileFault::ConditionDividesByZero, 1, 11);
    ExpectFault("#if 0 ? 1 : 1 / 0\n#endif", CompileFault::ConditionDividesByZero, 1, 15);
    ExpectFault("#define Z 0\n#if 5 / Z\n#endif", CompileFault::ConditionDividesByZero, 2, 7);
  }

  TEST_METHOD(DividingByZeroWhereNothingIsEvaluatedIsNoFault)
  {
    ExpectIf("0 && 1 / 0", false);
    ExpectIf("1 || 1 / 0", true);
    ExpectIf("0 && (1 % 0)", false);
    ExpectIf("0 ? 1 / 0 : 2", true);
    ExpectIf("1 ? 2 : 1 % 0", true);
    ExpectIf("0 && 1 / 0 || 1", true);
    ExpectIf("1 || (0 ? 1 / 0 : 1 / 0)", true);
    Assert::AreEqual(std::string("ok"), Pp("#if 0\n#if 1 / 0\n#endif\n#endif\nok"));
  }

  TEST_METHOD(AMalformedConditionIsAFault)
  {
    ExpectFault("#if\n#endif", CompileFault::BadCondition, 1, 2);
    ExpectFault("#if 1 +\n#endif", CompileFault::BadCondition, 1);
    ExpectFault("#if (1\n#endif", CompileFault::BadCondition, 1);
    ExpectFault("#if 1)\n#endif", CompileFault::BadCondition, 1, 6);
    ExpectFault("#if 1 2\n#endif", CompileFault::BadCondition, 1, 7);
    ExpectFault("#if \"s\"\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1.5\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1e3\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1 ? 2\n#endif", CompileFault::BadCondition, 1);
    ExpectFault("#if 1 ? 2 3 : 4\n#endif", CompileFault::BadCondition, 1);
    ExpectFault("#if 1, 2\n#endif", CompileFault::BadCondition, 1, 6);
    ExpectFault("#if 08\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 0x\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 12abc\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1 = 1\n#endif", CompileFault::BadCondition, 1, 7);
    ExpectFault("#if sizeof(int)\n#endif", CompileFault::BadCondition, 1);
    ExpectFault("#if * 2\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 99999999999999999999\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 18446744073709551616\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1 == \n#endif", CompileFault::BadCondition, 1);
    ExpectFault("#elif 1\n", CompileFault::ConditionalUnbalanced, 1);
    ExpectFault("#if 0\n#elif\n#endif", CompileFault::BadCondition, 2, 2);
  }

  TEST_METHOD(IdentifiersAreZeroExceptTrueAndFalse)
  {
    ExpectIf("FOO", false);
    ExpectIf("FOO == 0", true);
    ExpectIf("true", true);
    ExpectIf("false", false);
    ExpectIf("true + true == 2", true);
    ExpectIf("!false && !FOO", true);
    ExpectIf("int", false);
    ExpectIf("__STDC_VERSION__ >= 202311L", true);
    ExpectIf("__STDC__ == 1 && __STDC_HOSTED__ && __NCC__", true);
    ExpectIf("__STDC_NO_VLA__ && __STDC_NO_ATOMICS__ && __STDC_NO_COMPLEX__ && __STDC_NO_THREADS__", true);
    ExpectIf("__LINE__ == 1", true);
  }

  TEST_METHOD(DefinedAsksWhetherANameIsAMacro)
  {
    ExpectIf("defined(__STDC__)", true);
    ExpectIf("defined __STDC__", true);
    ExpectIf("defined ( __STDC__ )", true);
    ExpectIf("defined NOT_DEFINED", false);
    ExpectIf("!defined(NOT_DEFINED) && defined(__NCC__)", true);
    ExpectIf("defined defined", false);
    ExpectIf("defined(__LINE__) && defined(__FILE__) && defined(__DATE__)", true);
    ExpectIf("defined(__has_include) && defined(__has_c_attribute)", true);
    Assert::AreEqual(std::string("yes"), Pp("#define A\n#define B 0\n#if defined(A) && defined B && !defined C\nyes\n#endif"));
    Assert::AreEqual(std::string("no"), Pp("#define A\n#undef A\n#if defined(A)\nyes\n#else\nno\n#endif"));
  }

  TEST_METHOD(DefinedIsNotExpandedAndItsOperandIsNotEither)
  {
    Assert::AreEqual(std::string("yes"), Pp("#define A B\n#define B\n#if defined(A) && defined(B) && !defined(C)\nyes\n#endif"));
    Assert::AreEqual(std::string("yes"), Pp("#define A\n#if defined A + 1 == 2\nyes\n#else\nno\n#endif"));
  }

  TEST_METHOD(DefinedWrittenWrongIsAFault)
  {
    ExpectFault("#if defined\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if defined(\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if defined(A\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if defined(1)\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if defined()\n#endif", CompileFault::BadCondition, 1, 5);
  }

  TEST_METHOD(MacrosInAnIfAreExpandedFirst)
  {
    ExpectIf("0", false);
    Assert::AreEqual(std::string("yes"),
                     Pp("#define ONE 1\n#define TWO (ONE + ONE)\n#define F(x) ((x) * 2)\n#if TWO == 2 && F(TWO) == 4\nyes\n#endif"));
    Assert::AreEqual(std::string("yes"), Pp("#define EMPTY\n#if 1 EMPTY + EMPTY 1 == 2\nyes\n#endif"));
    Assert::AreEqual(std::string("yes"), Pp("#define D defined(X)\n#define X\n#if D\nyes\n#endif"));
    ExpectFault("#define f(x) x\n#if f(\n#endif", CompileFault::BadMacroCall, 2, 5);
  }

  TEST_METHOD(CharacterConstantsHaveTheirValues)
  {
    ExpectIf("'a' == 97 && 'A' == 65 && '0' == 48 && ' ' == 32", true);
    ExpectIf("'\\n' == 10 && '\\t' == 9 && '\\r' == 13 && '\\0' == 0 && '\\\\' == 92 && '\\'' == 39 && '\\\"' == 34", true);
    ExpectIf("'\\a' == 7 && '\\b' == 8 && '\\f' == 12 && '\\v' == 11 && '\\?' == 63", true);
    ExpectIf("'\\101' == 65 && '\\x41' == 65 && '\\x7f' == 127 && '\\7' == 7", true);
    ExpectIf("L'a' == 97 && u'a' == 97 && U'a' == 97 && u8'a' == 97", true);
    ExpectIf("u'\\x20AC' == 8364 && U'\\x1F600' == 128512", true);
    ExpectIf("u'\xE2\x82\xAC' == 8364 && U'\xF0\x9F\x98\x80' == 128512", true);
    ExpectIf("'a' - 'b' == -1", true);
    ExpectIf("u'a' - u'b' < 0", false);
    ExpectIf("'a' < 'b'", true);
  }

  TEST_METHOD(CharacterConstantsHaveTheValuesTheyHaveInAnExpression)
  {
    ExpectIf("'\\xff' == -1 && '\\377' < 0", true);
    ExpectIf("u8'\\xff' == 255 && L'\\xffffffff' == -1 && U'\\xffffffff' > 0", true);
    ExpectIf("'\\u0041' == 65 && u'\\u20AC' == 8364 && U'\\U0001F600' == 128512 && L'\\u00e9' == 233", true);
  }

  TEST_METHOD(CharacterConstantsThatAreNotOneCodeUnitAreRefused)
  {
    ExpectFault("#if 'ab'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if '\\u00e9'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if '\xC3\xA9'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if u8'\xC3\xA9'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if u'\\U0001F600'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if u'\\x10000'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if '\\uD800'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if '\\q'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if '\\x'\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if '\\x110000'\n#endif", CompileFault::BadCondition, 1, 5);
  }

  TEST_METHOD(IntegerConstantsHaveTheirValues)
  {
    ExpectIf("0x10 == 16 && 0XfF == 255 && 010 == 8 && 0b101 == 5 && 0B11 == 3 && 0 == 0 && 00 == 0", true);
    ExpectIf("1'000 == 1000 && 0x7f'ff == 32767 && 0b1'0 == 2", true);
    ExpectIf(
      "1u == 1 && 1U == 1 && 1l == 1 && 1L == 1 && 1ul == 1 && 1UL == 1 && 1lu == 1 && 1ll == 1 && 1LL == 1 && 1ull == 1 && 1LLU == 1",
      true);
    ExpectIf("18446744073709551615u == -1", true);
    ExpectIf("0xFFFFFFFFFFFFFFFF == -1", true);
    ExpectIf("0x7FFFFFFFFFFFFFFF > 0", true);
    ExpectIf("0x8000000000000000 > 0", true);
    ExpectIf("0777 == 511", true);
    ExpectFault("#if 1uu\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1.\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 0b2\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectIf("1wb", true);
    ExpectIf("0wb", false);
    ExpectIf("-1wb < 0", true);
    ExpectIf("1uwb - 2 > 0", true);
    ExpectIf("1WB == 1 && 1UWB == 1 && 1wbu == 1 && 1WBU == 1 && 0b11wb == 3 && 0x7Fwb == 127", true);
    ExpectIf("0xFFFFFFFFFFFFFFFFuwb == -1", true);
    ExpectIf("0xFFFFFFFFFFFFFFFFuwb > 0", true);
    ExpectIf("0x7FFFFFFFFFFFFFFFwb > 0", true);
    ExpectIf("0x7FFFFFFFFFFFFFFFwb - 1 < 0x7FFFFFFFFFFFFFFFwb", true);
    ExpectIf("-1wb > 0u", true);
    ExpectFault("#if 0x8000000000000000wb\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1wB\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1Wb\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1uwB\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if 1wbl\n#endif", CompileFault::BadCondition, 1, 5);
  }

  TEST_METHOD(HasIncludeAsksWhetherAFileIsInTheSet)
  {
    SourceSet set;
    set
      .Add("src/main.c",
           "#if __has_include(\"a.h\") && __has_include(<a.h>) && !__has_include(\"nope.h\") && !__has_include(<nope.h>)\nyes\n#endif\n"
           "#if __has_include(\"b.h\") && !__has_include(<b.h>)\nbeside\n#endif\n"
           "#if __has_include(<lib.h>) && !__has_include(<a/lib.h>)\nlib\n#endif\n"
           "#define NAME \"a.h\"\n#define ANGLE <a.h>\n#if __has_include(NAME) && __has_include(ANGLE)\nmacro\n#endif\n"
           "#ifdef __has_include\ndefined\n#endif\n#if defined(__has_include)\ndefined2\n#endif")
      .Add("a.h", "")
      .Add("src/b.h", "")
      .Add("lib/lib.h", "");
    Assert::AreEqual(std::string("yes beside lib macro defined defined2"), PpSet(set, "src/main.c", {"lib"}));
  }

  TEST_METHOD(HasIncludeNeedsAFileNameAndTheOtherTokensAreAFault)
  {
    ExpectFault("#if __has_include\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if __has_include(\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if __has_include(3)\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if __has_include()\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if __has_include(\"a\" \"b\")\n#endif", CompileFault::BadCondition, 1, 5);
  }

  TEST_METHOD(HasCAttributeGivesTheValuesOfTheAttributes)
  {
    ExpectIf("__has_c_attribute(nodiscard) == 202003L", true);
    ExpectIf("__has_c_attribute(deprecated) == 201904L", true);
    ExpectIf("__has_c_attribute(fallthrough) == 201904L", true);
    ExpectIf("__has_c_attribute(maybe_unused) == 201904L", true);
    ExpectIf("__has_c_attribute(noreturn) == 202202L", true);
    ExpectIf("__has_c_attribute(__nodiscard__) == 202003L", true);
    ExpectIf("__has_c_attribute(unknown) == 0", true);
    ExpectIf("__has_c_attribute(gnu::pure) == 0", true);
    ExpectIf("__has_c_attribute(nc::interface) == 1", true);
    for (const char* const name : {"interface", "states", "read", "write", "protocol", "count", "room", "lend", "give", "builtin"})
    {
      ExpectIf(std::string("__has_c_attribute(nc::") + name + ") == 1", true);
      ExpectIf(std::string("__has_c_attribute(nc::__") + name + "__) == 1", true);
      ExpectIf(std::string("__has_c_attribute(other::") + name + ") == 0", true);
    }
    ExpectIf("__has_c_attribute(nodiscard)", true);
    ExpectIf("__has_c_attribute(nope)", false);
    ExpectFault("#if __has_c_attribute\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if __has_c_attribute(1)\n#endif", CompileFault::BadCondition, 1, 5);
    ExpectFault("#if __has_c_attribute(a::b::c)\n#endif", CompileFault::BadCondition, 1, 5);
  }

  TEST_METHOD(AnIfIsReadWhereItsGroupIsNot)
  {
    Assert::AreEqual(std::string("x"), Pp("#if 0\n#if @\n#endif\n#elif 0\n#else\n#endif\nx"));
    Assert::AreEqual(std::string("x"), Pp("#if 0\n#if @ ?\n#endif\n#endif\nx"));
  }

  TEST_METHOD(AStrayCharacterInAnIfIsThatFault)
  {
    ExpectFault("#if 1 + @\n#endif", CompileFault::StrayCharacter, 1, 9);
    ExpectFault("#if 1 @\n#endif", CompileFault::StrayCharacter, 1, 7);
  }

  TEST_METHOD(ADirectiveEndsAtTheEndOfItsLineOnly)
  {
    Assert::AreEqual(std::string("a b"), Pp("#define X 1 \\\n + 2\n#if X == 3\na\n#endif\nb"));
    Assert::AreEqual(std::string("3 b"), Pp("#define X 1 \\\n + 2\n#if X == 3\n#define Y 3\n#endif\nY b"));
    Assert::AreEqual(std::string("1 + 2 + 4"), Pp("#define X 1 /* a\nb */ + 2\nX + 4"));
  }

  TEST_METHOD(OutputIsTheSameEveryTime)
  {
    const std::string text = "#define f(x,y) x ## y + #x\n#define g(a) f(a,a) __LINE__\ng(1) g(z) __FILE__ __DATE__";
    Assert::AreEqual(Pp(text), Pp(text));
    Assert::AreEqual(std::string("11 + \"1\" 3 zz + \"z\" 3 \"main.c\" \"Jan  1 1970\""), Pp(text));
  }

  TEST_METHOD(EveryFaultKindThePreprocessorMakesHasALineAndAFile)
  {
    // One text for each, so that a fault that lost its place would show.
    const char* const texts[] = {"/*",
                                 "'",
                                 "\"",
                                 "@",
                                 "''",
                                 "#foo",
                                 "#include <x>",
                                 "#if 1",
                                 "#if 1/0",
                                 "#if +",
                                 "#error",
                                 "#pragma x",
                                 "#line 0",
                                 "#define A 1\n#define A 2",
                                 "#define 3",
                                 "#define f(x) #y",
                                 "#define f(x) f(x) ##",
                                 "#define f(x,...) __VA_OPT__",
                                 "#define f(x) x\nf(",
                                 "#define c(a,b) a ## b\nc(+,-)",
                                 "\xFF",
                                 "#embed \"x\"",
                                 "#endif"};
    for (const char* const text : texts)
    {
      const CompileError error = FaultOf(text);
      Assert::AreNotEqual(NccCore::NO_FILE, error.place.file, Wide(text).c_str());
      Assert::IsTrue(error.place.line >= 1 && error.place.column >= 1, Wide(text).c_str());
    }
  }
};

} // namespace Neuron::NccCoreTests
