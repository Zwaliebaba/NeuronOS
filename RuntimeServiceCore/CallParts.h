// RuntimeServiceCore/CallParts.h
//
// What the files of RuntimeCore share: reading and writing the values of a call as an app's C lays them out, and picking
// the results out of a service's answer.
#pragma once

#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceAnswer.h"
#include "Ipc/Frame.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

inline void AppendU32(std::vector<std::uint8_t>& _bytes, std::uint32_t _value) noexcept
{
  for (std::uint32_t shift = 0; shift < 32; shift += 8)
  {
    _bytes.push_back(static_cast<std::uint8_t>(_value >> shift));
  }
}

inline void AppendU64(std::vector<std::uint8_t>& _bytes, std::uint64_t _value) noexcept
{
  for (std::uint32_t shift = 0; shift < 64; shift += 8)
  {
    _bytes.push_back(static_cast<std::uint8_t>(_value >> shift));
  }
}

[[nodiscard]] inline std::uint32_t U32At(std::span<const std::uint8_t> _bytes, std::size_t _offset) noexcept
{
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < 4; ++index)
  {
    value |= static_cast<std::uint32_t>(_bytes[_offset + index]) << (8 * index);
  }
  return value;
}

[[nodiscard]] inline std::uint64_t U64At(std::span<const std::uint8_t> _bytes, std::size_t _offset) noexcept
{
  return static_cast<std::uint64_t>(U32At(_bytes, _offset)) | (static_cast<std::uint64_t>(U32At(_bytes, _offset + 4)) << 32u);
}

/// The sum, or the nearest end of what 64 bits hold.
[[nodiscard]] inline std::int64_t SaturatingAdd(std::int64_t _left, std::int64_t _right) noexcept
{
  if (_right > 0 && _left > std::numeric_limits<std::int64_t>::max() - _right)
  {
    return std::numeric_limits<std::int64_t>::max();
  }
  if (_right < 0 && _left < std::numeric_limits<std::int64_t>::min() - _right)
  {
    return std::numeric_limits<std::int64_t>::min();
  }
  return _left + _right;
}

[[nodiscard]] inline std::uint64_t After(std::uint64_t _nowNanoseconds, std::uint64_t _nanoseconds) noexcept
{
  return _nanoseconds >= Ipc::NO_DEADLINE - _nowNanoseconds ? Ipc::NO_DEADLINE - 1 : _nowNanoseconds + _nanoseconds;
}

[[nodiscard]] inline std::uint32_t DetailNumber(PCode::Detail _detail) noexcept
{
  return static_cast<std::uint32_t>(_detail);
}

/// A detail an app may see: NeuronCore's own and an interface's, and none of those the services keep to themselves.
[[nodiscard]] inline std::uint32_t DetailForApp(std::uint32_t _detail) noexcept
{
  return _detail >= static_cast<std::uint32_t>(Encoding::ServiceDetail::NotHere) && _detail < PCode::DETAIL_FIRST_OF_AN_INTERFACE ? 0
                                                                                                                                  : _detail;
}

/// The results of an answer if it has those of this kind, whatever its outcome. By value: most answers are read where
/// they are asked about, and nothing may point into one that is gone.
template <class Results, class Answer>
[[nodiscard]] std::optional<Results> ResultsOf(std::expected<Answer, Encoding::EncodingFault> _answer) noexcept
{
  if (!_answer || !_answer->results)
  {
    return std::nullopt;
  }
  Results* const results = std::get_if<Results>(&*_answer->results);
  return results == nullptr ? std::nullopt : std::optional<Results>(std::move(*results));
}

/// The results of an answer that says the call was done.
template <class Results, class Answer>
[[nodiscard]] std::optional<Results> DoneResultsOf(std::expected<Answer, Encoding::EncodingFault> _answer) noexcept
{
  if (!_answer || _answer->outcome != PCode::Outcome::Done)
  {
    return std::nullopt;
  }
  return ResultsOf<Results>(std::move(_answer));
}

} // namespace Neuron::RuntimeServiceCore
