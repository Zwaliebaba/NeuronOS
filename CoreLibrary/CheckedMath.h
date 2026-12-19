// CoreLibrary/CheckedMath.h
//
// Arithmetic on sizes that came from outside (AGENTS.md R16). Each routine says whether the exact result fits in 64
// bits, and writes it only when it does. Unsigned arithmetic wraps without complaint, and a wrapped size that then
// passes a bounds check is the bug these exist to prevent.
#pragma once

#include <cstdint>
#include <limits>

namespace Neuron::CoreLibrary
{

[[nodiscard]] constexpr bool CheckedAdd(std::uint64_t _left, std::uint64_t _right, std::uint64_t& _outSum) noexcept
{
  if (_right > std::numeric_limits<std::uint64_t>::max() - _left)
  {
    return false;
  }
  _outSum = _left + _right;
  return true;
}

[[nodiscard]] constexpr bool CheckedMultiply(std::uint64_t _left, std::uint64_t _right, std::uint64_t& _outProduct) noexcept
{
  if (_left != 0 && _right > std::numeric_limits<std::uint64_t>::max() / _left)
  {
    return false;
  }
  _outProduct = _left * _right;
  return true;
}

/// Rounds `_value` up to a multiple of `_multiple`. False when `_multiple` is zero or the result does not fit.
[[nodiscard]] constexpr bool CheckedAlignUp(std::uint64_t _value, std::uint64_t _multiple, std::uint64_t& _outAligned) noexcept
{
  if (_multiple == 0)
  {
    return false;
  }
  const std::uint64_t remainder = _value % _multiple;
  if (remainder == 0)
  {
    _outAligned = _value;
    return true;
  }
  return CheckedAdd(_value, _multiple - remainder, _outAligned);
}

} // namespace Neuron::CoreLibrary
