// Runtime/Arithmetic.h
//
// What P-code's arithmetic instructions compute, where C++ would leave it undefined or to the machine
// (Design/Components.md, "The P-code machine", Arithmetic; AGENTS.md R27). Each routine has one result for every
// input, the same on every machine: integers are worked in unsigned types, a count is taken modulo the width before
// anything is shifted, a divisor of minus one never reaches the processor's own division, and a floating-point number
// is tested against a type's limits before it is converted.
//
// Floating point is the processor's own binary32 and binary64 arithmetic, rounding to nearest with ties to even,
// which is how a process starts and nothing in NeuronCore changes it. Two things are not left to it: a result that
// is not a number is rewritten to the one bit pattern, by its bits, and an unsigned 64-bit integer is never
// converted by an instruction of its own, because what a compiler emits for that is not the same everywhere.
#pragma once

#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace Neuron::Runtime
{

/// The one bit pattern of a result that is not a number: the quiet one, with its sign bit clear.
inline constexpr std::uint32_t NOT_A_NUMBER_BITS_32 = 0x7FC00000u;
inline constexpr std::uint64_t NOT_A_NUMBER_BITS_64 = 0x7FF8000000000000u;

/// The upper 64 bits of the 128-bit product of two unsigned numbers, from their 32-bit halves.
[[nodiscard]] constexpr std::uint64_t MultiplyHighUnsigned(std::uint64_t _left, std::uint64_t _right) noexcept
{
  constexpr std::uint64_t LOW_HALF = 0xFFFFFFFFu;
  const std::uint64_t leftLow = _left & LOW_HALF;
  const std::uint64_t leftHigh = _left >> 32u;
  const std::uint64_t rightLow = _right & LOW_HALF;
  const std::uint64_t rightHigh = _right >> 32u;

  const std::uint64_t lowLow = leftLow * rightLow;
  const std::uint64_t lowHigh = leftLow * rightHigh;
  const std::uint64_t highLow = leftHigh * rightLow;
  const std::uint64_t highHigh = leftHigh * rightHigh;

  // What the three lower products carry into the upper half. Each term is below 2^32, so the sum can't wrap.
  const std::uint64_t middle = (lowLow >> 32u) + (lowHigh & LOW_HALF) + (highLow & LOW_HALF);
  return highHigh + (lowHigh >> 32u) + (highLow >> 32u) + (middle >> 32u);
}

/// The upper 64 bits of the 128-bit product of two signed numbers, given and returned as their bits.
[[nodiscard]] constexpr std::uint64_t MultiplyHighSigned(std::uint64_t _left, std::uint64_t _right) noexcept
{
  // Read as unsigned, a negative number is 2^64 more than it is. Taking that back out of the product costs the
  // other number, once for each side that is negative, and only the upper half sees it.
  std::uint64_t high = MultiplyHighUnsigned(_left, _right);
  if ((_left >> 63u) != 0)
  {
    high -= _right;
  }
  if ((_right >> 63u) != 0)
  {
    high -= _left;
  }
  return high;
}

/// Signed division, rounded towards zero, on the bits of two numbers. The divisor is not zero: the caller has
/// stopped the instance for that. The most negative number divided by minus one wraps to itself.
template <std::unsigned_integral T> [[nodiscard]] constexpr T DivideSigned(T _dividend, T _divisor) noexcept
{
  using Signed = std::make_signed_t<T>;
  if (_divisor == std::numeric_limits<T>::max())
  {
    // By minus one: the negation, which wraps where the processor's division would trap.
    return static_cast<T>(T{0} - _dividend);
  }
  return static_cast<T>(static_cast<Signed>(_dividend) / static_cast<Signed>(_divisor));
}

/// The remainder of that division, with the sign of the dividend. The divisor is not zero.
template <std::unsigned_integral T> [[nodiscard]] constexpr T RemainderSigned(T _dividend, T _divisor) noexcept
{
  using Signed = std::make_signed_t<T>;
  if (_divisor == std::numeric_limits<T>::max())
  {
    return T{0};
  }
  return static_cast<T>(static_cast<Signed>(_dividend) % static_cast<Signed>(_divisor));
}

/// A shift count as P-code takes it: modulo the width of what is shifted.
template <std::unsigned_integral T> [[nodiscard]] constexpr std::uint32_t ShiftCount(std::uint64_t _count) noexcept
{
  return static_cast<std::uint32_t>(_count & (std::numeric_limits<T>::digits - 1u));
}

template <std::unsigned_integral T> [[nodiscard]] constexpr T ShiftLeft(T _value, std::uint64_t _count) noexcept
{
  return static_cast<T>(_value << ShiftCount<T>(_count));
}

template <std::unsigned_integral T> [[nodiscard]] constexpr T ShiftRightUnsigned(T _value, std::uint64_t _count) noexcept
{
  return static_cast<T>(_value >> ShiftCount<T>(_count));
}

/// A shift to the right that copies the sign bit, worked on the bits: the unsigned shift, with ones put in from the
/// top when the number is negative.
template <std::unsigned_integral T> [[nodiscard]] constexpr T ShiftRightSigned(T _value, std::uint64_t _count) noexcept
{
  const std::uint32_t count = ShiftCount<T>(_count);
  const bool isNegative = (_value >> (std::numeric_limits<T>::digits - 1u)) != 0;
  const T signBits = isNegative ? static_cast<T>(~(std::numeric_limits<T>::max() >> count)) : T{0};
  return static_cast<T>((_value >> count) | signBits);
}

/// The low bits of a number as a signed number of the width of `From`, widened to the width of `To`.
template <std::unsigned_integral To, std::unsigned_integral From> [[nodiscard]] constexpr To SignExtend(std::uint64_t _value) noexcept
{
  using SignedFrom = std::make_signed_t<From>;
  using SignedTo = std::make_signed_t<To>;
  return static_cast<To>(static_cast<SignedTo>(static_cast<SignedFrom>(static_cast<From>(_value))));
}

[[nodiscard]] inline float Float32Of(std::uint64_t _slot) noexcept
{
  return std::bit_cast<float>(static_cast<std::uint32_t>(_slot));
}

[[nodiscard]] inline double Float64Of(std::uint64_t _slot) noexcept
{
  return std::bit_cast<double>(_slot);
}

/// A binary32 result as a slot holds it: in the low half, with the one bit pattern if it is not a number.
[[nodiscard]] inline std::uint64_t SlotOfFloat32(float _value) noexcept
{
  constexpr std::uint32_t MAGNITUDE = 0x7FFFFFFFu;
  constexpr std::uint32_t INFINITY_BITS = 0x7F800000u;
  const std::uint32_t bits = std::bit_cast<std::uint32_t>(_value);
  return (bits & MAGNITUDE) > INFINITY_BITS ? NOT_A_NUMBER_BITS_32 : bits;
}

/// A binary64 result as a slot holds it, with the one bit pattern if it is not a number.
[[nodiscard]] inline std::uint64_t SlotOfFloat64(double _value) noexcept
{
  constexpr std::uint64_t MAGNITUDE = 0x7FFFFFFFFFFFFFFFu;
  constexpr std::uint64_t INFINITY_BITS = 0x7FF0000000000000u;
  const std::uint64_t bits = std::bit_cast<std::uint64_t>(_value);
  return (bits & MAGNITUDE) > INFINITY_BITS ? NOT_A_NUMBER_BITS_64 : bits;
}

/// An unsigned 64-bit integer as a floating-point number, rounded once, to nearest with ties to even.
template <std::floating_point F> [[nodiscard]] inline F FloatOfUnsigned64(std::uint64_t _value) noexcept
{
  if ((_value >> 63u) == 0)
  {
    return static_cast<F>(static_cast<std::int64_t>(_value));
  }
  // Too large for the signed conversion. Half of it fits, with the bit that was dropped kept as a mark that something
  // lay below, so that the one rounding sees what it would have seen. Doubling the result is exact.
  const std::uint64_t halved = (_value >> 1u) | (_value & 1u);
  const F half = static_cast<F>(static_cast<std::int64_t>(halved));
  return half + half;
}

/// Two to a power, which both formats hold exactly: a limit of an integer type as a floating-point number.
template <std::floating_point F> [[nodiscard]] constexpr F PowerOfTwo(int _exponent) noexcept
{
  F value{1};
  for (int doubled = 0; doubled < _exponent; ++doubled)
  {
    value *= F{2};
  }
  return value;
}

// Everything here that works on a floating-point number takes it to be binary32 or binary64.
static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559);

/// A quotient. A divisor of zero never reaches the processor's division, which C++ leaves undefined: zero or what
/// is not a number, divided by zero, is not a number, and anything else is infinity with the sign the two give it.
template <std::floating_point F> [[nodiscard]] inline F DivideFloat(F _dividend, F _divisor) noexcept
{
  if (_divisor != F{0})
  {
    return _dividend / _divisor;
  }
  if (std::isnan(_dividend) || _dividend == F{0})
  {
    return std::numeric_limits<F>::quiet_NaN();
  }
  return std::signbit(_dividend) != std::signbit(_divisor) ? -std::numeric_limits<F>::infinity() : std::numeric_limits<F>::infinity();
}

/// A floating-point number as a signed integer, rounded towards zero. One too large gives the largest integer, one
/// too small the smallest, and one that is not a number gives zero.
template <std::signed_integral To, std::floating_point F> [[nodiscard]] inline To SaturateToSigned(F _value) noexcept
{
  constexpr F TOO_LARGE = PowerOfTwo<F>(std::numeric_limits<To>::digits);
  if (std::isnan(_value))
  {
    return 0;
  }
  if (_value >= TOO_LARGE)
  {
    return std::numeric_limits<To>::max();
  }
  if (_value <= -TOO_LARGE)
  {
    return std::numeric_limits<To>::min();
  }
  return static_cast<To>(_value);
}

/// The same for an unsigned integer, whose smallest is zero.
template <std::unsigned_integral To, std::floating_point F> [[nodiscard]] inline To SaturateToUnsigned(F _value) noexcept
{
  constexpr F TOO_LARGE = PowerOfTwo<F>(std::numeric_limits<To>::digits);
  constexpr F SIGNED_TOO_LARGE = PowerOfTwo<F>(63);
  if (std::isnan(_value) || _value <= F{0})
  {
    return 0;
  }
  if (_value >= TOO_LARGE)
  {
    return std::numeric_limits<To>::max();
  }
  if (_value < SIGNED_TOO_LARGE)
  {
    return static_cast<To>(static_cast<std::int64_t>(_value));
  }
  // From 2^63 up, which only a 64-bit result reaches: taking 2^63 off is exact, and what is left fits the signed
  // conversion.
  return static_cast<To>(static_cast<std::uint64_t>(static_cast<std::int64_t>(_value - SIGNED_TOO_LARGE)) + (std::uint64_t{1} << 63u));
}

} // namespace Neuron::Runtime
