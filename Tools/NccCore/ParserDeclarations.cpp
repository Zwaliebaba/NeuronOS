// Tools/NccCore/ParserDeclarations.cpp
//
// Declarations (C23 6.7): specifiers, structs, enums, declarators, and the rules for declaring a name again (6.2.2, 6.7).
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>
#include <array>
#include <limits>

namespace Neuron::NccCore
{

namespace
{

constexpr std::array BUILT_IN_NAMES =
  std::to_array<std::string_view>({"memcpy", "memmove", "memset", "memcmp", "__nc_end", "__nc_stop", "__nc_heap_begin", "__nc_heap_end",
                                   "__nc_va_start", "__nc_sqrt", "__nc_sqrtf"});

/// Whether `_value` is one of the values the integer type `_type` holds.
bool FitsType(const TypeTable& _types, std::int64_t _value, TypeId _type) noexcept
{
  if (_types.KindOf(_type) == TypeKind::Bool)
  {
    return _value == 0 || _value == 1;
  }
  const std::uint64_t bits = _types.SizeOf(_type) * 8;
  if (bits >= 64)
  {
    return _types.IsSigned(_type) || _value >= 0;
  }
  if (_types.IsSigned(_type))
  {
    const auto limit = static_cast<std::int64_t>(std::uint64_t{1} << (bits - 1));
    return _value >= -limit && _value < limit;
  }
  return _value >= 0 && _value < static_cast<std::int64_t>(std::uint64_t{1} << bits);
}

bool FitsInt(std::int64_t _value) noexcept
{
  return _value >= std::numeric_limits<std::int32_t>::min() && _value <= std::numeric_limits<std::int32_t>::max();
}

} // namespace

Result<void> ParserState::ParseExternalDeclaration()
{
  if (IsPunct(Punctuator::Semicolon))
  {
    return FaultHere(CompileFault::UnexpectedToken);
  }
  return ParseDeclaration(nullptr, Attributes{});
}

Result<TypeId> ParserState::BaseType(const Specifiers& _specifiers)
{
  return T().Qualified(_specifiers.type, _specifiers.qualifiers);
}

// ---- static_assert ---------------------------------------------------------------------------------------------------

Result<void> ParserState::ParseStaticAssert()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ConstantValue> constant = ParseConstantExpression();
  if (!constant)
  {
    return Failure(constant.error());
  }
  if (IsPunct(Punctuator::Comma))
  {
    Take();
    if (Peek().kind != TokenKind::String)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    while (Peek().kind == TokenKind::String)
    {
      Take();
    }
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  if (constant->value == 0)
  {
    return Fault(CompileFault::StaticAssertFailed, place);
  }
  return {};
}

// ---- specifiers ------------------------------------------------------------------------------------------------------

Result<Specifiers> ParserState::ParseSpecifiers(SpecifierContext _context)
{
  // On the stack once for each level of struct nesting, so it holds the loop and the recursion and nothing else: what
  // a word means is TakeSpecifierWord's, and the type the words make ResolveSpecifiers' (ADR-012, the nesting ceiling).
  Specifiers specifiers;
  specifiers.place = Peek().place;
  SpecifierWords words;
  words.typePlace = specifiers.place;
  while (true)
  {
    if (IsWord("struct") || IsWord("union") || IsWord("enum"))
    {
      if (const Result<void> tag = ParseTagSpecifier(specifiers, words); !tag)
      {
        return Failure(tag.error());
      }
      continue;
    }
    const Result<bool> taken = TakeSpecifierWord(_context, specifiers, words);
    if (!taken)
    {
      return Failure(taken.error());
    }
    if (!*taken)
    {
      break;
    }
  }
  if (const Result<void> resolved = ResolveSpecifiers(_context, specifiers, words); !resolved)
  {
    return Failure(resolved.error());
  }
  return specifiers;
}

Result<void> ParserState::ParseTagSpecifier(Specifiers& _specifiers, SpecifierWords& _words)
{
  const Place place = Peek().place;
  if (_words.hasOther || _words.hasTypeWord)
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, place);
  }
  _words.typePlace = place;
  const Result<TypeId> type = IsWord("enum") ? ParseEnumSpecifier(_specifiers) : ParseStructSpecifier(_specifiers);
  if (!type)
  {
    return Failure(type.error());
  }
  _words.otherType = *type;
  _words.hasOther = true;
  return {};
}

Result<bool> ParserState::TakeSpecifierWord(SpecifierContext _context, Specifiers& _specifiers, SpecifierWords& _words)
{
  if (IsAttributeStart())
  {
    Result<Attributes> attributes = ParseAttributeSequence();
    if (!attributes)
    {
      return Failure(attributes.error());
    }
    MergeAttributes(_specifiers.attributes, std::move(*attributes));
    return true;
  }
  const Token& token = Peek();
  if (token.kind != TokenKind::Identifier)
  {
    return false;
  }
  const std::string_view text = token.text;
  const Place place = token.place;
  const Failure bad = Fault(CompileFault::BadDeclarationSpecifiers, place);

  auto setStorage = [&](StorageClass _storage) -> Result<void>
  {
    if ((_context != SpecifierContext::Declaration && !(_context == SpecifierContext::Parameter && _storage == StorageClass::Register)) ||
        _specifiers.storage != StorageClass::None)
    {
      return bad;
    }
    _specifiers.storage = _storage;
    _specifiers.storagePlace = place;
    Take();
    return {};
  };

  if (text == "auto")
  {
    // A storage class beside a type, and the request to infer one without (C23 6.7.1): ResolveSpecifiers decides.
    if (_words.sawAuto || _context != SpecifierContext::Declaration)
    {
      return bad;
    }
    _words.sawAuto = true;
    _words.autoPlace = place;
    Take();
    return true;
  }
  if (text == "typedef" || text == "extern" || text == "static" || text == "register")
  {
    StorageClass storage = StorageClass::Typedef;
    if (text == "extern")
    {
      storage = StorageClass::Extern;
    }
    else if (text == "static")
    {
      storage = StorageClass::Static;
    }
    else if (text == "register")
    {
      storage = StorageClass::Register;
    }
    if (const Result<void> set = setStorage(storage); !set)
    {
      return Failure(set.error());
    }
    return true;
  }
  if (text == "constexpr")
  {
    if (_context != SpecifierContext::Declaration || _specifiers.isConstexpr)
    {
      return bad;
    }
    _specifiers.isConstexpr = true;
    _specifiers.constexprPlace = place;
    Take();
    return true;
  }
  if (text == "thread_local" || text == "_Thread_local")
  {
    return Fault(CompileFault::NotSupportedYet, place);
  }
  if (text == "alignas" || text == "_Alignas")
  {
    if (const Result<void> aligned = ParseAlignas(_context, _specifiers); !aligned)
    {
      return Failure(aligned.error());
    }
    return true;
  }
  if (text == "inline" || text == "_Noreturn")
  {
    if (_context != SpecifierContext::Declaration)
    {
      return bad;
    }
    (text == "inline" ? _specifiers.isInline : _specifiers.isNoreturn) = true;
    Take();
    return true;
  }
  if (text == "const" || text == "volatile" || text == "restrict")
  {
    _specifiers.qualifiers |= text == "const" ? QUALIFIER_CONST : (text == "volatile" ? QUALIFIER_VOLATILE : QUALIFIER_RESTRICT);
    Take();
    return true;
  }
  if (text == "_Complex" || text == "_Imaginary" || text == "_Decimal32" || text == "_Decimal64" || text == "_Decimal128" ||
      text == "_Atomic")
  {
    return Fault(CompileFault::NotSupportedYet, place);
  }
  if (text == "_BitInt")
  {
    if (_words.hasOther || _words.bitIntCount > 0)
    {
      return bad;
    }
    if (const Result<void> width = ParseBitIntWord(_words); !width)
    {
      return Failure(width.error());
    }
    return true;
  }
  if (text == "typeof" || text == "typeof_unqual")
  {
    if (_words.hasOther || _words.hasTypeWord)
    {
      return bad;
    }
    const Result<TypeId> type = ParseTypeof();
    if (!type)
    {
      return Failure(type.error());
    }
    _words.otherType = *type;
    _words.typePlace = place;
    _words.hasOther = true;
    return true;
  }
  const bool isBaseWord = text == "void" || text == "char" || text == "short" || text == "int" || text == "long" || text == "signed" ||
                          text == "unsigned" || text == "bool" || text == "_Bool" || text == "float" || text == "double";
  if (isBaseWord)
  {
    if (_words.hasOther)
    {
      return bad;
    }
    if (!_words.hasTypeWord)
    {
      _words.typePlace = place;
      _words.hasTypeWord = true;
    }
    ++(text == "void"       ? _words.voidCount
       : text == "char"     ? _words.charCount
       : text == "short"    ? _words.shortCount
       : text == "int"      ? _words.intCount
       : text == "long"     ? _words.longCount
       : text == "signed"   ? _words.signedCount
       : text == "unsigned" ? _words.unsignedCount
       : text == "float"    ? _words.floatCount
       : text == "double"   ? _words.doubleCount
                            : _words.boolCount);
    Take();
    return true;
  }
  if (IsName() && !_words.hasOther && !_words.hasTypeWord && IsTypedefName(text))
  {
    _words.otherType = D(LookupName(text)).type;
    _words.typePlace = place;
    _words.hasOther = true;
    Take();
    return true;
  }
  return false;
}

Result<void> ParserState::ParseBitIntWord(SpecifierWords& _words)
{
  // `_BitInt ( constant-expression )`: the width is at least 1, and for a signed one 2, which ResolveSpecifiers checks
  // when it knows the sign, and at most BITINT_WIDTH_MAX (C23 6.7.2.7).
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ConstantValue> constant = ParseConstantExpression();
  if (!constant)
  {
    return Failure(constant.error());
  }
  const bool isNegative = T().IsSigned(constant->type) && static_cast<std::int64_t>(constant->value) < 0;
  if (isNegative || constant->value == 0 || constant->value > BITINT_WIDTH_MAX)
  {
    return Fault(CompileFault::OutOfRange, constant->place);
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (!_words.hasTypeWord)
  {
    _words.typePlace = place;
    _words.hasTypeWord = true;
  }
  _words.bitIntCount = 1;
  _words.bitIntWidth = static_cast<std::uint32_t>(constant->value);
  _words.bitIntPlace = constant->place;
  return {};
}

Result<void> ParserState::ResolveSpecifiers(SpecifierContext _context, Specifiers& _specifiers, const SpecifierWords& _words)
{
  const Failure invalid = Fault(CompileFault::BadDeclarationSpecifiers, _words.typePlace);
  if (_words.hasOther)
  {
    _specifiers.type = _words.otherType;
  }
  else if (_words.hasTypeWord)
  {
    if (_words.signedCount > 1 || _words.unsignedCount > 1 || (_words.signedCount > 0 && _words.unsignedCount > 0) ||
        _words.voidCount > 1 || _words.charCount > 1 || _words.shortCount > 1 || _words.intCount > 1 || _words.boolCount > 1 ||
        _words.longCount > 2 || _words.floatCount > 1 || _words.doubleCount > 1)
    {
      return invalid;
    }
    const int floating = _words.floatCount + _words.doubleCount;
    const bool isSigned = _words.signedCount > 0;
    const bool isUnsigned = _words.unsignedCount > 0;
    const int sign = _words.signedCount + _words.unsignedCount;
    TypeKind kind = TypeKind::Int;
    TypeId bitIntType = NO_TYPE;
    if (_words.bitIntCount > 0)
    {
      // `_BitInt(N)` beside `signed` or `unsigned` and no other type word; a signed one holds a sign bit and a bit more.
      if (floating + _words.voidCount + _words.charCount + _words.shortCount + _words.intCount + _words.longCount + _words.boolCount > 0)
      {
        return invalid;
      }
      if (!isUnsigned && _words.bitIntWidth < 2)
      {
        return Fault(CompileFault::OutOfRange, _words.bitIntPlace);
      }
      bitIntType = T().BitIntOf(_words.bitIntWidth, isUnsigned);
    }
    else if (floating > 0)
    {
      // `float`, `double` and `long double`, which is double here (Design/Compiler.md, "What C means here").
      const bool isLongDouble = _words.doubleCount > 0 && _words.longCount == 1;
      if (floating > 1 || _words.voidCount + _words.charCount + _words.shortCount + _words.intCount + sign + _words.boolCount > 0 ||
          (_words.longCount > 0 && !isLongDouble))
      {
        return invalid;
      }
      kind = _words.floatCount > 0 ? TypeKind::Float : (isLongDouble ? TypeKind::LongDouble : TypeKind::Double);
    }
    else if (_words.voidCount > 0)
    {
      if (_words.charCount + _words.shortCount + _words.intCount + _words.longCount + sign + _words.boolCount > 0)
      {
        return invalid;
      }
      kind = TypeKind::Void;
    }
    else if (_words.boolCount > 0)
    {
      if (_words.charCount + _words.shortCount + _words.intCount + _words.longCount + sign > 0)
      {
        return invalid;
      }
      kind = TypeKind::Bool;
    }
    else if (_words.charCount > 0)
    {
      if (_words.shortCount + _words.intCount + _words.longCount > 0)
      {
        return invalid;
      }
      kind = isSigned ? TypeKind::SignedChar : (isUnsigned ? TypeKind::UnsignedChar : TypeKind::Char);
    }
    else if (_words.shortCount > 0)
    {
      if (_words.longCount > 0)
      {
        return invalid;
      }
      kind = isUnsigned ? TypeKind::UnsignedShort : TypeKind::Short;
    }
    else if (_words.longCount > 0)
    {
      if (_words.longCount == 2)
      {
        kind = isUnsigned ? TypeKind::UnsignedLongLong : TypeKind::LongLong;
      }
      else
      {
        kind = isUnsigned ? TypeKind::UnsignedLong : TypeKind::Long;
      }
    }
    else
    {
      kind = isUnsigned ? TypeKind::UnsignedInt : TypeKind::Int;
    }
    _specifiers.type = bitIntType != NO_TYPE ? bitIntType : T().Basic(kind);
  }
  else
  {
    if (_words.sawAuto && _context == SpecifierContext::Declaration && _specifiers.storage != StorageClass::Typedef)
    {
      // `auto` and no type: each declarator's type is inferred from its initializer (C23 6.7.10).
      _specifiers.infersType = true;
      _specifiers.autoPlace = _words.autoPlace;
      return {};
    }
    return Fault(CompileFault::BadDeclarationSpecifiers, _words.sawAuto ? _words.autoPlace : _specifiers.place);
  }
  if (_words.sawAuto)
  {
    // `auto` beside a type is the storage class, of an object in a block.
    if (_context != SpecifierContext::Declaration || _specifiers.storage != StorageClass::None)
    {
      return Fault(CompileFault::BadDeclarationSpecifiers, _words.autoPlace);
    }
    _specifiers.storage = StorageClass::Auto;
    _specifiers.storagePlace = _words.autoPlace;
  }
  _specifiers.hasType = true;
  if ((_specifiers.qualifiers & QUALIFIER_RESTRICT) != 0 && !T().IsPointer(_specifiers.type))
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.place);
  }
  return {};
}

Result<TypeId> ParserState::ParseStructSpecifier(Specifiers& _specifiers)
{
  // On the stack once for each level of struct nesting: the head is ParseStructHead's (ADR-012).
  Place tagPlace;
  const Result<TypeId> record = ParseStructHead(_specifiers, tagPlace);
  if (!record || !IsPunct(Punctuator::LeftBrace))
  {
    return record;
  }
  if (const Result<void> body = ParseStructBody(*record, tagPlace); !body)
  {
    return Failure(body.error());
  }
  return record;
}

Result<TypeId> ParserState::ParseStructHead(Specifiers& _specifiers, Place& _tagPlace)
{
  const bool isUnion = IsWord("union");
  const TypeKind kind = isUnion ? TypeKind::Union : TypeKind::Struct;
  const Place structPlace = Take().place;
  Result<Attributes> attributes = ParseAttributeSequence();
  if (!attributes)
  {
    return Failure(attributes.error());
  }
  if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::StructTag); !checked)
  {
    return Failure(checked.error());
  }
  std::string_view tag;
  _tagPlace = structPlace;
  if (IsName())
  {
    _tagPlace = Peek().place;
    tag = Take().text;
  }
  const bool hasBody = IsPunct(Punctuator::LeftBrace);
  if (tag.empty() && !hasBody)
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  const bool isAlone = !hasBody && IsPunct(Punctuator::Semicolon) && _specifiers.storage == StorageClass::None &&
                       _specifiers.qualifiers == 0 && !_specifiers.isConstexpr && !_specifiers.isInline && !_specifiers.isNoreturn;

  TypeId record = NO_TYPE;
  if (!tag.empty())
  {
    if (hasBody || isAlone)
    {
      const auto found = CurrentScope().tags.find(tag);
      if (found != CurrentScope().tags.end())
      {
        record = found->second;
      }
    }
    else
    {
      record = LookupTag(tag);
    }
  }
  if (record != NO_TYPE)
  {
    if (T().KindOf(record) != kind)
    {
      return Fault(CompileFault::Redeclared, _tagPlace);
    }
  }
  else
  {
    record = T().NewRecord(isUnion, tag, m_unit, _tagPlace);
    if (!tag.empty())
    {
      CurrentScope().tags[tag] = record;
    }
  }
  _specifiers.declaresTag = true;
  _specifiers.tagIsNamed = !tag.empty();

  if (attributes->isNodiscard)
  {
    T().RecordOf(record).isNodiscard = true;
  }
  if (attributes->hasInterface || attributes->hasStates)
  {
    const Place attributePlace = attributes->hasInterface ? attributes->interfacePlace : attributes->statesPlace;
    if (hasBody || T().RecordOf(record).isComplete)
    {
      return Fault(CompileFault::BadInterface, attributePlace);
    }
    if (!attributes->hasInterface)
    {
      return Fault(CompileFault::BadAttribute, attributes->statesPlace);
    }
    InterfaceMarker marker;
    marker.isInterface = true;
    marker.linkKind = attributes->linkKind;
    marker.statesType = attributes->hasStates ? attributes->statesType : NO_TYPE;
    marker.place = attributes->interfacePlace;
    InterfaceMarker& existing = T().RecordOf(record).interfaceMarker;
    if (existing.isInterface && (existing.linkKind != marker.linkKind || existing.statesType != marker.statesType))
    {
      return Fault(CompileFault::BadInterface, attributePlace);
    }
    existing = marker;
  }
  if (hasBody)
  {
    if (T().RecordOf(record).isComplete)
    {
      return Fault(CompileFault::Redefined, _tagPlace);
    }
    if (T().RecordOf(record).interfaceMarker.isInterface)
    {
      return FaultHere(CompileFault::BadInterface);
    }
  }
  return record;
}

Result<void> ParserState::ParseStructBody(TypeId _record, const Place& _place)
{
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return nesting;
  }
  const DepthScope scope(m_depth);
  Take(); // `{`
  std::vector<Member> members;
  const std::size_t recoveriesBefore = m_recoveryCount;
  while (!IsPunct(Punctuator::RightBrace))
  {
    if (Peek().kind == TokenKind::End)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    const RecoveryMark mark = Mark(false);
    if (const Result<void> member = ParseMemberDeclaration(members); !member && !Recover(member.error(), mark, RecoveryLevel::Block))
    {
      return member;
    }
  }
  const Place closePlace = Take().place;
  if (members.empty())
  {
    // A struct with no member; or one whose every member was an error, which has been reported.
    return Fault(recoveriesBefore == m_recoveryCount ? CompileFault::NotSupportedYet : CompileFault::FollowsAnError, closePlace);
  }
  bool hasConst = false;
  for (const Member& member : members)
  {
    hasConst = hasConst || (EffectiveQualifiers(member.type) & QUALIFIER_CONST) != 0 || HasConstMember(member.type);
  }
  if (!T().CompleteRecord(_record, std::move(members)) || T().RecordOf(_record).sizeBytes > OBJECT_SIZE_MAX_BYTES)
  {
    return Fault(CompileFault::OutOfRange, _place);
  }
  if (hasConst)
  {
    m_constRecords.insert(T().Get(_record).index);
  }
  return {};
}

Result<void> ParserState::ParseMemberDeclaration(std::vector<Member>& _members)
{
  // On the stack once for each level of struct nesting, as the specifiers are: the declarators are
  // ParseMemberDeclarators' (ADR-012).
  if (IsWord("static_assert") || IsWord("_Static_assert"))
  {
    return ParseStaticAssert();
  }
  const Result<Specifiers> specifiers = ParseSpecifiers(SpecifierContext::Member);
  if (!specifiers)
  {
    return Failure(specifiers.error());
  }
  if (IsPunct(Punctuator::Semicolon))
  {
    if (specifiers->declaresTag && !specifiers->tagIsNamed)
    {
      return AddAnonymousMember(*specifiers, _members);
    }
    if (!specifiers->declaresTag)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    Take();
    return {};
  }
  return ParseMemberDeclarators(*specifiers, _members);
}

Result<void> ParserState::ParseAlignas(SpecifierContext _context, Specifiers& _specifiers)
{
  // `alignas(type-name)` or `alignas(constant-expression)`: an object or a member, never a type, a function or a
  // parameter (C23 6.7.6). Zero asks for nothing.
  const Place place = Take().place;
  if (_context == SpecifierContext::Parameter || _context == SpecifierContext::TypeName)
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, place);
  }
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  std::uint64_t alignment = 0;
  if (StartsTypeName())
  {
    const Result<TypeId> type = ParseTypeName();
    if (!type)
    {
      return Failure(type.error());
    }
    if (T().KindOf(*type) == TypeKind::Function || !T().IsComplete(*type))
    {
      return Fault(CompileFault::IncompleteType, place);
    }
    alignment = T().AlignOf(*type);
  }
  else
  {
    const Result<ConstantValue> constant = ParseConstantExpression();
    if (!constant)
    {
      return Failure(constant.error());
    }
    const bool isNegative = T().IsSigned(constant->type) && static_cast<std::int64_t>(constant->value) < 0;
    if (isNegative || constant->value > ALIGNMENT_MAX_BYTES || (constant->value & (constant->value - 1)) != 0)
    {
      return Fault(CompileFault::OutOfRange, constant->place);
    }
    alignment = constant->value;
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (!_specifiers.hasAlignas)
  {
    _specifiers.alignasPlace = place;
  }
  _specifiers.hasAlignas = true;
  _specifiers.alignBytes = std::max(_specifiers.alignBytes, alignment);
  return {};
}

Result<void> ParserState::CheckAlignas(const Specifiers& _specifiers, TypeId _type, bool _isAutomatic)
{
  // An `alignas` may not ask for less than the type needs, and an object on the stack for no more than 16, which is
  // what the frame is aligned to (ADR-018).
  const std::uint64_t natural = T().IsComplete(_type) ? T().AlignOf(_type) : 1;
  if (_specifiers.alignBytes != 0 && _specifiers.alignBytes < natural)
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.alignasPlace);
  }
  if (_isAutomatic && std::max(_specifiers.alignBytes, natural) > AUTOMATIC_ALIGNMENT_MAX_BYTES)
  {
    return Fault(CompileFault::NotSupportedYet, _specifiers.hasAlignas ? _specifiers.alignasPlace : _specifiers.place);
  }
  return {};
}

Result<void> ParserState::AddAnonymousMember(const Specifiers& _specifiers, std::vector<Member>& _members)
{
  // `struct { int a; };` or `union { ... };` inside a record: its members are found as if they were the outer
  // record's own, and it is initialized as one member.
  const Result<TypeId> base = BaseType(_specifiers);
  if (!base)
  {
    return Failure(base.error());
  }
  if (!T().IsRecord(*base) || !T().IsComplete(*base) || _specifiers.storage != StorageClass::None)
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.place);
  }
  for (const Member& inner : T().RecordOf(*base).members)
  {
    if (!inner.name.empty() && HasMemberNamed(_members, inner.name))
    {
      return Fault(CompileFault::Redeclared, _specifiers.place);
    }
  }
  Member member;
  member.type = *base;
  _members.push_back(member);
  Take(); // `;`
  return {};
}

bool ParserState::HasMemberNamed(const std::vector<Member>& _members, std::string_view _name) const noexcept
{
  // A record nests no deeper than the parser does, so this recursion is bounded by NESTING_DEPTH_MAX. An unnamed
  // bit-field has no name to clash.
  if (_name.empty())
  {
    return false;
  }
  for (const Member& member : _members)
  {
    if (member.name == _name ||
        (member.name.empty() && T().IsRecord(member.type) && HasMemberNamed(T().RecordOf(member.type).members, _name)))
    {
      return true;
    }
  }
  return false;
}

Result<void> ParserState::AddBitField(const Specifiers& _specifiers, TypeId _type, std::string_view _name, const Place& _place,
                                      std::vector<Member>& _members)
{
  // `declarator : width` or `: width` (C23 6.7.3.2). Any integer type may hold one, as in the reference compiler, and
  // a width is at most its type's bits; `bool` holds one bit. Only an unnamed one may have width zero.
  Take(); // `:`
  if (_specifiers.hasAlignas)
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.alignasPlace);
  }
  if (!T().IsInteger(_type))
  {
    return Fault(CompileFault::BadBitField, _place);
  }
  const Result<ConstantValue> width = ParseConstantExpression();
  if (!width)
  {
    return Failure(width.error());
  }
  const bool isNegative = T().IsSigned(width->type) && static_cast<std::int64_t>(width->value) < 0;
  const std::uint64_t widthMax = T().KindOf(_type) == TypeKind::Bool ? 1 : T().BitWidthOf(_type);
  if (isNegative || width->value > widthMax || (width->value == 0 && !_name.empty()))
  {
    return Fault(CompileFault::BadBitField, width->place);
  }
  Member member;
  member.name = _name;
  member.type = _type;
  member.isBitField = true;
  member.bitWidth = static_cast<std::uint32_t>(width->value);
  _members.push_back(member);
  return {};
}

Result<void> ParserState::ParseMemberDeclarators(const Specifiers& _specifiers, std::vector<Member>& _members)
{
  const Result<TypeId> base = BaseType(_specifiers);
  if (!base)
  {
    return Failure(base.error());
  }
  while (true)
  {
    if (IsPunct(Punctuator::Colon))
    {
      // An unnamed bit-field: padding, or with width zero, the end of a unit.
      if (const Result<void> checked = CheckAttributes(_specifiers.attributes, AttributePlace::Other); !checked)
      {
        return checked;
      }
      if (const Result<void> bitField = AddBitField(_specifiers, *base, {}, Peek().place, _members); !bitField)
      {
        return bitField;
      }
      if (!IsPunct(Punctuator::Comma))
      {
        break;
      }
      Take();
      continue;
    }
    const Result<Declarator> declarator = ParseDeclarator(false);
    if (!declarator)
    {
      return Failure(declarator.error());
    }
    const Result<TypeId> type = ApplyDeclarator(*base, *declarator, false);
    if (!type)
    {
      return Failure(type.error());
    }
    Attributes all = _specifiers.attributes;
    MergeAttributes(all, Attributes(declarator->attributes));
    if (const Result<void> checked = CheckAttributes(all, AttributePlace::Other); !checked)
    {
      return checked;
    }
    if (!declarator->ops.empty() && declarator->ops.back().kind == OpKind::Function)
    {
      if (const Result<void> checked = CheckAttributes(declarator->ops.back().attributes, AttributePlace::Other); !checked)
      {
        return checked;
      }
    }
    const Type typeInfo = T().Get(*type);
    if (typeInfo.kind == TypeKind::Function)
    {
      return Fault(CompileFault::IncompatibleTypes, declarator->place);
    }
    if (T().IsVariablyModified(*type))
    {
      return Fault(CompileFault::BadArraySize, declarator->place); // C23 6.7.2.1: a member is never variably modified
    }
    if (typeInfo.kind == TypeKind::Array && typeInfo.count == ARRAY_COUNT_UNKNOWN)
    {
      return Fault(CompileFault::NotSupportedYet, declarator->place); // a flexible array member
    }
    if (!T().IsComplete(*type))
    {
      return Fault(CompileFault::IncompleteType, declarator->place);
    }
    if (const Result<void> size = CheckObjectSize(*type, declarator->place); !size)
    {
      return size;
    }
    if (HasMemberNamed(_members, declarator->name))
    {
      return Fault(CompileFault::Redeclared, declarator->place);
    }
    if (IsPunct(Punctuator::Colon))
    {
      if (const Result<void> bitField = AddBitField(_specifiers, *type, declarator->name, declarator->place, _members); !bitField)
      {
        return bitField;
      }
      if (!IsPunct(Punctuator::Comma))
      {
        break;
      }
      Take();
      continue;
    }
    if (const Result<void> aligned = CheckAlignas(_specifiers, *type, false); !aligned)
    {
      return aligned;
    }
    Member member;
    member.name = declarator->name;
    member.type = *type;
    member.alignBytes = _specifiers.alignBytes > T().AlignOf(*type) ? _specifiers.alignBytes : 0;
    _members.push_back(member);
    if (!IsPunct(Punctuator::Comma))
    {
      break;
    }
    Take();
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  return {};
}

Result<TypeId> ParserState::ParseEnumSpecifier(Specifiers& _specifiers)
{
  const Place enumPlace = Take().place;
  Result<Attributes> attributes = ParseAttributeSequence();
  if (!attributes)
  {
    return Failure(attributes.error());
  }
  if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::EnumTag); !checked)
  {
    return Failure(checked.error());
  }
  std::string_view tag;
  Place tagPlace = enumPlace;
  if (IsName())
  {
    tagPlace = Peek().place;
    tag = Take().text;
  }
  bool isFixed = false;
  TypeId fixedType = NO_TYPE;
  // A colon not followed by a type is someone else's: a bit-field's width, or a generic association's (C23 6.7.2.2).
  if (IsPunct(Punctuator::Colon) && StartsTypeName(1))
  {
    Take();
    const Result<Specifiers> underlying = ParseSpecifiers(SpecifierContext::Member);
    if (!underlying)
    {
      return Failure(underlying.error());
    }
    if (!T().IsInteger(underlying->type) || T().KindOf(underlying->type) == TypeKind::Enum || T().IsBitInt(underlying->type))
    {
      return Fault(CompileFault::BadDeclarationSpecifiers, underlying->place);
    }
    isFixed = true;
    fixedType = T().Unqualified(underlying->type);
  }
  const bool hasBody = IsPunct(Punctuator::LeftBrace);
  if (tag.empty() && !hasBody)
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  const bool isAlone = !hasBody && IsPunct(Punctuator::Semicolon) && _specifiers.storage == StorageClass::None &&
                       _specifiers.qualifiers == 0 && !_specifiers.isConstexpr && !_specifiers.isInline && !_specifiers.isNoreturn;
  TypeId type = NO_TYPE;
  if (!tag.empty())
  {
    if (hasBody || isAlone || isFixed)
    {
      const auto found = CurrentScope().tags.find(tag);
      if (found != CurrentScope().tags.end())
      {
        type = found->second;
      }
    }
    else
    {
      type = LookupTag(tag);
    }
  }
  if (type != NO_TYPE)
  {
    if (T().KindOf(type) != TypeKind::Enum)
    {
      return Fault(CompileFault::Redeclared, tagPlace);
    }
  }
  else
  {
    type = T().NewEnum(tag, m_unit, tagPlace);
    if (!tag.empty())
    {
      CurrentScope().tags[tag] = type;
    }
  }
  _specifiers.declaresTag = true;
  _specifiers.tagIsNamed = !tag.empty();
  if (isFixed)
  {
    EnumInfo& info = T().EnumOf(type);
    if (info.statesUnderlying && info.underlying != fixedType)
    {
      return Fault(CompileFault::Redeclared, tagPlace);
    }
    if (!info.statesUnderlying && !info.constants.empty())
    {
      return Fault(CompileFault::Redeclared, tagPlace);
    }
    info.underlying = fixedType;
    info.statesUnderlying = true;
    info.isComplete = true;
  }
  if (hasBody)
  {
    if (!T().EnumOf(type).constants.empty())
    {
      return Fault(CompileFault::Redefined, tagPlace);
    }
    if (const Result<void> body = ParseEnumBody(type, T().EnumOf(type).statesUnderlying); !body)
    {
      return Failure(body.error());
    }
  }
  return type;
}

Result<void> ParserState::ParseEnumBody(TypeId _enum, bool _isFixed)
{
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return nesting;
  }
  const DepthScope scope(m_depth);
  Take(); // `{`
  if (IsPunct(Punctuator::RightBrace))
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  std::vector<DeclId> constants;
  std::int64_t previous = 0;
  std::int64_t smallest = 0;
  std::int64_t largest = 0;
  while (true)
  {
    if (!IsName())
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    const Token name = Take();
    if (IsAttributeStart())
    {
      const Result<Attributes> attributes = ParseAttributeSequence();
      if (!attributes)
      {
        return Failure(attributes.error());
      }
      if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::Other); !checked)
      {
        return Failure(checked.error());
      }
    }
    std::int64_t value = 0;
    if (IsPunct(Punctuator::Equal))
    {
      Take();
      const Result<ConstantValue> constant = ParseConstantExpression();
      if (!constant)
      {
        return Failure(constant.error());
      }
      if (!T().IsSigned(constant->type) && constant->value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
      {
        return Fault(CompileFault::OutOfRange, name.place);
      }
      value = static_cast<std::int64_t>(constant->value);
    }
    else if (!constants.empty())
    {
      if (previous == std::numeric_limits<std::int64_t>::max())
      {
        return Fault(CompileFault::OutOfRange, name.place);
      }
      value = previous + 1;
    }
    if (_isFixed && !FitsType(T(), value, T().EnumOf(_enum).underlying))
    {
      return Fault(CompileFault::OutOfRange, name.place);
    }
    if (CurrentScope().names.contains(name.text))
    {
      return Fault(CompileFault::Redeclared, name.place);
    }
    const TypeId constantType = _isFixed ? _enum : (FitsInt(value) ? T().Basic(TypeKind::Int) : T().Basic(TypeKind::Long));
    const DeclId id = NewDecl(DeclKind::EnumConstant, name.text, constantType, name.place);
    D(id).value = value;
    CurrentScope().names[name.text] = id;
    if (IsFileScope())
    {
      ListInUnit(id);
    }
    T().EnumOf(_enum).constants.push_back(EnumConstant{name.text, value});
    constants.push_back(id);
    smallest = constants.size() == 1 ? value : std::min(smallest, value);
    largest = constants.size() == 1 ? value : std::max(largest, value);
    previous = value;
    if (!IsPunct(Punctuator::Comma))
    {
      break;
    }
    Take();
    if (IsPunct(Punctuator::RightBrace))
    {
      break;
    }
  }
  if (const Result<Place> close = Expect(Punctuator::RightBrace); !close)
  {
    return Failure(close.error());
  }
  if (!_isFixed)
  {
    TypeId underlying = T().Basic(TypeKind::Int);
    if (!FitsInt(smallest) || !FitsInt(largest))
    {
      underlying = (smallest >= 0 && largest <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))
                     ? T().Basic(TypeKind::UnsignedInt)
                     : T().Basic(TypeKind::Long);
    }
    EnumInfo& info = T().EnumOf(_enum);
    info.underlying = underlying;
    info.isComplete = true;
    for (const DeclId id : constants)
    {
      D(id).type = FitsInt(D(id).value) ? T().Basic(TypeKind::Int) : _enum;
    }
  }
  return {};
}

// ---- declarators -----------------------------------------------------------------------------------------------------

bool ParserState::IsNestedDeclaratorStart() const noexcept
{
  if (IsPunct(Punctuator::Star, 1) || IsPunct(Punctuator::LeftParenthesis, 1) || IsAttributeStart(1))
  {
    return true;
  }
  return IsName(1) && !IsTypedefName(Peek(1).text);
}

Result<Declarator> ParserState::ParseDeclarator(bool _abstractAllowed)
{
  // On the stack once for each level of parentheses, so it holds the recursion and little else: the pointers before
  // and the suffixes after are in the functions below it (ADR-012, the nesting ceiling).
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  Declarator declarator;
  declarator.place = Peek().place;
  std::vector<DeclaratorOp> prefix;
  if (const Result<void> pointers = ParseDeclaratorPointers(prefix); !pointers)
  {
    return Failure(pointers.error());
  }
  std::vector<DeclaratorOp> inner;
  if (IsName())
  {
    if (const Result<void> named = ParseDeclaratorName(declarator); !named)
    {
      return Failure(named.error());
    }
  }
  else if (IsPunct(Punctuator::LeftParenthesis) && IsNestedDeclaratorStart())
  {
    Take();
    Result<Declarator> nested = ParseDeclarator(_abstractAllowed);
    if (!nested)
    {
      return nested;
    }
    if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
    {
      return Failure(close.error());
    }
    declarator.name = nested->name;
    declarator.place = nested->place;
    declarator.hasName = nested->hasName;
    declarator.attributes = std::move(nested->attributes);
    inner = std::move(nested->ops);
  }
  else if (!_abstractAllowed)
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  if (const Result<void> finished = FinishDeclarator(declarator, prefix, inner); !finished)
  {
    return Failure(finished.error());
  }
  return declarator;
}

Result<void> ParserState::ParseDeclaratorPointers(std::vector<DeclaratorOp>& _prefix)
{
  while (IsPunct(Punctuator::Star))
  {
    DeclaratorOp op;
    op.kind = OpKind::Pointer;
    op.place = Take().place;
    while (true)
    {
      if (IsAttributeStart())
      {
        const Result<Attributes> attributes = ParseAttributeSequence();
        if (!attributes)
        {
          return Failure(attributes.error());
        }
        if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::Other); !checked)
        {
          return Failure(checked.error());
        }
      }
      else if (IsWord("const") || IsWord("volatile") || IsWord("restrict"))
      {
        const std::string_view text = Take().text;
        op.qualifiers |= text == "const" ? QUALIFIER_CONST : (text == "volatile" ? QUALIFIER_VOLATILE : QUALIFIER_RESTRICT);
      }
      else
      {
        break;
      }
    }
    if (_prefix.size() >= NESTING_DEPTH_MAX)
    {
      return Fault(CompileFault::NestedTooDeeply, op.place);
    }
    _prefix.push_back(std::move(op));
  }
  return {};
}

Result<void> ParserState::ParseDeclaratorName(Declarator& _declarator)
{
  _declarator.place = Peek().place;
  _declarator.name = Take().text;
  _declarator.hasName = true;
  if (IsAttributeStart())
  {
    Result<Attributes> attributes = ParseAttributeSequence();
    if (!attributes)
    {
      return Failure(attributes.error());
    }
    _declarator.attributes = std::move(*attributes);
  }
  return {};
}

Result<void> ParserState::FinishDeclarator(Declarator& _declarator, std::vector<DeclaratorOp>& _prefix, std::vector<DeclaratorOp>& _inner)
{
  std::vector<DeclaratorOp> suffix;
  while (true)
  {
    DeclaratorOp op;
    if (IsPunct(Punctuator::LeftBracket) && !IsAttributeStart())
    {
      op.kind = OpKind::Array;
      op.place = Peek().place;
      if (const Result<void> parsed = ParseArraySuffix(op); !parsed)
      {
        return Failure(parsed.error());
      }
    }
    else if (IsPunct(Punctuator::LeftParenthesis))
    {
      op.kind = OpKind::Function;
      if (const Result<void> parsed = ParseFunctionSuffix(op); !parsed)
      {
        return Failure(parsed.error());
      }
    }
    else
    {
      break;
    }
    if (IsAttributeStart())
    {
      Result<Attributes> attributes = ParseAttributeSequence();
      if (!attributes)
      {
        return Failure(attributes.error());
      }
      op.attributes = std::move(*attributes);
    }
    const Place opPlace = op.place;
    suffix.push_back(std::move(op));
    if (_prefix.size() + suffix.size() > NESTING_DEPTH_MAX)
    {
      return Fault(CompileFault::NestedTooDeeply, opPlace);
    }
  }
  _declarator.ops = std::move(_prefix);
  for (auto op = suffix.rbegin(); op != suffix.rend(); ++op)
  {
    _declarator.ops.push_back(std::move(*op));
  }
  for (DeclaratorOp& op : _inner)
  {
    _declarator.ops.push_back(std::move(op));
  }
  if (_declarator.ops.size() > NESTING_DEPTH_MAX)
  {
    return Fault(CompileFault::NestedTooDeeply, _declarator.place);
  }
  return {};
}

Result<void> ParserState::ParseArraySuffix(DeclaratorOp& _op)
{
  Take(); // `[`
  while (IsWord("static") || IsWord("const") || IsWord("volatile") || IsWord("restrict"))
  {
    const std::string_view text = Take().text;
    if (text == "static")
    {
      _op.isStatic = true;
    }
    else
    {
      _op.qualifiers |= text == "const" ? QUALIFIER_CONST : (text == "volatile" ? QUALIFIER_VOLATILE : QUALIFIER_RESTRICT);
    }
  }
  if (IsPunct(Punctuator::RightBracket))
  {
    if (_op.isStatic)
    {
      return FaultHere(CompileFault::BadArraySize);
    }
    Take();
    return {};
  }
  if (IsPunct(Punctuator::Star) && IsPunct(Punctuator::RightBracket, 1))
  {
    // `[*]`: a variable length array whose size is not given, in the declaration of a function that is not its definition.
    Take();
    Take();
    _op.count = ARRAY_COUNT_VARIABLE;
    return {};
  }
  const Place place = Peek().place;
  const Result<ExprId> raw = ParseConditional();
  if (!raw)
  {
    return Failure(raw.error());
  }
  const Result<ExprId> value = Value(*raw);
  if (!value)
  {
    return Failure(value.error());
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return height;
  }
  const TypeId type = E(*value).type;
  if (!T().IsInteger(type))
  {
    return Fault(CompileFault::BadArraySize, place);
  }
  std::uint64_t count = 0;
  switch (EvaluateInteger(m_program, *value, count))
  {
  case ConstantStatus::Constant:
    break;
  case ConstantStatus::DividesByZero:
    return Fault(CompileFault::ConstantDividesByZero, place);
  case ConstantStatus::NotConstant:
    // A variable length array: its count is a value of the running program (ADR-023).
    _op.count = ARRAY_COUNT_VARIABLE;
    _op.sizeExpr = *value;
    if (const Result<Place> close = Expect(Punctuator::RightBracket); !close)
    {
      return Failure(close.error());
    }
    return {};
  }
  if (count == 0 || (T().IsSigned(type) && static_cast<std::int64_t>(count) < 0))
  {
    return Fault(CompileFault::BadArraySize, place);
  }
  _op.count = count;
  if (const Result<Place> close = Expect(Punctuator::RightBracket); !close)
  {
    return Failure(close.error());
  }
  return {};
}

Result<void> ParserState::ResolveMarkers(DeclaratorOp& _op)
{
  _op.markers.assign(_op.parameters.size(), ParameterMarker{});
  for (std::size_t index = 0; index < _op.parameters.size(); ++index)
  {
    const Attributes& attributes = _op.parameters[index].attributes;
    if (attributes.markerKind == ParameterMarkerKind::None)
    {
      continue;
    }
    ParameterMarker& marker = _op.markers[index];
    marker.kind = attributes.markerKind;
    marker.place = attributes.markerPlace;
    auto find = [&](int _which) -> Result<std::uint32_t>
    {
      for (std::size_t other = 0; other < _op.parameters.size(); ++other)
      {
        if (!_op.parameters[other].name.empty() && _op.parameters[other].name == attributes.markerNames[_which])
        {
          return static_cast<std::uint32_t>(other);
        }
      }
      return Fault(CompileFault::BadAttribute, attributes.markerNamePlaces[_which]);
    };
    if (attributes.markerKind == ParameterMarkerKind::Count || attributes.markerKind == ParameterMarkerKind::Room)
    {
      const Result<std::uint32_t> first = find(0);
      if (!first)
      {
        return Failure(first.error());
      }
      if (attributes.markerKind == ParameterMarkerKind::Count)
      {
        marker.countParameter = *first;
      }
      else
      {
        marker.roomParameter = *first;
        const Result<std::uint32_t> second = find(1);
        if (!second)
        {
          return Failure(second.error());
        }
        marker.outCountParameter = *second;
      }
    }
    _op.hasMarkers = true;
  }
  return {};
}

Result<ParameterInfo> ParserState::ParseParameter()
{
  const std::size_t pendingBase = m_pendingSizes.size();
  const bool sawUnsizedBefore = m_sawUnsizedArray;
  m_sawUnsizedArray = false;
  const Result<Specifiers> specifiers = ParseSpecifiers(SpecifierContext::Parameter);
  if (!specifiers)
  {
    return Failure(specifiers.error());
  }
  const Result<Declarator> declarator = ParseDeclarator(true);
  if (!declarator)
  {
    return Failure(declarator.error());
  }
  const Result<TypeId> base = BaseType(*specifiers);
  if (!base)
  {
    return Failure(base.error());
  }
  const Result<TypeId> type = ApplyDeclarator(*base, *declarator, true);
  if (!type)
  {
    return Failure(type.error());
  }
  if (const Result<void> checked = CheckAttributes(specifiers->attributes, AttributePlace::Other); !checked)
  {
    return Failure(checked.error());
  }
  if (!declarator->ops.empty() && declarator->ops.back().kind == OpKind::Function)
  {
    if (const Result<void> checked = CheckAttributes(declarator->ops.back().attributes, AttributePlace::Other); !checked)
    {
      return Failure(checked.error());
    }
  }
  if (const Result<void> checked = CheckAttributes(declarator->attributes, AttributePlace::Parameter); !checked)
  {
    return Failure(checked.error());
  }
  if (T().IsVoid(*type))
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, specifiers->place);
  }
  ParameterInfo info;
  info.name = declarator->name;
  info.place = declarator->place;
  info.type = *type;
  info.attributes = declarator->attributes;
  info.isRegister = specifiers->storage == StorageClass::Register;
  // The parameter is declared here, so that the size of a later one can name it; the function's definition keeps it.
  info.decl = NewDecl(DeclKind::Object, declarator->name, *type, declarator->place);
  D(info.decl).isParameter = true;
  D(info.decl).isMaybeUnused = specifiers->attributes.isMaybeUnused || declarator->attributes.isMaybeUnused;
  if (!declarator->name.empty())
  {
    if (CurrentScope().names.contains(declarator->name))
    {
      return Fault(CompileFault::Redeclared, declarator->place); // two parameters of one name, in a declaration too
    }
    CurrentScope().names[declarator->name] = info.decl;
  }
  info.sizes = TakeSizes(pendingBase);
  info.hasUnsizedArray = m_sawUnsizedArray;
  m_sawUnsizedArray = sawUnsizedBefore;
  return info;
}

Result<void> ParserState::ParseFunctionSuffix(DeclaratorOp& _op)
{
  _op.place = Take().place; // `(`
  PushScope();
  ++m_prototypeDepth;
  if (IsPunct(Punctuator::RightParenthesis))
  {
    // `()` is `(void)` in C23.
  }
  else if (IsWord("void") && IsPunct(Punctuator::RightParenthesis, 1))
  {
    Take();
  }
  else
  {
    while (true)
    {
      if (IsPunct(Punctuator::Ellipsis))
      {
        _op.isVariadic = true;
        _op.variadicPlace = Take().place;
        break;
      }
      Result<ParameterInfo> parameter = ParseParameter();
      if (!parameter)
      {
        return Failure(parameter.error());
      }
      _op.parameters.push_back(std::move(*parameter));
      if (!IsPunct(Punctuator::Comma))
      {
        break;
      }
      Take();
    }
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  --m_prototypeDepth;
  PopScope();
  return ResolveMarkers(_op);
}

Result<TypeId> ParserState::ApplyDeclarator(TypeId _base, const Declarator& _declarator, bool _isParameter)
{
  const std::size_t pendingBase = m_pendingSizes.size();
  TypeId type = _base;
  for (std::size_t index = 0; index < _declarator.ops.size(); ++index)
  {
    const DeclaratorOp& op = _declarator.ops[index];
    const bool isLast = index + 1 == _declarator.ops.size();
    if (!(isLast && op.kind == OpKind::Function))
    {
      if (const Result<void> checked = CheckAttributes(op.attributes, AttributePlace::Other); !checked)
      {
        return Failure(checked.error());
      }
    }
    switch (op.kind)
    {
    case OpKind::Pointer:
      type = T().PointerTo(type);
      if (op.qualifiers != 0)
      {
        type = T().Qualified(type, op.qualifiers);
      }
      break;
    case OpKind::Array:
    {
      if (T().KindOf(type) == TypeKind::Function)
      {
        return Fault(CompileFault::IncompatibleTypes, op.place);
      }
      if (!T().IsComplete(type))
      {
        return Fault(CompileFault::IncompleteType, op.place);
      }
      if (!_isParameter && (op.qualifiers != 0 || op.isStatic))
      {
        return Fault(CompileFault::BadDeclarationSpecifiers, op.place);
      }
      if (op.count == ARRAY_COUNT_VARIABLE)
      {
        const Result<TypeId> variable = MakeVariableArray(type, op);
        if (!variable)
        {
          return variable;
        }
        type = *variable;
        break;
      }
      if (op.count != ARRAY_COUNT_UNKNOWN)
      {
        const std::uint64_t elementSize = T().SizeOf(type);
        if (elementSize != 0 && op.count > OBJECT_SIZE_MAX_BYTES / elementSize)
        {
          return Fault(CompileFault::OutOfRange, op.place);
        }
      }
      type = T().ArrayOf(type, op.count);
      break;
    }
    case OpKind::Function:
    {
      const TypeKind returned = T().KindOf(type);
      if (returned == TypeKind::Array || returned == TypeKind::Function)
      {
        return Fault(CompileFault::IncompatibleTypes, op.place);
      }
      std::vector<TypeId> parameters;
      parameters.reserve(op.parameters.size());
      for (const ParameterInfo& parameter : op.parameters)
      {
        parameters.push_back(T().Unqualified(parameter.type));
      }
      type = T().FunctionOf(type, std::move(parameters), op.isVariadic);
      break;
    }
    }
    if (const Result<void> depth = CheckTypeDepth(type, op.place); !depth)
    {
      return Failure(depth.error());
    }
  }
  // The ops are applied from the type outwards, which reads the declarator from its right: the counts are saved in the order
  // they are written.
  std::reverse(m_pendingSizes.begin() + static_cast<std::ptrdiff_t>(pendingBase), m_pendingSizes.end());
  if (_isParameter)
  {
    const Type info = T().Get(type);
    if (info.kind == TypeKind::Array)
    {
      std::uint8_t qualifiers = 0;
      if (!_declarator.ops.empty() && _declarator.ops.back().kind == OpKind::Array)
      {
        qualifiers = _declarator.ops.back().qualifiers;
      }
      type = T().PointerTo(info.target);
      if (qualifiers != 0)
      {
        type = T().Qualified(type, qualifiers);
      }
    }
    else if (info.kind == TypeKind::Function)
    {
      type = T().PointerTo(type);
    }
  }
  return type;
}

Result<TypeId> ParserState::MakeVariableArray(TypeId _element, const DeclaratorOp& _op)
{
  if (_op.sizeExpr == NO_NODE)
  {
    // `[*]` stands only among the parameters of a function declarator.
    if (m_prototypeDepth == 0)
    {
      return Fault(CompileFault::BadArraySize, _op.place);
    }
    m_sawUnsizedArray = true;
    return T().VariableArrayOf(_element, NO_NODE);
  }
  // The count is saved in a hidden local of unsigned long, converted when the declaration or the type name is reached.
  // A parameter's are the function's own, which its definition lists; at file scope the type is refused where it is used.
  const TypeId word = T().Basic(TypeKind::UnsignedLong);
  const DeclId count = NewDecl(DeclKind::Object, std::string_view{}, word, _op.place);
  const bool isAtFileScope = m_prototypeDepth == 0 && IsFileScope();
  if (m_prototypeDepth == 0 && !isAtFileScope)
  {
    m_program.locals.push_back(count);
  }
  if (!isAtFileScope)
  {
    Expr object;
    object.kind = ExprKind::Object;
    object.type = word;
    object.isLvalue = true;
    object.decl = count;
    object.place = _op.place;
    const ExprId target = NewExpr(object);
    Expr assign;
    assign.kind = ExprKind::Assign;
    assign.type = word;
    assign.first = target;
    assign.second = ConvertTo(_op.sizeExpr, word);
    assign.place = _op.place;
    m_pendingSizes.push_back(NewExpr(assign));
  }
  return T().VariableArrayOf(_element, count);
}

std::vector<ExprId> ParserState::TakeSizes(std::size_t _base)
{
  std::vector<ExprId> sizes;
  if (_base < m_pendingSizes.size())
  {
    sizes.assign(m_pendingSizes.begin() + static_cast<std::ptrdiff_t>(_base), m_pendingSizes.end());
    m_pendingSizes.resize(_base);
  }
  return sizes;
}

ExprId ParserState::WithSizes(std::size_t _base, ExprId _expr)
{
  // The counts first, in the order the types were read, and then the expression: `(counts..., expr)`.
  const std::vector<ExprId> sizes = TakeSizes(_base);
  ExprId result = _expr;
  for (auto size = sizes.rbegin(); size != sizes.rend(); ++size)
  {
    Expr comma;
    comma.kind = ExprKind::Comma;
    comma.type = E(result).type;
    comma.first = *size;
    comma.second = result;
    comma.place = E(_expr).place;
    result = NewExpr(comma);
  }
  return result;
}

void ParserState::ListSizes(std::vector<StmtId>* _statements, const std::vector<ExprId>& _sizes)
{
  if (_statements == nullptr)
  {
    return;
  }
  for (const ExprId size : _sizes)
  {
    const StmtId statement = NewStmt(StmtKind::Expression, E(size).place);
    S(statement).expr = size;
    _statements->push_back(statement);
  }
}

void ParserState::NoteVariablyModified(TypeId _type)
{
  if (!IsFileScope() && T().IsVariablyModified(_type))
  {
    m_variablyModified.push_back(++m_variablyModifiedCount);
  }
}

Result<void> ParserState::CheckVariablyModifiedDeclaration(const Specifiers& _specifiers, TypeId _type, bool _isFunction,
                                                           const Place& _place) const noexcept
{
  // C23 6.7.6.2: only an identifier with no linkage, at block scope, has a variably modified type. No object is a
  // variable length array: ncc offers the types and not the objects (ADR-023).
  if (!T().IsVariablyModified(_type))
  {
    return {};
  }
  const bool isTypedef = _specifiers.storage == StorageClass::Typedef;
  if (!isTypedef && !_isFunction && T().IsVariableLength(_type))
  {
    return Fault(CompileFault::NotSupportedYet, _place);
  }
  // A function has linkage, whatever its storage class says.
  if (IsFileScope() || (!isTypedef && (_isFunction || _specifiers.storage == StorageClass::Extern)))
  {
    return Fault(CompileFault::BadArraySize, _place);
  }
  return {};
}

bool ParserState::IsVariablyModifiedJump(const std::vector<std::uint32_t>& _from, const std::vector<std::uint32_t>& _to) const noexcept
{
  // Into the scope of an identifier that the jump starts outside of: one of those in scope at the label is not in scope
  // at the `goto`. Both lists are in the order the identifiers were declared.
  return !std::ranges::includes(_from, _to);
}

Result<TypeId> ParserState::ParseTypeName()
{
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  const Result<Specifiers> specifiers = ParseSpecifiers(SpecifierContext::TypeName);
  if (!specifiers)
  {
    return Failure(specifiers.error());
  }
  const Result<Declarator> declarator = ParseDeclarator(true);
  if (!declarator)
  {
    return Failure(declarator.error());
  }
  if (declarator->hasName)
  {
    return Fault(CompileFault::UnexpectedToken, declarator->place);
  }
  const Result<TypeId> base = BaseType(*specifiers);
  if (!base)
  {
    return base;
  }
  const Result<TypeId> type = ApplyDeclarator(*base, *declarator, false);
  if (!type)
  {
    return type;
  }
  if (IsFileScope() && m_prototypeDepth == 0 && T().IsVariablyModified(*type))
  {
    return Fault(CompileFault::BadArraySize, declarator->place);
  }
  if (const Result<void> checked = CheckAttributes(specifiers->attributes, AttributePlace::Other); !checked)
  {
    return Failure(checked.error());
  }
  if (!declarator->ops.empty() && declarator->ops.back().kind == OpKind::Function)
  {
    if (const Result<void> checked = CheckAttributes(declarator->ops.back().attributes, AttributePlace::Other); !checked)
    {
      return Failure(checked.error());
    }
  }
  return type;
}

// ---- entities --------------------------------------------------------------------------------------------------------

Result<TypeId> ParserState::ParseTypeof()
{
  // `typeof ( expression )` or `typeof ( type-name )`, and `typeof_unqual`, which drops the qualifiers (C23 6.7.2.5). The
  // expression is not converted to a value and is never evaluated: an array stays an array, and a const object const.
  const bool isUnqualified = IsWord("typeof_unqual");
  Take();
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  TypeId type = NO_TYPE;
  if (StartsTypeName())
  {
    const Result<TypeId> named = ParseTypeName();
    if (!named)
    {
      return Failure(named.error());
    }
    type = *named;
  }
  else
  {
    const Result<ExprId> expression = ParseExpression();
    if (!expression)
    {
      return Failure(expression.error());
    }
    if (IsBitField(*expression))
    {
      return Fault(CompileFault::IncompatibleTypes, E(*expression).place);
    }
    type = E(*expression).type;
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  return isUnqualified ? T().Unqualified(type) : type;
}

Result<DeclId> ParserState::DeclareTypedef(const Declarator& _declarator, TypeId _type)
{
  if (!_declarator.hasName)
  {
    return Fault(CompileFault::ExpectedToken, _declarator.place);
  }
  const auto found = CurrentScope().names.find(_declarator.name);
  if (found != CurrentScope().names.end())
  {
    const Decl& existing = D(found->second);
    if (existing.kind == DeclKind::Typedef && existing.type == _type)
    {
      return found->second;
    }
    return Fault(CompileFault::Redeclared, _declarator.place);
  }
  const DeclId id = NewDecl(DeclKind::Typedef, _declarator.name, _type, _declarator.place);
  CurrentScope().names[_declarator.name] = id;
  if (IsFileScope())
  {
    ListInUnit(id);
  }
  return id;
}

Result<void> ParserState::SetOperation(DeclId _function, const Specifiers&, const Declarator& _declarator)
{
  const DeclaratorOp& op = _declarator.ops.back();
  const Attributes& attributes = op.attributes;
  if (attributes.hasRead || attributes.hasWrite)
  {
    if (op.parameters.empty())
    {
      return Fault(CompileFault::BadInterface, _declarator.place);
    }
    const TypeId first = op.parameters[0].type;
    if (!T().IsPointer(first) || !T().IsRecord(T().Get(first).target) || !T().RecordOf(T().Get(first).target).interfaceMarker.isInterface)
    {
      return Fault(CompileFault::BadInterface, _declarator.place);
    }
    const TypeId returned = T().Get(D(_function).type).target;
    if (!T().IsRecord(returned) || T().RecordOf(returned).tag != "NcResult")
    {
      return Fault(CompileFault::BadInterface, _declarator.place);
    }
    OperationMarker& operation = D(_function).operation;
    operation.isOperation = true;
    operation.kind = attributes.hasRead ? PCode::OperationKind::Read : PCode::OperationKind::Write;
    operation.protocol = attributes.protocol;
    operation.place = attributes.operationPlace;
  }
  if (D(_function).operation.isOperation || op.hasMarkers)
  {
    if (attributes.hasRead || attributes.hasWrite || op.hasMarkers)
    {
      D(_function).parameterMarkers = op.markers;
    }
  }
  return {};
}

Result<DeclId> ParserState::DeclareFunction(const Specifiers& _specifiers, const Declarator& _declarator, TypeId _type)
{
  if (!_declarator.hasName)
  {
    return Fault(CompileFault::ExpectedToken, _declarator.place);
  }
  const std::string_view name = _declarator.name;
  const bool isStatic = _specifiers.storage == StorageClass::Static;
  if (_specifiers.isConstexpr || (_specifiers.storage != StorageClass::None && _specifiers.storage != StorageClass::Extern && !isStatic) ||
      (isStatic && !IsFileScope()))
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.place);
  }
  Attributes all = _specifiers.attributes;
  MergeAttributes(all, Attributes(_declarator.attributes));
  MergeAttributes(all, Attributes(_declarator.ops.back().attributes));
  if (const Result<void> checked = CheckAttributes(_specifiers.attributes, AttributePlace::Declaration); !checked)
  {
    return Failure(checked.error());
  }
  if (const Result<void> checked = CheckAttributes(_declarator.attributes, AttributePlace::Declaration); !checked)
  {
    return Failure(checked.error());
  }
  if (const Result<void> checked = CheckAttributes(_declarator.ops.back().attributes, AttributePlace::FunctionSuffix); !checked)
  {
    return Failure(checked.error());
  }
  if (all.isBuiltIn && std::ranges::find(BUILT_IN_NAMES, name) == BUILT_IN_NAMES.end())
  {
    return Fault(CompileFault::BadBuiltIn, all.builtInPlace);
  }

  DeclId existing = NO_NODE;
  const auto fileFound = m_scopes[0].names.find(name);
  if (fileFound != m_scopes[0].names.end())
  {
    existing = fileFound->second;
  }
  else if (!IsFileScope())
  {
    const auto blockFound = m_blockExterns.find(name);
    if (blockFound != m_blockExterns.end())
    {
      existing = blockFound->second;
    }
  }
  if (!IsFileScope())
  {
    const auto here = CurrentScope().names.find(name);
    if (here != CurrentScope().names.end() && here->second != existing)
    {
      return Fault(CompileFault::Redeclared, _declarator.place);
    }
  }
  DeclId id = existing;
  if (existing != NO_NODE)
  {
    const Decl& previous = D(existing);
    if (previous.kind != DeclKind::Function || !T().AreCompatible(previous.type, _type) ||
        (isStatic && previous.linkage == Linkage::External))
    {
      return Fault(CompileFault::Redeclared, _declarator.place);
    }
  }
  else
  {
    id = NewDecl(DeclKind::Function, name, _type, _declarator.place);
    D(id).linkage = isStatic ? Linkage::Internal : Linkage::External;
    m_scopes[IsFileScope() ? 0 : m_scopes.size() - 1].names[name] = id;
    if (!IsFileScope())
    {
      m_blockExterns[name] = id;
    }
    ListInUnit(id);
  }
  if (!IsFileScope())
  {
    CurrentScope().names[name] = id;
  }
  if (all.isNodiscard)
  {
    D(id).isNodiscard = true;
  }
  if (all.isBuiltIn)
  {
    D(id).isBuiltIn = true;
  }
  if (all.isNoreturn || _specifiers.isNoreturn)
  {
    D(id).isNoreturn = true;
  }
  if (const Result<void> operation = SetOperation(id, _specifiers, _declarator); !operation)
  {
    return Failure(operation.error());
  }
  return id;
}

Result<DeclId> ParserState::DeclareObject(const Specifiers& _specifiers, const Declarator& _declarator, TypeId _type, bool _hasInitializer)
{
  if (!_declarator.hasName)
  {
    return Fault(CompileFault::ExpectedToken, _declarator.place);
  }
  const std::string_view name = _declarator.name;
  const StorageClass storage = _specifiers.storage;
  if (_specifiers.isInline || _specifiers.isNoreturn || (_specifiers.isConstexpr && storage == StorageClass::Extern))
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.place);
  }
  if (IsFileScope() && (storage == StorageClass::Auto || storage == StorageClass::Register))
  {
    return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.storagePlace);
  }
  Attributes all = _specifiers.attributes;
  MergeAttributes(all, Attributes(_declarator.attributes));
  if (const Result<void> checked = CheckAttributes(all, AttributePlace::Declaration); !checked)
  {
    return Failure(checked.error());
  }
  if (all.isNodiscard)
  {
    return Fault(CompileFault::BadAttribute, all.nodiscardPlace);
  }
  if (all.isBuiltIn)
  {
    return Fault(CompileFault::BadAttribute, all.builtInPlace);
  }
  if (T().IsVoid(_type))
  {
    return Fault(CompileFault::IncompleteType, _declarator.place);
  }
  TypeId type = _type;
  if (_specifiers.isConstexpr)
  {
    const TypeKind kind = T().KindOf(type);
    if (!T().IsArithmetic(type) && kind != TypeKind::Pointer)
    {
      return Fault(CompileFault::NotSupportedYet, _specifiers.constexprPlace);
    }
    if (!_hasInitializer)
    {
      return Fault(CompileFault::BadInitializer, _declarator.place);
    }
    type = T().Qualified(type, QUALIFIER_CONST);
  }

  DeclId id = NO_NODE;
  if (IsFileScope())
  {
    // A file-scope constexpr object has internal linkage, as `static` has (C23 6.2.2).
    const bool isStatic = storage == StorageClass::Static || _specifiers.isConstexpr;
    const auto found = m_scopes[0].names.find(name);
    if (found != m_scopes[0].names.end())
    {
      const Decl& previous = D(found->second);
      if (previous.kind != DeclKind::Object || !T().AreCompatible(previous.type, type) ||
          (isStatic && previous.linkage == Linkage::External))
      {
        return Fault(CompileFault::Redeclared, _declarator.place);
      }
      if (_hasInitializer && previous.initializer != NO_NODE)
      {
        return Fault(CompileFault::Redefined, _declarator.place);
      }
      id = found->second;
      const Type previousType = T().Get(previous.type);
      if (previousType.kind == TypeKind::Array && previousType.count == ARRAY_COUNT_UNKNOWN)
      {
        D(id).type = type;
      }
    }
    else
    {
      id = NewDecl(DeclKind::Object, name, type, _declarator.place);
      D(id).linkage = isStatic ? Linkage::Internal : Linkage::External;
      D(id).hasStaticStorage = true;
      m_scopes[0].names[name] = id;
      ListInUnit(id);
    }
    D(id).isConstexpr = D(id).isConstexpr || _specifiers.isConstexpr;
    if (_hasInitializer || storage != StorageClass::Extern)
    {
      if (!D(id).isDefined)
      {
        D(id).isDefined = true;
        D(id).definitionPlace = _declarator.place;
      }
      if (!_hasInitializer && std::ranges::find(m_tentative, id) == m_tentative.end())
      {
        m_tentative.push_back(id);
      }
    }
    return id;
  }

  const auto here = CurrentScope().names.find(name);
  if (storage == StorageClass::Extern)
  {
    if (_hasInitializer)
    {
      return Fault(CompileFault::BadInitializer, _declarator.place);
    }
    DeclId existing = NO_NODE;
    const auto fileFound = m_scopes[0].names.find(name);
    if (fileFound != m_scopes[0].names.end())
    {
      existing = fileFound->second;
    }
    else if (const auto blockFound = m_blockExterns.find(name); blockFound != m_blockExterns.end())
    {
      existing = blockFound->second;
    }
    if ((here != CurrentScope().names.end() && here->second != existing))
    {
      return Fault(CompileFault::Redeclared, _declarator.place);
    }
    if (existing != NO_NODE)
    {
      const Decl& previous = D(existing);
      if (previous.kind != DeclKind::Object || !T().AreCompatible(previous.type, type))
      {
        return Fault(CompileFault::Redeclared, _declarator.place);
      }
      id = existing;
    }
    else
    {
      id = NewDecl(DeclKind::Object, name, type, _declarator.place);
      D(id).linkage = Linkage::External;
      D(id).hasStaticStorage = true;
      m_blockExterns[name] = id;
      ListInUnit(id);
    }
    CurrentScope().names[name] = id;
    return id;
  }
  if (here != CurrentScope().names.end())
  {
    return Fault(CompileFault::Redeclared, _declarator.place);
  }
  id = NewDecl(DeclKind::Object, name, type, _declarator.place);
  D(id).isConstexpr = _specifiers.isConstexpr;
  D(id).isMaybeUnused = all.isMaybeUnused;
  CurrentScope().names[name] = id;
  if (storage == StorageClass::Static)
  {
    D(id).hasStaticStorage = true;
    D(id).isDefined = true;
    D(id).definitionPlace = _declarator.place;
    ListInUnit(id);
  }
  else
  {
    m_program.locals.push_back(id);
    if (storage == StorageClass::Register)
    {
      m_registerDecls.insert(id);
    }
  }
  if (!_hasInitializer && !T().IsComplete(type))
  {
    return Fault(CompileFault::IncompleteType, _declarator.place);
  }
  return id;
}

Result<void> ParserState::ParseDeclaration(std::vector<StmtId>* _statements, Attributes _leading)
{
  if (IsWord("static_assert") || IsWord("_Static_assert"))
  {
    return ParseStaticAssert();
  }
  const std::size_t pendingBase = m_pendingSizes.size();
  if (IsAttributeStart())
  {
    Result<Attributes> more = ParseAttributeSequence();
    if (!more)
    {
      return Failure(more.error());
    }
    MergeAttributes(_leading, std::move(*more));
  }
  if (_leading.any && IsPunct(Punctuator::Semicolon))
  {
    if (const Result<void> checked = CheckAttributes(_leading, AttributePlace::Other); !checked)
    {
      return checked;
    }
    Take();
    return {};
  }
  Result<Specifiers> parsed = ParseSpecifiers(SpecifierContext::Declaration);
  if (!parsed)
  {
    return Failure(parsed.error());
  }
  Specifiers specifiers = std::move(*parsed);
  MergeAttributes(_leading, std::move(specifiers.attributes));
  specifiers.attributes = std::move(_leading);
  if (specifiers.infersType)
  {
    return ParseInferredDeclaration(specifiers, _statements);
  }
  if (IsPunct(Punctuator::Semicolon))
  {
    Take();
    return {};
  }
  const Result<TypeId> base = BaseType(specifiers);
  if (!base)
  {
    return Failure(base.error());
  }
  const bool isFileScope = IsFileScope();
  bool isFirst = true;
  while (true)
  {
    const Result<Declarator> declarator = ParseDeclarator(false);
    if (!declarator)
    {
      return Failure(declarator.error());
    }
    const Result<TypeId> type = ApplyDeclarator(*base, *declarator, false);
    if (!type)
    {
      return Failure(type.error());
    }
    const std::vector<ExprId> sizes = TakeSizes(pendingBase);
    const bool isFunction = !declarator->ops.empty() && declarator->ops.back().kind == OpKind::Function;
    if (const Result<void> checked = CheckVariablyModifiedDeclaration(specifiers, *type, isFunction, declarator->place); !checked)
    {
      return checked;
    }
    if (isFirst && isFunction && IsPunct(Punctuator::LeftBrace) && specifiers.storage != StorageClass::Typedef)
    {
      if (!isFileScope)
      {
        return FaultHere(CompileFault::UnexpectedToken);
      }
      return ParseFunctionDefinition(specifiers, *declarator, *type);
    }
    isFirst = false;
    const bool hasInitializer = IsPunct(Punctuator::Equal);
    if (specifiers.storage == StorageClass::Typedef || isFunction)
    {
      if (hasInitializer)
      {
        return FaultHere(CompileFault::BadInitializer);
      }
    }
    Result<DeclId> id = Fault(CompileFault::None, declarator->place);
    if ((specifiers.storage == StorageClass::Typedef || isFunction) && specifiers.hasAlignas)
    {
      return Fault(CompileFault::BadDeclarationSpecifiers, specifiers.alignasPlace);
    }
    if (specifiers.storage == StorageClass::Typedef)
    {
      Attributes all = specifiers.attributes;
      MergeAttributes(all, Attributes(declarator->attributes));
      if (const Result<void> checked = CheckAttributes(all, AttributePlace::Declaration); !checked)
      {
        return checked;
      }
      if (all.isNodiscard || all.isBuiltIn)
      {
        return Fault(CompileFault::BadAttribute, all.any ? all.place : declarator->place);
      }
      id = DeclareTypedef(*declarator, *type);
    }
    else if (isFunction)
    {
      id = DeclareFunction(specifiers, *declarator, *type);
    }
    else
    {
      const bool isAutomatic = !IsFileScope() && specifiers.storage != StorageClass::Static && specifiers.storage != StorageClass::Extern;
      if (const Result<void> aligned = CheckAlignas(specifiers, *type, isAutomatic); !aligned)
      {
        return aligned;
      }
      id = DeclareObject(specifiers, *declarator, *type, hasInitializer);
      if (id && specifiers.alignBytes > T().AlignOf(*type))
      {
        D(*id).alignBytes = std::max(D(*id).alignBytes, specifiers.alignBytes);
      }
    }
    if (!id)
    {
      return Failure(id.error());
    }
    NoteVariablyModified(*type);
    if (hasInitializer)
    {
      if (const Result<void> initializer = ParseInitializer(*id); !initializer)
      {
        return initializer;
      }
    }
    ListSizes(_statements, sizes);
    ListDeclaration(_statements, *id, declarator->place);
    if (!IsPunct(Punctuator::Comma))
    {
      break;
    }
    Take();
  }
  const Result<Place> semicolon = Expect(Punctuator::Semicolon);
  if (!semicolon)
  {
    return Failure(semicolon.error());
  }
  return {};
}

void ParserState::ListDeclaration(std::vector<StmtId>* _statements, DeclId _decl, const Place& _place)
{
  // An automatic object is a statement where it is declared, which sets it up; anything else holds its place.
  if (_statements == nullptr)
  {
    return;
  }
  const Decl& decl = D(_decl);
  if (decl.kind == DeclKind::Object && !decl.hasStaticStorage && !IsFileScope())
  {
    const StmtId statement = NewStmt(StmtKind::Declaration, _place);
    S(statement).decl = _decl;
    _statements->push_back(statement);
  }
  else
  {
    _statements->push_back(NewStmt(StmtKind::Null, _place));
  }
}

Result<void> ParserState::ParseInferredDeclaration(const Specifiers& _specifiers, std::vector<StmtId>* _statements)
{
  // C23 6.7.10: each declarator is a name and nothing more, with an initializer that is one expression, and the name's
  // type is that expression's after its conversion to a value, without qualifiers. One declaration infers one type.
  TypeId inferred = NO_TYPE;
  while (true)
  {
    const Result<Declarator> declarator = ParseDeclarator(false);
    if (!declarator)
    {
      return Failure(declarator.error());
    }
    if (!declarator->ops.empty() || !declarator->hasName)
    {
      return Fault(CompileFault::BadDeclarationSpecifiers, _specifiers.autoPlace);
    }
    if (!IsPunct(Punctuator::Equal))
    {
      return FaultHere(CompileFault::BadInitializer);
    }
    const Place equalsPlace = Take().place;
    if (IsPunct(Punctuator::LeftBrace))
    {
      return FaultHere(CompileFault::BadInitializer);
    }
    m_inferredName = declarator->name;
    const Result<ExprId> raw = ParseAssignment();
    m_inferredName = {};
    if (!raw)
    {
      return Failure(raw.error());
    }
    const Result<ExprId> value = Value(*raw);
    if (!value)
    {
      return Failure(value.error());
    }
    TypeId type = T().Unqualified(E(*value).type);
    if (T().Get(type).kind == TypeKind::Function)
    {
      type = T().PointerTo(type);
    }
    if (T().KindOf(type) == TypeKind::Void || !T().IsComplete(type))
    {
      return Fault(CompileFault::BadInitializer, E(*raw).place);
    }
    if (inferred != NO_TYPE && type != inferred)
    {
      return Fault(CompileFault::IncompatibleTypes, E(*raw).place);
    }
    inferred = type;
    const TypeId declared = T().Qualified(type, _specifiers.qualifiers);
    if (const Result<void> checked = CheckVariablyModifiedDeclaration(_specifiers, declared, false, declarator->place); !checked)
    {
      return checked;
    }
    const bool isAutomatic = !IsFileScope() && _specifiers.storage != StorageClass::Static && _specifiers.storage != StorageClass::Extern;
    if (const Result<void> aligned = CheckAlignas(_specifiers, declared, isAutomatic); !aligned)
    {
      return aligned;
    }
    const Result<DeclId> id = DeclareObject(_specifiers, *declarator, declared, true);
    if (!id)
    {
      return Failure(id.error());
    }
    if (_specifiers.alignBytes > T().AlignOf(declared))
    {
      D(*id).alignBytes = std::max(D(*id).alignBytes, _specifiers.alignBytes);
    }
    NoteVariablyModified(declared);
    if (const Result<void> initializer = ParseInitializer(*id, false, *raw, equalsPlace); !initializer)
    {
      return initializer;
    }
    ListDeclaration(_statements, *id, declarator->place);
    if (!IsPunct(Punctuator::Comma))
    {
      break;
    }
    Take();
  }
  const Result<Place> semicolon = Expect(Punctuator::Semicolon);
  if (!semicolon)
  {
    return Failure(semicolon.error());
  }
  return {};
}

Result<void> ParserState::ParseFunctionDefinition(const Specifiers& _specifiers, const Declarator& _declarator, TypeId _type)
{
  const DeclaratorOp& op = _declarator.ops.back();
  const Result<DeclId> declared = DeclareFunction(_specifiers, _declarator, _type);
  if (!declared)
  {
    return Failure(declared.error());
  }
  const DeclId id = *declared;
  if (D(id).body != NO_NODE)
  {
    return Fault(CompileFault::Redefined, _declarator.place);
  }
  if (D(id).isBuiltIn)
  {
    return Fault(CompileFault::BadBuiltIn, _declarator.place);
  }
  const TypeId returnType = T().Get(_type).target;
  if (!T().IsVoid(returnType) && !T().IsComplete(returnType))
  {
    return Fault(CompileFault::IncompleteType, _declarator.place);
  }
  for (const ParameterInfo& parameter : op.parameters)
  {
    if (!T().IsComplete(parameter.type))
    {
      return Fault(CompileFault::IncompleteType, parameter.place);
    }
    if (parameter.hasUnsizedArray)
    {
      return Fault(CompileFault::BadArraySize, parameter.place); // `[*]` is for a declaration that is not a definition
    }
  }
  PushScope();
  const std::uint32_t parameterFirst = static_cast<std::uint32_t>(m_program.parameters.size());
  for (const ParameterInfo& parameter : op.parameters)
  {
    const DeclId parameterId = parameter.decl;
    m_program.parameters.push_back(parameterId);
    if (!parameter.name.empty())
    {
      if (CurrentScope().names.contains(parameter.name))
      {
        return Fault(CompileFault::Redeclared, parameter.place);
      }
      CurrentScope().names[parameter.name] = parameterId;
    }
    if (parameter.isRegister)
    {
      m_registerDecls.insert(parameterId);
    }
  }
  const std::uint32_t localFirst = static_cast<std::uint32_t>(m_program.locals.size());
  // The counts of the variable length array types among the parameters are saved on entry, in the order of the
  // parameters: the function's first statements.
  std::vector<StmtId> entry;
  for (const ParameterInfo& parameter : op.parameters)
  {
    for (const ExprId size : parameter.sizes)
    {
      m_program.locals.push_back(E(E(size).first).decl);
    }
    ListSizes(&entry, parameter.sizes);
  }
  m_function = FunctionContext{};
  m_function.isActive = true;
  m_function.returnType = T().Unqualified(returnType);
  m_function.recoveriesAtStart = m_recoveryCount;
  const std::size_t recoveriesBefore = m_recoveryCount;
  const Result<StmtId> parsed = ParseCompound(false);
  if (!parsed)
  {
    return Failure(parsed.error());
  }
  StmtId body = *parsed;
  if (!entry.empty())
  {
    entry.push_back(body);
    body = SingleStatement(entry, _declarator.place);
  }
  WarnUnused(CurrentScope());
  PopScope();
  const Place firstUndefined = [&]()
  {
    Place place;
    std::uint32_t best = std::numeric_limits<std::uint32_t>::max();
    for (const auto& [labelName, info] : m_function.labels)
    {
      if (!info.isDefined && info.number < best)
      {
        best = info.number;
        place = info.firstUse;
      }
    }
    return place;
  }();
  // A label is defined in a statement an error skipped as often as not: a body with an error is not asked for them.
  if (firstUndefined.file != NO_FILE && recoveriesBefore == m_recoveryCount)
  {
    return Fault(CompileFault::BadJump, firstUndefined);
  }
  Decl& function = D(id);
  function.body = body;
  function.parameterFirst = parameterFirst;
  function.parameterCount = static_cast<std::uint32_t>(op.parameters.size());
  function.localFirst = localFirst;
  function.localCount = static_cast<std::uint32_t>(m_program.locals.size()) - localFirst;
  function.labelCount = static_cast<std::uint32_t>(m_function.labels.size());
  function.isDefined = true;
  function.definitionPlace = _declarator.place;
  m_function = FunctionContext{};
  return {};
}

} // namespace Neuron::NccCore
