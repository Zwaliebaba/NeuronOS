// PCode/InterfaceEncoding.h
//
// The numbers of an interface's canonical encoding (Design/Components.md, "The interface's encoding"). Every number
// in the encoding is little-endian and nothing in a description or in a call's values is padded.
#pragma once

#include <cstddef>
#include <cstdint>

namespace Neuron::PCode
{

/// The one version of the encoding this tree writes and reads. Zero is never a version.
inline constexpr std::uint32_t INTERFACE_ENCODING_VERSION = 1;

/// The size of the hash that names an interface: BLAKE2b with a 32-byte result, over its description.
inline constexpr std::size_t INTERFACE_HASH_BYTES = 32;

/// The most interfaces a component can list: `calli` names one by its place, in 16 bits.
inline constexpr std::uint32_t INTERFACE_COUNT_MAX = 65536;

inline constexpr std::uint8_t STATE_COUNT_MIN = 1;
inline constexpr std::uint8_t STATE_COUNT_MAX = 254;

/// As a state after a call: the handle is closed.
inline constexpr std::uint8_t STATE_CLOSED = 255;

/// What a component does with an interface in its list.
enum class InterfaceRole : std::uint32_t
{
  Imported = 1,
  Exported = 2,
  Named = 3 // only named by another interface in the list
};

enum class LinkKind : std::uint8_t
{
  Fused = 1,
  Splittable = 2
};

enum class OperationKind : std::uint8_t
{
  Read = 1, // free of side effects
  Write = 2
};

enum class ValueShape : std::uint8_t
{
  One = 1,         // one number or handle
  Block = 2,       // a block of fixed size
  CountedArray = 3 // a pointer with a count
};

enum class ValueKind : std::uint8_t
{
  U8 = 1,
  U16 = 2,
  U32 = 3,
  U64 = 4,
  I8 = 5,
  I16 = 6,
  I32 = 7,
  I64 = 8,
  Bool = 9,
  F32 = 10,
  F64 = 11,
  Handle = 12
};

inline constexpr std::uint8_t VALUE_KIND_FIRST = 1;
inline constexpr std::uint8_t VALUE_KIND_LAST = 12;

enum class HandleMode : std::uint8_t
{
  None = 0, // the run is not a handle
  Lent = 1, // for the call
  Given = 2 // for good
};

/// The bytes one thing of this kind takes in a component's memory. A handle is a pointer whose value is its number.
[[nodiscard]] constexpr std::uint32_t MemoryBytesOf(ValueKind _kind) noexcept
{
  switch (_kind)
  {
  case ValueKind::U8:
  case ValueKind::I8:
  case ValueKind::Bool:
    return 1;
  case ValueKind::U16:
  case ValueKind::I16:
    return 2;
  case ValueKind::U32:
  case ValueKind::I32:
  case ValueKind::F32:
    return 4;
  case ValueKind::U64:
  case ValueKind::I64:
  case ValueKind::F64:
  case ValueKind::Handle:
    return 8;
  }
  return 0;
}

/// The bytes one thing of this kind takes in a call. A handle takes none: it goes in the list of handles.
[[nodiscard]] constexpr std::uint32_t CallBytesOf(ValueKind _kind) noexcept
{
  return _kind == ValueKind::Handle ? 0 : MemoryBytesOf(_kind);
}

} // namespace Neuron::PCode
