// Tests/NccCoreTests/ParseText.h
//
// Runs text through the preprocessor and the parser, and writes what came out as short text a test can compare.
#pragma once

#include "CppUnitTest.h"

#include "Tools/NccCore/Parser.h"

#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCoreTests
{

using namespace Neuron::NccCore;

/// Fails the test, and says what the two texts were, when they differ.
inline void ExpectText(const std::string& _expected, const std::string& _actual)
{
  if (_expected != _actual)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Logger::WriteMessage(("expected: " + _expected + "\n  actual: " + _actual).c_str());
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"the texts differ");
  }
}

/// One parsed text. The program's names point into `bytes` and `tokens`, so all three stay together.
struct Parsed
{
  std::string text;
  std::vector<std::uint8_t> bytes;
  TokenList tokens;
  Program program;
  std::optional<CompileError> error; // the first
  std::vector<CompileError> errors;  // every one, in the order they were found
  bool isStopped = false;
  std::vector<CompileWarning> warnings;
};

[[nodiscard]] inline std::unique_ptr<Parsed> ParseText(std::string_view _text)
{
  auto parsed = std::make_unique<Parsed>();
  parsed->text = std::string(_text);
  parsed->bytes.assign(parsed->text.begin(), parsed->text.end());
  const SourceFile file{"test.c", std::span<const std::uint8_t>(parsed->bytes), true};
  const std::span<const SourceFile> files(&file, 1);
  auto tokens = Preprocess(files, 0, {});
  if (!tokens)
  {
    parsed->error = tokens.error();
    return parsed;
  }
  parsed->tokens = std::move(*tokens);
  ErrorList errors;
  WarningList warnings;
  Parse(parsed->tokens, 0, parsed->program, errors, warnings);
  parsed->warnings = warnings.Take();
  parsed->isStopped = errors.IsStopped();
  parsed->errors = errors.Take();
  if (!parsed->errors.empty())
  {
    parsed->error = parsed->errors.front();
  }
  return parsed;
}

/// The fault `_parsed` ended in, or None.
[[nodiscard]] inline CompileFault FaultOf(const Parsed& _parsed)
{
  return _parsed.error ? _parsed.error->fault : CompileFault::None;
}

/// Where the fault `_parsed` ended in was found, or no place.
[[nodiscard]] inline Place PlaceOf(const Parsed& _parsed)
{
  return _parsed.error ? _parsed.error->place : Place{};
}

[[nodiscard]] inline CompileFault FaultOf(std::string_view _text)
{
  const auto parsed = ParseText(_text);
  return parsed->error ? parsed->error->fault : CompileFault::None;
}

[[nodiscard]] inline std::uint32_t LineOf(std::string_view _text)
{
  const auto parsed = ParseText(_text);
  return parsed->error ? parsed->error->place.line : 0;
}

/// Fails the test unless `_text` is refused with `_fault` at line `_line`.
inline void ExpectFault(CompileFault _fault, std::uint32_t _line, std::string_view _text)
{
  const auto parsed = ParseText(_text);
  if (!parsed->error || parsed->error->fault != _fault || parsed->error->place.line != _line)
  {
    const std::string got = parsed->error ? "fault " + std::to_string(static_cast<std::uint32_t>(parsed->error->fault)) + " at line " +
                                              std::to_string(parsed->error->place.line)
                                          : std::string("no fault");
    Microsoft::VisualStudio::CppUnitTestFramework::Logger::WriteMessage(("expected fault " +
                                                                         std::to_string(static_cast<std::uint32_t>(_fault)) + " at line " +
                                                                         std::to_string(_line) + ", got " + got + "\n" + std::string(_text))
                                                                          .c_str());
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"the fault differs");
  }
}

/// Fails the test unless `_text` parses.
inline void ExpectParses(std::string_view _text)
{
  const auto parsed = ParseText(_text);
  if (parsed->error)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Logger::WriteMessage(
      ("fault " + std::to_string(static_cast<std::uint32_t>(parsed->error->fault)) + " at line " +
       std::to_string(parsed->error->place.line) + "\n" + std::string(_text))
        .c_str());
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"the text does not parse");
  }
}

[[nodiscard]] inline const Decl* Find(const Parsed& _parsed, std::string_view _name)
{
  for (const Decl& decl : _parsed.program.declarations)
  {
    if (decl.name == _name)
    {
      return &decl;
    }
  }
  return nullptr;
}

[[nodiscard]] inline std::string TypeText(const TypeTable& _types, TypeId _type)
{
  const Type& type = _types.Get(_type);
  std::string qualifiers;
  if ((type.qualifiers & QUALIFIER_CONST) != 0)
  {
    qualifiers += " const";
  }
  if ((type.qualifiers & QUALIFIER_VOLATILE) != 0)
  {
    qualifiers += " volatile";
  }
  if ((type.qualifiers & QUALIFIER_RESTRICT) != 0)
  {
    qualifiers += " restrict";
  }
  static constexpr const char* NAMES[] = {
    "void", "bool",          "char",      "signed char",        "unsigned char", "short",  "unsigned short", "int",      "unsigned int",
    "long", "unsigned long", "long long", "unsigned long long", "float",         "double", "long double",    "nullptr_t"};
  switch (type.kind)
  {
  case TypeKind::Pointer:
    return TypeText(_types, type.target) + "*" + qualifiers;
  case TypeKind::Array:
  {
    // A variable length array's count is not known here: it is `*`, as a prototype writes one.
    const std::string count = type.count == ARRAY_COUNT_VARIABLE ? "*" : std::to_string(type.count);
    const std::string dimension = "[" + (type.count == ARRAY_COUNT_UNKNOWN ? std::string() : count) + "]";
    std::string element = TypeText(_types, type.target);
    if (_types.KindOf(type.target) == TypeKind::Array)
    {
      element.insert(element.find('['), dimension);
      return element;
    }
    return element + dimension;
  }
  case TypeKind::Function:
  {
    std::string text = TypeText(_types, type.target) + "(";
    const Signature& signature = _types.SignatureOf(_types.Unqualified(_type));
    for (std::size_t index = 0; index < signature.parameters.size(); ++index)
    {
      text += (index == 0 ? "" : ",") + TypeText(_types, signature.parameters[index]);
    }
    return text + ")";
  }
  case TypeKind::Struct:
    return "struct " + std::string(_types.RecordOf(_type).tag) + qualifiers;
  case TypeKind::Union:
    return "union " + std::string(_types.RecordOf(_type).tag) + qualifiers;
  case TypeKind::Enum:
    return "enum " + std::string(_types.EnumOf(_type).tag) + qualifiers;
  case TypeKind::BitInt:
    return "_BitInt(" + std::to_string(type.count) + ")" + qualifiers;
  case TypeKind::UnsignedBitInt:
    return "unsigned _BitInt(" + std::to_string(type.count) + ")" + qualifiers;
  default:
    return std::string(NAMES[static_cast<std::size_t>(type.kind)]) + qualifiers;
  }
}

[[nodiscard]] inline std::string OperatorText(Operator _op)
{
  static constexpr const char* NAMES[] = {"None",      "Add",        "Subtract",  "Multiply", "Divide",      "Remainder",
                                          "ShiftLeft", "ShiftRight", "BitAnd",    "BitOr",    "BitXor",      "Equal",
                                          "NotEqual",  "Less",       "LessEqual", "Greater",  "GreaterEqual"};
  return NAMES[static_cast<std::size_t>(_op)];
}

/// An expression as text: `Load(Object:x)`, `Convert<long>(Integer:1)`, `Binary.Add(a,b)`.
[[nodiscard]] inline std::string Shape(const Program& _program, ExprId _id)
{
  if (_id == NO_NODE)
  {
    return "-";
  }
  const Expr& expr = _program.expressions[_id];
  const auto child = [&](ExprId _child) { return Shape(_program, _child); };
  switch (expr.kind)
  {
  case ExprKind::Integer:
    return "Integer:" + std::to_string(static_cast<std::int64_t>(expr.value));
  case ExprKind::Floating:
    return std::format("Floating:{:#x}", expr.value);
  case ExprKind::Object:
    return "Object:" + std::string(_program.declarations[expr.decl].name);
  case ExprKind::FunctionAddress:
    return "FunctionAddress:" + std::string(_program.declarations[expr.decl].name);
  case ExprKind::String:
    return "String#" + std::to_string(expr.value);
  case ExprKind::Dereference:
    return "Dereference(" + child(expr.first) + ")";
  case ExprKind::Member:
    return "Member+" + std::to_string(expr.value) + "(" + child(expr.first) + ")";
  case ExprKind::CompoundLiteral:
    return "CompoundLiteral";
  case ExprKind::Load:
    return "Load(" + child(expr.first) + ")";
  case ExprKind::ArrayToPointer:
    return "ArrayToPointer(" + child(expr.first) + ")";
  case ExprKind::AddressOf:
    return "AddressOf(" + child(expr.first) + ")";
  case ExprKind::Convert:
    return "Convert<" + TypeText(_program.types, expr.type) + ">(" + child(expr.first) + ")";
  case ExprKind::Negate:
    return "Negate(" + child(expr.first) + ")";
  case ExprKind::BitNot:
    return "BitNot(" + child(expr.first) + ")";
  case ExprKind::LogicalNot:
    return "LogicalNot(" + child(expr.first) + ")";
  case ExprKind::Binary:
    return "Binary." + OperatorText(expr.op) + "(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::PointerAdd:
    return "PointerAdd(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::PointerDifference:
    return "PointerDifference(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::LogicalAnd:
    return "LogicalAnd(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::LogicalOr:
    return "LogicalOr(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::Conditional:
    return "Conditional(" + child(expr.first) + "," + child(expr.second) + "," + child(expr.third) + ")";
  case ExprKind::Comma:
    return "Comma(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::Assign:
    return "Assign(" + child(expr.first) + "," + child(expr.second) + ")";
  case ExprKind::CompoundAssign:
    return "CompoundAssign." + OperatorText(expr.op) + "<" + TypeText(_program.types, expr.operationType) + ">(" + child(expr.first) + "," +
           child(expr.second) + ")";
  case ExprKind::PreIncrement:
    return "PreIncrement(" + child(expr.first) + ")";
  case ExprKind::PreDecrement:
    return "PreDecrement(" + child(expr.first) + ")";
  case ExprKind::PostIncrement:
    return "PostIncrement(" + child(expr.first) + ")";
  case ExprKind::PostDecrement:
    return "PostDecrement(" + child(expr.first) + ")";
  case ExprKind::Call:
  {
    std::string text = "Call(" + child(expr.first);
    for (std::uint32_t index = 0; index < expr.argumentCount; ++index)
    {
      text += ";" + child(_program.arguments[expr.argumentFirst + index]);
    }
    return text + ")";
  }
  case ExprKind::ImportHandle:
    return "ImportHandle<" + TypeText(_program.types, expr.operationType) + ">";
  case ExprKind::VaArg:
    return "VaArg<" + TypeText(_program.types, expr.type) + ">(" + child(expr.first) + ")";
  case ExprKind::VariableSize:
    return "VariableSize<" + TypeText(_program.types, expr.operationType) + ">";
  }
  return "?";
}

[[nodiscard]] inline std::string StmtShape(const Program& _program, StmtId _id)
{
  if (_id == NO_NODE)
  {
    return "-";
  }
  const Stmt& stmt = _program.statements[_id];
  const auto child = [&](StmtId _child) { return StmtShape(_program, _child); };
  const auto expr = [&](ExprId _expr) { return Shape(_program, _expr); };
  switch (stmt.kind)
  {
  case StmtKind::Null:
    return "Null";
  case StmtKind::Expression:
    return "Expression(" + expr(stmt.expr) + ")";
  case StmtKind::Compound:
  {
    std::string text = "Compound[";
    for (std::uint32_t index = 0; index < stmt.childCount; ++index)
    {
      text += (index == 0 ? "" : " ") + child(_program.children[stmt.childFirst + index]);
    }
    return text + "]";
  }
  case StmtKind::If:
    return "If(" + expr(stmt.expr) + ";" + child(stmt.body) + ";" + child(stmt.otherwise) + ")";
  case StmtKind::While:
    return "While(" + expr(stmt.expr) + ";" + child(stmt.body) + ")";
  case StmtKind::DoWhile:
    return "DoWhile(" + child(stmt.body) + ";" + expr(stmt.expr) + ")";
  case StmtKind::For:
    return "For(" + child(stmt.init) + ";" + expr(stmt.expr) + ";" + expr(stmt.step) + ";" + child(stmt.body) + ")";
  case StmtKind::Switch:
  {
    std::string text = "Switch(" + expr(stmt.expr) + ";" + child(stmt.body) + ";cases";
    for (std::uint32_t index = 0; index < stmt.childCount; ++index)
    {
      const Stmt& label = _program.statements[_program.children[stmt.childFirst + index]];
      text += label.kind == StmtKind::Default ? " default" : " " + std::to_string(static_cast<std::int64_t>(label.value));
    }
    return text + ")";
  }
  case StmtKind::Case:
    return "Case:" + std::to_string(static_cast<std::int64_t>(stmt.value)) + "(" + child(stmt.body) + ")";
  case StmtKind::Default:
    return "Default(" + child(stmt.body) + ")";
  case StmtKind::Break:
    return "Break";
  case StmtKind::Continue:
    return "Continue";
  case StmtKind::Return:
    return "Return(" + expr(stmt.expr) + ")";
  case StmtKind::Goto:
    return "Goto:" + std::to_string(stmt.label);
  case StmtKind::Label:
    return "Label:" + std::to_string(stmt.label) + "(" + child(stmt.body) + ")";
  case StmtKind::Declaration:
  {
    const Decl& decl = _program.declarations[stmt.decl];
    return "Declaration:" + std::string(decl.name) + (decl.initializer == NO_NODE ? "" : "=init");
  }
  }
  return "?";
}

/// The body of the function `_name`, as text.
[[nodiscard]] inline std::string BodyShape(const Parsed& _parsed, std::string_view _name)
{
  const Decl* decl = Find(_parsed, _name);
  if (decl == nullptr || decl->body == NO_NODE)
  {
    return "(no body)";
  }
  return StmtShape(_parsed.program, decl->body);
}

/// Text for `void f_(void) { <body> }` after `_prelude`: what the body is.
[[nodiscard]] inline std::string BodyOf(std::string_view _prelude, std::string_view _body)
{
  const auto parsed = ParseText(std::string(_prelude) + "\nvoid f_(void) { " + std::string(_body) + " }\n");
  if (parsed->error)
  {
    return "fault " + std::to_string(static_cast<std::uint32_t>(parsed->error->fault)) + " at line " +
           std::to_string(parsed->error->place.line);
  }
  return BodyShape(*parsed, "f_");
}

/// The expression `_expr` as the first statement of a function, after `_prelude`, as text.
[[nodiscard]] inline std::string ShapeOf(std::string_view _prelude, std::string_view _expr)
{
  std::string body = BodyOf(_prelude, std::string(_expr) + ";");
  constexpr std::string_view HEAD = "Compound[Expression(";
  if (!body.starts_with(HEAD) || !body.ends_with(")]"))
  {
    return body;
  }
  return body.substr(HEAD.size(), body.size() - HEAD.size() - 2);
}

/// The type of the first expression statement in the function `_name`.
[[nodiscard]] inline std::string TypeOfFirst(std::string_view _prelude, std::string_view _expr)
{
  const auto parsed = ParseText(std::string(_prelude) + "\nvoid f_(void) { " + std::string(_expr) + "; }\n");
  if (parsed->error)
  {
    return "fault";
  }
  const Decl* decl = Find(*parsed, "f_");
  const Stmt& body = parsed->program.statements[decl->body];
  const Stmt& first = parsed->program.statements[parsed->program.children[body.childFirst]];
  return TypeText(parsed->program.types, parsed->program.expressions[first.expr].type);
}

} // namespace Neuron::NccCoreTests
