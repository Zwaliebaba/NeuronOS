// Tools/Assembler/Assembler.cpp
//
// Two passes over the text. The first reads every directive, counts each function's instructions and collects
// every name, so that a name may be used before the line that gives it. The second reads the instructions again
// and encodes them. Nothing is kept for an instruction between the two, so what the assembler holds is bounded by
// the text and by the component it writes.
#include "pch.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/Assembler/Lexer.h"
#include "Tools/ComponentWriter/ComponentParts.h"
#include "Tools/ComponentWriter/ConstantPool.h"
#include "Tools/ComponentWriter/InterfaceParts.h"
#include "Tools/ComponentWriter/WriteFault.h"
#include "CoreLibrary/LittleEndian.h"
#include "PCode/ComponentFile.h"
#include "PCode/Instruction.h"
#include "PCode/InterfaceEncoding.h"
#include "PCode/Opcode.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::Assembler
{

namespace
{

// A number as the text gave it: a literal, or a name that stands for one.
struct Value
{
  bool isName = false;
  std::string_view name;
  std::uint64_t bits = 0;
  bool isNegative = false;
};

struct FunctionIr
{
  std::string_view name;
  std::uint32_t slotCount = 0;
  std::uint32_t parameterCount = 0;
  std::uint32_t returnsValue = 0;
  std::uint32_t instructionCount = 0;
};

// Where a name of an interface or of an operation was given, and how often: twice, and it says nothing.
struct NameUse
{
  std::uint32_t index = 0;
  std::uint32_t count = 0;
};

// A name inside something that is numbered: a label in a function, an operation in an interface.
using ScopedName = std::pair<std::uint32_t, std::string_view>;

enum class DataKind : std::uint8_t
{
  Bytes,   // `byteCount` bytes of m_literals, from `number`
  Zero,    // `number` zero bytes
  Align,   // zero bytes up to a multiple of `number`
  Address, // the 8-byte value of `name`
  Label    // `name` is the address of what follows
};

struct DataItem
{
  DataKind kind = DataKind::Bytes;
  std::uint32_t line = 0;
  std::uint64_t number = 0;
  std::uint64_t byteCount = 0;
  std::string_view name;
};

// What a name outside a function stands for: a function's number, or the address of data.
struct Symbol
{
  bool isFunction = false;
  std::uint64_t value = 0;
};

struct RunIr
{
  std::uint32_t line = 0;
  std::uint8_t kind = 0;
  std::uint8_t handleMode = 0;
  bool isSelf = false;         // a handle of the interface it is written in
  bool isPlace = false;        // a handle of the interface at `place` in the text
  std::uint32_t place = 0;     //   from 0
  std::string_view targetName; // otherwise: a handle of the interface with this name
  std::uint32_t count = 0;
  std::uint32_t placeBytes = 0;
};

struct ValueIr
{
  std::uint8_t shape = 0;
  std::uint32_t elementBytes = 0;
  std::vector<RunIr> runs;
};

struct ProtocolIr
{
  std::uint8_t fromState = 0;
  std::uint8_t stateWhenDone = 0;
  std::uint8_t stateWhenNone = 0;
};

struct OperationIr
{
  std::string_view name;
  std::uint8_t kind = 0;
  bool isNeverAllowed = false;
  std::vector<ProtocolIr> protocol; // left empty: allowed in every state, and changing none
  std::vector<ValueIr> parameters;
  std::vector<ValueIr> results;
};

struct InterfaceIr
{
  std::uint32_t line = 0;
  std::string_view name;
  std::uint8_t linkKind = 0;
  std::uint32_t role = 0;
  std::uint32_t stateCount = 1;
  bool hasStates = false;
  std::vector<OperationIr> operations;
};

struct ExportIr
{
  std::uint32_t line = 0;
  Value function;
};

struct HeaderOverride
{
  std::uint64_t offset = 0;
  bool isWide = false; // 8 bytes, not 4
  std::uint64_t value = 0;
};

enum class Scope : std::uint8_t
{
  Top,
  Function,
  Interface
};

enum class Pass : std::uint8_t
{
  Structure, // everything but the instructions
  Code       // the instructions
};

// A walk along the tokens of one line.
class Cursor
{
public:
  explicit Cursor(std::span<const Token> _tokens) noexcept
    : m_tokens(_tokens)
  {
  }

  [[nodiscard]] bool AtEnd() const noexcept
  {
    return m_position >= m_tokens.size();
  }

  [[nodiscard]] const Token* Peek(std::size_t _ahead = 0) const noexcept
  {
    return m_position + _ahead < m_tokens.size() ? &m_tokens[m_position + _ahead] : nullptr;
  }

  // The next token if it is of this kind, and null, with nothing taken, if it is not.
  [[nodiscard]] const Token* Take(TokenKind _kind) noexcept
  {
    const Token* token = Peek();
    if (token == nullptr || token->kind != _kind)
    {
      return nullptr;
    }
    ++m_position;
    return token;
  }

  // True, and taken, if the next token is this word.
  [[nodiscard]] bool TakeWord(std::string_view _word) noexcept
  {
    const Token* token = Peek();
    if (token == nullptr || token->kind != TokenKind::Name || token->text != _word)
    {
      return false;
    }
    ++m_position;
    return true;
  }

private:
  std::span<const Token> m_tokens;
  std::size_t m_position = 0;
};

// One of a fixed few words, and the number it stands for.
struct Word
{
  std::string_view text;
  std::uint32_t number;
};

constexpr std::array<Word, 12> VALUE_KINDS{{{"u8", 1},
                                            {"u16", 2},
                                            {"u32", 3},
                                            {"u64", 4},
                                            {"i8", 5},
                                            {"i16", 6},
                                            {"i32", 7},
                                            {"i64", 8},
                                            {"bool", 9},
                                            {"f32", 10},
                                            {"f64", 11},
                                            {"handle", 12}}};
constexpr std::array<Word, 2> LINK_KINDS{{{"fused", 1}, {"splittable", 2}}};
constexpr std::array<Word, 3> ROLES{{{"import", 1}, {"export", 2}, {"named", 3}}};
constexpr std::array<Word, 2> OPERATION_KINDS{{{"read", 1}, {"write", 2}}};
constexpr std::array<Word, 2> HANDLE_MODES{{{"lend", 1}, {"give", 2}}};
constexpr std::array<Word, 3> SHAPES{{{"value", 1}, {"block", 2}, {"array", 3}}};

// The fields of the header that `.header` can set, by the names the text form gives them.
struct HeaderField
{
  std::string_view name;
  std::uint64_t offset;
  bool isWide;
};

constexpr std::array<HeaderField, 13> HEADER_FIELDS{{
  {"mark", PCode::HEADER_MARK_OFFSET, true},
  {"version", PCode::HEADER_VERSION_OFFSET, false},
  {"zero", PCode::HEADER_ZERO_OFFSET, false},
  {"memory", PCode::HEADER_MEMORY_BYTES_OFFSET, true},
  {"readonly", PCode::HEADER_READ_ONLY_BYTES_OFFSET, true},
  {"callarea", PCode::HEADER_CALL_AREA_BYTES_OFFSET, true},
  {"frames", PCode::HEADER_FRAME_SLOT_COUNT_OFFSET, true},
  {"interface", PCode::HEADER_INTERFACE_BYTES_OFFSET, true},
  {"exports", PCode::HEADER_EXPORT_COUNT_OFFSET, false},
  {"functions", PCode::HEADER_FUNCTION_COUNT_OFFSET, false},
  {"instructions", PCode::HEADER_INSTRUCTION_COUNT_OFFSET, true},
  {"constants", PCode::HEADER_CONSTANT_COUNT_OFFSET, true},
  {"image", PCode::HEADER_MEMORY_IMAGE_BYTES_OFFSET, true},
}};

// Every directive the text form has.
constexpr std::array<std::string_view, 28> DIRECTIVES{
  "version", "memory",    "frames", "callarea",  "header",   "constant", "function", "word",   "end",  "rodata",
  "data",    "u8",        "u16",    "u32",       "u64",      "f32",      "f64",      "bytes",  "zero", "align",
  "address", "interface", "states", "operation", "protocol", "param",    "result",   "export",
};

template <std::size_t Count>
[[nodiscard]] bool FindWord(const std::array<Word, Count>& _words, std::string_view _text, std::uint32_t& _outNumber) noexcept
{
  for (const Word& word : _words)
  {
    if (word.text == _text)
    {
      _outNumber = word.number;
      return true;
    }
  }
  return false;
}

// True when a number fits a field of `_bitCount` bits, read either as unsigned or as signed.
[[nodiscard]] bool FitsField(std::uint64_t _bits, bool _isNegative, std::uint32_t _bitCount) noexcept
{
  if (_bitCount >= 64)
  {
    return true;
  }
  if (_isNegative)
  {
    // At least the most negative number of that width: every bit from the sign bit up is set.
    return (_bits >> (_bitCount - 1u)) == (std::numeric_limits<std::uint64_t>::max() >> (_bitCount - 1u));
  }
  return (_bits >> _bitCount) == 0;
}

class TextAssembler
{
public:
  explicit TextAssembler(std::string_view _text) noexcept
    : m_text(_text)
  {
  }

  [[nodiscard]] std::expected<std::vector<std::uint8_t>, AssembleError> Run() noexcept;

private:
  // ── Both passes ────────────────────────────────────────────────────────────────────────────────────────────────
  [[nodiscard]] bool Fail(AssembleFault _fault) noexcept;
  [[nodiscard]] bool FailAt(AssembleFault _fault, std::uint32_t _line) noexcept;
  [[nodiscard]] bool WalkLines(Pass _pass) noexcept;
  [[nodiscard]] bool Line(Pass _pass) noexcept;
  [[nodiscard]] bool Directive(Pass _pass, const Token& _directive, Cursor& _cursor) noexcept;
  [[nodiscard]] bool ExpectEnd(const Cursor& _cursor) noexcept;
  [[nodiscard]] bool TakeUnsigned(Cursor& _cursor, std::uint64_t _max, std::uint64_t& _outNumber) noexcept;
  [[nodiscard]] bool TakeName(Cursor& _cursor, std::string_view& _outName) noexcept;
  [[nodiscard]] bool TakeValue(Cursor& _cursor, bool _allowFloat, Value& _outValue) noexcept;
  template <std::size_t Count>
  [[nodiscard]] bool TakeOneOf(Cursor& _cursor, const std::array<Word, Count>& _words, std::uint32_t& _outNumber) noexcept;

  // ── The first pass ─────────────────────────────────────────────────────────────────────────────────────────────
  [[nodiscard]] bool DefineLabel(std::string_view _name) noexcept;
  [[nodiscard]] bool DefineSymbol(std::string_view _name, bool _isFunction, std::uint64_t _value) noexcept;
  [[nodiscard]] bool ComponentDirective(const Token& _directive, Cursor& _cursor) noexcept;
  [[nodiscard]] bool BeginFunction(Cursor& _cursor) noexcept;
  [[nodiscard]] bool BeginInterface(Cursor& _cursor) noexcept;
  [[nodiscard]] bool InterfaceDirective(const Token& _directive, Cursor& _cursor) noexcept;
  [[nodiscard]] bool ReadValueIr(Cursor& _cursor, ValueIr& _outValue) noexcept;
  [[nodiscard]] bool ReadRunKind(Cursor& _cursor, RunIr& _outRun) noexcept;
  [[nodiscard]] bool DataDirective(const Token& _directive, Cursor& _cursor) noexcept;
  [[nodiscard]] bool AddLiteral(std::span<const std::uint8_t> _bytes) noexcept;

  // ── Between the passes ─────────────────────────────────────────────────────────────────────────────────────────
  [[nodiscard]] bool LayOutData() noexcept;
  [[nodiscard]] bool ResolveValue(const Value& _value, std::uint32_t _line, std::uint64_t& _outBits, bool& _outIsNegative) noexcept;
  [[nodiscard]] bool ResolveConstants() noexcept;
  [[nodiscard]] bool EncodeInterfaces() noexcept;
  [[nodiscard]] bool TargetOf(const RunIr& _run, std::uint32_t& _outInterfaceIndex) noexcept;
  [[nodiscard]] bool PartsOf(const InterfaceIr& _entry, ComponentWriter::InterfaceParts& _outParts) noexcept;

  // ── The second pass ────────────────────────────────────────────────────────────────────────────────────────────
  [[nodiscard]] bool Instruction(const Token& _name, Cursor& _cursor) noexcept;
  [[nodiscard]] bool SlotOperand(Cursor& _cursor, std::uint16_t& _outSlot) noexcept;
  [[nodiscard]] bool NumberOperand(Cursor& _cursor, std::uint32_t _bitCount, bool _allowNegative, bool _allowFloat,
                                   std::uint64_t& _outBits) noexcept;
  [[nodiscard]] bool FieldOperand(Cursor& _cursor, PCode::FieldUse _use, std::uint16_t& _outField) noexcept;
  [[nodiscard]] bool ConstantOperand(Cursor& _cursor, PCode::ConstantUse _use, bool _allowFloat, std::uint32_t& _outConstant) noexcept;
  [[nodiscard]] bool PoolIndexOf(std::uint64_t _value, std::uint32_t& _outIndex) noexcept;
  [[nodiscard]] bool EmitWord(std::uint64_t _word) noexcept;

  // ── The file ───────────────────────────────────────────────────────────────────────────────────────────────────
  [[nodiscard]] bool WriteFile(std::vector<std::uint8_t>& _outFile) noexcept;

  std::string_view m_text;
  AssembleError m_error{};
  std::uint32_t m_line = 0;
  std::vector<Token> m_tokens;

  // Where the line being read stands.
  Scope m_scope = Scope::Top;
  bool m_sawVersion = false;
  bool m_hasDataSection = false;
  std::uint32_t m_dataSection = 0; // 0 read-only, 1 the rest
  std::uint32_t m_functionIndex = 0;

  // The component's own directives.
  std::uint32_t m_version = 0;
  std::uint64_t m_memoryBytes = 0;
  std::uint64_t m_frameSlotCount = 0;
  std::uint64_t m_callAreaBytes = 0;
  bool m_hasMemory = false;
  bool m_hasFrames = false;
  bool m_hasCallArea = false;
  std::vector<HeaderOverride> m_headerOverrides;

  std::vector<FunctionIr> m_functions;
  std::map<ScopedName, std::uint32_t> m_labels; // a function's label, and the index of the instruction after it
  std::map<std::string_view, Symbol> m_symbols;

  std::array<std::vector<DataItem>, 2> m_data;
  std::vector<std::uint8_t> m_literals;
  std::uint64_t m_readOnlyBytes = 0;
  std::vector<std::uint8_t> m_image;

  std::vector<InterfaceIr> m_interfaces;
  std::map<std::string_view, NameUse> m_interfaceNames;
  std::map<ScopedName, NameUse> m_operationNames; // an interface's place in the text, and its operation's name
  std::vector<ExportIr> m_exports;
  std::vector<ComponentWriter::EncodedInterface> m_encoded; // each interface's description and its hash

  std::vector<ExportIr> m_constantLines; // `.constant`, with the line it stands on
  ComponentWriter::ConstantPool m_constants{ASSEMBLER_COMPONENT_BYTES_MAX / PCode::CONSTANT_BYTES};

  std::vector<std::uint64_t> m_code; // every function's instructions, one after another
};

bool TextAssembler::Fail(AssembleFault _fault) noexcept
{
  return FailAt(_fault, m_line);
}

bool TextAssembler::FailAt(AssembleFault _fault, std::uint32_t _line) noexcept
{
  // The first fault is the one reported.
  if (m_error.fault == AssembleFault::None)
  {
    m_error.fault = _fault;
    m_error.line = _line;
  }
  return false;
}

bool TextAssembler::ExpectEnd(const Cursor& _cursor) noexcept
{
  return _cursor.AtEnd() || Fail(AssembleFault::UnexpectedToken);
}

bool TextAssembler::TakeUnsigned(Cursor& _cursor, std::uint64_t _max, std::uint64_t& _outNumber) noexcept
{
  const Token* token = _cursor.Take(TokenKind::Integer);
  if (token == nullptr)
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  if (token->isNegative || token->bits > _max)
  {
    return Fail(AssembleFault::NumberOutOfRange);
  }
  _outNumber = token->bits;
  return true;
}

bool TextAssembler::TakeName(Cursor& _cursor, std::string_view& _outName) noexcept
{
  const Token* token = _cursor.Take(TokenKind::Name);
  if (token == nullptr)
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  _outName = token->text;
  return true;
}

// A number, or a name that stands for one. A floating-point number is its bits, and is taken only where bits are what
// is wanted: as what `const32` loads and as an entry of the constants section. The data has its own directives.
bool TextAssembler::TakeValue(Cursor& _cursor, bool _allowFloat, Value& _outValue) noexcept
{
  const Token* token = _cursor.Peek();
  if (token == nullptr)
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  Value value{};
  switch (token->kind)
  {
  case TokenKind::Name:
    if (LooksLikeSlot(token->text))
    {
      return Fail(AssembleFault::WrongOperand);
    }
    value.isName = true;
    value.name = token->text;
    break;
  case TokenKind::Float32:
  case TokenKind::Float64:
    if (!_allowFloat)
    {
      return Fail(AssembleFault::WrongOperand);
    }
    [[fallthrough]];
  case TokenKind::Integer:
    value.bits = token->bits;
    value.isNegative = token->isNegative;
    break;
  default:
    return Fail(AssembleFault::UnexpectedToken);
  }
  (void)_cursor.Take(token->kind);
  _outValue = value;
  return true;
}

template <std::size_t Count>
bool TextAssembler::TakeOneOf(Cursor& _cursor, const std::array<Word, Count>& _words, std::uint32_t& _outNumber) noexcept
{
  const Token* token = _cursor.Take(TokenKind::Name);
  if (token == nullptr)
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  return FindWord(_words, token->text, _outNumber) || Fail(AssembleFault::UnknownWord);
}

bool TextAssembler::WalkLines(Pass _pass) noexcept
{
  m_line = 0;
  m_scope = Scope::Top;
  m_sawVersion = false;
  m_hasDataSection = false;
  m_functionIndex = 0;
  std::size_t position = 0;
  while (position < m_text.size())
  {
    std::size_t end = m_text.find('\n', position);
    if (end == std::string_view::npos)
    {
      end = m_text.size();
    }
    ++m_line;
    const AssembleFault lexFault = LexLine(m_text.substr(position, end - position), m_tokens);
    if (lexFault != AssembleFault::None)
    {
      return Fail(lexFault);
    }
    if (!m_tokens.empty() && !Line(_pass))
    {
      return false;
    }
    position = end + 1;
  }
  if (m_scope != Scope::Top)
  {
    return Fail(AssembleFault::MissingEnd);
  }
  if (!m_sawVersion)
  {
    return FailAt(AssembleFault::VersionNotFirst, 0);
  }
  return true;
}

bool TextAssembler::Line(Pass _pass) noexcept
{
  Cursor cursor(m_tokens);
  const Token* first = cursor.Peek();
  const bool isVersion = first->kind == TokenKind::Directive && first->text == "version";
  if (!m_sawVersion && !isVersion)
  {
    return Fail(AssembleFault::VersionNotFirst);
  }

  // A label, and then perhaps what it labels on the same line.
  const Token* second = cursor.Peek(1);
  if (first->kind == TokenKind::Name && second != nullptr && second->kind == TokenKind::Colon)
  {
    const std::string_view name = first->text;
    (void)cursor.Take(TokenKind::Name);
    (void)cursor.Take(TokenKind::Colon);
    if (_pass == Pass::Structure && !DefineLabel(name))
    {
      return false;
    }
    if (cursor.AtEnd())
    {
      return true;
    }
    first = cursor.Peek();
  }

  if (first->kind == TokenKind::Directive)
  {
    const Token directive = *first;
    (void)cursor.Take(TokenKind::Directive);
    return Directive(_pass, directive, cursor);
  }
  if (first->kind == TokenKind::Name)
  {
    if (m_scope != Scope::Function)
    {
      return Fail(AssembleFault::Misplaced);
    }
    const Token name = *first;
    (void)cursor.Take(TokenKind::Name);
    if (_pass == Pass::Structure)
    {
      // Only counted now. A name that is no instruction is found when it is encoded.
      ++m_functions[m_functionIndex].instructionCount;
      return true;
    }
    return Instruction(name, cursor);
  }
  return Fail(AssembleFault::UnexpectedToken);
}

bool TextAssembler::DefineLabel(std::string_view _name) noexcept
{
  if (LooksLikeSlot(_name))
  {
    return Fail(AssembleFault::ReservedName);
  }
  if (m_scope == Scope::Function)
  {
    return m_labels.emplace(ScopedName(m_functionIndex, _name), m_functions[m_functionIndex].instructionCount).second ||
           Fail(AssembleFault::DuplicateName);
  }
  if (m_scope != Scope::Top || !m_hasDataSection)
  {
    return Fail(AssembleFault::Misplaced);
  }
  if (!DefineSymbol(_name, false, 0))
  {
    return false;
  }
  DataItem item{};
  item.kind = DataKind::Label;
  item.line = m_line;
  item.name = _name;
  m_data[m_dataSection].push_back(item);
  return true;
}

bool TextAssembler::DefineSymbol(std::string_view _name, bool _isFunction, std::uint64_t _value) noexcept
{
  if (LooksLikeSlot(_name))
  {
    return Fail(AssembleFault::ReservedName);
  }
  Symbol symbol{};
  symbol.isFunction = _isFunction;
  symbol.value = _value;
  return m_symbols.emplace(_name, symbol).second || Fail(AssembleFault::DuplicateName);
}

bool TextAssembler::Directive(Pass _pass, const Token& _directive, Cursor& _cursor) noexcept
{
  const std::string_view name = _directive.text;
  // A directive there is none of is that wherever it stands; from here on, one in the wrong place is misplaced.
  if (std::ranges::find(DIRECTIVES, name) == DIRECTIVES.end())
  {
    return Fail(AssembleFault::UnknownDirective);
  }

  // The directives that say where the lines after them stand. Both passes follow these.
  if (name == "version")
  {
    if (m_sawVersion)
    {
      return Fail(AssembleFault::DuplicateDirective);
    }
    m_sawVersion = true;
    std::uint64_t version = 0;
    if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint32_t>::max(), version))
    {
      return false;
    }
    m_version = static_cast<std::uint32_t>(version);
    return ExpectEnd(_cursor);
  }
  if (name == "function" || name == "interface")
  {
    if (m_scope != Scope::Top)
    {
      return Fail(AssembleFault::MissingEnd);
    }
    if (name == "function")
    {
      m_scope = Scope::Function;
      return _pass == Pass::Code || BeginFunction(_cursor);
    }
    m_scope = Scope::Interface;
    return _pass == Pass::Code || BeginInterface(_cursor);
  }
  if (name == "end")
  {
    if (m_scope == Scope::Top)
    {
      return Fail(AssembleFault::Misplaced);
    }
    if (m_scope == Scope::Function)
    {
      ++m_functionIndex;
    }
    m_scope = Scope::Top;
    return ExpectEnd(_cursor);
  }

  if (m_scope == Scope::Function)
  {
    if (name != "word")
    {
      return Fail(AssembleFault::Misplaced);
    }
    if (_pass == Pass::Structure)
    {
      ++m_functions[m_functionIndex].instructionCount;
      return true;
    }
    const Token* word = _cursor.Take(TokenKind::Integer);
    if (word == nullptr)
    {
      return Fail(AssembleFault::UnexpectedToken);
    }
    return ExpectEnd(_cursor) && EmitWord(word->bits);
  }
  if (_pass == Pass::Code)
  {
    return true;
  }
  if (m_scope == Scope::Interface)
  {
    return InterfaceDirective(_directive, _cursor);
  }
  return ComponentDirective(_directive, _cursor);
}

bool TextAssembler::ComponentDirective(const Token& _directive, Cursor& _cursor) noexcept
{
  const std::string_view name = _directive.text;
  const std::uint64_t anyNumber = std::numeric_limits<std::uint64_t>::max();
  if (name == "memory" || name == "frames" || name == "callarea")
  {
    bool& hasIt = name == "memory" ? m_hasMemory : name == "frames" ? m_hasFrames : m_hasCallArea;
    std::uint64_t& number = name == "memory" ? m_memoryBytes : name == "frames" ? m_frameSlotCount : m_callAreaBytes;
    if (hasIt)
    {
      return Fail(AssembleFault::DuplicateDirective);
    }
    hasIt = true;
    return TakeUnsigned(_cursor, anyNumber, number) && ExpectEnd(_cursor);
  }
  if (name == "header")
  {
    std::string_view field;
    if (!TakeName(_cursor, field))
    {
      return false;
    }
    const auto found = std::ranges::find_if(HEADER_FIELDS, [field](const HeaderField& _candidate) { return _candidate.name == field; });
    if (found == HEADER_FIELDS.end())
    {
      return Fail(AssembleFault::UnknownWord);
    }
    HeaderOverride override{};
    override.offset = found->offset;
    override.isWide = found->isWide;
    if (!TakeUnsigned(_cursor, found->isWide ? anyNumber : std::numeric_limits<std::uint32_t>::max(), override.value))
    {
      return false;
    }
    m_headerOverrides.push_back(override);
    return ExpectEnd(_cursor);
  }
  if (name == "constant")
  {
    ExportIr line{};
    line.line = m_line;
    if (!TakeValue(_cursor, true, line.function))
    {
      return false;
    }
    m_constantLines.push_back(line);
    return ExpectEnd(_cursor);
  }
  if (name == "rodata" || name == "data")
  {
    m_hasDataSection = true;
    m_dataSection = name == "rodata" ? 0u : 1u;
    return ExpectEnd(_cursor);
  }
  return DataDirective(_directive, _cursor);
}

bool TextAssembler::BeginFunction(Cursor& _cursor) noexcept
{
  FunctionIr function{};
  if (!TakeName(_cursor, function.name))
  {
    return false;
  }
  function.returnsValue = _cursor.TakeWord("returns") ? 1u : 0u;
  std::uint64_t parameterCount = 0;
  std::uint64_t slotCount = 0;
  if (!_cursor.TakeWord("params"))
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint16_t>::max(), parameterCount))
  {
    return false;
  }
  if (!_cursor.TakeWord("slots"))
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint32_t>::max(), slotCount) || !ExpectEnd(_cursor))
  {
    return false;
  }
  function.parameterCount = static_cast<std::uint32_t>(parameterCount);
  function.slotCount = static_cast<std::uint32_t>(slotCount);
  m_functions.push_back(function);
  // Functions are numbered from 1 in the order they are written.
  return DefineSymbol(function.name, true, m_functions.size());
}

bool TextAssembler::BeginInterface(Cursor& _cursor) noexcept
{
  InterfaceIr entry{};
  entry.line = m_line;
  std::uint32_t linkKind = 0;
  if (!TakeName(_cursor, entry.name) || !TakeOneOf(_cursor, LINK_KINDS, linkKind) || !TakeOneOf(_cursor, ROLES, entry.role) ||
      !ExpectEnd(_cursor))
  {
    return false;
  }
  if (entry.name.size() > 255)
  {
    return Fail(AssembleFault::NumberOutOfRange);
  }
  entry.linkKind = static_cast<std::uint8_t>(linkKind);
  NameUse& use = m_interfaceNames[entry.name];
  use.index = static_cast<std::uint32_t>(m_interfaces.size());
  ++use.count;
  m_interfaces.push_back(std::move(entry));
  return true;
}

bool TextAssembler::InterfaceDirective(const Token& _directive, Cursor& _cursor) noexcept
{
  const std::string_view name = _directive.text;
  InterfaceIr& entry = m_interfaces.back();
  if (name == "states")
  {
    if (entry.hasStates)
    {
      return Fail(AssembleFault::DuplicateDirective);
    }
    // A protocol is written against the number of states, so that number comes before any operation.
    if (!entry.operations.empty())
    {
      return Fail(AssembleFault::Misplaced);
    }
    entry.hasStates = true;
    std::uint64_t stateCount = 0;
    if (!TakeUnsigned(_cursor, 255, stateCount))
    {
      return false;
    }
    entry.stateCount = static_cast<std::uint32_t>(stateCount);
    return ExpectEnd(_cursor);
  }
  if (name == "operation")
  {
    OperationIr operation{};
    std::uint32_t kind = 0;
    if (!TakeName(_cursor, operation.name) || !TakeOneOf(_cursor, OPERATION_KINDS, kind) || !ExpectEnd(_cursor))
    {
      return false;
    }
    if (operation.name.size() > 255 || entry.operations.size() >= 65535)
    {
      return Fail(AssembleFault::NumberOutOfRange);
    }
    operation.kind = static_cast<std::uint8_t>(kind);
    NameUse& use = m_operationNames[ScopedName(static_cast<std::uint32_t>(m_interfaces.size() - 1), operation.name)];
    use.index = static_cast<std::uint32_t>(entry.operations.size());
    ++use.count;
    entry.operations.push_back(std::move(operation));
    return true;
  }

  // Everything else that may stand here belongs to an operation.
  if (entry.operations.empty())
  {
    return Fail(AssembleFault::Misplaced);
  }
  OperationIr& operation = entry.operations.back();
  if (name == "protocol")
  {
    if (_cursor.TakeWord("never"))
    {
      if (operation.isNeverAllowed || !operation.protocol.empty())
      {
        return Fail(AssembleFault::DuplicateDirective);
      }
      operation.isNeverAllowed = true;
      return ExpectEnd(_cursor);
    }
    if (operation.isNeverAllowed)
    {
      return Fail(AssembleFault::DuplicateDirective);
    }
    ProtocolIr step{};
    std::uint64_t fromState = 0;
    if (!TakeUnsigned(_cursor, 255, fromState))
    {
      return false;
    }
    if (fromState >= entry.stateCount)
    {
      return Fail(AssembleFault::NumberOutOfRange);
    }
    step.fromState = static_cast<std::uint8_t>(fromState);
    for (std::uint8_t* state : {&step.stateWhenDone, &step.stateWhenNone})
    {
      std::uint64_t number = PCode::STATE_CLOSED;
      if (!_cursor.TakeWord("closed") && !TakeUnsigned(_cursor, 255, number))
      {
        return false;
      }
      *state = static_cast<std::uint8_t>(number);
    }
    if (std::ranges::any_of(operation.protocol, [&step](const ProtocolIr& _other) { return _other.fromState == step.fromState; }))
    {
      return Fail(AssembleFault::DuplicateDirective);
    }
    operation.protocol.push_back(step);
    return ExpectEnd(_cursor);
  }
  if (name == "param" || name == "result")
  {
    std::vector<ValueIr>& values = name == "param" ? operation.parameters : operation.results;
    if (values.size() >= 255)
    {
      return Fail(AssembleFault::NumberOutOfRange);
    }
    ValueIr value{};
    if (!ReadValueIr(_cursor, value))
    {
      return false;
    }
    values.push_back(std::move(value));
    return ExpectEnd(_cursor);
  }
  if (name == "export")
  {
    // Only an exported interface has functions that carry out its operations.
    if (entry.role != static_cast<std::uint32_t>(PCode::InterfaceRole::Exported))
    {
      return Fail(AssembleFault::Misplaced);
    }
    ExportIr exported{};
    exported.line = m_line;
    if (!TakeValue(_cursor, false, exported.function))
    {
      return false;
    }
    m_exports.push_back(exported);
    return ExpectEnd(_cursor);
  }
  return Fail(AssembleFault::Misplaced);
}

// A kind, and for a handle how it is passed and of which interface: `u32`, or `handle lend Journal`.
bool TextAssembler::ReadRunKind(Cursor& _cursor, RunIr& _outRun) noexcept
{
  std::uint32_t kind = 0;
  if (!TakeOneOf(_cursor, VALUE_KINDS, kind))
  {
    return false;
  }
  _outRun.line = m_line;
  _outRun.kind = static_cast<std::uint8_t>(kind);
  if (static_cast<PCode::ValueKind>(kind) != PCode::ValueKind::Handle)
  {
    return true;
  }
  std::uint32_t mode = 0;
  if (!TakeOneOf(_cursor, HANDLE_MODES, mode))
  {
    return false;
  }
  _outRun.handleMode = static_cast<std::uint8_t>(mode);
  // The interface: `self`, a name, or a place in this text counted from 0, for when two have one name.
  if (const Token* place = _cursor.Take(TokenKind::Integer); place != nullptr)
  {
    if (place->isNegative || place->bits > std::numeric_limits<std::uint32_t>::max())
    {
      return Fail(AssembleFault::NumberOutOfRange);
    }
    _outRun.isPlace = true;
    _outRun.place = static_cast<std::uint32_t>(place->bits);
    return true;
  }
  if (!TakeName(_cursor, _outRun.targetName))
  {
    return false;
  }
  _outRun.isSelf = _outRun.targetName == "self";
  return true;
}

bool TextAssembler::ReadValueIr(Cursor& _cursor, ValueIr& _outValue) noexcept
{
  std::uint32_t shape = 0;
  if (!TakeOneOf(_cursor, SHAPES, shape))
  {
    return false;
  }
  _outValue.shape = static_cast<std::uint8_t>(shape);
  if (static_cast<PCode::ValueShape>(shape) == PCode::ValueShape::One)
  {
    RunIr run{};
    if (!ReadRunKind(_cursor, run))
    {
      return false;
    }
    run.count = 1;
    _outValue.runs.push_back(run);
    return true;
  }

  // block size { kind*count @place, … }
  std::uint64_t elementBytes = 0;
  if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint32_t>::max(), elementBytes))
  {
    return false;
  }
  _outValue.elementBytes = static_cast<std::uint32_t>(elementBytes);
  if (_cursor.Take(TokenKind::OpenBrace) == nullptr)
  {
    return Fail(AssembleFault::UnexpectedToken);
  }
  while (_cursor.Take(TokenKind::CloseBrace) == nullptr)
  {
    if (!_outValue.runs.empty() && _cursor.Take(TokenKind::Comma) == nullptr)
    {
      return Fail(AssembleFault::UnexpectedToken);
    }
    if (_outValue.runs.size() >= 65535)
    {
      return Fail(AssembleFault::NumberOutOfRange);
    }
    RunIr run{};
    std::uint64_t count = 0;
    std::uint64_t placeBytes = 0;
    if (!ReadRunKind(_cursor, run))
    {
      return false;
    }
    if (_cursor.Take(TokenKind::Star) == nullptr)
    {
      return Fail(AssembleFault::UnexpectedToken);
    }
    if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint32_t>::max(), count))
    {
      return false;
    }
    if (_cursor.Take(TokenKind::At) == nullptr)
    {
      return Fail(AssembleFault::UnexpectedToken);
    }
    if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint32_t>::max(), placeBytes))
    {
      return false;
    }
    run.count = static_cast<std::uint32_t>(count);
    run.placeBytes = static_cast<std::uint32_t>(placeBytes);
    _outValue.runs.push_back(run);
  }
  return true;
}

bool TextAssembler::AddLiteral(std::span<const std::uint8_t> _bytes) noexcept
{
  DataItem item{};
  item.kind = DataKind::Bytes;
  item.line = m_line;
  item.number = m_literals.size();
  item.byteCount = _bytes.size();
  m_literals.insert(m_literals.end(), _bytes.begin(), _bytes.end());
  m_data[m_dataSection].push_back(item);
  return true;
}

bool TextAssembler::DataDirective(const Token& _directive, Cursor& _cursor) noexcept
{
  const std::string_view name = _directive.text;
  std::uint32_t widthBytes = 0;
  const bool isInteger = name == "u8" || name == "u16" || name == "u32" || name == "u64";
  const bool isFloat = name == "f32" || name == "f64";
  const bool isData = isInteger || isFloat || name == "bytes" || name == "zero" || name == "align" || name == "address";
  if (!isData || !m_hasDataSection)
  {
    return Fail(AssembleFault::Misplaced);
  }

  if (isInteger || isFloat)
  {
    widthBytes = name == "u8" ? 1u : name == "u16" ? 2u : (name == "u32" || name == "f32") ? 4u : 8u;
    // One or more numbers, with commas between them.
    do
    {
      const Token* token = _cursor.Peek();
      if (token == nullptr || (token->kind != TokenKind::Integer && token->kind != TokenKind::Float32 && token->kind != TokenKind::Float64))
      {
        return Fail(AssembleFault::UnexpectedToken);
      }
      std::uint64_t bits = token->bits;
      if (isFloat)
      {
        std::uint32_t narrowBits = 0;
        const bool isRead = widthBytes == 4 ? ParseFloat32(token->text, narrowBits) : ParseFloat64(token->text, bits);
        if (!isRead)
        {
          return Fail(AssembleFault::BadNumber);
        }
        bits = widthBytes == 4 ? narrowBits : bits;
      }
      else if (token->kind != TokenKind::Integer)
      {
        return Fail(AssembleFault::WrongOperand);
      }
      else if (!FitsField(bits, token->isNegative, widthBytes * 8u))
      {
        return Fail(AssembleFault::NumberOutOfRange);
      }
      (void)_cursor.Take(token->kind);
      std::array<std::uint8_t, 8> encoded{};
      CoreLibrary::StoreLe64(encoded.data(), bits);
      if (!AddLiteral(std::span<const std::uint8_t>(encoded).first(widthBytes)))
      {
        return false;
      }
    } while (_cursor.Take(TokenKind::Comma) != nullptr);
    return ExpectEnd(_cursor);
  }
  if (name == "bytes")
  {
    const Token* text = _cursor.Take(TokenKind::Text);
    if (text == nullptr)
    {
      return Fail(AssembleFault::UnexpectedToken);
    }
    std::vector<std::uint8_t> bytes;
    if (!UnescapeText(text->text, bytes))
    {
      return Fail(AssembleFault::BadString);
    }
    return AddLiteral(bytes) && ExpectEnd(_cursor);
  }

  DataItem item{};
  item.line = m_line;
  if (name == "address")
  {
    // A name, or the number it would stand for: eight bytes either way.
    if (const Token* number = _cursor.Take(TokenKind::Integer); number != nullptr)
    {
      if (number->isNegative)
      {
        return Fail(AssembleFault::NumberOutOfRange);
      }
      std::array<std::uint8_t, 8> encoded{};
      CoreLibrary::StoreLe64(encoded.data(), number->bits);
      return AddLiteral(encoded) && ExpectEnd(_cursor);
    }
    item.kind = DataKind::Address;
    if (!TakeName(_cursor, item.name))
    {
      return false;
    }
  }
  else
  {
    item.kind = name == "zero" ? DataKind::Zero : DataKind::Align;
    if (!TakeUnsigned(_cursor, std::numeric_limits<std::uint64_t>::max(), item.number))
    {
      return false;
    }
    if (item.kind == DataKind::Align && item.number == 0)
    {
      return Fail(AssembleFault::NumberOutOfRange);
    }
  }
  m_data[m_dataSection].push_back(item);
  return ExpectEnd(_cursor);
}

// Gives every data label its address and writes the memory image: the read-only data first, from the memory's first
// address, and the rest after it.
bool TextAssembler::LayOutData() noexcept
{
  // First the places, so that an `.address` may name a label that comes after it.
  std::uint64_t offset = 0;
  for (std::uint32_t section = 0; section < 2; ++section)
  {
    for (const DataItem& item : m_data[section])
    {
      std::uint64_t byteCount = 0;
      switch (item.kind)
      {
      case DataKind::Bytes:
        byteCount = item.byteCount;
        break;
      case DataKind::Zero:
        byteCount = item.number;
        break;
      case DataKind::Align:
        // The base address is a multiple of 65,536, but not of every number, so it is the address that is aligned.
        byteCount = (item.number - (PCode::MEMORY_BASE_ADDRESS + offset) % item.number) % item.number;
        break;
      case DataKind::Address:
        byteCount = 8;
        break;
      case DataKind::Label:
        m_symbols[item.name].value = PCode::MEMORY_BASE_ADDRESS + offset;
        break;
      }
      if (byteCount > ASSEMBLER_COMPONENT_BYTES_MAX || offset + byteCount > ASSEMBLER_COMPONENT_BYTES_MAX)
      {
        return FailAt(AssembleFault::TooLarge, item.line);
      }
      offset += byteCount;
    }
    if (section == 0)
    {
      m_readOnlyBytes = offset;
    }
  }

  // Then the bytes. `offset` is under the ceiling, so the image is.
  m_image.reserve(static_cast<std::size_t>(offset));
  for (const std::vector<DataItem>& section : m_data)
  {
    for (const DataItem& item : section)
    {
      switch (item.kind)
      {
      case DataKind::Bytes:
      {
        const std::span<const std::uint8_t> bytes =
          std::span<const std::uint8_t>(m_literals)
            .subspan(static_cast<std::size_t>(item.number), static_cast<std::size_t>(item.byteCount));
        m_image.insert(m_image.end(), bytes.begin(), bytes.end());
        break;
      }
      case DataKind::Zero:
        m_image.insert(m_image.end(), static_cast<std::size_t>(item.number), 0);
        break;
      case DataKind::Align:
        while ((PCode::MEMORY_BASE_ADDRESS + m_image.size()) % item.number != 0)
        {
          m_image.push_back(0);
        }
        break;
      case DataKind::Address:
      {
        const auto found = m_symbols.find(item.name);
        if (found == m_symbols.end())
        {
          return FailAt(AssembleFault::UnknownName, item.line);
        }
        std::array<std::uint8_t, 8> encoded{};
        CoreLibrary::StoreLe64(encoded.data(), found->second.value);
        m_image.insert(m_image.end(), encoded.begin(), encoded.end());
        break;
      }
      case DataKind::Label:
        break;
      }
    }
  }
  return true;
}

bool TextAssembler::ResolveValue(const Value& _value, std::uint32_t _line, std::uint64_t& _outBits, bool& _outIsNegative) noexcept
{
  if (!_value.isName)
  {
    _outBits = _value.bits;
    _outIsNegative = _value.isNegative;
    return true;
  }
  const auto found = m_symbols.find(_value.name);
  if (found == m_symbols.end())
  {
    return FailAt(AssembleFault::UnknownName, _line);
  }
  _outBits = found->second.value;
  _outIsNegative = false;
  return true;
}

// The entries `.constant` asks for, as they are and ahead of the ones `=` makes.
bool TextAssembler::ResolveConstants() noexcept
{
  for (const ExportIr& line : m_constantLines)
  {
    std::uint64_t bits = 0;
    bool isNegative = false;
    if (!ResolveValue(line.function, line.line, bits, isNegative))
    {
      return false;
    }
    if (!m_constants.Add(bits))
    {
      return FailAt(AssembleFault::TooLarge, line.line);
    }
  }
  return true;
}

bool TextAssembler::PoolIndexOf(std::uint64_t _value, std::uint32_t& _outIndex) noexcept
{
  // Equal numbers share one entry.
  return m_constants.IndexOf(_value, _outIndex) || Fail(AssembleFault::TooLarge);
}

// Which interface of the text a handle is of, when it is not the one it is written in.
bool TextAssembler::TargetOf(const RunIr& _run, std::uint32_t& _outInterfaceIndex) noexcept
{
  if (_run.isPlace)
  {
    if (_run.place >= m_interfaces.size())
    {
      return FailAt(AssembleFault::UnknownName, _run.line);
    }
    _outInterfaceIndex = _run.place;
    return true;
  }
  const auto found = m_interfaceNames.find(_run.targetName);
  if (found == m_interfaceNames.end())
  {
    return FailAt(AssembleFault::UnknownName, _run.line);
  }
  if (found->second.count > 1)
  {
    return FailAt(AssembleFault::AmbiguousName, _run.line);
  }
  _outInterfaceIndex = found->second.index;
  return true;
}

// An interface as the writer takes it: every handle of another interface as that interface's place in the text, and
// every operation's protocol as one step for each state.
bool TextAssembler::PartsOf(const InterfaceIr& _entry, ComponentWriter::InterfaceParts& _outParts) noexcept
{
  _outParts.name = _entry.name;
  _outParts.linkKind = _entry.linkKind;
  _outParts.stateCount = _entry.stateCount;
  _outParts.operations.reserve(_entry.operations.size());
  std::vector<std::uint32_t> named; // the other interfaces this one names, each once
  for (const OperationIr& operation : _entry.operations)
  {
    ComponentWriter::OperationParts& parts = _outParts.operations.emplace_back();
    parts.name = operation.name;
    parts.kind = operation.kind;
    parts.protocol.reserve(_entry.stateCount);
    for (std::uint32_t state = 0; state < _entry.stateCount; ++state)
    {
      // Left out, the protocol allows the operation in every state and changes none. A line for a state says what
      // that state does, and there is at most one for each.
      ComponentWriter::ProtocolStepParts step{};
      if (operation.protocol.empty() && !operation.isNeverAllowed)
      {
        step = {.isAllowed = true, .stateWhenDone = static_cast<std::uint8_t>(state), .stateWhenNone = static_cast<std::uint8_t>(state)};
      }
      for (const ProtocolIr& line : operation.protocol)
      {
        if (line.fromState == state)
        {
          step = {.isAllowed = true, .stateWhenDone = line.stateWhenDone, .stateWhenNone = line.stateWhenNone};
        }
      }
      parts.protocol.push_back(step);
    }
    for (const bool isResult : {false, true})
    {
      const std::vector<ValueIr>& values = isResult ? operation.results : operation.parameters;
      std::vector<ComponentWriter::ValueParts>& valueParts = isResult ? parts.results : parts.parameters;
      valueParts.reserve(values.size());
      for (const ValueIr& value : values)
      {
        ComponentWriter::ValueParts& valuePart = valueParts.emplace_back();
        valuePart.shape = value.shape;
        valuePart.elementBytes = value.elementBytes;
        valuePart.runs.reserve(value.runs.size());
        for (const RunIr& run : value.runs)
        {
          ComponentWriter::RunParts runPart{.kind = run.kind,
                                            .handleMode = run.handleMode,
                                            .handleTarget = ComponentWriter::HANDLE_OF_ITSELF,
                                            .count = run.count,
                                            .placeBytes = run.placeBytes};
          if (static_cast<PCode::ValueKind>(run.kind) == PCode::ValueKind::Handle && !run.isSelf)
          {
            if (!TargetOf(run, runPart.handleTarget))
            {
              return false;
            }
            // Its own name, or its own place, is another way to write `self`.
            if (&m_interfaces[runPart.handleTarget] == &_entry)
            {
              runPart.handleTarget = ComponentWriter::HANDLE_OF_ITSELF;
            }
            // An interface names at most 255 others: the description counts them in one byte.
            else if (std::ranges::find(named, runPart.handleTarget) == named.end())
            {
              if (named.size() >= 255)
              {
                return FailAt(AssembleFault::NumberOutOfRange, run.line);
              }
              named.push_back(runPart.handleTarget);
            }
          }
          valuePart.runs.push_back(runPart);
        }
      }
    }
  }
  return true;
}

// Has every interface's description written, and the hash that names it worked out.
bool TextAssembler::EncodeInterfaces() noexcept
{
  // A short line for an operation becomes three bytes for every state of its interface. What that comes to is held
  // against the ceiling before any of it is built: the descriptions are part of the component.
  constexpr std::uint64_t PROTOCOL_STEP_BYTES = 3;
  std::uint64_t protocolBytes = 0;
  for (const InterfaceIr& entry : m_interfaces)
  {
    protocolBytes += std::uint64_t{entry.operations.size()} * entry.stateCount * PROTOCOL_STEP_BYTES;
    if (protocolBytes > ASSEMBLER_COMPONENT_BYTES_MAX)
    {
      return FailAt(AssembleFault::TooLarge, entry.line);
    }
  }
  std::vector<ComponentWriter::InterfaceParts> parts(m_interfaces.size());
  for (std::size_t index = 0; index < m_interfaces.size(); ++index)
  {
    if (!PartsOf(m_interfaces[index], parts[index]))
    {
      return false;
    }
  }
  auto encoded = ComponentWriter::EncodeInterfaces(parts, ASSEMBLER_COMPONENT_BYTES_MAX);
  if (!encoded.has_value())
  {
    const std::uint32_t line = m_interfaces[encoded.error().interfaceIndex].line;
    switch (encoded.error().fault)
    {
    case ComponentWriter::WriteFault::InterfaceNamesItself:
      return FailAt(AssembleFault::InterfaceNamesItself, line);
    case ComponentWriter::WriteFault::TooLarge:
      return FailAt(AssembleFault::TooLarge, line);
    case ComponentWriter::WriteFault::None:
    case ComponentWriter::WriteFault::CountOutOfRange:
    case ComponentWriter::WriteFault::NoSuchInterface:
      // Every count and every name was checked where its line was read, so the writer finds none of these.
      return FailAt(AssembleFault::NumberOutOfRange, line);
    }
  }
  m_encoded = std::move(*encoded);
  return true;
}

bool TextAssembler::EmitWord(std::uint64_t _word) noexcept
{
  if ((m_code.size() + 1) * PCode::INSTRUCTION_BYTES > ASSEMBLER_COMPONENT_BYTES_MAX)
  {
    return Fail(AssembleFault::TooLarge);
  }
  m_code.push_back(_word);
  return true;
}

bool TextAssembler::SlotOperand(Cursor& _cursor, std::uint16_t& _outSlot) noexcept
{
  const Token* token = _cursor.Peek();
  if (token == nullptr)
  {
    return Fail(AssembleFault::WrongOperandCount);
  }
  if (token->kind != TokenKind::Name || !LooksLikeSlot(token->text))
  {
    return Fail(AssembleFault::WrongOperand);
  }
  std::uint32_t slot = 0;
  if (!SlotNumberOf(token->text, slot))
  {
    return Fail(AssembleFault::NumberOutOfRange);
  }
  (void)_cursor.Take(TokenKind::Name);
  _outSlot = static_cast<std::uint16_t>(slot);
  return true;
}

// A number for a field of `_bitCount` bits: a literal, a function's name or a data label.
bool TextAssembler::NumberOperand(Cursor& _cursor, std::uint32_t _bitCount, bool _allowNegative, bool _allowFloat,
                                  std::uint64_t& _outBits) noexcept
{
  const Token* token = _cursor.Peek();
  if (token == nullptr)
  {
    return Fail(AssembleFault::WrongOperandCount);
  }
  if (token->kind == TokenKind::Name && LooksLikeSlot(token->text))
  {
    return Fail(AssembleFault::WrongOperand);
  }
  if (token->kind != TokenKind::Name && token->kind != TokenKind::Integer && token->kind != TokenKind::Float32 &&
      token->kind != TokenKind::Float64)
  {
    return Fail(AssembleFault::WrongOperand);
  }
  Value value{};
  std::uint64_t bits = 0;
  bool isNegative = false;
  if (!TakeValue(_cursor, _allowFloat, value) || !ResolveValue(value, m_line, bits, isNegative))
  {
    return false;
  }
  if ((isNegative && !_allowNegative) || !FitsField(bits, isNegative, _bitCount))
  {
    return Fail(AssembleFault::NumberOutOfRange);
  }
  _outBits = _bitCount >= 64 ? bits : bits & ((std::uint64_t{1} << _bitCount) - 1u);
  return true;
}

bool TextAssembler::FieldOperand(Cursor& _cursor, PCode::FieldUse _use, std::uint16_t& _outField) noexcept
{
  std::uint64_t number = 0;
  switch (_use)
  {
  case PCode::FieldUse::Unused:
    _outField = 0;
    return true;
  case PCode::FieldUse::Slot:
    return SlotOperand(_cursor, _outField);
  case PCode::FieldUse::Number:
  case PCode::FieldUse::Function:
    // A function is named, or numbered: a number lets a test call one that is not there.
    if (!NumberOperand(_cursor, 16, false, false, number))
    {
      return false;
    }
    _outField = static_cast<std::uint16_t>(number);
    return true;
  }
  return Fail(AssembleFault::UnexpectedToken);
}

bool TextAssembler::ConstantOperand(Cursor& _cursor, PCode::ConstantUse _use, bool _allowFloat, std::uint32_t& _outConstant) noexcept
{
  const Token* token = _cursor.Peek();
  if (token == nullptr)
  {
    return Fail(AssembleFault::WrongOperandCount);
  }
  std::uint64_t number = 0;
  switch (_use)
  {
  case PCode::ConstantUse::None:
    return Fail(AssembleFault::UnexpectedToken);

  case PCode::ConstantUse::Number:
    break;

  case PCode::ConstantUse::Jump:
    if (token->kind == TokenKind::Name && !LooksLikeSlot(token->text))
    {
      // The index of the instruction after that label, in this function.
      const auto found = m_labels.find(ScopedName(m_functionIndex, token->text));
      if (found == m_labels.end())
      {
        return Fail(AssembleFault::UnknownName);
      }
      (void)_cursor.Take(TokenKind::Name);
      _outConstant = found->second;
      return true;
    }
    if (token->kind != TokenKind::Integer)
    {
      return Fail(AssembleFault::WrongOperand);
    }
    break;

  case PCode::ConstantUse::Entry:
    if (_cursor.Take(TokenKind::Equals) != nullptr)
    {
      Value value{};
      bool isNegative = false;
      return TakeValue(_cursor, true, value) && ResolveValue(value, m_line, number, isNegative) && PoolIndexOf(number, _outConstant);
    }
    if (token->kind != TokenKind::Integer)
    {
      return Fail(AssembleFault::WrongOperand);
    }
    break;

  case PCode::ConstantUse::Operation:
    if (token->kind == TokenKind::Qualified)
    {
      // An interface's place, times 65,536, and one of its operations. A name that two have says nothing.
      const auto interfaceFound = m_interfaceNames.find(token->text);
      if (interfaceFound == m_interfaceNames.end())
      {
        return Fail(AssembleFault::UnknownName);
      }
      if (interfaceFound->second.count > 1)
      {
        return Fail(AssembleFault::AmbiguousName);
      }
      const std::uint32_t interfaceIndex = interfaceFound->second.index;
      const auto operationFound = m_operationNames.find(ScopedName(interfaceIndex, token->second));
      if (operationFound == m_operationNames.end())
      {
        return Fail(AssembleFault::UnknownName);
      }
      if (operationFound->second.count > 1)
      {
        return Fail(AssembleFault::AmbiguousName);
      }
      if (interfaceIndex > 65535)
      {
        return Fail(AssembleFault::NumberOutOfRange);
      }
      const std::uint32_t operationIndex = operationFound->second.index;
      (void)_cursor.Take(TokenKind::Qualified);
      _outConstant = interfaceIndex * 65536u + operationIndex;
      return true;
    }
    if (token->kind != TokenKind::Integer)
    {
      return Fail(AssembleFault::WrongOperand);
    }
    break;
  }
  // A number as it is: any that fits 32 bits, signed or not.
  if (!NumberOperand(_cursor, 32, true, _allowFloat, number))
  {
    return false;
  }
  _outConstant = static_cast<std::uint32_t>(number);
  return true;
}

bool TextAssembler::Instruction(const Token& _name, Cursor& _cursor) noexcept
{
  PCode::Opcode opcode = PCode::Opcode::Mov;
  if (!PCode::FindOpcode(_name.text, opcode))
  {
    return Fail(AssembleFault::UnknownInstruction);
  }
  const PCode::InstructionInfo& info = *PCode::FindInstruction(static_cast<std::uint16_t>(opcode));

  // The fields the row has, in its order, with commas between them.
  bool isFirst = true;
  const auto separator = [this, &_cursor, &isFirst]() noexcept
  {
    if (isFirst)
    {
      isFirst = false;
      return true;
    }
    if (_cursor.AtEnd())
    {
      return Fail(AssembleFault::WrongOperandCount);
    }
    return _cursor.Take(TokenKind::Comma) != nullptr || Fail(AssembleFault::UnexpectedToken);
  };
  std::array<std::uint16_t, 3> fields{0, 0, 0};
  const std::array<PCode::FieldUse, 3> uses{info.a, info.form == PCode::InstructionForm::Fields ? info.b : PCode::FieldUse::Unused,
                                            info.form == PCode::InstructionForm::Fields ? info.c : PCode::FieldUse::Unused};
  for (std::size_t index = 0; index < fields.size(); ++index)
  {
    if (uses[index] == PCode::FieldUse::Unused)
    {
      continue;
    }
    if (!separator() || !FieldOperand(_cursor, uses[index], fields[index]))
    {
      return false;
    }
  }
  std::uint32_t constant = 0;
  // A floating-point number is bits to load, so only the instruction that loads 32 bits as they are takes one as
  // its `k`. The 64 bits of a binary64 number are an entry of the constants section, written with `=`.
  const bool loadsBits = opcode == PCode::Opcode::Const32;
  if (info.form == PCode::InstructionForm::Constant && (!separator() || !ConstantOperand(_cursor, info.k, loadsBits, constant)))
  {
    return false;
  }
  if (!_cursor.AtEnd())
  {
    // A comma and more, or anything at all after an instruction that takes nothing, is a field too many.
    return Fail(isFirst || _cursor.Peek()->kind == TokenKind::Comma ? AssembleFault::WrongOperandCount : AssembleFault::UnexpectedToken);
  }
  return EmitWord(info.form == PCode::InstructionForm::Fields ? PCode::MakeFieldsWord(opcode, fields[0], fields[1], fields[2])
                                                              : PCode::MakeConstantWord(opcode, fields[0], constant));
}

bool TextAssembler::WriteFile(std::vector<std::uint8_t>& _outFile) noexcept
{
  std::vector<ComponentWriter::InterfaceEntry> interfaces;
  interfaces.reserve(m_interfaces.size());
  for (std::size_t index = 0; index < m_interfaces.size(); ++index)
  {
    interfaces.push_back({.role = m_interfaces[index].role, .description = m_encoded[index].description});
  }

  std::vector<std::uint32_t> exports;
  exports.reserve(m_exports.size());
  for (const ExportIr& exported : m_exports)
  {
    std::uint64_t functionNumber = 0;
    bool isNegative = false;
    if (!ResolveValue(exported.function, exported.line, functionNumber, isNegative))
    {
      return false;
    }
    if (isNegative || functionNumber > std::numeric_limits<std::uint32_t>::max())
    {
      return FailAt(AssembleFault::NumberOutOfRange, exported.line);
    }
    exports.push_back(static_cast<std::uint32_t>(functionNumber));
  }

  // Every function's instructions follow those of the one before it.
  std::vector<ComponentWriter::FunctionParts> functions;
  functions.reserve(m_functions.size());
  const std::span<const std::uint64_t> code(m_code);
  std::size_t firstInstruction = 0;
  for (const FunctionIr& function : m_functions)
  {
    if (function.instructionCount > code.size() - firstInstruction)
    {
      return FailAt(AssembleFault::TooLarge, 0); // the two passes counted alike, so this is not reached
    }
    functions.push_back({.slotCount = function.slotCount,
                         .parameterCount = function.parameterCount,
                         .returnsValue = function.returnsValue,
                         .code = code.subspan(firstInstruction, function.instructionCount)});
    firstInstruction += function.instructionCount;
  }

  auto file = ComponentWriter::WriteComponent({.version = m_version,
                                               .memoryBytes = m_memoryBytes,
                                               .readOnlyBytes = m_readOnlyBytes,
                                               .callAreaBytes = m_callAreaBytes,
                                               .frameSlotCount = m_frameSlotCount,
                                               .interfaces = interfaces,
                                               .exports = exports,
                                               .functions = functions,
                                               .constants = m_constants.Entries(),
                                               .memoryImage = m_image},
                                              ASSEMBLER_COMPONENT_BYTES_MAX);
  if (!file.has_value())
  {
    return FailAt(AssembleFault::TooLarge, 0);
  }

  // What `.header` asks for goes in last, in place of what was worked out. Every field is in the header, and the
  // file is never shorter than that.
  for (const HeaderOverride& override : m_headerOverrides)
  {
    std::uint8_t* const field = file->data() + static_cast<std::size_t>(override.offset);
    if (override.isWide)
    {
      CoreLibrary::StoreLe64(field, override.value);
    }
    else
    {
      CoreLibrary::StoreLe32(field, static_cast<std::uint32_t>(override.value));
    }
  }
  _outFile = std::move(*file);
  return true;
}

std::expected<std::vector<std::uint8_t>, AssembleError> TextAssembler::Run() noexcept
{
  std::vector<std::uint8_t> file;
  const bool isAssembled = (m_text.size() <= ASSEMBLER_TEXT_BYTES_MAX || FailAt(AssembleFault::TooLarge, 0)) &&
                           WalkLines(Pass::Structure) && LayOutData() && ResolveConstants() && EncodeInterfaces() &&
                           WalkLines(Pass::Code) && WriteFile(file);
  if (!isAssembled)
  {
    return std::unexpected(m_error);
  }
  return file;
}

} // namespace

std::expected<std::vector<std::uint8_t>, AssembleError> Assemble(std::string_view _text) noexcept
{
  TextAssembler assembler(_text);
  return assembler.Run();
}

} // namespace Neuron::Assembler
