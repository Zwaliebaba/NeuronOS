// Encoding/Layout.h
//
// What every record's encoding is made of (ADR-043). A record states its layout and its rules once, in one function
// template that is run by two classes: LayoutWriter turns a value into bytes, and LayoutReader bytes into a value.
// So the two can't disagree about an order, a width or a rule.
//
//   template <class Archive>
//   void Describe(Archive& _archive, typename Archive::template Field<ItemLink>& _link) noexcept
//   {
//     _archive.U64(_link.number);
//     _archive.Hash(_link.hash);
//     _archive.Require((_link.number == 0) == IsZero(_link.hash), EncodingFault::BadLink);
//   }
//
// Both stop at the first fault and keep it: a step after it does nothing, so a description runs to its end without
// asking after each step. Numbers are little-endian and nothing is padded (AGENTS.md R21). A number that says which
// of several things follows, a flag and a count are always checked, so a value has one spelling.
//
// This header is for the .cpp files of Encoding. Whoever uses a record includes the record's own header.
#pragma once

#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/ByteWriter.h"
#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// The kind, mode or role `Number` is, when it is numbered from 1 without a gap to its last enumerator. The primary
/// template is left undefined, so that a number without a stated end does not compile.
template <class Number> struct LastNumber;

/// An element of a list before it is read. A number that has a stated list starts as one of that list, never as zero.
template <class Element> [[nodiscard]] Element Unread() noexcept
{
  if constexpr (std::is_enum_v<Element>)
  {
    return LastNumber<Element>::VALUE;
  }
  else
  {
    return Element{};
  }
}

/// A record or a part of one that is described by a Describe of its own. A part with no field has no bytes.
template <class Archive, class Part> void DescribePart(Archive& _archive, Part& _part) noexcept
{
  if constexpr (!std::is_empty_v<Part>)
  {
    Describe(_archive, _part);
  }
}

class LayoutWriter
{
public:
  /// How a description names a field: here it is only read.
  template <class Value> using Field = const Value;

  static constexpr bool IS_READER = false;

  explicit LayoutWriter(std::size_t _maxBytes) noexcept
    : m_writer(_maxBytes)
  {
  }

  void Require(bool _holds, EncodingFault _fault) noexcept
  {
    if (!_holds && m_fault == EncodingFault::None)
    {
      m_fault = _fault;
    }
  }

  void U8(std::uint8_t _value) noexcept
  {
    m_writer.WriteU8(_value);
  }
  void U16(std::uint16_t _value) noexcept
  {
    m_writer.WriteU16(_value);
  }
  void U32(std::uint32_t _value) noexcept
  {
    m_writer.WriteU32(_value);
  }
  void U64(std::uint64_t _value) noexcept
  {
    m_writer.WriteU64(_value);
  }
  void Hash(const Crypto::Hash256& _value) noexcept
  {
    m_writer.WriteBytes(_value);
  }
  void Flag(bool _value) noexcept
  {
    U8(_value ? 1 : 0);
  }

  template <class Number> void Enumerated(Number _value) noexcept
  {
    static_assert(std::to_underlying(LastNumber<Number>::VALUE) < 256);
    const auto number = std::to_underlying(_value);
    Require(number >= 1 && number <= std::to_underlying(LastNumber<Number>::VALUE), EncodingFault::UnknownNumber);
    U8(static_cast<std::uint8_t>(number));
  }

  /// A length of four bytes, and the bytes.
  void Bytes(const std::vector<std::uint8_t>& _bytes, std::size_t _minBytes, std::size_t _maxBytes) noexcept
  {
    Require(_bytes.size() >= _minBytes && _bytes.size() <= _maxBytes, EncodingFault::SizeOutOfRange);
    if (m_fault == EncodingFault::None)
    {
      U32(static_cast<std::uint32_t>(_bytes.size()));
      m_writer.WriteBytes(_bytes);
    }
  }

  /// The last bytes of a record, which have no length of their own.
  void Rest(std::span<const std::uint8_t> _bytes, std::size_t _minBytes, std::size_t _maxBytes) noexcept
  {
    Require(_bytes.size() >= _minBytes && _bytes.size() <= _maxBytes, EncodingFault::SizeOutOfRange);
    if (m_fault == EncodingFault::None)
    {
      m_writer.WriteBytes(_bytes);
    }
  }

  /// A count of four bytes, and each element as `_describe` lays it out.
  template <class Element, class Fn>
  void List(const std::vector<Element>& _list, std::size_t _minCount, std::size_t _maxCount, const Fn& _describe) noexcept
  {
    Require(_list.size() >= _minCount && _list.size() <= _maxCount, EncodingFault::CountOutOfRange);
    if (m_fault == EncodingFault::None)
    {
      U32(static_cast<std::uint32_t>(_list.size()));
    }
    for (const Element& element : _list)
    {
      if (m_fault != EncodingFault::None)
      {
        return;
      }
      _describe(element);
    }
  }

  /// A flag, and the value where the flag is 1.
  template <class Value, class Fn> void Optional(const std::optional<Value>& _value, const Fn& _describe) noexcept
  {
    Flag(_value.has_value());
    if (_value)
    {
      _describe(*_value);
    }
  }

  /// A value that is there exactly when what came before it says so, and has no flag of its own.
  template <class Value, class Fn> void Implied(const std::optional<Value>& _value, bool _isThere, const Fn& _describe) noexcept
  {
    Require(_value.has_value() == _isThere, EncodingFault::Contradiction);
    if (_value && _isThere)
    {
      _describe(*_value);
    }
  }

  /// Which alternative a choice holds, numbered from 1 in the order they are listed.
  template <class... Parts> void ChoiceNumber(const std::variant<Parts...>& _choice) noexcept
  {
    static_assert(sizeof...(Parts) < 256);
    U8(static_cast<std::uint8_t>(_choice.index() + 1));
  }

  template <class... Parts> void ChoiceBody(const std::variant<Parts...>& _choice) noexcept
  {
    (DescribeIfHeld(std::get_if<Parts>(&_choice)), ...);
  }

  [[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> Finish() noexcept
  {
    Require(!m_writer.Failed(), EncodingFault::TooLarge);
    if (m_fault != EncodingFault::None)
    {
      return std::unexpected(m_fault);
    }
    return m_writer.TakeBytes();
  }

private:
  template <class Part> void DescribeIfHeld(const Part* _part) noexcept
  {
    if (_part != nullptr)
    {
      DescribePart(*this, *_part);
    }
  }

  CoreLibrary::ByteWriter m_writer;
  EncodingFault m_fault = EncodingFault::None;
};

class LayoutReader
{
public:
  /// How a description names a field: here it is filled in.
  template <class Value> using Field = Value;

  static constexpr bool IS_READER = true;

  explicit LayoutReader(std::span<const std::uint8_t> _bytes) noexcept
    : m_reader(_bytes)
  {
  }

  void Require(bool _holds, EncodingFault _fault) noexcept
  {
    if (!_holds && m_fault == EncodingFault::None)
    {
      m_fault = _fault;
    }
  }

  void U8(std::uint8_t& _outValue) noexcept
  {
    if (m_fault == EncodingFault::None)
    {
      Require(m_reader.ReadU8(_outValue), EncodingFault::Truncated);
    }
  }
  void U16(std::uint16_t& _outValue) noexcept
  {
    if (m_fault == EncodingFault::None)
    {
      Require(m_reader.ReadU16(_outValue), EncodingFault::Truncated);
    }
  }
  void U32(std::uint32_t& _outValue) noexcept
  {
    if (m_fault == EncodingFault::None)
    {
      Require(m_reader.ReadU32(_outValue), EncodingFault::Truncated);
    }
  }
  void U64(std::uint64_t& _outValue) noexcept
  {
    if (m_fault == EncodingFault::None)
    {
      Require(m_reader.ReadU64(_outValue), EncodingFault::Truncated);
    }
  }
  void Hash(Crypto::Hash256& _outValue) noexcept
  {
    const std::span<const std::uint8_t> bytes = Take(Crypto::HASH256_BYTES);
    if (bytes.size() == _outValue.size())
    {
      for (std::size_t index = 0; index < _outValue.size(); ++index)
      {
        _outValue[index] = bytes[index];
      }
    }
  }
  void Flag(bool& _outValue) noexcept
  {
    std::uint8_t number = 0;
    U8(number);
    Require(number <= 1, EncodingFault::UnknownNumber);
    _outValue = number == 1;
  }

  template <class Number> void Enumerated(Number& _outValue) noexcept
  {
    static_assert(std::to_underlying(LastNumber<Number>::VALUE) < 256);
    std::uint8_t number = 0;
    U8(number);
    Require(number >= 1 && number <= std::to_underlying(LastNumber<Number>::VALUE), EncodingFault::UnknownNumber);
    if (m_fault == EncodingFault::None)
    {
      _outValue = static_cast<Number>(number);
    }
  }

  void Bytes(std::vector<std::uint8_t>& _outBytes, std::size_t _minBytes, std::size_t _maxBytes) noexcept
  {
    std::uint32_t byteCount = 0;
    U32(byteCount);
    Require(byteCount >= _minBytes && byteCount <= _maxBytes, EncodingFault::SizeOutOfRange);
    // Taken from the input before anything is allocated for it (R16).
    const std::span<const std::uint8_t> bytes = Take(byteCount);
    _outBytes.assign(bytes.begin(), bytes.end());
  }

  /// A view of all that is left of the input.
  void Rest(std::span<const std::uint8_t>& _outBytes, std::size_t _minBytes, std::size_t _maxBytes) noexcept
  {
    const std::size_t byteCount = m_reader.RemainingBytes();
    Require(byteCount >= _minBytes && byteCount <= _maxBytes, EncodingFault::SizeOutOfRange);
    _outBytes = Take(byteCount);
  }

  /// The list grows as its elements are read and stops at the first fault, so it never holds more than the input
  /// had bytes for, whatever its count says (R16).
  template <class Element, class Fn>
  void List(std::vector<Element>& _outList, std::size_t _minCount, std::size_t _maxCount, const Fn& _describe) noexcept
  {
    std::uint32_t count = 0;
    U32(count);
    Require(count >= _minCount && count <= _maxCount, EncodingFault::CountOutOfRange);
    _outList.clear();
    for (std::uint32_t index = 0; index < count && m_fault == EncodingFault::None; ++index)
    {
      Element element = Unread<Element>();
      _describe(element);
      _outList.push_back(std::move(element));
    }
  }

  template <class Value, class Fn> void Optional(std::optional<Value>& _outValue, const Fn& _describe) noexcept
  {
    bool isThere = false;
    Flag(isThere);
    Implied(_outValue, isThere, _describe);
  }

  template <class Value, class Fn> void Implied(std::optional<Value>& _outValue, bool _isThere, const Fn& _describe) noexcept
  {
    _outValue.reset();
    if (_isThere && m_fault == EncodingFault::None)
    {
      _describe(_outValue.emplace());
    }
  }

  template <class... Parts> void ChoiceNumber(std::variant<Parts...>& _outChoice) noexcept
  {
    static_assert(sizeof...(Parts) < 256);
    std::uint8_t number = 0;
    U8(number);
    Require(number >= 1 && number <= sizeof...(Parts), EncodingFault::UnknownNumber);
    if (m_fault == EncodingFault::None)
    {
      std::uint8_t candidate = 0;
      (HoldIf<Parts>(_outChoice, ++candidate == number), ...);
    }
  }

  template <class... Parts> void ChoiceBody(std::variant<Parts...>& _outChoice) noexcept
  {
    (DescribeIfHeld(std::get_if<Parts>(&_outChoice)), ...);
  }

  [[nodiscard]] EncodingFault Finish() noexcept
  {
    Require(m_reader.RemainingBytes() == 0, EncodingFault::TrailingBytes);
    return m_fault;
  }

private:
  /// The next bytes of the input, or none once something is wrong.
  [[nodiscard]] std::span<const std::uint8_t> Take(std::size_t _byteCount) noexcept
  {
    std::span<const std::uint8_t> bytes;
    if (m_fault == EncodingFault::None)
    {
      Require(m_reader.ReadBytes(_byteCount, bytes), EncodingFault::Truncated);
    }
    return bytes;
  }

  template <class Part, class Choice> static void HoldIf(Choice& _outChoice, bool _isChosen) noexcept
  {
    if (_isChosen)
    {
      _outChoice = Part{};
    }
  }

  template <class Part> void DescribeIfHeld(Part* _part) noexcept
  {
    if (_part != nullptr && m_fault == EncodingFault::None)
    {
      DescribePart(*this, *_part);
    }
  }

  CoreLibrary::ByteReader m_reader;
  EncodingFault m_fault = EncodingFault::None;
};

/// A choice whose alternative follows its number at once.
template <class Archive, class Choice> void DescribeChoice(Archive& _archive, Choice& _choice) noexcept
{
  _archive.ChoiceNumber(_choice);
  _archive.ChoiceBody(_choice);
}

/// The version every record begins with. Nothing after a version this build does not know is looked at.
template <class Archive> void DescribeVersion(Archive& _archive, std::uint16_t _version) noexcept
{
  std::uint16_t version = _version;
  _archive.U16(version);
  _archive.Require(version == _version, EncodingFault::UnsupportedVersion);
}

template <class Record>
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRecord(const Record& _record, std::uint16_t _version,
                                                                                  std::size_t _maxBytes) noexcept
{
  LayoutWriter writer(_maxBytes);
  DescribeVersion(writer, _version);
  Describe(writer, _record);
  return writer.Finish();
}

template <class Record>
[[nodiscard]] std::expected<Record, EncodingFault> ReadRecord(std::span<const std::uint8_t> _bytes, std::uint16_t _version,
                                                              std::size_t _maxBytes) noexcept
{
  if (_bytes.size() > _maxBytes)
  {
    return std::unexpected(EncodingFault::TooLarge);
  }
  LayoutReader reader(_bytes);
  Record record{};
  DescribeVersion(reader, _version);
  Describe(reader, record);
  const EncodingFault fault = reader.Finish();
  if (fault != EncodingFault::None)
  {
    return std::unexpected(fault);
  }
  return record;
}

} // namespace Neuron::Encoding
