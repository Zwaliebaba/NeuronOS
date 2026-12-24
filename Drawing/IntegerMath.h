// Drawing/IntegerMath.h
//
// Division and roots with one stated answer. The same list has to give the same bytes in every build (ADR-121), so
// nothing in Drawing uses a floating-point number, and a division says which way it rounds.
#pragma once

#include <bit>
#include <cstdint>

namespace Neuron::Drawing
{

/// The quotient, rounded down also when `_numerator` is negative. `_denominator` is positive.
[[nodiscard]] constexpr std::int64_t FloorDivide(std::int64_t _numerator, std::int64_t _denominator) noexcept
{
  const std::int64_t quotient = _numerator / _denominator;
  return _numerator % _denominator < 0 ? quotient - 1 : quotient;
}

/// The nearest whole quotient, and the higher of two that are equally near. `_denominator` is positive.
[[nodiscard]] constexpr std::int64_t RoundDivide(std::int64_t _numerator, std::int64_t _denominator) noexcept
{
  return FloorDivide(_numerator + _denominator / 2, _denominator);
}

/// The greatest number whose square is not more than `_value`.
[[nodiscard]] constexpr std::uint64_t IntegerSquareRoot(std::uint64_t _value) noexcept
{
  std::uint64_t root = 0;
  std::uint64_t rest = _value;
  // The highest power of four that is not more than the value, and downwards from there.
  std::uint64_t bit = _value == 0 ? 0 : std::uint64_t{1} << ((static_cast<unsigned>(std::bit_width(_value)) - 1u) & ~1u);
  while (bit != 0)
  {
    if (rest >= root + bit)
    {
      rest -= root + bit;
      root = (root >> 1u) + bit;
    }
    else
    {
      root >>= 1u;
    }
    bit >>= 2u;
  }
  return root;
}

/// The smallest number whose square is at least `_value`.
[[nodiscard]] constexpr std::uint64_t SquareRootRoundedUp(std::uint64_t _value) noexcept
{
  const std::uint64_t root = IntegerSquareRoot(_value);
  return root * root == _value ? root : root + 1;
}

} // namespace Neuron::Drawing
