// Tests/EncodingTests/SampleValues.h
//
// The values Build/EncodingSamples.py writes, built in C++, and what the suite compares records with.
#pragma once

#include "CppUnitTest.h"
#include "Crypto/HashKind.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/RegionName.h"
#include "Encoding/SigningChain.h"
#include "PCode/ComponentShape.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::EncodingTests
{

inline constexpr std::uint64_t START_NANOSECONDS = 1'800'000'000'000'000'000u;
inline constexpr std::uint64_t HOUR_NANOSECONDS = 3'600'000'000'000u;

/// A made-up hash: 32 times one byte.
[[nodiscard]] inline Crypto::Hash256 Name(std::uint8_t _fill)
{
  Crypto::Hash256 name{};
  name.fill(_fill);
  return name;
}

[[nodiscard]] inline Encoding::PublicKey Key(std::uint32_t _algorithm, std::uint8_t _fill, std::size_t _byteCount)
{
  return {.algorithm = _algorithm, .bytes = std::vector<std::uint8_t>(_byteCount, _fill)};
}

[[nodiscard]] inline Encoding::KeyGroup RootOne()
{
  return {.keys = {Key(1, 0x31, 32)}};
}
[[nodiscard]] inline Encoding::KeyGroup RootTwo()
{
  return {.keys = {Key(1, 0x32, 32)}};
}
[[nodiscard]] inline Encoding::KeyGroup Pair()
{
  return {.keys = {Key(1, 0x33, 32), Key(7, 0x34, 48)}};
}
[[nodiscard]] inline Encoding::KeyGroup Fallback()
{
  return {.keys = {Key(2, 0x35, 32)}};
}

[[nodiscard]] inline Encoding::SigningDevice Signer()
{
  return {.device = Name(0x11), .certificate = Name(0x12)};
}
[[nodiscard]] inline Encoding::LogPosition Position()
{
  return {Name(0x21), Name(0x22)};
}
[[nodiscard]] inline Encoding::ItemLink Link(std::uint64_t _number, std::uint8_t _fill)
{
  return {.number = _number, .hash = Name(_fill)};
}

[[nodiscard]] inline Encoding::RegionName Region(std::string_view _name)
{
  return {_name.begin(), _name.end()};
}

[[nodiscard]] inline std::uint8_t HexDigit(char _digit)
{
  return static_cast<std::uint8_t>(_digit <= '9' ? _digit - '0' : _digit - 'a' + 10);
}

[[nodiscard]] inline std::vector<std::uint8_t> BytesOf(std::string_view _hex)
{
  std::vector<std::uint8_t> bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(HexDigit(_hex[index]) * 16 + HexDigit(_hex[index + 1])));
  }
  return bytes;
}

inline void RequireSameName(std::string_view _expectedHex, const Crypto::Hash256& _name)
{
  const std::vector<std::uint8_t> name(_name.begin(), _name.end());
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(BytesOf(_expectedHex) == name, L"the name differs");
}

/// The value is written as the other writer's bytes, and those bytes are read as the value.
template <class Record, class Writer, class Reader>
void RequireSample(std::string_view _hex, const Record& _value, Writer _write, Reader _read)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const std::vector<std::uint8_t> expected = BytesOf(_hex);
  const auto written = _write(_value);
  Assert::IsTrue(written.has_value(), L"the sample could not be written");
  Assert::IsTrue(*written == expected, L"the sample was written as other bytes");
  const auto read = _read(expected);
  Assert::IsTrue(read.has_value(), L"the sample could not be read");
  Assert::IsTrue(*read == _value, L"the sample was read as another value");
}

/// A component that exports one interface, with one operation that reads.
[[nodiscard]] inline PCode::ComponentShape SampleShape()
{
  return {.interfaces = {{.role = PCode::InterfaceRole::Exported,
                          .hash = Name(0x71),
                          .linkKind = PCode::LinkKind::Splittable,
                          .operations = {PCode::OperationKind::Read}}},
          .memoryBytes = 4096,
          .frameSlotCount = 64};
}

/// The same, for a record that is named by the hash of its bytes.
template <class Record, class Writer, class Reader>
void RequireSample(std::string_view _hex, std::string_view _nameHex, Crypto::HashKind _kind, const Record& _value, Writer _write,
                   Reader _read)
{
  RequireSample(_hex, _value, _write, _read);
  RequireSameName(_nameHex, Crypto::HashOf(_kind, BytesOf(_hex)));
}

/// What is there, in a test that can't go on without it.
template <class Value> [[nodiscard]] Value Require(std::optional<Value> _value)
{
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(_value.has_value(), L"a value is missing");
  return std::move(_value).value_or(Value{});
}

template <class Value> void RequireFault(Encoding::EncodingFault _expected, const std::expected<Value, Encoding::EncodingFault>& _actual)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::IsFalse(_actual.has_value(), L"what should be refused was accepted");
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_actual.error()));
}

} // namespace Neuron::EncodingTests
