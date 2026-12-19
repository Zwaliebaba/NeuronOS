// Tests/PCodeTests/DescriptionBytes.h
//
// Small routines for writing an interface's description out as bytes in a test, field by field. They know the
// encoding's widths and nothing of its rules, so a test can write a description that breaks one.
#pragma once

#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <vector>

namespace Neuron::PCodeTests
{

using Bytes = std::vector<std::uint8_t>;

inline Bytes Join(std::initializer_list<Bytes> _parts)
{
  Bytes joined;
  for (const Bytes& part : _parts)
  {
    joined.insert(joined.end(), part.begin(), part.end());
  }
  return joined;
}

inline Bytes U8(std::uint32_t _value)
{
  return Bytes{static_cast<std::uint8_t>(_value & 0xFFu)};
}

inline Bytes U16(std::uint32_t _value)
{
  return Bytes{static_cast<std::uint8_t>(_value & 0xFFu), static_cast<std::uint8_t>((_value >> 8u) & 0xFFu)};
}

inline Bytes U32(std::uint32_t _value)
{
  return Bytes{static_cast<std::uint8_t>(_value & 0xFFu), static_cast<std::uint8_t>((_value >> 8u) & 0xFFu),
               static_cast<std::uint8_t>((_value >> 16u) & 0xFFu), static_cast<std::uint8_t>((_value >> 24u) & 0xFFu)};
}

/// A name: its length in one byte, then its bytes.
inline Bytes Name(std::string_view _name)
{
  Bytes bytes = U8(static_cast<std::uint32_t>(_name.size()));
  for (const char character : _name)
  {
    bytes.push_back(static_cast<std::uint8_t>(character));
  }
  return bytes;
}

/// The start of a description, up to and including the interface's name. Named hashes, if any, follow it.
inline Bytes Start(std::uint32_t _version, std::uint32_t _linkKind, std::uint32_t _stateCount, std::uint32_t _operationCount,
                   std::uint32_t _namedInterfaceCount, std::string_view _name)
{
  return Join({U32(_version), U8(_linkKind), U8(_stateCount), U16(_operationCount), U8(_namedInterfaceCount), Name(_name)});
}

/// The start of an operation, up to its protocol: name, kind, and the counts of parameters and results.
inline Bytes Operation(std::string_view _name, std::uint32_t _kind, std::uint32_t _parameterCount, std::uint32_t _resultCount)
{
  return Join({Name(_name), U8(_kind), U8(_parameterCount), U8(_resultCount)});
}

/// One state's entry in an operation's protocol.
inline Bytes Step(std::uint32_t _allowed, std::uint32_t _stateWhenDone, std::uint32_t _stateWhenNone)
{
  return Join({U8(_allowed), U8(_stateWhenDone), U8(_stateWhenNone)});
}

/// The start of a value, up to its runs.
inline Bytes Value(std::uint32_t _shape, std::uint32_t _elementBytes, std::uint32_t _runCount)
{
  return Join({U8(_shape), U32(_elementBytes), U16(_runCount)});
}

inline Bytes Run(std::uint32_t _kind, std::uint32_t _handleMode, std::uint32_t _handleInterface, std::uint32_t _count,
                 std::uint32_t _placeBytes)
{
  return Join({U8(_kind), U8(_handleMode), U16(_handleInterface), U32(_count), U32(_placeBytes)});
}

/// One number of a kind: a whole value.
inline Bytes One(std::uint32_t _kind)
{
  return Join({Value(1, 0, 1), Run(_kind, 0, 0, 1, 0)});
}

/// Thirty-two bytes that stand for a hash, all the same.
inline Bytes Hash(std::uint32_t _fill)
{
  return Bytes(32, static_cast<std::uint8_t>(_fill & 0xFFu));
}

} // namespace Neuron::PCodeTests
