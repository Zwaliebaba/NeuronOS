// Tools/NccCore/Preprocessor.cpp
//
// Translation phase 4 (Design/Compiler.md, "The preprocessor"). Macro expansion keeps a stack of contexts, one for each
// replacement list being rescanned, and a macro is disabled for as long as its context is on the stack: a name found
// while it is disabled is marked, for good, as one that is not expanded again. A macro call's arguments are expanded in
// a context of their own, a barrier that a call can't read past. Nothing here recurses with the input's shape, but for
// the arguments of a call inside the arguments of a call and the operands of an `#if`, and both are held under a ceiling.
#include "pch.h"
#include "Tools/NccCore/Preprocessor.h"

#include "Tools/NccCore/PreprocessingLexer.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>

namespace Neuron::NccCore
{

namespace
{

using Status = std::expected<void, CompileError>;

template <typename T> using Result = std::expected<T, CompileError>;

constexpr std::uint32_t NO_NAME = 0xFFFFFFFFu;

/// How deeply the arguments of a macro call may hold macro calls whose arguments hold macro calls.
constexpr std::uint32_t SEQUENCE_DEPTH_MAX = 64;

constexpr std::uint32_t LINE_NUMBER_MAX = 2147483647u;

/// How many bytes of spelling the stringizing and the pasting of one translation unit may make (AGENTS.md R16).
constexpr std::size_t SPELLING_BYTES_MAX = std::size_t{16} * 1024 * 1024;

[[nodiscard]] std::unexpected<CompileError> Fail(CompileFault _fault, Place _place) noexcept
{
  return std::unexpected<CompileError>(CompileError{_fault, _place});
}

[[nodiscard]] bool IsPunct(const PpToken& _token, Punctuator _punctuator) noexcept
{
  return _token.token.kind == TokenKind::Punctuator && _token.token.punctuator == _punctuator && _token.bad == CompileFault::None;
}

[[nodiscard]] bool IsName(const PpToken& _token, std::string_view _name) noexcept
{
  return _token.token.kind == TokenKind::Identifier && _token.token.text == _name;
}

// ---------------------------------------------------------------------------------------------------------------------
// The value of an `#if`
// ---------------------------------------------------------------------------------------------------------------------

struct CondValue
{
  std::uint64_t bits = 0;
  bool isUnsigned = false;
};

[[nodiscard]] std::string LowerAscii(std::string_view _text)
{
  std::string lower(_text);
  for (char& c : lower)
  {
    if (c >= 'A' && c <= 'Z')
    {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return lower;
}

[[nodiscard]] Result<CondValue> EvaluateNumber(const PpToken& _token) noexcept
{
  const Place place = _token.token.place;
  std::string text;
  for (const char c : _token.token.text)
  {
    if (c != '\'')
    {
      text.push_back(c);
    }
  }
  std::size_t i = 0;
  std::uint64_t base = 10;
  if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
  {
    base = 16;
    i = 2;
  }
  else if (text.size() >= 2 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B'))
  {
    base = 2;
    i = 2;
  }
  else if (text.size() >= 2 && text[0] == '0')
  {
    base = 8;
  }
  std::uint64_t value = 0;
  std::size_t digitCount = 0;
  for (; i < text.size(); ++i)
  {
    const char c = text[i];
    std::uint64_t digit = 0;
    if (c >= '0' && c <= '9')
    {
      digit = static_cast<std::uint64_t>(c - '0');
    }
    else if (base == 16 && c >= 'a' && c <= 'f')
    {
      digit = static_cast<std::uint64_t>(c - 'a') + 10;
    }
    else if (base == 16 && c >= 'A' && c <= 'F')
    {
      digit = static_cast<std::uint64_t>(c - 'A') + 10;
    }
    else
    {
      break;
    }
    if (digit >= base)
    {
      break;
    }
    if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / base)
    {
      return Fail(CompileFault::BadCondition, place);
    }
    value = value * base + digit;
    ++digitCount;
  }
  if (digitCount == 0)
  {
    return Fail(CompileFault::BadCondition, place);
  }
  const std::string suffix = LowerAscii(std::string_view(text).substr(i));
  bool hasUnsigned = false;
  if (suffix.empty() || suffix == "l" || suffix == "ll")
  {
    hasUnsigned = false;
  }
  else if (suffix == "u" || suffix == "ul" || suffix == "lu" || suffix == "ull" || suffix == "llu")
  {
    hasUnsigned = true;
  }
  else if (suffix == "wb" || suffix == "uwb" || suffix == "wbu")
  {
    return Fail(CompileFault::NotSupportedYet, place);
  }
  else
  {
    return Fail(CompileFault::BadCondition, place);
  }
  CondValue result;
  result.bits = value;
  result.isUnsigned = hasUnsigned || value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  return result;
}

[[nodiscard]] Result<CondValue> EvaluateCharacter(const PpToken& _token) noexcept
{
  const Place place = _token.token.place;
  const std::string_view text = _token.token.text;
  std::size_t start = 0;
  bool isPlain = false;
  bool isUnsigned = false;
  if (text.starts_with("u8"))
  {
    start = 2;
    isUnsigned = true;
  }
  else if (text.starts_with('u') || text.starts_with('U'))
  {
    start = 1;
    isUnsigned = true;
  }
  else if (text.starts_with('L'))
  {
    start = 1;
  }
  else
  {
    isPlain = true;
  }
  if (text.size() < start + 3)
  {
    return Fail(CompileFault::BadCondition, place);
  }
  const std::string_view content = text.substr(start + 1, text.size() - start - 2);
  std::uint64_t value = 0;
  std::size_t used = 0;
  if (content[0] == '\\')
  {
    if (content.size() < 2)
    {
      return Fail(CompileFault::BadCondition, place);
    }
    const char e = content[1];
    used = 2;
    switch (e)
    {
    case 'n':
      value = 10;
      break;
    case 't':
      value = 9;
      break;
    case 'r':
      value = 13;
      break;
    case 'a':
      value = 7;
      break;
    case 'b':
      value = 8;
      break;
    case 'f':
      value = 12;
      break;
    case 'v':
      value = 11;
      break;
    case '\\':
    case '\'':
    case '"':
      value = static_cast<std::uint64_t>(static_cast<unsigned char>(e));
      break;
    case '?':
      value = 63;
      break;
    case 'x':
    {
      std::size_t count = 0;
      while (used < content.size())
      {
        const char c = content[used];
        std::uint64_t digit = 0;
        if (c >= '0' && c <= '9')
        {
          digit = static_cast<std::uint64_t>(c - '0');
        }
        else if (c >= 'a' && c <= 'f')
        {
          digit = static_cast<std::uint64_t>(c - 'a') + 10;
        }
        else if (c >= 'A' && c <= 'F')
        {
          digit = static_cast<std::uint64_t>(c - 'A') + 10;
        }
        else
        {
          break;
        }
        value = value * 16 + digit;
        if (value > 0x10FFFF)
        {
          return Fail(CompileFault::BadCondition, place);
        }
        ++used;
        ++count;
      }
      if (count == 0)
      {
        return Fail(CompileFault::BadCondition, place);
      }
      break;
    }
    case 'u':
    case 'U':
      return Fail(CompileFault::NotSupportedYet, place);
    default:
      if (e >= '0' && e <= '7')
      {
        used = 1;
        while (used < content.size() && used < 4 && content[used] >= '0' && content[used] <= '7')
        {
          value = value * 8 + static_cast<std::uint64_t>(content[used] - '0');
          ++used;
        }
      }
      else
      {
        return Fail(CompileFault::BadCondition, place);
      }
      break;
    }
  }
  else
  {
    const auto lead = static_cast<std::uint8_t>(content[0]);
    if (lead < 0x80)
    {
      value = lead;
      used = 1;
    }
    else
    {
      if (isPlain)
      {
        return Fail(CompileFault::NotSupportedYet, place);
      }
      std::size_t length = 2;
      value = lead & 0x1Fu;
      if (lead >= 0xF0)
      {
        length = 4;
        value = lead & 0x07u;
      }
      else if (lead >= 0xE0)
      {
        length = 3;
        value = lead & 0x0Fu;
      }
      if (content.size() < length)
      {
        return Fail(CompileFault::BadCondition, place);
      }
      for (std::size_t k = 1; k < length; ++k)
      {
        value = (value << 6u) | (static_cast<std::uint8_t>(content[k]) & 0x3Fu);
      }
      used = length;
    }
  }
  if (used != content.size())
  {
    return Fail(CompileFault::NotSupportedYet, place); // more than one character
  }
  if (value > 0x10FFFF)
  {
    return Fail(CompileFault::BadCondition, place);
  }
  if (isPlain && value > 0x7F)
  {
    return Fail(CompileFault::NotSupportedYet, place);
  }
  CondValue result;
  result.bits = value;
  result.isUnsigned = isUnsigned;
  return result;
}

[[nodiscard]] int BinaryPrecedence(Punctuator _punctuator) noexcept
{
  switch (_punctuator)
  {
  case Punctuator::Star:
  case Punctuator::Slash:
  case Punctuator::Percent:
    return 10;
  case Punctuator::Plus:
  case Punctuator::Minus:
    return 9;
  case Punctuator::LessLess:
  case Punctuator::GreaterGreater:
    return 8;
  case Punctuator::Less:
  case Punctuator::Greater:
  case Punctuator::LessEqual:
  case Punctuator::GreaterEqual:
    return 7;
  case Punctuator::EqualEqual:
  case Punctuator::ExclamationEqual:
    return 6;
  case Punctuator::Ampersand:
    return 5;
  case Punctuator::Caret:
    return 4;
  case Punctuator::Bar:
    return 3;
  case Punctuator::AmpersandAmpersand:
    return 2;
  case Punctuator::BarBar:
    return 1;
  default:
    return 0;
  }
}

[[nodiscard]] Result<CondValue> ApplyBinary(Punctuator _op, CondValue _left, CondValue _right, bool _live, Place _place) noexcept
{
  const bool isUnsigned = _left.isUnsigned || _right.isUnsigned;
  const std::uint64_t a = _left.bits;
  const std::uint64_t b = _right.bits;
  const auto sa = static_cast<std::int64_t>(a);
  const auto sb = static_cast<std::int64_t>(b);
  CondValue out;
  out.isUnsigned = isUnsigned;
  switch (_op)
  {
  case Punctuator::Star:
    out.bits = a * b;
    break;
  case Punctuator::Slash:
  case Punctuator::Percent:
  {
    const bool isDivide = _op == Punctuator::Slash;
    if (b == 0)
    {
      if (_live)
      {
        return Fail(CompileFault::ConditionDividesByZero, _place);
      }
      out.bits = 0;
    }
    else if (isUnsigned)
    {
      out.bits = isDivide ? a / b : a % b;
    }
    else if (sa == std::numeric_limits<std::int64_t>::min() && sb == -1)
    {
      out.bits = isDivide ? a : 0;
    }
    else
    {
      out.bits = static_cast<std::uint64_t>(isDivide ? sa / sb : sa % sb);
    }
    break;
  }
  case Punctuator::Plus:
    out.bits = a + b;
    break;
  case Punctuator::Minus:
    out.bits = a - b;
    break;
  case Punctuator::LessLess:
  case Punctuator::GreaterGreater:
  {
    out.isUnsigned = _left.isUnsigned;
    bool toLeft = _op == Punctuator::LessLess;
    std::uint64_t count = b;
    if (!_right.isUnsigned && sb < 0)
    {
      toLeft = !toLeft;
      count = std::uint64_t{0} - b;
    }
    if (toLeft)
    {
      out.bits = count >= 64 ? 0 : a << count;
    }
    else if (_left.isUnsigned)
    {
      out.bits = count >= 64 ? 0 : a >> count;
    }
    else if (count >= 64)
    {
      out.bits = sa < 0 ? ~std::uint64_t{0} : 0;
    }
    else
    {
      // An arithmetic shift, written on unsigned operands: the bits shifted in are copies of the sign bit.
      out.bits = (a >> count) | (sa < 0 ? ~(~std::uint64_t{0} >> count) : std::uint64_t{0});
    }
    break;
  }
  case Punctuator::Less:
    out.isUnsigned = false;
    out.bits = (isUnsigned ? a < b : sa < sb) ? 1 : 0;
    break;
  case Punctuator::Greater:
    out.isUnsigned = false;
    out.bits = (isUnsigned ? a > b : sa > sb) ? 1 : 0;
    break;
  case Punctuator::LessEqual:
    out.isUnsigned = false;
    out.bits = (isUnsigned ? a <= b : sa <= sb) ? 1 : 0;
    break;
  case Punctuator::GreaterEqual:
    out.isUnsigned = false;
    out.bits = (isUnsigned ? a >= b : sa >= sb) ? 1 : 0;
    break;
  case Punctuator::EqualEqual:
    out.isUnsigned = false;
    out.bits = a == b ? 1 : 0;
    break;
  case Punctuator::ExclamationEqual:
    out.isUnsigned = false;
    out.bits = a != b ? 1 : 0;
    break;
  case Punctuator::Ampersand:
    out.bits = a & b;
    break;
  case Punctuator::Caret:
    out.bits = a ^ b;
    break;
  case Punctuator::Bar:
    out.bits = a | b;
    break;
  case Punctuator::AmpersandAmpersand:
    out.isUnsigned = false;
    out.bits = (a != 0 && b != 0) ? 1 : 0;
    break;
  case Punctuator::BarBar:
    out.isUnsigned = false;
    out.bits = (a != 0 || b != 0) ? 1 : 0;
    break;
  default:
    return Fail(CompileFault::BadCondition, _place);
  }
  return out;
}

/// The expression of an `#if`, after macros are expanded and `defined` and `__has_include` are replaced by numbers.
class ConditionParser
{
public:
  ConditionParser(std::span<const PpToken> _tokens, Place _where) noexcept
    : m_tokens(_tokens),
      m_where(_where)
  {
  }

  [[nodiscard]] Result<bool> Evaluate() noexcept
  {
    const Result<CondValue> value = EvaluateValue();
    if (!value)
    {
      return std::unexpected(value.error());
    }
    return value->bits != 0;
  }

  /// The value of the whole expression, with its signedness.
  [[nodiscard]] Result<CondValue> EvaluateValue() noexcept
  {
    const Result<CondValue> value = ParseTernary(true);
    if (!value)
    {
      return value;
    }
    if (m_position != m_tokens.size())
    {
      return Fail(CompileFault::BadCondition, m_tokens[m_position].token.place);
    }
    return value;
  }

private:
  [[nodiscard]] const PpToken* Current() const noexcept
  {
    return m_position < m_tokens.size() ? &m_tokens[m_position] : nullptr;
  }

  [[nodiscard]] Place CurrentPlace() const noexcept
  {
    return m_position < m_tokens.size() ? m_tokens[m_position].token.place : m_where;
  }

  [[nodiscard]] bool AtPunct(Punctuator _punctuator) const noexcept
  {
    return m_position < m_tokens.size() && IsPunct(m_tokens[m_position], _punctuator);
  }

  [[nodiscard]] Status Enter() noexcept
  {
    if (m_depth >= CONDITION_DEPTH_MAX)
    {
      return Fail(CompileFault::NestedTooDeeply, CurrentPlace());
    }
    ++m_depth;
    return {};
  }

  [[nodiscard]] Result<CondValue> ParseTernary(bool _live) noexcept
  {
    const Result<CondValue> condition = ParseBinary(1, _live);
    if (!condition)
    {
      return condition;
    }
    if (!AtPunct(Punctuator::Question))
    {
      return condition;
    }
    ++m_position;
    const Status entered = Enter();
    if (!entered)
    {
      return std::unexpected(entered.error());
    }
    const bool taken = condition->bits != 0;
    const Result<CondValue> whenTrue = ParseTernary(_live && taken);
    if (!whenTrue)
    {
      return whenTrue;
    }
    if (!AtPunct(Punctuator::Colon))
    {
      return Fail(CompileFault::BadCondition, CurrentPlace());
    }
    ++m_position;
    const Result<CondValue> whenFalse = ParseTernary(_live && !taken);
    if (!whenFalse)
    {
      return whenFalse;
    }
    --m_depth;
    CondValue result = taken ? *whenTrue : *whenFalse;
    result.isUnsigned = whenTrue->isUnsigned || whenFalse->isUnsigned;
    return result;
  }

  [[nodiscard]] Result<CondValue> ParseBinary(int _minPrecedence, bool _live) noexcept
  {
    Result<CondValue> left = ParseUnary(_live);
    if (!left)
    {
      return left;
    }
    for (;;)
    {
      const PpToken* token = Current();
      if (token == nullptr || token->token.kind != TokenKind::Punctuator || token->bad != CompileFault::None)
      {
        break;
      }
      const int precedence = BinaryPrecedence(token->token.punctuator);
      if (precedence == 0 || precedence < _minPrecedence)
      {
        break;
      }
      const Punctuator op = token->token.punctuator;
      const Place opPlace = token->token.place;
      ++m_position;
      bool rightLive = _live;
      if (op == Punctuator::AmpersandAmpersand)
      {
        rightLive = _live && left->bits != 0;
      }
      else if (op == Punctuator::BarBar)
      {
        rightLive = _live && left->bits == 0;
      }
      const Result<CondValue> right = ParseBinary(precedence + 1, rightLive);
      if (!right)
      {
        return right;
      }
      left = ApplyBinary(op, *left, *right, _live, opPlace);
      if (!left)
      {
        return left;
      }
    }
    return left;
  }

  [[nodiscard]] Result<CondValue> ParseUnary(bool _live) noexcept
  {
    const PpToken* token = Current();
    if (token != nullptr && token->token.kind == TokenKind::Punctuator && token->bad == CompileFault::None)
    {
      const Punctuator op = token->token.punctuator;
      if (op == Punctuator::Plus || op == Punctuator::Minus || op == Punctuator::Tilde || op == Punctuator::Exclamation)
      {
        ++m_position;
        const Status entered = Enter();
        if (!entered)
        {
          return std::unexpected(entered.error());
        }
        Result<CondValue> operand = ParseUnary(_live);
        if (!operand)
        {
          return operand;
        }
        --m_depth;
        CondValue result = *operand;
        switch (op)
        {
        case Punctuator::Minus:
          result.bits = std::uint64_t{0} - result.bits;
          break;
        case Punctuator::Tilde:
          result.bits = ~result.bits;
          break;
        case Punctuator::Exclamation:
          result.bits = result.bits == 0 ? 1 : 0;
          result.isUnsigned = false;
          break;
        default:
          break;
        }
        return result;
      }
    }
    return ParsePrimary(_live);
  }

  [[nodiscard]] Result<CondValue> ParsePrimary(bool _live) noexcept
  {
    const PpToken* token = Current();
    if (token == nullptr)
    {
      return Fail(CompileFault::BadCondition, m_where);
    }
    if (token->bad != CompileFault::None)
    {
      return Fail(token->bad, token->token.place);
    }
    switch (token->token.kind)
    {
    case TokenKind::Number:
      ++m_position;
      return EvaluateNumber(*token);
    case TokenKind::Character:
      ++m_position;
      return EvaluateCharacter(*token);
    case TokenKind::Identifier:
    {
      ++m_position;
      CondValue value;
      value.bits = token->token.text == "true" ? 1 : 0;
      return value;
    }
    case TokenKind::Punctuator:
      if (token->token.punctuator == Punctuator::LeftParenthesis)
      {
        ++m_position;
        const Status entered = Enter();
        if (!entered)
        {
          return std::unexpected(entered.error());
        }
        const Result<CondValue> inner = ParseTernary(_live);
        if (!inner)
        {
          return inner;
        }
        if (!AtPunct(Punctuator::RightParenthesis))
        {
          return Fail(CompileFault::BadCondition, CurrentPlace());
        }
        ++m_position;
        --m_depth;
        return inner;
      }
      return Fail(CompileFault::BadCondition, token->token.place);
    default:
      return Fail(CompileFault::BadCondition, token->token.place);
    }
  }

  std::span<const PpToken> m_tokens;
  Place m_where;
  std::size_t m_position = 0;
  std::uint32_t m_depth = 0;
};

// ---------------------------------------------------------------------------------------------------------------------
// Macros
// ---------------------------------------------------------------------------------------------------------------------

enum class Builtin : std::uint8_t
{
  None,
  Line,
  File
};

struct MacroDef
{
  bool isFunction = false;
  bool isVariadic = false;
  bool isPredefined = false;
  bool hasPaste = false; // a `##` in the replacement list: even an object-like macro then has it carried out
  Builtin builtin = Builtin::None;
  std::vector<std::string_view> params; // for a variadic macro the last is `__VA_ARGS__`
  std::vector<PpToken> body;
  std::vector<std::int32_t> bodyParam; // the parameter each body token names, or -1
  Place place;
};

struct NameEntry
{
  const MacroDef* def = nullptr;
  bool disabled = false;
};

struct Context
{
  std::vector<PpToken> owned;
  const std::vector<PpToken>* shared = nullptr;
  std::size_t pos = 0;
  std::uint32_t nameId = NO_NAME; // the macro that is disabled while this context is on the stack
  bool barrier = false;
  bool relabel = false;
  bool overrideSpace = false;
  bool firstHasSpace = false;
  Place place;

  [[nodiscard]] const std::vector<PpToken>& Tokens() const noexcept
  {
    return shared != nullptr ? *shared : owned;
  }
};

struct CondEntry
{
  bool parentActive = false;
  bool active = false;
  bool anyTaken = false;
  bool seenElse = false;
  Place place;
};

struct Frame
{
  Frame(std::uint32_t _fileIndex, std::span<const std::uint8_t> _bytes, std::deque<std::string>& _spellings,
        std::string_view _name) noexcept
    : fileIndex(_fileIndex),
      lexer(_bytes, _fileIndex, _spellings),
      presumedName(_name)
  {
  }

  std::uint32_t fileIndex;
  PreprocessingLexer lexer;
  std::vector<CondEntry> conds;
  std::int64_t lineDelta = 0;
  std::string_view presumedName;
};

struct Invocation
{
  const MacroDef* def = nullptr;
  std::vector<std::vector<PpToken>> args;
  std::vector<std::vector<PpToken>> expanded;
  std::vector<bool> isExpanded;
  Place place;
};

struct AttributeValue
{
  std::string_view name;
  std::string_view value;
};

constexpr AttributeValue ATTRIBUTES[] = {
  {"nodiscard", "202003L"}, {"deprecated", "201904L"}, {"fallthrough", "201904L"}, {"maybe_unused", "201904L"}, {"noreturn", "202202L"},
  {"nc::interface", "1"},   {"nc::states", "1"},       {"nc::read", "1"},          {"nc::write", "1"},          {"nc::protocol", "1"},
  {"nc::count", "1"},       {"nc::room", "1"},         {"nc::lend", "1"},          {"nc::give", "1"},           {"nc::builtin", "1"},
};

[[nodiscard]] bool IsReservedMacroName(std::string_view _name) noexcept
{
  return _name == "defined" || _name == "__VA_ARGS__" || _name == "__VA_OPT__" || _name == "__has_include" ||
         _name == "__has_c_attribute" || _name == "__has_embed" || _name == "_Pragma";
}

[[nodiscard]] bool SameDefinition(const MacroDef& _a, const MacroDef& _b) noexcept
{
  if (_a.isFunction != _b.isFunction || _a.isVariadic != _b.isVariadic || _a.params != _b.params || _a.body.size() != _b.body.size())
  {
    return false;
  }
  for (std::size_t i = 0; i < _a.body.size(); ++i)
  {
    const Token& x = _a.body[i].token;
    const Token& y = _b.body[i].token;
    if (x.kind != y.kind || x.punctuator != y.punctuator || x.text != y.text || (i > 0 && x.hasSpaceBefore != y.hasSpaceBefore))
    {
      return false;
    }
  }
  return true;
}

[[nodiscard]] std::optional<std::string> NormalizePath(std::string_view _path)
{
  std::vector<std::string_view> parts;
  std::size_t start = 0;
  for (;;)
  {
    const std::size_t slash = _path.find('/', start);
    const std::string_view segment = _path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
    if (segment == "..")
    {
      if (parts.empty())
      {
        return std::nullopt;
      }
      parts.pop_back();
    }
    else if (!segment.empty() && segment != ".")
    {
      parts.push_back(segment);
    }
    if (slash == std::string_view::npos)
    {
      break;
    }
    start = slash + 1;
  }
  std::string joined;
  for (std::size_t i = 0; i < parts.size(); ++i)
  {
    if (i > 0)
    {
      joined.push_back('/');
    }
    joined.append(parts[i]);
  }
  return joined;
}

[[nodiscard]] std::string_view DirectoryOf(std::string_view _name) noexcept
{
  const std::size_t slash = _name.rfind('/');
  return slash == std::string_view::npos ? std::string_view() : _name.substr(0, slash);
}

/// The text of every byte as a decimal number, which an `#embed` makes its tokens of. The tokens point into this table.
struct DecimalByte
{
  std::array<char, 3> digits{};
  std::uint8_t length = 0;
};

[[nodiscard]] constexpr std::array<DecimalByte, 256> MakeDecimalBytes() noexcept
{
  std::array<DecimalByte, 256> table{};
  for (std::uint32_t value = 0; value < table.size(); ++value)
  {
    DecimalByte& entry = table[value];
    if (value >= 100u)
    {
      entry.digits[entry.length++] = static_cast<char>('0' + value / 100u);
    }
    if (value >= 10u)
    {
      entry.digits[entry.length++] = static_cast<char>('0' + value / 10u % 10u);
    }
    entry.digits[entry.length++] = static_cast<char>('0' + value % 10u);
  }
  return table;
}

constexpr std::array<DecimalByte, 256> DECIMAL_BYTES = MakeDecimalBytes();

/// What follows the header name of an `#embed` or a `__has_embed`.
struct EmbedParameters
{
  std::uint64_t limitBytes = std::numeric_limits<std::uint64_t>::max();
  std::vector<PpToken> prefix;
  std::vector<PpToken> suffix;
  std::vector<PpToken> ifEmpty;
  bool hasLimit = false;
  bool hasPrefix = false;
  bool hasSuffix = false;
  bool hasIfEmpty = false;
  bool isUnknown = false; // a parameter that is not one of the standard four, spelled either way
};

/// The header name of an `#embed` or a `__has_embed`, and where its parameters begin in the tokens it was read from.
struct EmbedOperand
{
  std::string target;
  bool isQuoted = false;
  std::size_t parametersFrom = 0;
};

enum class ConditionKind : std::uint8_t
{
  If,
  Ifdef,
  Ifndef
};

class Engine
{
public:
  Engine(std::span<const SourceFile> _sources, std::span<const std::string_view> _includeDirectories,
         std::span<const std::string_view> _embedDirectories) noexcept
    : m_sources(_sources),
      m_includeDirectories(_includeDirectories),
      m_embedDirectories(_embedDirectories)
  {
  }

  [[nodiscard]] Result<TokenList> Run(std::uint32_t _fileIndex) noexcept;

private:
  // Reading.
  [[nodiscard]] Result<PpToken> ReadToken() noexcept;
  [[nodiscard]] Result<PpToken> ReadFromFile() noexcept;
  void PopContext() noexcept;
  void PushBack(const PpToken& _token) noexcept;
  [[nodiscard]] bool Skipping() const noexcept;
  [[nodiscard]] Status PushFrame(std::uint32_t _fileIndex) noexcept;
  [[nodiscard]] Status ReadLine(std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] std::string_view Store(std::string&& _text) noexcept;
  [[nodiscard]] Status Output(const PpToken& _token) noexcept;

  // Directives.
  [[nodiscard]] Status HandleDirective() noexcept;
  [[nodiscard]] Status DirectiveConditionStart(const std::vector<PpToken>& _line, ConditionKind _kind) noexcept;
  [[nodiscard]] Status DirectiveElse(const std::vector<PpToken>& _line, ConditionKind _kind) noexcept;
  [[nodiscard]] Status DirectiveElseOnly(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectiveEndif(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Result<bool> EvaluateGroup(const std::vector<PpToken>& _line, ConditionKind _kind) noexcept;
  [[nodiscard]] Result<bool> EvaluateCondition(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectiveDefine(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectiveUndef(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectiveInclude(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectiveEmbed(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectiveLine(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status DirectivePragma(const std::vector<PpToken>& _line) noexcept;
  [[nodiscard]] Status ApplyPragma(const std::vector<PpToken>& _tokens, std::size_t _from, Place _place) noexcept;
  [[nodiscard]] Status ParseParameters(const std::vector<PpToken>& _line, std::size_t& _index, MacroDef& _def) noexcept;
  [[nodiscard]] Status AnalyzeBody(MacroDef& _def) noexcept;
  [[nodiscard]] Status InstallMacro(const PpToken& _name, MacroDef&& _def) noexcept;
  [[nodiscard]] std::optional<std::uint32_t> ResolveInclude(std::string_view _target, bool _isQuoted,
                                                            std::uint32_t _fromFile) const noexcept;
  [[nodiscard]] std::optional<std::uint32_t> ResolveEmbed(std::string_view _target, bool _isQuoted, std::uint32_t _fromFile) const noexcept;
  [[nodiscard]] std::optional<std::uint32_t> FindFile(std::string_view _target, const std::vector<std::string_view>& _directories,
                                                      bool _isEmbed) const noexcept;
  [[nodiscard]] Result<EmbedOperand> ReadEmbedOperand(std::vector<PpToken>& _tokens, Place _place, CompileFault _fault) noexcept;
  [[nodiscard]] Result<EmbedParameters> ReadEmbedParameters(const std::vector<PpToken>& _tokens, std::size_t _from,
                                                            CompileFault _fault) noexcept;
  [[nodiscard]] Result<std::uint64_t> EvaluateLimit(const std::vector<PpToken>& _tokens, Place _place, CompileFault _fault) noexcept;
  [[nodiscard]] Result<bool> HasInclude(const std::vector<PpToken>& _operand, Place _place) noexcept;
  [[nodiscard]] bool IsDefinedName(std::string_view _name) const noexcept;
  [[nodiscard]] std::uint32_t InternName(std::string_view _name);

  // Expansion.
  [[nodiscard]] Status ExpandSequence(std::vector<PpToken>&& _in, std::vector<PpToken>& _out, Place _where) noexcept;
  [[nodiscard]] Status ExpandStep(PpToken _token, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Status ExpandBuiltin(const MacroDef& _def, const PpToken& _token, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Status ExpandDefined(const PpToken& _token, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Status ExpandHasInclude(const PpToken& _token, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Status ExpandHasCAttribute(const PpToken& _token, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Status ExpandHasEmbed(const PpToken& _token, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Status ExpandPragmaOperator(const PpToken& _token) noexcept;
  [[nodiscard]] Result<std::vector<std::vector<PpToken>>> CollectArguments(const MacroDef& _def, const PpToken& _name) noexcept;
  [[nodiscard]] Result<std::vector<PpToken>> CollectParenthesized(const PpToken& _name) noexcept;
  [[nodiscard]] Status PushMacroContext(std::uint32_t _nameId, const std::vector<PpToken>* _shared, std::vector<PpToken>&& _owned,
                                        const PpToken& _caller) noexcept;
  [[nodiscard]] Result<const std::vector<PpToken>*> ExpandedArgument(Invocation& _inv, std::size_t _index) noexcept;
  [[nodiscard]] Status SubstituteRange(Invocation& _inv, std::size_t _begin, std::size_t _end, std::vector<PpToken>& _out) noexcept;
  [[nodiscard]] Result<PpToken> Paste(const PpToken& _left, const PpToken& _right, Place _place) noexcept;
  [[nodiscard]] Result<PpToken> Stringize(const std::vector<PpToken>& _tokens, const PpToken& _hash, Place _place) noexcept;
  [[nodiscard]] Status ChargeSpelling(std::size_t _bytes, Place _place) noexcept;
  void Predefine() noexcept;
  void DefineObject(std::string_view _name, TokenKind _kind, std::string&& _text) noexcept;

  [[nodiscard]] Frame* FindFrame(std::uint32_t _fileIndex) noexcept;
  [[nodiscard]] static std::size_t FindVaOptClose(const MacroDef& _def, std::size_t _vaOptIndex) noexcept;

  std::span<const SourceFile> m_sources;
  std::span<const std::string_view> m_includeDirectories;
  std::span<const std::string_view> m_embedDirectories;
  std::map<std::string_view, std::uint32_t> m_fileByName;
  std::deque<std::string> m_spellings;
  std::unordered_map<std::string_view, std::uint32_t> m_nameIds;
  std::vector<NameEntry> m_names;
  std::deque<MacroDef> m_definitions;
  std::vector<Context> m_stack;
  std::vector<Frame> m_frames;
  std::vector<bool> m_onceFiles;
  std::vector<Token> m_out;
  bool m_conditionMode = false;
  std::uint32_t m_sequenceDepth = 0;
  std::uint32_t m_argDepth = 0;
  std::uint32_t m_macroContexts = 0;
  std::size_t m_budget = 0;
  std::size_t m_spellingBytes = 0;
};

// ---------------------------------------------------------------------------------------------------------------------
// Small things
// ---------------------------------------------------------------------------------------------------------------------

std::string_view Engine::Store(std::string&& _text) noexcept
{
  m_spellings.push_back(std::move(_text));
  return m_spellings.back();
}

std::uint32_t Engine::InternName(std::string_view _name)
{
  const auto it = m_nameIds.find(_name);
  if (it != m_nameIds.end())
  {
    return it->second;
  }
  const auto id = static_cast<std::uint32_t>(m_names.size());
  m_names.emplace_back();
  m_nameIds.emplace(_name, id);
  return id;
}

bool Engine::IsDefinedName(std::string_view _name) const noexcept
{
  if (_name == "__has_include" || _name == "__has_c_attribute" || _name == "__has_embed")
  {
    return true;
  }
  const auto it = m_nameIds.find(_name);
  return it != m_nameIds.end() && m_names[it->second].def != nullptr;
}

Frame* Engine::FindFrame(std::uint32_t _fileIndex) noexcept
{
  for (std::size_t i = m_frames.size(); i > 0; --i)
  {
    if (m_frames[i - 1].fileIndex == _fileIndex)
    {
      return &m_frames[i - 1];
    }
  }
  return nullptr;
}

bool Engine::Skipping() const noexcept
{
  const Frame& frame = m_frames.back();
  return !frame.conds.empty() && !frame.conds.back().active;
}

void Engine::DefineObject(std::string_view _name, TokenKind _kind, std::string&& _text) noexcept
{
  MacroDef def;
  def.isPredefined = true;
  PpToken token;
  token.token.kind = _kind;
  token.token.text = Store(std::move(_text));
  def.body.push_back(token);
  def.bodyParam.push_back(-1);
  m_definitions.push_back(std::move(def));
  m_names[InternName(_name)].def = &m_definitions.back();
}

void Engine::Predefine() noexcept
{
  DefineObject("__STDC__", TokenKind::Number, "1");
  DefineObject("__STDC_VERSION__", TokenKind::Number, "202311L");
  DefineObject("__STDC_HOSTED__", TokenKind::Number, "1");
  DefineObject("__STDC_UTF_16__", TokenKind::Number, "1");
  DefineObject("__STDC_UTF_32__", TokenKind::Number, "1");
  DefineObject("__STDC_NO_ATOMICS__", TokenKind::Number, "1");
  DefineObject("__STDC_NO_COMPLEX__", TokenKind::Number, "1");
  DefineObject("__STDC_NO_THREADS__", TokenKind::Number, "1");
  DefineObject("__STDC_NO_VLA__", TokenKind::Number, "1");
  DefineObject("__STDC_EMBED_NOT_FOUND__", TokenKind::Number, "0");
  DefineObject("__STDC_EMBED_FOUND__", TokenKind::Number, "1");
  DefineObject("__STDC_EMBED_EMPTY__", TokenKind::Number, "2");
  DefineObject("__NCC__", TokenKind::Number, "1");
  DefineObject("__DATE__", TokenKind::String, "\"" + std::string(FIXED_DATE) + "\"");
  DefineObject("__TIME__", TokenKind::String, "\"" + std::string(FIXED_TIME) + "\"");
  for (const auto& [name, builtin] :
       {std::pair{std::string_view("__LINE__"), Builtin::Line}, std::pair{std::string_view("__FILE__"), Builtin::File}})
  {
    MacroDef def;
    def.isPredefined = true;
    def.builtin = builtin;
    m_definitions.push_back(std::move(def));
    m_names[InternName(name)].def = &m_definitions.back();
  }
}

Status Engine::PushFrame(std::uint32_t _fileIndex) noexcept
{
  const SourceFile& file = m_sources[_fileIndex];
  if (file.bytes.size() > std::numeric_limits<std::uint32_t>::max() - 16)
  {
    return Fail(CompileFault::SourceTooLarge, Place{_fileIndex, 1, 1});
  }
  m_frames.emplace_back(_fileIndex, file.bytes, m_spellings, file.name);
  const Status encoding = m_frames.back().lexer.CheckEncoding();
  if (!encoding)
  {
    return encoding;
  }
  return {};
}

Status Engine::ReadLine(std::vector<PpToken>& _line) noexcept
{
  for (;;)
  {
    Frame& frame = m_frames.back();
    const Result<PpToken> peeked = frame.lexer.Peek();
    if (!peeked)
    {
      return std::unexpected(peeked.error());
    }
    if (peeked->token.kind == TokenKind::End || peeked->startsLine)
    {
      return {};
    }
    const Result<PpToken> taken = frame.lexer.Next();
    if (!taken)
    {
      return std::unexpected(taken.error());
    }
    _line.push_back(*taken);
  }
}

void Engine::PopContext() noexcept
{
  const std::uint32_t id = m_stack.back().nameId;
  if (id != NO_NAME)
  {
    m_names[id].disabled = false;
    --m_macroContexts;
  }
  m_stack.pop_back();
}

void Engine::PushBack(const PpToken& _token) noexcept
{
  Context context;
  context.owned.push_back(_token);
  m_stack.push_back(std::move(context));
}

Result<PpToken> Engine::ReadToken() noexcept
{
  while (!m_stack.empty())
  {
    Context& context = m_stack.back();
    const std::vector<PpToken>& tokens = context.Tokens();
    if (context.pos < tokens.size())
    {
      PpToken token = tokens[context.pos];
      if (context.relabel)
      {
        token.token.place = context.place;
      }
      if (context.pos == 0 && context.overrideSpace)
      {
        token.token.hasSpaceBefore = context.firstHasSpace;
      }
      ++context.pos;
      return token;
    }
    if (context.barrier)
    {
      PpToken end;
      end.sequenceEnd = true;
      return end;
    }
    PopContext();
  }
  return ReadFromFile();
}

Result<PpToken> Engine::ReadFromFile() noexcept
{
  for (;;)
  {
    Frame& frame = m_frames.back();
    const Result<PpToken> lexed = frame.lexer.Next();
    if (!lexed)
    {
      return std::unexpected(lexed.error());
    }
    const PpToken token = *lexed;
    if (token.token.kind == TokenKind::End)
    {
      if (!frame.conds.empty())
      {
        return Fail(CompileFault::ConditionalUnbalanced, frame.conds.back().place);
      }
      return token;
    }
    if (token.startsLine && IsPunct(token, Punctuator::Hash))
    {
      const Status handled = HandleDirective();
      if (!handled)
      {
        return std::unexpected(handled.error());
      }
      if (!m_stack.empty())
      {
        return ReadToken(); // an `#embed` left its tokens to be read
      }
      continue;
    }
    if (Skipping())
    {
      continue;
    }
    return token;
  }
}

Status Engine::Output(const PpToken& _token) noexcept
{
  if (_token.bad != CompileFault::None)
  {
    return Fail(_token.bad, _token.token.place);
  }
  if (m_out.size() + 2 > TRANSLATION_UNIT_TOKENS_MAX)
  {
    return Fail(CompileFault::ExpansionTooLarge, _token.token.place);
  }
  m_out.push_back(_token.token);
  return {};
}

// ---------------------------------------------------------------------------------------------------------------------
// Directives
// ---------------------------------------------------------------------------------------------------------------------

Status Engine::HandleDirective() noexcept
{
  std::vector<PpToken> line;
  const Status read = ReadLine(line);
  if (!read)
  {
    return read;
  }
  if (line.empty())
  {
    return {}; // the null directive
  }
  const PpToken& name = line[0];
  const bool skipping = Skipping();
  if (name.token.kind != TokenKind::Identifier)
  {
    if (skipping)
    {
      return {};
    }
    return Fail(CompileFault::UnknownDirective, name.token.place);
  }
  const std::string_view directive = name.token.text;
  if (directive == "if")
  {
    return DirectiveConditionStart(line, ConditionKind::If);
  }
  if (directive == "ifdef")
  {
    return DirectiveConditionStart(line, ConditionKind::Ifdef);
  }
  if (directive == "ifndef")
  {
    return DirectiveConditionStart(line, ConditionKind::Ifndef);
  }
  if (directive == "elif")
  {
    return DirectiveElse(line, ConditionKind::If);
  }
  if (directive == "elifdef")
  {
    return DirectiveElse(line, ConditionKind::Ifdef);
  }
  if (directive == "elifndef")
  {
    return DirectiveElse(line, ConditionKind::Ifndef);
  }
  if (directive == "else")
  {
    return DirectiveElseOnly(line);
  }
  if (directive == "endif")
  {
    return DirectiveEndif(line);
  }
  if (skipping)
  {
    return {};
  }
  if (directive == "define")
  {
    return DirectiveDefine(line);
  }
  if (directive == "undef")
  {
    return DirectiveUndef(line);
  }
  if (directive == "include")
  {
    return DirectiveInclude(line);
  }
  if (directive == "line")
  {
    return DirectiveLine(line);
  }
  if (directive == "error")
  {
    return Fail(CompileFault::ErrorDirective, name.token.place);
  }
  if (directive == "warning")
  {
    return {};
  }
  if (directive == "pragma")
  {
    return DirectivePragma(line);
  }
  if (directive == "embed")
  {
    return DirectiveEmbed(line);
  }
  return Fail(CompileFault::UnknownDirective, name.token.place);
}

Result<bool> Engine::EvaluateGroup(const std::vector<PpToken>& _line, ConditionKind _kind) noexcept
{
  if (_kind == ConditionKind::If)
  {
    return EvaluateCondition(_line);
  }
  if (_line.size() < 2 || _line[1].token.kind != TokenKind::Identifier)
  {
    return Fail(CompileFault::BadDirective, _line.size() < 2 ? _line[0].token.place : _line[1].token.place);
  }
  if (_line.size() > 2)
  {
    return Fail(CompileFault::BadDirective, _line[2].token.place);
  }
  const bool defined = IsDefinedName(_line[1].token.text);
  return _kind == ConditionKind::Ifdef ? defined : !defined;
}

Result<bool> Engine::EvaluateCondition(const std::vector<PpToken>& _line) noexcept
{
  const Place where = _line[0].token.place;
  std::vector<PpToken> in(_line.begin() + 1, _line.end());
  if (in.empty())
  {
    return Fail(CompileFault::BadCondition, where);
  }
  std::vector<PpToken> out;
  m_conditionMode = true;
  const Status expanded = ExpandSequence(std::move(in), out, where);
  m_conditionMode = false;
  if (!expanded)
  {
    return std::unexpected(expanded.error());
  }
  for (const PpToken& token : out)
  {
    if (token.bad != CompileFault::None)
    {
      return Fail(token.bad, token.token.place);
    }
  }
  ConditionParser parser(out, where);
  return parser.Evaluate();
}

Status Engine::DirectiveConditionStart(const std::vector<PpToken>& _line, ConditionKind _kind) noexcept
{
  const bool parentActive = !Skipping();
  bool active = false;
  if (parentActive)
  {
    const Result<bool> value = EvaluateGroup(_line, _kind);
    if (!value)
    {
      return std::unexpected(value.error());
    }
    active = *value;
  }
  CondEntry entry;
  entry.parentActive = parentActive;
  entry.active = active;
  entry.anyTaken = active || !parentActive;
  entry.place = _line[0].token.place;
  m_frames.back().conds.push_back(entry);
  return {};
}

Status Engine::DirectiveElse(const std::vector<PpToken>& _line, ConditionKind _kind) noexcept
{
  Frame& frame = m_frames.back();
  if (frame.conds.empty() || frame.conds.back().seenElse)
  {
    return Fail(CompileFault::ConditionalUnbalanced, _line[0].token.place);
  }
  CondEntry& top = frame.conds.back();
  if (!top.parentActive || top.anyTaken)
  {
    top.active = false;
    return {};
  }
  const Result<bool> value = EvaluateGroup(_line, _kind);
  if (!value)
  {
    return std::unexpected(value.error());
  }
  CondEntry& again = m_frames.back().conds.back();
  again.active = *value;
  if (*value)
  {
    again.anyTaken = true;
  }
  return {};
}

Status Engine::DirectiveElseOnly(const std::vector<PpToken>& _line) noexcept
{
  Frame& frame = m_frames.back();
  if (frame.conds.empty() || frame.conds.back().seenElse)
  {
    return Fail(CompileFault::ConditionalUnbalanced, _line[0].token.place);
  }
  CondEntry& top = frame.conds.back();
  if (top.parentActive && _line.size() > 1)
  {
    return Fail(CompileFault::BadDirective, _line[1].token.place);
  }
  top.active = top.parentActive && !top.anyTaken;
  top.anyTaken = true;
  top.seenElse = true;
  return {};
}

Status Engine::DirectiveEndif(const std::vector<PpToken>& _line) noexcept
{
  Frame& frame = m_frames.back();
  if (frame.conds.empty())
  {
    return Fail(CompileFault::ConditionalUnbalanced, _line[0].token.place);
  }
  const bool parentActive = frame.conds.back().parentActive;
  if (parentActive && _line.size() > 1)
  {
    return Fail(CompileFault::BadDirective, _line[1].token.place);
  }
  frame.conds.pop_back();
  return {};
}

Status Engine::ParseParameters(const std::vector<PpToken>& _line, std::size_t& _index, MacroDef& _def) noexcept
{
  // _line[_index] is the `(`.
  const Place where = _line[1].token.place;
  ++_index;
  bool first = true;
  for (;;)
  {
    if (_index >= _line.size())
    {
      return Fail(CompileFault::BadMacroDefinition, where);
    }
    const PpToken& token = _line[_index];
    if (first && IsPunct(token, Punctuator::RightParenthesis))
    {
      ++_index;
      return {};
    }
    first = false;
    if (IsPunct(token, Punctuator::Ellipsis))
    {
      _def.isVariadic = true;
      _def.params.push_back("__VA_ARGS__");
      ++_index;
      if (_index >= _line.size() || !IsPunct(_line[_index], Punctuator::RightParenthesis))
      {
        return Fail(CompileFault::BadMacroDefinition, token.token.place);
      }
      ++_index;
      return {};
    }
    if (token.token.kind != TokenKind::Identifier || token.token.text == "__VA_ARGS__" || token.token.text == "__VA_OPT__")
    {
      return Fail(CompileFault::BadMacroDefinition, token.token.place);
    }
    if (std::find(_def.params.begin(), _def.params.end(), token.token.text) != _def.params.end())
    {
      return Fail(CompileFault::BadMacroDefinition, token.token.place);
    }
    _def.params.push_back(token.token.text);
    ++_index;
    if (_index >= _line.size())
    {
      return Fail(CompileFault::BadMacroDefinition, where);
    }
    if (IsPunct(_line[_index], Punctuator::RightParenthesis))
    {
      ++_index;
      return {};
    }
    if (!IsPunct(_line[_index], Punctuator::Comma))
    {
      return Fail(CompileFault::BadMacroDefinition, _line[_index].token.place);
    }
    ++_index;
  }
}

std::size_t Engine::FindVaOptClose(const MacroDef& _def, std::size_t _vaOptIndex) noexcept
{
  std::size_t depth = 1;
  for (std::size_t j = _vaOptIndex + 2; j < _def.body.size(); ++j)
  {
    if (IsPunct(_def.body[j], Punctuator::LeftParenthesis))
    {
      ++depth;
    }
    else if (IsPunct(_def.body[j], Punctuator::RightParenthesis))
    {
      --depth;
      if (depth == 0)
      {
        return j;
      }
    }
  }
  return _def.body.size();
}

Status Engine::AnalyzeBody(MacroDef& _def) noexcept
{
  const std::size_t count = _def.body.size();
  _def.bodyParam.assign(count, -1);
  if (!_def.body.empty())
  {
    _def.body[0].token.hasSpaceBefore = false;
  }
  for (std::size_t i = 0; i < count; ++i)
  {
    const PpToken& token = _def.body[i];
    if (token.token.kind != TokenKind::Identifier)
    {
      continue;
    }
    if (token.token.text == "__VA_ARGS__")
    {
      if (!_def.isVariadic)
      {
        return Fail(CompileFault::BadMacroDefinition, token.token.place);
      }
      _def.bodyParam[i] = static_cast<std::int32_t>(_def.params.size() - 1);
      continue;
    }
    if (_def.isFunction)
    {
      const auto it = std::find(_def.params.begin(), _def.params.end(), token.token.text);
      if (it != _def.params.end())
      {
        _def.bodyParam[i] = static_cast<std::int32_t>(it - _def.params.begin());
      }
    }
  }
  for (std::size_t i = 0; i < count; ++i)
  {
    const PpToken& token = _def.body[i];
    if (IsName(token, "__VA_OPT__"))
    {
      if (!_def.isVariadic || i + 1 >= count || !IsPunct(_def.body[i + 1], Punctuator::LeftParenthesis))
      {
        return Fail(CompileFault::BadVaOpt, token.token.place);
      }
      const std::size_t close = FindVaOptClose(_def, i);
      if (close >= count)
      {
        return Fail(CompileFault::BadVaOpt, token.token.place);
      }
      for (std::size_t j = i + 2; j < close; ++j)
      {
        if (IsName(_def.body[j], "__VA_OPT__"))
        {
          return Fail(CompileFault::BadVaOpt, _def.body[j].token.place);
        }
      }
      if (close > i + 2)
      {
        if (IsPunct(_def.body[i + 2], Punctuator::HashHash))
        {
          return Fail(CompileFault::BadPaste, _def.body[i + 2].token.place);
        }
        if (IsPunct(_def.body[close - 1], Punctuator::HashHash))
        {
          return Fail(CompileFault::BadPaste, _def.body[close - 1].token.place);
        }
      }
    }
    if (_def.isFunction && IsPunct(token, Punctuator::Hash))
    {
      const bool ok = i + 1 < count && (_def.bodyParam[i + 1] >= 0 || (IsName(_def.body[i + 1], "__VA_OPT__") && _def.isVariadic));
      if (!ok)
      {
        return Fail(CompileFault::BadStringize, token.token.place);
      }
    }
    if (IsPunct(token, Punctuator::HashHash))
    {
      if (i == 0 || i + 1 == count)
      {
        return Fail(CompileFault::BadPaste, token.token.place);
      }
      _def.hasPaste = true;
    }
  }
  return {};
}

Status Engine::InstallMacro(const PpToken& _name, MacroDef&& _def) noexcept
{
  const std::uint32_t id = InternName(_name.token.text);
  const MacroDef* existing = m_names[id].def;
  if (existing != nullptr)
  {
    if (existing->isPredefined)
    {
      return Fail(CompileFault::BadMacroDefinition, _name.token.place);
    }
    if (!SameDefinition(*existing, _def))
    {
      return Fail(CompileFault::MacroRedefined, _name.token.place);
    }
    return {};
  }
  _def.place = _name.token.place;
  m_definitions.push_back(std::move(_def));
  m_names[id].def = &m_definitions.back();
  return {};
}

Status Engine::DirectiveDefine(const std::vector<PpToken>& _line) noexcept
{
  if (_line.size() < 2)
  {
    return Fail(CompileFault::BadMacroDefinition, _line[0].token.place);
  }
  const PpToken& name = _line[1];
  if (name.token.kind != TokenKind::Identifier || IsReservedMacroName(name.token.text))
  {
    return Fail(CompileFault::BadMacroDefinition, name.token.place);
  }
  MacroDef def;
  std::size_t index = 2;
  if (index < _line.size() && IsPunct(_line[index], Punctuator::LeftParenthesis) && !_line[index].token.hasSpaceBefore)
  {
    def.isFunction = true;
    const Status params = ParseParameters(_line, index, def);
    if (!params)
    {
      return params;
    }
  }
  def.body.assign(_line.begin() + static_cast<std::ptrdiff_t>(index), _line.end());
  for (PpToken& token : def.body)
  {
    token.startsLine = false;
  }
  const Status analyzed = AnalyzeBody(def);
  if (!analyzed)
  {
    return analyzed;
  }
  return InstallMacro(name, std::move(def));
}

Status Engine::DirectiveUndef(const std::vector<PpToken>& _line) noexcept
{
  if (_line.size() < 2 || _line[1].token.kind != TokenKind::Identifier)
  {
    return Fail(CompileFault::BadDirective, _line.size() < 2 ? _line[0].token.place : _line[1].token.place);
  }
  if (_line.size() > 2)
  {
    return Fail(CompileFault::BadDirective, _line[2].token.place);
  }
  const PpToken& name = _line[1];
  if (IsReservedMacroName(name.token.text))
  {
    return Fail(CompileFault::BadMacroDefinition, name.token.place);
  }
  const auto it = m_nameIds.find(name.token.text);
  if (it == m_nameIds.end() || m_names[it->second].def == nullptr)
  {
    return {};
  }
  if (m_names[it->second].def->isPredefined)
  {
    return Fail(CompileFault::BadMacroDefinition, name.token.place);
  }
  m_names[it->second].def = nullptr;
  return {};
}

std::optional<std::uint32_t> Engine::FindFile(std::string_view _target, const std::vector<std::string_view>& _directories,
                                              bool _isEmbed) const noexcept
{
  if (_target.empty() || _target.front() == '/')
  {
    return std::nullopt;
  }
  for (const std::string_view directory : _directories)
  {
    std::string joined;
    if (!directory.empty())
    {
      joined.append(directory);
      joined.push_back('/');
    }
    joined.append(_target);
    const std::optional<std::string> normalized = NormalizePath(joined);
    if (!normalized.has_value() || normalized->empty())
    {
      continue;
    }
    const auto it = m_fileByName.find(*normalized);
    if (it != m_fileByName.end() && (_isEmbed || !m_sources[it->second].isResource))
    {
      return it->second;
    }
  }
  return std::nullopt;
}

std::optional<std::uint32_t> Engine::ResolveInclude(std::string_view _target, bool _isQuoted, std::uint32_t _fromFile) const noexcept
{
  std::vector<std::string_view> directories;
  if (_isQuoted)
  {
    directories.push_back(DirectoryOf(m_sources[_fromFile].name));
  }
  for (const std::string_view directory : m_includeDirectories)
  {
    directories.push_back(directory);
  }
  directories.push_back(std::string_view());
  return FindFile(_target, directories, false);
}

std::optional<std::uint32_t> Engine::ResolveEmbed(std::string_view _target, bool _isQuoted, std::uint32_t _fromFile) const noexcept
{
  std::vector<std::string_view> directories;
  if (_isQuoted)
  {
    directories.push_back(DirectoryOf(m_sources[_fromFile].name));
  }
  for (const std::string_view directory : m_embedDirectories)
  {
    directories.push_back(directory);
  }
  return FindFile(_target, directories, true);
}

Status Engine::DirectiveInclude(const std::vector<PpToken>& _line) noexcept
{
  const PpToken& name = _line[0];
  if (_line.size() < 2)
  {
    return Fail(CompileFault::BadDirective, name.token.place);
  }
  const PpToken& operand = _line[1];
  if (operand.bad != CompileFault::None)
  {
    return Fail(operand.bad, operand.token.place);
  }
  std::string target;
  bool isQuoted = false;
  if (operand.isHeaderName || (operand.token.kind == TokenKind::String && operand.token.text.front() == '"'))
  {
    if (_line.size() > 2)
    {
      return Fail(CompileFault::BadDirective, _line[2].token.place);
    }
    target = std::string(operand.token.text.substr(1, operand.token.text.size() - 2));
    isQuoted = !operand.isHeaderName;
  }
  else
  {
    std::vector<PpToken> in(_line.begin() + 1, _line.end());
    std::vector<PpToken> out;
    const Status expanded = ExpandSequence(std::move(in), out, name.token.place);
    if (!expanded)
    {
      return expanded;
    }
    for (const PpToken& token : out)
    {
      if (token.bad != CompileFault::None)
      {
        return Fail(token.bad, token.token.place);
      }
    }
    if (out.empty())
    {
      return Fail(CompileFault::BadDirective, name.token.place);
    }
    if (out[0].token.kind == TokenKind::String && out[0].token.text.front() == '"')
    {
      if (out.size() > 1)
      {
        return Fail(CompileFault::BadDirective, name.token.place);
      }
      target = std::string(out[0].token.text.substr(1, out[0].token.text.size() - 2));
      isQuoted = true;
    }
    else if (IsPunct(out[0], Punctuator::Less))
    {
      std::size_t close = 1;
      while (close < out.size() && !IsPunct(out[close], Punctuator::Greater))
      {
        if (close > 1 && out[close].token.hasSpaceBefore)
        {
          target.push_back(' ');
        }
        target.append(out[close].token.text);
        ++close;
      }
      if (close >= out.size() || close + 1 != out.size())
      {
        return Fail(CompileFault::BadDirective, name.token.place);
      }
    }
    else
    {
      return Fail(CompileFault::BadDirective, name.token.place);
    }
  }
  const std::uint32_t current = m_frames.back().fileIndex;
  const std::optional<std::uint32_t> found = ResolveInclude(target, isQuoted, current);
  if (!found.has_value())
  {
    return Fail(CompileFault::IncludeNotFound, name.token.place);
  }
  if (m_onceFiles[*found])
  {
    return {};
  }
  if (m_frames.size() + 1 > INCLUDE_DEPTH_MAX)
  {
    return Fail(CompileFault::IncludeTooDeep, name.token.place);
  }
  return PushFrame(*found);
}

Result<EmbedOperand> Engine::ReadEmbedOperand(std::vector<PpToken>& _tokens, Place _place, CompileFault _fault) noexcept
{
  for (const PpToken& token : _tokens)
  {
    if (token.bad != CompileFault::None)
    {
      return Fail(token.bad, token.token.place);
    }
  }
  if (_tokens.empty())
  {
    return Fail(_fault, _place);
  }
  EmbedOperand operand;
  const PpToken& first = _tokens[0];
  if (first.isHeaderName || (first.token.kind == TokenKind::String && first.token.text.front() == '"'))
  {
    operand.target = std::string(first.token.text.substr(1, first.token.text.size() - 2));
    operand.isQuoted = !first.isHeaderName;
    operand.parametersFrom = 1;
    return operand;
  }
  // Not written as a header name: what the tokens expand to is one.
  std::vector<PpToken> in(_tokens);
  std::vector<PpToken> out;
  const Status expanded = ExpandSequence(std::move(in), out, _place);
  if (!expanded)
  {
    return std::unexpected(expanded.error());
  }
  for (const PpToken& token : out)
  {
    if (token.bad != CompileFault::None)
    {
      return Fail(token.bad, token.token.place);
    }
  }
  _tokens = std::move(out);
  if (_tokens.empty())
  {
    return Fail(_fault, _place);
  }
  if (_tokens[0].token.kind == TokenKind::String && _tokens[0].token.text.front() == '"')
  {
    operand.target = std::string(_tokens[0].token.text.substr(1, _tokens[0].token.text.size() - 2));
    operand.isQuoted = true;
    operand.parametersFrom = 1;
    return operand;
  }
  if (!IsPunct(_tokens[0], Punctuator::Less))
  {
    return Fail(_fault, _place);
  }
  std::size_t close = 1;
  while (close < _tokens.size() && !IsPunct(_tokens[close], Punctuator::Greater))
  {
    if (close > 1 && _tokens[close].token.hasSpaceBefore)
    {
      operand.target.push_back(' ');
    }
    operand.target.append(_tokens[close].token.text);
    ++close;
  }
  if (close >= _tokens.size())
  {
    return Fail(_fault, _place);
  }
  operand.parametersFrom = close + 1;
  return operand;
}

Result<std::uint64_t> Engine::EvaluateLimit(const std::vector<PpToken>& _tokens, Place _place, CompileFault _fault) noexcept
{
  if (_tokens.empty())
  {
    return Fail(_fault, _place);
  }
  std::vector<PpToken> in(_tokens);
  std::vector<PpToken> out;
  const bool wasConditionMode = m_conditionMode;
  m_conditionMode = true;
  const Status expanded = ExpandSequence(std::move(in), out, _place);
  m_conditionMode = wasConditionMode;
  if (!expanded)
  {
    return std::unexpected(expanded.error());
  }
  for (const PpToken& token : out)
  {
    if (token.bad != CompileFault::None)
    {
      return Fail(token.bad, token.token.place);
    }
  }
  ConditionParser parser(out, _place);
  const Result<CondValue> value = parser.EvaluateValue();
  if (!value)
  {
    return std::unexpected(value.error());
  }
  if (!value->isUnsigned && (value->bits >> 63u) != 0)
  {
    return Fail(_fault, _place); // a limit below zero
  }
  return value->bits;
}

Result<EmbedParameters> Engine::ReadEmbedParameters(const std::vector<PpToken>& _tokens, std::size_t _from, CompileFault _fault) noexcept
{
  EmbedParameters parameters;
  std::size_t index = _from;
  while (index < _tokens.size())
  {
    const PpToken& name = _tokens[index];
    if (name.token.kind != TokenKind::Identifier)
    {
      return Fail(_fault, name.token.place);
    }
    ++index;
    bool isQualified = false;
    if (index < _tokens.size() && IsPunct(_tokens[index], Punctuator::ColonColon))
    {
      if (index + 1 >= _tokens.size() || _tokens[index + 1].token.kind != TokenKind::Identifier)
      {
        return Fail(_fault, _tokens[index].token.place);
      }
      isQualified = true;
      index += 2;
    }
    bool hasArguments = false;
    std::vector<PpToken> inner;
    if (index < _tokens.size() && IsPunct(_tokens[index], Punctuator::LeftParenthesis))
    {
      hasArguments = true;
      std::size_t depth = 0;
      bool isClosed = false;
      for (++index; index < _tokens.size() && !isClosed; ++index)
      {
        if (IsPunct(_tokens[index], Punctuator::LeftParenthesis))
        {
          ++depth;
        }
        else if (IsPunct(_tokens[index], Punctuator::RightParenthesis))
        {
          if (depth == 0)
          {
            isClosed = true;
            continue;
          }
          --depth;
        }
        inner.push_back(_tokens[index]);
      }
      if (!isClosed)
      {
        return Fail(_fault, name.token.place);
      }
    }
    std::string_view spelling = name.token.text;
    if (spelling.size() > 4 && spelling.starts_with("__") && spelling.ends_with("__"))
    {
      spelling = spelling.substr(2, spelling.size() - 4);
    }
    const bool isLimit = spelling == "limit";
    const bool isPrefix = spelling == "prefix";
    const bool isSuffix = spelling == "suffix";
    const bool isIfEmpty = spelling == "if_empty";
    if (isQualified || !(isLimit || isPrefix || isSuffix || isIfEmpty))
    {
      parameters.isUnknown = true;
      continue;
    }
    bool& seen = isLimit ? parameters.hasLimit : isPrefix ? parameters.hasPrefix : isSuffix ? parameters.hasSuffix : parameters.hasIfEmpty;
    if (!hasArguments || seen)
    {
      return Fail(_fault, name.token.place);
    }
    seen = true;
    if (isLimit)
    {
      const Result<std::uint64_t> limit = EvaluateLimit(inner, name.token.place, _fault);
      if (!limit)
      {
        return std::unexpected(limit.error());
      }
      parameters.limitBytes = *limit;
    }
    else
    {
      (isPrefix ? parameters.prefix : isSuffix ? parameters.suffix : parameters.ifEmpty) = std::move(inner);
    }
  }
  return parameters;
}

Status Engine::DirectiveEmbed(const std::vector<PpToken>& _line) noexcept
{
  const PpToken& name = _line[0];
  const Place place = name.token.place;
  std::vector<PpToken> tokens(_line.begin() + 1, _line.end());
  const Result<EmbedOperand> operand = ReadEmbedOperand(tokens, place, CompileFault::BadDirective);
  if (!operand)
  {
    return std::unexpected(operand.error());
  }
  Result<EmbedParameters> parameters = ReadEmbedParameters(tokens, operand->parametersFrom, CompileFault::BadDirective);
  if (!parameters)
  {
    return std::unexpected(parameters.error());
  }
  if (parameters->isUnknown)
  {
    return Fail(CompileFault::BadDirective, place);
  }
  const std::optional<std::uint32_t> found = ResolveEmbed(operand->target, operand->isQuoted, m_frames.back().fileIndex);
  if (!found.has_value())
  {
    return Fail(CompileFault::IncludeNotFound, place);
  }
  const std::span<const std::uint8_t> bytes = m_sources[*found].bytes;
  const std::size_t byteCount = static_cast<std::size_t>(std::min<std::uint64_t>(bytes.size(), parameters->limitBytes));
  if (byteCount > EMBED_BYTES_MAX)
  {
    return Fail(CompileFault::ExpansionTooLarge, place);
  }
  Context context;
  if (byteCount == 0)
  {
    context.owned = std::move(parameters->ifEmpty);
  }
  else
  {
    context.owned = std::move(parameters->prefix);
    context.owned.reserve(context.owned.size() + parameters->suffix.size() + 2 * byteCount);
    PpToken number;
    number.token.kind = TokenKind::Number;
    number.token.place = place;
    number.endLine = place.line;
    PpToken comma = number;
    comma.token.kind = TokenKind::Punctuator;
    comma.token.punctuator = Punctuator::Comma;
    comma.token.text = ",";
    for (std::size_t i = 0; i < byteCount; ++i)
    {
      if (i > 0)
      {
        context.owned.push_back(comma);
      }
      const DecimalByte& decimal = DECIMAL_BYTES[bytes[i]];
      number.token.text = std::string_view(decimal.digits.data(), decimal.length);
      context.owned.push_back(number);
    }
    context.owned.insert(context.owned.end(), parameters->suffix.begin(), parameters->suffix.end());
  }
  if (context.owned.size() > MACRO_EXPANSION_TOKENS_MAX)
  {
    return Fail(CompileFault::ExpansionTooLarge, place);
  }
  if (!context.owned.empty())
  {
    m_stack.push_back(std::move(context));
  }
  return {};
}

Status Engine::DirectiveLine(const std::vector<PpToken>& _line) noexcept
{
  const PpToken& name = _line[0];
  if (_line.size() < 2)
  {
    return Fail(CompileFault::BadLineDirective, name.token.place);
  }
  std::vector<PpToken> in(_line.begin() + 1, _line.end());
  std::vector<PpToken> out;
  const Status expanded = ExpandSequence(std::move(in), out, name.token.place);
  if (!expanded)
  {
    return expanded;
  }
  for (const PpToken& token : out)
  {
    if (token.bad != CompileFault::None)
    {
      return Fail(token.bad, token.token.place);
    }
  }
  if (out.empty() || out.size() > 2 || out[0].token.kind != TokenKind::Number)
  {
    return Fail(CompileFault::BadLineDirective, name.token.place);
  }
  std::uint64_t value = 0;
  for (const char c : out[0].token.text)
  {
    if (c < '0' || c > '9')
    {
      return Fail(CompileFault::BadLineDirective, out[0].token.place);
    }
    value = value * 10 + static_cast<std::uint64_t>(c - '0');
    if (value > LINE_NUMBER_MAX)
    {
      return Fail(CompileFault::BadLineDirective, out[0].token.place);
    }
  }
  if (value == 0)
  {
    return Fail(CompileFault::BadLineDirective, out[0].token.place);
  }
  std::optional<std::string_view> newName;
  if (out.size() == 2)
  {
    const PpToken& text = out[1];
    if (text.token.kind != TokenKind::String || text.token.text.front() != '"' || text.isHeaderName)
    {
      return Fail(CompileFault::BadLineDirective, text.token.place);
    }
    const std::string_view inner = text.token.text.substr(1, text.token.text.size() - 2);
    std::string unescaped;
    for (std::size_t i = 0; i < inner.size(); ++i)
    {
      if (inner[i] == '\\' && i + 1 < inner.size() && (inner[i + 1] == '"' || inner[i + 1] == '\\'))
      {
        ++i;
      }
      unescaped.push_back(inner[i]);
    }
    newName = Store(std::move(unescaped));
  }
  Frame& frame = m_frames.back();
  const std::int64_t lastLine = static_cast<std::int64_t>(_line.back().endLine);
  frame.lineDelta = static_cast<std::int64_t>(value) - (lastLine + 1);
  if (newName.has_value())
  {
    frame.presumedName = *newName;
  }
  return {};
}

Status Engine::ApplyPragma(const std::vector<PpToken>& _tokens, std::size_t _from, Place _place) noexcept
{
  if (_from < _tokens.size() && IsName(_tokens[_from], "once"))
  {
    if (_tokens.size() > _from + 1)
    {
      return Fail(CompileFault::BadDirective, _tokens[_from + 1].token.place);
    }
    m_onceFiles[m_frames.back().fileIndex] = true;
    return {};
  }
  return Fail(CompileFault::UnknownPragma, _place);
}

Status Engine::DirectivePragma(const std::vector<PpToken>& _line) noexcept
{
  return ApplyPragma(_line, 1, _line[0].token.place);
}

// ---------------------------------------------------------------------------------------------------------------------
// Expansion
// ---------------------------------------------------------------------------------------------------------------------

Status Engine::ExpandSequence(std::vector<PpToken>&& _in, std::vector<PpToken>& _out, Place _where) noexcept
{
  if (m_sequenceDepth >= SEQUENCE_DEPTH_MAX)
  {
    return Fail(CompileFault::NestedTooDeeply, _where);
  }
  ++m_sequenceDepth;
  Context barrier;
  barrier.owned = std::move(_in);
  barrier.barrier = true;
  m_stack.push_back(std::move(barrier));
  for (;;)
  {
    const Result<PpToken> token = ReadToken();
    if (!token)
    {
      return std::unexpected(token.error());
    }
    if (token->sequenceEnd)
    {
      break;
    }
    const Status stepped = ExpandStep(*token, _out);
    if (!stepped)
    {
      return stepped;
    }
  }
  m_stack.pop_back();
  --m_sequenceDepth;
  return {};
}

Status Engine::PushMacroContext(std::uint32_t _nameId, const std::vector<PpToken>* _shared, std::vector<PpToken>&& _owned,
                                const PpToken& _caller) noexcept
{
  const std::size_t count = _shared != nullptr ? _shared->size() : _owned.size();
  m_budget += std::max<std::size_t>(count, 1);
  if (m_budget > MACRO_EXPANSION_TOKENS_MAX)
  {
    return Fail(CompileFault::ExpansionTooLarge, _caller.token.place);
  }
  Context context;
  context.owned = std::move(_owned);
  context.shared = _shared;
  context.nameId = _nameId;
  context.relabel = true;
  context.overrideSpace = true;
  context.firstHasSpace = _caller.token.hasSpaceBefore;
  context.place = _caller.token.place;
  m_names[_nameId].disabled = true;
  ++m_macroContexts;
  m_stack.push_back(std::move(context));
  return {};
}

Status Engine::ExpandBuiltin(const MacroDef& _def, const PpToken& _token, std::vector<PpToken>& _out) noexcept
{
  PpToken result = _token;
  result.token.punctuator = Punctuator::None;
  const Frame* frame = FindFrame(_token.token.place.file);
  if (frame == nullptr)
  {
    frame = &m_frames.back();
  }
  if (_def.builtin == Builtin::Line)
  {
    const std::int64_t line = static_cast<std::int64_t>(_token.token.place.line) + frame->lineDelta;
    result.token.kind = TokenKind::Number;
    result.token.text = Store(std::to_string(line));
  }
  else
  {
    std::string text = "\"";
    for (const char c : frame->presumedName)
    {
      if (c == '"' || c == '\\')
      {
        text.push_back('\\');
      }
      text.push_back(c);
    }
    text.push_back('"');
    result.token.kind = TokenKind::String;
    result.token.text = Store(std::move(text));
  }
  _out.push_back(result);
  return {};
}

Status Engine::ExpandDefined(const PpToken& _token, std::vector<PpToken>& _out) noexcept
{
  Result<PpToken> next = ReadToken();
  if (!next)
  {
    return std::unexpected(next.error());
  }
  const bool hasParenthesis = IsPunct(*next, Punctuator::LeftParenthesis);
  if (hasParenthesis)
  {
    next = ReadToken();
    if (!next)
    {
      return std::unexpected(next.error());
    }
  }
  if (next->sequenceEnd || next->token.kind != TokenKind::Identifier)
  {
    return Fail(CompileFault::BadCondition, _token.token.place);
  }
  const std::string_view operand = next->token.text;
  if (hasParenthesis)
  {
    const Result<PpToken> close = ReadToken();
    if (!close)
    {
      return std::unexpected(close.error());
    }
    if (!IsPunct(*close, Punctuator::RightParenthesis))
    {
      return Fail(CompileFault::BadCondition, _token.token.place);
    }
  }
  PpToken result = _token;
  result.token.kind = TokenKind::Number;
  result.token.text = IsDefinedName(operand) ? "1" : "0";
  _out.push_back(result);
  return {};
}

Result<std::vector<PpToken>> Engine::CollectParenthesized(const PpToken& _name) noexcept
{
  const Result<PpToken> open = ReadToken();
  if (!open)
  {
    return std::unexpected(open.error());
  }
  if (!IsPunct(*open, Punctuator::LeftParenthesis))
  {
    return Fail(CompileFault::BadCondition, _name.token.place);
  }
  std::vector<PpToken> inner;
  std::size_t depth = 0;
  for (;;)
  {
    const Result<PpToken> token = ReadToken();
    if (!token)
    {
      return std::unexpected(token.error());
    }
    if (token->sequenceEnd || token->token.kind == TokenKind::End)
    {
      return Fail(CompileFault::BadCondition, _name.token.place);
    }
    if (IsPunct(*token, Punctuator::LeftParenthesis))
    {
      ++depth;
    }
    else if (IsPunct(*token, Punctuator::RightParenthesis))
    {
      if (depth == 0)
      {
        return inner;
      }
      --depth;
    }
    inner.push_back(*token);
  }
}

Result<bool> Engine::HasInclude(const std::vector<PpToken>& _operand, Place _place) noexcept
{
  std::vector<PpToken> tokens = _operand;
  const bool isDirect = tokens.size() == 1 && tokens[0].token.kind == TokenKind::String && tokens[0].bad == CompileFault::None;
  if (!isDirect)
  {
    std::vector<PpToken> expanded;
    const Status status = ExpandSequence(std::move(tokens), expanded, _place);
    if (!status)
    {
      return std::unexpected(status.error());
    }
    tokens = std::move(expanded);
  }
  std::string target;
  bool isQuoted = false;
  if (tokens.size() == 1 && tokens[0].token.kind == TokenKind::String && !tokens[0].isHeaderName && tokens[0].token.text.front() == '"')
  {
    target = std::string(tokens[0].token.text.substr(1, tokens[0].token.text.size() - 2));
    isQuoted = true;
  }
  else if (tokens.size() == 1 && tokens[0].isHeaderName)
  {
    target = std::string(tokens[0].token.text.substr(1, tokens[0].token.text.size() - 2));
  }
  else if (tokens.size() >= 3 && IsPunct(tokens.front(), Punctuator::Less) && IsPunct(tokens.back(), Punctuator::Greater))
  {
    for (std::size_t i = 1; i + 1 < tokens.size(); ++i)
    {
      if (i > 1 && tokens[i].token.hasSpaceBefore)
      {
        target.push_back(' ');
      }
      target.append(tokens[i].token.text);
    }
  }
  else
  {
    return Fail(CompileFault::BadCondition, _place);
  }
  return ResolveInclude(target, isQuoted, m_frames.back().fileIndex).has_value();
}

Status Engine::ExpandHasInclude(const PpToken& _token, std::vector<PpToken>& _out) noexcept
{
  const Result<std::vector<PpToken>> operand = CollectParenthesized(_token);
  if (!operand)
  {
    return std::unexpected(operand.error());
  }
  const Result<bool> found = HasInclude(*operand, _token.token.place);
  if (!found)
  {
    return std::unexpected(found.error());
  }
  PpToken result = _token;
  result.token.kind = TokenKind::Number;
  result.token.text = *found ? "1" : "0";
  _out.push_back(result);
  return {};
}

Status Engine::ExpandHasEmbed(const PpToken& _token, std::vector<PpToken>& _out) noexcept
{
  const Result<std::vector<PpToken>> collected = CollectParenthesized(_token);
  if (!collected)
  {
    return std::unexpected(collected.error());
  }
  std::vector<PpToken> tokens = *collected;
  const Place place = _token.token.place;
  const Result<EmbedOperand> operand = ReadEmbedOperand(tokens, place, CompileFault::BadCondition);
  if (!operand)
  {
    return std::unexpected(operand.error());
  }
  const Result<EmbedParameters> parameters = ReadEmbedParameters(tokens, operand->parametersFrom, CompileFault::BadCondition);
  if (!parameters)
  {
    return std::unexpected(parameters.error());
  }
  std::string_view value = "0"; // __STDC_EMBED_NOT_FOUND__
  if (!parameters->isUnknown)
  {
    const std::optional<std::uint32_t> found = ResolveEmbed(operand->target, operand->isQuoted, m_frames.back().fileIndex);
    if (found.has_value())
    {
      const std::uint64_t size = std::min<std::uint64_t>(m_sources[*found].bytes.size(), parameters->limitBytes);
      value = size == 0 ? "2" : "1"; // __STDC_EMBED_EMPTY__, __STDC_EMBED_FOUND__
    }
  }
  PpToken result = _token;
  result.token.kind = TokenKind::Number;
  result.token.text = value;
  _out.push_back(result);
  return {};
}

Status Engine::ExpandHasCAttribute(const PpToken& _token, std::vector<PpToken>& _out) noexcept
{
  const Result<std::vector<PpToken>> operand = CollectParenthesized(_token);
  if (!operand)
  {
    return std::unexpected(operand.error());
  }
  const auto strip = [](std::string_view _name)
  {
    if (_name.size() > 4 && _name.starts_with("__") && _name.ends_with("__"))
    {
      return _name.substr(2, _name.size() - 4);
    }
    return _name;
  };
  std::string key;
  if (operand->size() == 1 && (*operand)[0].token.kind == TokenKind::Identifier)
  {
    key = std::string(strip((*operand)[0].token.text));
  }
  else if (operand->size() == 3 && (*operand)[0].token.kind == TokenKind::Identifier && IsPunct((*operand)[1], Punctuator::ColonColon) &&
           (*operand)[2].token.kind == TokenKind::Identifier)
  {
    key = std::string(strip((*operand)[0].token.text)) + "::" + std::string(strip((*operand)[2].token.text));
  }
  else
  {
    return Fail(CompileFault::BadCondition, _token.token.place);
  }
  std::string_view value = "0";
  for (const AttributeValue& attribute : ATTRIBUTES)
  {
    if (attribute.name == key)
    {
      value = attribute.value;
      break;
    }
  }
  PpToken result = _token;
  result.token.kind = TokenKind::Number;
  result.token.text = value;
  _out.push_back(result);
  return {};
}

Status Engine::ExpandPragmaOperator(const PpToken& _token) noexcept
{
  const Result<PpToken> open = ReadToken();
  if (!open)
  {
    return std::unexpected(open.error());
  }
  if (!IsPunct(*open, Punctuator::LeftParenthesis))
  {
    return Fail(CompileFault::BadDirective, _token.token.place);
  }
  const Result<PpToken> literal = ReadToken();
  if (!literal)
  {
    return std::unexpected(literal.error());
  }
  if (literal->sequenceEnd || literal->token.kind != TokenKind::String || literal->isHeaderName || literal->bad != CompileFault::None)
  {
    return Fail(CompileFault::BadDirective, _token.token.place);
  }
  const Result<PpToken> close = ReadToken();
  if (!close)
  {
    return std::unexpected(close.error());
  }
  if (!IsPunct(*close, Punctuator::RightParenthesis))
  {
    return Fail(CompileFault::BadDirective, _token.token.place);
  }
  const std::string_view text = literal->token.text;
  const std::size_t quote = text.find('"');
  const std::string_view inner = text.substr(quote + 1, text.size() - quote - 2);
  std::string destringized;
  for (std::size_t i = 0; i < inner.size(); ++i)
  {
    if (inner[i] == '\\' && i + 1 < inner.size() && (inner[i + 1] == '"' || inner[i + 1] == '\\'))
    {
      ++i;
    }
    destringized.push_back(inner[i]);
  }
  const std::string_view stored = Store(std::move(destringized));
  const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(stored.data()), stored.size());
  PreprocessingLexer lexer(bytes, _token.token.place.file, m_spellings);
  std::vector<PpToken> tokens;
  for (;;)
  {
    const Result<PpToken> lexed = lexer.Next();
    if (!lexed)
    {
      return std::unexpected(lexed.error());
    }
    if (lexed->token.kind == TokenKind::End)
    {
      break;
    }
    tokens.push_back(*lexed);
  }
  return ApplyPragma(tokens, 0, _token.token.place);
}

Result<std::vector<std::vector<PpToken>>> Engine::CollectArguments(const MacroDef& _def, const PpToken& _name) noexcept
{
  std::vector<std::vector<PpToken>> args;
  args.emplace_back();
  const std::size_t named = _def.params.size() - (_def.isVariadic ? 1 : 0);
  std::size_t depth = 0;
  std::size_t total = 0;
  for (;;)
  {
    const Result<PpToken> read = ReadToken();
    if (!read)
    {
      return std::unexpected(read.error());
    }
    const PpToken& token = *read;
    if (token.sequenceEnd || token.token.kind == TokenKind::End)
    {
      return Fail(CompileFault::BadMacroCall, _name.token.place);
    }
    if (IsPunct(token, Punctuator::LeftParenthesis))
    {
      ++depth;
    }
    else if (IsPunct(token, Punctuator::RightParenthesis))
    {
      if (depth == 0)
      {
        break;
      }
      --depth;
    }
    else if (IsPunct(token, Punctuator::Comma) && depth == 0 && !(_def.isVariadic && args.size() - 1 == named))
    {
      args.emplace_back();
      continue;
    }
    if (++total > MACRO_EXPANSION_TOKENS_MAX)
    {
      return Fail(CompileFault::ExpansionTooLarge, _name.token.place);
    }
    args.back().push_back(token);
  }
  if (!_def.isVariadic)
  {
    if (named == 0 && args.size() == 1 && args[0].empty())
    {
      args.clear();
    }
    else if (args.size() != named)
    {
      return Fail(CompileFault::BadMacroCall, _name.token.place);
    }
  }
  else
  {
    if (args.size() < named)
    {
      return Fail(CompileFault::BadMacroCall, _name.token.place);
    }
    if (args.size() == named)
    {
      args.emplace_back();
    }
  }
  return args;
}

Result<const std::vector<PpToken>*> Engine::ExpandedArgument(Invocation& _inv, std::size_t _index) noexcept
{
  if (!_inv.isExpanded[_index])
  {
    std::vector<PpToken> copy = _inv.args[_index];
    std::vector<PpToken> out;
    ++m_argDepth;
    const Status status = ExpandSequence(std::move(copy), out, _inv.place);
    --m_argDepth;
    if (!status)
    {
      return std::unexpected(status.error());
    }
    _inv.expanded[_index] = std::move(out);
    _inv.isExpanded[_index] = true;
  }
  return &_inv.expanded[_index];
}

Status Engine::ChargeSpelling(std::size_t _bytes, Place _place) noexcept
{
  if (_bytes > SPELLING_BYTES_MAX - m_spellingBytes)
  {
    return Fail(CompileFault::ExpansionTooLarge, _place);
  }
  m_spellingBytes += _bytes;
  return {};
}

Result<PpToken> Engine::Stringize(const std::vector<PpToken>& _tokens, const PpToken& _hash, Place _place) noexcept
{
  std::string text = "\"";
  bool first = true;
  for (const PpToken& token : _tokens)
  {
    if (token.isPlacemarker)
    {
      continue;
    }
    if (!first && token.token.hasSpaceBefore)
    {
      text.push_back(' ');
    }
    first = false;
    const bool isLiteral = token.token.kind == TokenKind::String || token.token.kind == TokenKind::Character;
    for (const char c : token.token.text)
    {
      if (isLiteral && (c == '"' || c == '\\'))
      {
        text.push_back('\\');
      }
      text.push_back(c);
    }
  }
  text.push_back('"');
  const Status charged = ChargeSpelling(text.size(), _place);
  if (!charged)
  {
    return std::unexpected(charged.error());
  }
  PpToken result;
  result.token.kind = TokenKind::String;
  result.token.place = _place;
  result.token.hasSpaceBefore = _hash.token.hasSpaceBefore;
  result.token.text = Store(std::move(text));
  return result;
}

Result<PpToken> Engine::Paste(const PpToken& _left, const PpToken& _right, Place _place) noexcept
{
  if (_left.isPlacemarker)
  {
    PpToken result = _right;
    result.token.hasSpaceBefore = _left.token.hasSpaceBefore;
    return result;
  }
  if (_right.isPlacemarker)
  {
    return _left;
  }
  const Status charged = ChargeSpelling(_left.token.text.size() + _right.token.text.size(), _place);
  if (!charged)
  {
    return std::unexpected(charged.error());
  }
  std::string joined(_left.token.text);
  joined.append(_right.token.text);
  const std::string_view stored = Store(std::move(joined));
  PpToken pasted;
  if (!LexOneToken(stored, _place.file, m_spellings, pasted))
  {
    return Fail(CompileFault::BadPaste, _place);
  }
  pasted.startsLine = false;
  pasted.token.hasSpaceBefore = _left.token.hasSpaceBefore;
  pasted.token.place = _left.token.place;
  return pasted;
}

Status Engine::SubstituteRange(Invocation& _inv, std::size_t _begin, std::size_t _end, std::vector<PpToken>& _out) noexcept
{
  const MacroDef& def = *_inv.def;
  bool pendingPaste = false;
  std::vector<PpToken> sequence;

  const auto emit = [&]() -> Status
  {
    if (sequence.empty())
    {
      return {};
    }
    std::size_t from = 0;
    if (pendingPaste && !_out.empty())
    {
      const Result<PpToken> merged = Paste(_out.back(), sequence[0], _inv.place);
      if (!merged)
      {
        return std::unexpected(merged.error());
      }
      _out.back() = *merged;
      from = 1;
    }
    pendingPaste = false;
    _out.insert(_out.end(), sequence.begin() + static_cast<std::ptrdiff_t>(from), sequence.end());
    if (m_budget + _out.size() > MACRO_EXPANSION_TOKENS_MAX)
    {
      return Fail(CompileFault::ExpansionTooLarge, _inv.place);
    }
    return {};
  };

  const auto placemarker = [&](const PpToken& _at)
  {
    PpToken marker;
    marker.isPlacemarker = true;
    marker.token.kind = TokenKind::Punctuator;
    marker.token.hasSpaceBefore = _at.token.hasSpaceBefore;
    marker.token.place = _inv.place;
    return marker;
  };

  for (std::size_t i = _begin; i < _end; ++i)
  {
    const PpToken& body = def.body[i];
    const std::int32_t param = def.bodyParam[i];
    sequence.clear();

    if (param < 0 && IsPunct(body, Punctuator::HashHash))
    {
      pendingPaste = true;
      continue;
    }

    if (def.isFunction && IsPunct(body, Punctuator::Hash))
    {
      const std::size_t next = i + 1;
      if (def.bodyParam[next] >= 0)
      {
        const Result<PpToken> text = Stringize(_inv.args[static_cast<std::size_t>(def.bodyParam[next])], body, _inv.place);
        if (!text)
        {
          return std::unexpected(text.error());
        }
        sequence.push_back(*text);
        i = next;
      }
      else
      {
        const std::size_t close = FindVaOptClose(def, next);
        std::vector<PpToken> inner;
        const Result<const std::vector<PpToken>*> varArgs = ExpandedArgument(_inv, def.params.size() - 1);
        if (!varArgs)
        {
          return std::unexpected(varArgs.error());
        }
        if (!(*varArgs)->empty())
        {
          const Status status = SubstituteRange(_inv, next + 2, close, inner);
          if (!status)
          {
            return status;
          }
        }
        const Result<PpToken> text = Stringize(inner, body, _inv.place);
        if (!text)
        {
          return std::unexpected(text.error());
        }
        sequence.push_back(*text);
        i = close;
      }
      const Status status = emit();
      if (!status)
      {
        return status;
      }
      continue;
    }

    if (param >= 0)
    {
      const bool beforeIsPaste = i > _begin && def.bodyParam[i - 1] < 0 && IsPunct(def.body[i - 1], Punctuator::HashHash);
      const bool afterIsPaste = i + 1 < _end && def.bodyParam[i + 1] < 0 && IsPunct(def.body[i + 1], Punctuator::HashHash);
      const auto index = static_cast<std::size_t>(param);
      if (beforeIsPaste || afterIsPaste)
      {
        sequence = _inv.args[index];
        if (sequence.empty())
        {
          sequence.push_back(placemarker(body));
        }
      }
      else
      {
        const Result<const std::vector<PpToken>*> expanded = ExpandedArgument(_inv, index);
        if (!expanded)
        {
          return std::unexpected(expanded.error());
        }
        sequence = **expanded;
      }
      if (!sequence.empty())
      {
        sequence[0].token.hasSpaceBefore = body.token.hasSpaceBefore;
      }
      const Status status = emit();
      if (!status)
      {
        return status;
      }
      continue;
    }

    if (def.isVariadic && IsName(body, "__VA_OPT__"))
    {
      const std::size_t close = FindVaOptClose(def, i);
      const Result<const std::vector<PpToken>*> varArgs = ExpandedArgument(_inv, def.params.size() - 1);
      if (!varArgs)
      {
        return std::unexpected(varArgs.error());
      }
      if (!(*varArgs)->empty())
      {
        const Status status = SubstituteRange(_inv, i + 2, close, sequence);
        if (!status)
        {
          return status;
        }
      }
      if (sequence.empty())
      {
        sequence.push_back(placemarker(body));
      }
      sequence[0].token.hasSpaceBefore = body.token.hasSpaceBefore;
      i = close;
      const Status status = emit();
      if (!status)
      {
        return status;
      }
      continue;
    }

    sequence.push_back(body);
    const Status status = emit();
    if (!status)
    {
      return status;
    }
  }
  return {};
}

Status Engine::ExpandStep(PpToken _token, std::vector<PpToken>& _out) noexcept
{
  if (_token.token.kind != TokenKind::Identifier || _token.noExpand || _token.bad != CompileFault::None)
  {
    _out.push_back(_token);
    return {};
  }
  const std::string_view name = _token.token.text;
  if (m_conditionMode)
  {
    if (name == "defined")
    {
      return ExpandDefined(_token, _out);
    }
    if (name == "__has_include")
    {
      return ExpandHasInclude(_token, _out);
    }
    if (name == "__has_c_attribute")
    {
      return ExpandHasCAttribute(_token, _out);
    }
    if (name == "__has_embed")
    {
      return ExpandHasEmbed(_token, _out);
    }
  }
  if (name == "_Pragma")
  {
    return ExpandPragmaOperator(_token);
  }
  const auto found = m_nameIds.find(name);
  if (found == m_nameIds.end() || m_names[found->second].def == nullptr)
  {
    _out.push_back(_token);
    return {};
  }
  const std::uint32_t id = found->second;
  if (m_names[id].disabled)
  {
    _token.noExpand = true;
    _out.push_back(_token);
    return {};
  }
  const MacroDef& def = *m_names[id].def;
  if (m_macroContexts == 0 && m_argDepth == 0)
  {
    m_budget = 0;
  }
  if (def.builtin != Builtin::None)
  {
    return ExpandBuiltin(def, _token, _out);
  }
  if (!def.isFunction)
  {
    if (!def.hasPaste)
    {
      return PushMacroContext(id, &def.body, {}, _token);
    }
    Invocation pasting;
    pasting.def = &def;
    pasting.place = _token.token.place;
    std::vector<PpToken> pasted;
    const Status done = SubstituteRange(pasting, 0, def.body.size(), pasted);
    if (!done)
    {
      return done;
    }
    pasted.erase(std::remove_if(pasted.begin(), pasted.end(), [](const PpToken& _t) { return _t.isPlacemarker; }), pasted.end());
    return PushMacroContext(id, nullptr, std::move(pasted), _token);
  }
  const Result<PpToken> next = ReadToken();
  if (!next)
  {
    return std::unexpected(next.error());
  }
  if (!IsPunct(*next, Punctuator::LeftParenthesis))
  {
    if (!next->sequenceEnd)
    {
      PushBack(*next);
    }
    _out.push_back(_token);
    return {};
  }
  Result<std::vector<std::vector<PpToken>>> args = CollectArguments(def, _token);
  if (!args)
  {
    return std::unexpected(args.error());
  }
  Invocation invocation;
  invocation.def = &def;
  invocation.args = std::move(*args);
  invocation.expanded.resize(invocation.args.size());
  invocation.isExpanded.assign(invocation.args.size(), false);
  invocation.place = _token.token.place;
  std::vector<PpToken> replaced;
  const Status substituted = SubstituteRange(invocation, 0, def.body.size(), replaced);
  if (!substituted)
  {
    return substituted;
  }
  replaced.erase(std::remove_if(replaced.begin(), replaced.end(), [](const PpToken& _t) { return _t.isPlacemarker; }), replaced.end());
  return PushMacroContext(id, nullptr, std::move(replaced), _token);
}

// ---------------------------------------------------------------------------------------------------------------------
// The whole translation unit
// ---------------------------------------------------------------------------------------------------------------------

Result<TokenList> Engine::Run(std::uint32_t _fileIndex) noexcept
{
  if (_fileIndex >= m_sources.size())
  {
    return Fail(CompileFault::NoSource, Place{});
  }
  if (m_sources[_fileIndex].isResource)
  {
    return Fail(CompileFault::NoSource, Place{_fileIndex, 1, 1});
  }
  for (std::size_t i = 0; i < m_sources.size(); ++i)
  {
    m_fileByName.emplace(m_sources[i].name, static_cast<std::uint32_t>(i));
  }
  m_onceFiles.assign(m_sources.size(), false);
  Predefine();
  const Status opened = PushFrame(_fileIndex);
  if (!opened)
  {
    return std::unexpected(opened.error());
  }
  std::vector<PpToken> scratch;
  for (;;)
  {
    const Result<PpToken> read = ReadToken();
    if (!read)
    {
      return std::unexpected(read.error());
    }
    if (read->token.kind == TokenKind::End)
    {
      if (m_frames.size() > 1)
      {
        m_frames.pop_back();
        continue;
      }
      break;
    }
    scratch.clear();
    const Status stepped = ExpandStep(*read, scratch);
    if (!stepped)
    {
      return std::unexpected(stepped.error());
    }
    for (const PpToken& token : scratch)
    {
      const Status output = Output(token);
      if (!output)
      {
        return std::unexpected(output.error());
      }
    }
  }
  Token end;
  end.kind = TokenKind::End;
  end.place = m_frames.front().lexer.EndPlace();
  m_out.push_back(end);
  TokenList list;
  list.tokens = std::move(m_out);
  list.spellings = std::move(m_spellings);
  return list;
}

} // namespace

std::expected<TokenList, CompileError> Preprocess(std::span<const SourceFile> _sources, std::uint32_t _fileIndex,
                                                  std::span<const std::string_view> _includeDirectories,
                                                  std::span<const std::string_view> _embedDirectories) noexcept
{
  Engine engine(_sources, _includeDirectories, _embedDirectories);
  return engine.Run(_fileIndex);
}

} // namespace Neuron::NccCore
