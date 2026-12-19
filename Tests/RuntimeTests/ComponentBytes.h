// Tests/RuntimeTests/ComponentBytes.h
//
// Small routines for writing a component file out as bytes in a test, part by part. They know the file's widths and
// how its sections follow one another, and none of the verifier's rules, so a test can write a component that breaks
// one. The routines for an interface's description are those of Tests/PCodeTests/DescriptionBytes.h, written out
// again here because one suite does not include another's headers (AGENTS.md §2).
#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <vector>

namespace Neuron::RuntimeTests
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

inline void Append(Bytes& _bytes, const Bytes& _more)
{
  _bytes.insert(_bytes.end(), _more.begin(), _more.end());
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
  return Join({U16(_value & 0xFFFFu), U16(_value >> 16u)});
}

inline Bytes U64(std::uint64_t _value)
{
  return Join({U32(static_cast<std::uint32_t>(_value & 0xFFFFFFFFu)), U32(static_cast<std::uint32_t>(_value >> 32u))});
}

/// Zero bytes up to the next multiple of 8.
inline void PadToEight(Bytes& _bytes)
{
  while (_bytes.size() % 8 != 0)
  {
    _bytes.push_back(0);
  }
}

// ── An interface's description ──────────────────────────────────────────────────────────────────────────────────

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
inline Bytes Start(std::uint32_t _linkKind, std::uint32_t _stateCount, std::uint32_t _operationCount, std::uint32_t _namedInterfaceCount,
                   std::string_view _name)
{
  return Join({U32(1), U8(_linkKind), U8(_stateCount), U16(_operationCount), U8(_namedInterfaceCount), Name(_name)});
}

/// The start of an operation that is a write, up to its protocol.
inline Bytes Operation(std::string_view _name, std::uint32_t _parameterCount, std::uint32_t _resultCount)
{
  return Join({Name(_name), U8(2), U8(_parameterCount), U8(_resultCount)});
}

/// A protocol entry for a call that is allowed and leaves the handle in state 0.
inline Bytes Allowed()
{
  return Bytes{1, 0, 0};
}

inline Bytes Value(std::uint32_t _shape, std::uint32_t _elementBytes, std::uint32_t _runCount)
{
  return Join({U8(_shape), U32(_elementBytes), U16(_runCount)});
}

inline Bytes Run(std::uint32_t _kind, std::uint32_t _handleMode, std::uint32_t _handleInterface, std::uint32_t _count,
                 std::uint32_t _placeBytes)
{
  return Join({U8(_kind), U8(_handleMode), U16(_handleInterface), U32(_count), U32(_placeBytes)});
}

/// One 32-bit unsigned number: a whole value.
inline Bytes OneU32()
{
  return Join({Value(1, 0, 1), Run(3, 0, 0, 1, 0)});
}

/// An array of bytes with a count: a whole value.
inline Bytes ArrayOfU8()
{
  return Join({Value(3, 1, 1), Run(1, 0, 0, 1, 0)});
}

/// One handle, lent for the call, of this interface (0) or of the named interface at that place (from 1).
inline Bytes OneHandle(std::uint32_t _handleInterface)
{
  return Join({Value(1, 0, 1), Run(12, 1, _handleInterface, 1, 0)});
}

// ── A component file ────────────────────────────────────────────────────────────────────────────────────────────

struct InterfaceBytes
{
  std::uint32_t role = 1;
  Bytes description;
};

struct FunctionBytes
{
  std::uint32_t slotCount = 1;
  std::uint32_t parameterCount = 0;
  std::uint32_t returnsValue = 0;
  std::vector<std::uint64_t> code;
};

/// Where the parts of a file written by ComponentBytes::Build lie.
struct ComponentOffsets
{
  std::size_t interfaceSection = 0;
  std::size_t exports = 0;
  std::size_t functions = 0;
  std::size_t code = 0;
  std::size_t constants = 0;
  std::size_t memoryImage = 0;
};

/// The parts of a component, as a test states them. Build writes the file a compiler would for those parts: every
/// count and size in the header is what the parts are, and every function begins where the one before it ends.
struct ComponentBytes
{
  std::uint64_t memoryBytes = 4096;
  std::uint64_t readOnlyBytes = 0;
  std::uint64_t callAreaBytes = 0;
  std::uint64_t frameSlotCount = 1024;
  std::vector<InterfaceBytes> interfaces;
  std::vector<std::uint32_t> exports;
  std::vector<FunctionBytes> functions;
  std::vector<std::uint64_t> constants;
  Bytes memoryImage;

  [[nodiscard]] Bytes InterfaceSection() const
  {
    Bytes section = Join({U32(static_cast<std::uint32_t>(interfaces.size())), U32(0)});
    for (const InterfaceBytes& entry : interfaces)
    {
      Append(section, U32(entry.role));
      Append(section, U32(static_cast<std::uint32_t>(entry.description.size())));
      Append(section, entry.description);
      PadToEight(section);
    }
    return section;
  }

  [[nodiscard]] Bytes Build(ComponentOffsets* _outOffsets = nullptr) const
  {
    const Bytes interfaceSection = InterfaceSection();
    std::uint64_t instructionCount = 0;
    for (const FunctionBytes& function : functions)
    {
      instructionCount += function.code.size();
    }

    Bytes file{'N', 'C', 'P', 'C', 'O', 'D', 'E', 0};
    Append(file, U32(1));
    Append(file, U32(0));
    Append(file, U64(memoryBytes));
    Append(file, U64(readOnlyBytes));
    Append(file, U64(callAreaBytes));
    Append(file, U64(frameSlotCount));
    Append(file, U64(interfaceSection.size()));
    Append(file, U32(static_cast<std::uint32_t>(exports.size())));
    Append(file, U32(static_cast<std::uint32_t>(functions.size())));
    Append(file, U64(instructionCount));
    Append(file, U64(constants.size()));
    Append(file, U64(memoryImage.size()));

    ComponentOffsets offsets;
    offsets.interfaceSection = file.size();
    Append(file, interfaceSection);
    PadToEight(file);

    offsets.exports = file.size();
    for (const std::uint32_t functionNumber : exports)
    {
      Append(file, U32(functionNumber));
    }
    PadToEight(file);

    offsets.functions = file.size();
    std::uint32_t firstInstruction = 0;
    for (const FunctionBytes& function : functions)
    {
      Append(file, U32(firstInstruction));
      Append(file, U32(static_cast<std::uint32_t>(function.code.size())));
      Append(file, U32(function.slotCount));
      Append(file, U16(function.parameterCount));
      Append(file, U16(function.returnsValue));
      firstInstruction += static_cast<std::uint32_t>(function.code.size());
    }

    offsets.code = file.size();
    for (const FunctionBytes& function : functions)
    {
      for (const std::uint64_t word : function.code)
      {
        Append(file, U64(word));
      }
    }

    offsets.constants = file.size();
    for (const std::uint64_t constant : constants)
    {
      Append(file, U64(constant));
    }

    offsets.memoryImage = file.size();
    Append(file, memoryImage);
    if (_outOffsets != nullptr)
    {
      *_outOffsets = offsets;
    }
    return file;
  }
};

/// Overwrites a 32-bit number in a file that was already written.
inline void Patch32(Bytes& _file, std::size_t _offset, std::uint32_t _value)
{
  const Bytes value = U32(_value);
  for (std::size_t index = 0; index < value.size(); ++index)
  {
    _file[_offset + index] = value[index];
  }
}

/// Overwrites a 64-bit number in a file that was already written.
inline void Patch64(Bytes& _file, std::size_t _offset, std::uint64_t _value)
{
  const Bytes value = U64(_value);
  for (std::size_t index = 0; index < value.size(); ++index)
  {
    _file[_offset + index] = value[index];
  }
}

/// Overwrites a 16-bit number in a file that was already written.
inline void Patch16(Bytes& _file, std::size_t _offset, std::uint32_t _value)
{
  const Bytes value = U16(_value);
  for (std::size_t index = 0; index < value.size(); ++index)
  {
    _file[_offset + index] = value[index];
  }
}

} // namespace Neuron::RuntimeTests
