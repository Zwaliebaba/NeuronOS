// Tools/NccCore/ParserAttributes.cpp
//
// Attributes (C23 6.7.13), and what the `nc` ones say (Design/Compiler.md, "What the compiler knows beyond a header").
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

namespace Neuron::NccCore
{

namespace
{

std::string_view Normalized(std::string_view _name) noexcept
{
  if (_name.size() > 4 && _name.starts_with("__") && _name.ends_with("__"))
  {
    return _name.substr(2, _name.size() - 4);
  }
  return _name;
}

} // namespace

void ParserState::MergeAttributes(Attributes& _into, Attributes&& _from)
{
  if (!_from.any)
  {
    return;
  }
  if (!_into.any)
  {
    _into.place = _from.place;
  }
  _into.any = true;
  if (_from.isNodiscard)
  {
    _into.isNodiscard = true;
    _into.nodiscardPlace = _from.nodiscardPlace;
  }
  if (_from.isBuiltIn)
  {
    _into.isBuiltIn = true;
    _into.builtInPlace = _from.builtInPlace;
  }
  _into.isMaybeUnused = _into.isMaybeUnused || _from.isMaybeUnused;
  _into.isFallthrough = _into.isFallthrough || _from.isFallthrough;
  _into.isNoreturn = _into.isNoreturn || _from.isNoreturn;
  if (_from.hasInterface)
  {
    _into.hasInterface = true;
    _into.linkKind = _from.linkKind;
    _into.interfacePlace = _from.interfacePlace;
  }
  if (_from.hasStates)
  {
    _into.hasStates = true;
    _into.statesType = _from.statesType;
    _into.statesPlace = _from.statesPlace;
  }
  if (_from.hasRead || _from.hasWrite)
  {
    _into.hasRead = _from.hasRead;
    _into.hasWrite = _from.hasWrite;
    _into.operationPlace = _from.operationPlace;
  }
  if (_from.hasProtocol)
  {
    _into.hasProtocol = true;
    _into.protocolPlace = _from.protocolPlace;
    for (const ProtocolMarker& marker : _from.protocol)
    {
      _into.protocol.push_back(marker);
    }
  }
  if (_from.markerKind != ParameterMarkerKind::None)
  {
    _into.markerKind = _from.markerKind;
    _into.markerPlace = _from.markerPlace;
    _into.markerNames[0] = _from.markerNames[0];
    _into.markerNames[1] = _from.markerNames[1];
    _into.markerNamePlaces[0] = _from.markerNamePlaces[0];
    _into.markerNamePlaces[1] = _from.markerNamePlaces[1];
  }
}

Result<Attributes> ParserState::ParseAttributeSequence()
{
  Attributes result;
  while (IsAttributeStart())
  {
    Take();
    Take();
    while (true)
    {
      if (IsPunct(Punctuator::RightBracket))
      {
        break;
      }
      if (IsPunct(Punctuator::Comma))
      {
        Take(); // an empty attribute
        continue;
      }
      const Result<void> one = ParseOneAttribute(result);
      if (!one)
      {
        return Failure(one.error());
      }
      if (IsPunct(Punctuator::Comma))
      {
        Take();
        continue;
      }
      break;
    }
    const Result<Place> first = Expect(Punctuator::RightBracket);
    if (!first)
    {
      return Failure(first.error());
    }
    const Result<Place> second = Expect(Punctuator::RightBracket);
    if (!second)
    {
      return Failure(second.error());
    }
  }
  return result;
}

Result<void> ParserState::ParseStandardArguments(const Token& _name)
{
  if (!IsPunct(Punctuator::LeftParenthesis))
  {
    return {};
  }
  if (_name.text != "nodiscard" && _name.text != "deprecated")
  {
    return Fault(CompileFault::BadAttribute, Peek().place);
  }
  Take();
  if (Peek().kind != TokenKind::String)
  {
    return Fault(CompileFault::BadAttribute, Peek().place);
  }
  while (Peek().kind == TokenKind::String)
  {
    Take();
  }
  return Expect(Punctuator::RightParenthesis).transform([](const Place&) {});
}

Result<void> ParserState::ParseOneAttribute(Attributes& _into)
{
  if (Peek().kind != TokenKind::Identifier)
  {
    return FaultHere(CompileFault::UnexpectedToken);
  }
  const Token head = Take();
  std::string_view prefix;
  std::string_view name = head.text;
  if (IsPunct(Punctuator::ColonColon))
  {
    prefix = name;
    Take();
    if (Peek().kind != TokenKind::Identifier)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    name = Take().text;
  }
  name = Normalized(name);
  const Place place = head.place;
  if (!_into.any)
  {
    _into.any = true;
    _into.place = place;
  }
  const Failure bad = Fault(CompileFault::BadAttribute, place);

  if (prefix.empty())
  {
    if (name == "nodiscard")
    {
      _into.isNodiscard = true;
      _into.nodiscardPlace = place;
      Token named = head;
      named.text = "nodiscard";
      return ParseStandardArguments(named);
    }
    if (name == "deprecated")
    {
      Token named = head;
      named.text = "deprecated";
      return ParseStandardArguments(named);
    }
    if (name == "maybe_unused" || name == "noreturn" || name == "_Noreturn" || name == "unsequenced" || name == "reproducible" ||
        name == "fallthrough")
    {
      if (IsPunct(Punctuator::LeftParenthesis))
      {
        return Fault(CompileFault::BadAttribute, Peek().place);
      }
      _into.isMaybeUnused = _into.isMaybeUnused || name == "maybe_unused";
      _into.isFallthrough = _into.isFallthrough || name == "fallthrough";
      _into.isNoreturn = _into.isNoreturn || name == "noreturn" || name == "_Noreturn";
      return {};
    }
    return bad;
  }
  if (prefix != "nc")
  {
    return bad;
  }

  auto noArguments = [&]() -> Result<void>
  {
    if (IsPunct(Punctuator::LeftParenthesis))
    {
      return Fault(CompileFault::BadAttribute, Peek().place);
    }
    return {};
  };
  auto openParenthesis = [&]() -> Result<void>
  {
    if (!IsPunct(Punctuator::LeftParenthesis))
    {
      return bad;
    }
    Take();
    return {};
  };
  auto closeParenthesis = [&]() -> Result<void>
  {
    if (!IsPunct(Punctuator::RightParenthesis))
    {
      return Fault(CompileFault::BadAttribute, Peek().place);
    }
    Take();
    return {};
  };

  if (name == "interface")
  {
    if (const Result<void> open = openParenthesis(); !open)
    {
      return open;
    }
    if (!IsWord("fused") && !IsWord("splittable"))
    {
      return Fault(CompileFault::BadAttribute, Peek().place);
    }
    _into.hasInterface = true;
    _into.linkKind = Take().text == "fused" ? PCode::LinkKind::Fused : PCode::LinkKind::Splittable;
    _into.interfacePlace = place;
    return closeParenthesis();
  }
  if (name == "states")
  {
    if (const Result<void> open = openParenthesis(); !open)
    {
      return open;
    }
    const Place typePlace = Peek().place;
    const Result<TypeId> type = ParseTypeName();
    if (!type)
    {
      return Failure(type.error());
    }
    if (T().KindOf(*type) != TypeKind::Enum || !T().IsComplete(*type))
    {
      return Fault(CompileFault::BadInterface, typePlace);
    }
    _into.hasStates = true;
    _into.statesType = T().Unqualified(*type);
    _into.statesPlace = place;
    return closeParenthesis();
  }
  if (name == "read" || name == "write")
  {
    if (_into.hasRead || _into.hasWrite)
    {
      return bad;
    }
    _into.hasRead = name == "read";
    _into.hasWrite = name == "write";
    _into.operationPlace = place;
    return noArguments();
  }
  if (name == "protocol")
  {
    if (const Result<void> open = openParenthesis(); !open)
    {
      return open;
    }
    ProtocolMarker marker;
    std::uint32_t* fields[3] = {&marker.fromState, &marker.stateWhenDone, &marker.stateWhenNone};
    for (int index = 0; index < 3; ++index)
    {
      if (index > 0)
      {
        if (!IsPunct(Punctuator::Comma))
        {
          return Fault(CompileFault::BadAttribute, Peek().place);
        }
        Take();
      }
      const Place valuePlace = Peek().place;
      const Result<ConstantValue> value = ParseConstantExpression();
      if (!value)
      {
        return Failure(value.error());
      }
      const bool isNegative = T().IsSigned(value->type) && static_cast<std::int64_t>(value->value) < 0;
      if (isNegative || value->value > 0xFFFFFFFFull)
      {
        return Fault(CompileFault::BadAttribute, valuePlace);
      }
      *fields[index] = static_cast<std::uint32_t>(value->value);
    }
    _into.hasProtocol = true;
    _into.protocolPlace = place;
    _into.protocol.push_back(marker);
    return closeParenthesis();
  }
  if (name == "count" || name == "room" || name == "lend" || name == "give")
  {
    if (_into.markerKind != ParameterMarkerKind::None)
    {
      return bad;
    }
    _into.markerPlace = place;
    if (name == "lend" || name == "give")
    {
      _into.markerKind = name == "lend" ? ParameterMarkerKind::Lend : ParameterMarkerKind::Give;
      return noArguments();
    }
    if (const Result<void> open = openParenthesis(); !open)
    {
      return open;
    }
    const int names = name == "count" ? 1 : 2;
    for (int index = 0; index < names; ++index)
    {
      if (index > 0)
      {
        if (!IsPunct(Punctuator::Comma))
        {
          return Fault(CompileFault::BadAttribute, Peek().place);
        }
        Take();
      }
      if (Peek().kind != TokenKind::Identifier)
      {
        return Fault(CompileFault::BadAttribute, Peek().place);
      }
      _into.markerNamePlaces[index] = Peek().place;
      _into.markerNames[index] = Take().text;
    }
    _into.markerKind = name == "count" ? ParameterMarkerKind::Count : ParameterMarkerKind::Room;
    return closeParenthesis();
  }
  if (name == "builtin")
  {
    _into.isBuiltIn = true;
    _into.builtInPlace = place;
    return noArguments();
  }
  return bad;
}

Result<void> ParserState::CheckAttributes(const Attributes& _attributes, AttributePlace _where) const noexcept
{
  if (!_attributes.any)
  {
    return {};
  }
  if ((_attributes.hasInterface || _attributes.hasStates) && _where != AttributePlace::StructTag)
  {
    return Fault(CompileFault::BadInterface, _attributes.hasInterface ? _attributes.interfacePlace : _attributes.statesPlace);
  }
  if (_attributes.isBuiltIn && _where != AttributePlace::Declaration)
  {
    return Fault(CompileFault::BadAttribute, _attributes.builtInPlace);
  }
  if (_attributes.isNodiscard && _where == AttributePlace::Parameter)
  {
    return Fault(CompileFault::BadAttribute, _attributes.nodiscardPlace);
  }
  if ((_attributes.hasRead || _attributes.hasWrite) && _where != AttributePlace::FunctionSuffix)
  {
    return Fault(CompileFault::BadAttribute, _attributes.operationPlace);
  }
  if (_attributes.hasProtocol && (_where != AttributePlace::FunctionSuffix || (!_attributes.hasRead && !_attributes.hasWrite)))
  {
    return Fault(CompileFault::BadAttribute, _attributes.protocolPlace);
  }
  if (_attributes.markerKind != ParameterMarkerKind::None && _where != AttributePlace::Parameter)
  {
    return Fault(CompileFault::BadAttribute, _attributes.markerPlace);
  }
  return {};
}

} // namespace Neuron::NccCore
