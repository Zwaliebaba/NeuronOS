// Encoding/FallbackKeyText.cpp
#include "pch.h"
#include "Encoding/FallbackKeyText.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/RecoveryNumbers.h"

#include <algorithm>

namespace Neuron::Encoding
{
namespace
{

constexpr std::string_view SIGNS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr std::size_t SIGN_BITS = 5;
constexpr std::size_t GROUP_SIGNS = 4;
constexpr std::size_t DATA_SIGNS = FALLBACK_LINE_SIGNS - 2;
constexpr std::size_t SPARE_BITS = DATA_SIGNS * SIGN_BITS - FALLBACK_LINE_BYTES * 8;
// The field of 32 elements as polynomials over one bit, modulo x^5 + x^2 + 1, as for the recovery numbers.
constexpr std::uint32_t FIELD_OVERFLOW = 0x20;
constexpr std::uint32_t FIELD_MODULUS = 0x25;
constexpr std::size_t FIELD_ORDER = 31;
/// What the second sum of every line of a fallback key comes to. The first comes to the line's number plus one.
constexpr std::uint8_t KIND_SUM = 0x16;

static_assert(SIGNS.size() == std::size_t{1} << SIGN_BITS);
static_assert(SPARE_BITS == 2);
// The signs of a line count with powers of x that differ, and so do their squares, while there are no more than 31.
static_assert(FALLBACK_LINE_SIGNS <= FIELD_ORDER);
static_assert(FALLBACK_LINE_COUNT < FIELD_ORDER);
static_assert(FALLBACK_LINE_TEXT_BYTES == FALLBACK_LINE_SIGNS + FALLBACK_LINE_SIGNS / GROUP_SIGNS - 1);

using Signs = std::array<std::uint8_t, FALLBACK_LINE_SIGNS>;

/// An element of the field times x. It takes the same steps for every element, since the element may be of a secret.
[[nodiscard]] constexpr std::uint8_t TimesX(std::uint8_t _element) noexcept
{
  const std::uint32_t shifted = std::uint32_t{_element} << 1U;
  return static_cast<std::uint8_t>(shifted ^ (FIELD_MODULUS & (0U - ((shifted & FIELD_OVERFLOW) >> SIGN_BITS))));
}

[[nodiscard]] constexpr std::uint8_t Times(std::uint8_t _left, std::uint8_t _right) noexcept
{
  std::uint8_t product = 0;
  for (std::size_t bit = SIGN_BITS; bit-- != 0;)
  {
    product = TimesX(product);
    product = static_cast<std::uint8_t>(product ^ (_left & (0U - ((std::uint32_t{_right} >> bit) & 1U))));
  }
  return product;
}

/// x to the power `_exponent`.
[[nodiscard]] constexpr std::uint8_t PowerOfX(std::size_t _exponent) noexcept
{
  std::uint8_t power = 1;
  for (std::size_t step = 0; step != _exponent % FIELD_ORDER; ++step)
  {
    power = TimesX(power);
  }
  return power;
}

/// One over a public element that is not zero: its 30th power.
[[nodiscard]] constexpr std::uint8_t OneOver(std::uint8_t _element) noexcept
{
  std::uint8_t power = 1;
  for (std::size_t step = 0; step != FIELD_ORDER - 1; ++step)
  {
    power = Times(power, _element);
  }
  return power;
}

struct Sums
{
  /// Each sign times the power of x of its place.
  std::uint8_t first = 0;
  /// Each sign times the square of that.
  std::uint8_t second = 0;
};

/// Any two places have powers that differ and squares that differ, so one wrong sign changes both sums, and two wrong
/// signs can't leave both as they were: that would take two columns of the sums that are multiples of each other.
[[nodiscard]] constexpr Sums SumsOf(std::span<const std::uint8_t> _signs) noexcept
{
  Sums sums;
  for (std::size_t place = 0; place != _signs.size(); ++place)
  {
    sums.first = static_cast<std::uint8_t>(sums.first ^ Times(_signs[place], PowerOfX(place)));
    sums.second = static_cast<std::uint8_t>(sums.second ^ Times(_signs[place], PowerOfX(2 * place)));
  }
  return sums;
}

[[nodiscard]] constexpr std::uint8_t FirstSumOf(std::size_t _line) noexcept
{
  return static_cast<std::uint8_t>(_line + 1);
}

/// The value of a sign as typed, or nothing.
[[nodiscard]] bool ValueOf(char _sign, std::uint8_t& _outValue) noexcept
{
  char sign = _sign >= 'a' && _sign <= 'z' ? static_cast<char>(_sign - 'a' + 'A') : _sign;
  if (sign == 'I' || sign == 'L')
  {
    sign = '1';
  }
  else if (sign == 'O')
  {
    sign = '0';
  }
  const std::size_t value = SIGNS.find(sign);
  if (value == std::string_view::npos)
  {
    return false;
  }
  _outValue = static_cast<std::uint8_t>(value);
  return true;
}

} // namespace

void WriteFallbackKeyLine(std::span<const std::uint8_t, FALLBACK_LINE_BYTES> _bytes, std::size_t _line,
                          std::span<char, FALLBACK_LINE_TEXT_BYTES> _outText) noexcept
{
  Signs signs{};
  for (std::size_t bit = 0; bit != FALLBACK_LINE_BYTES * 8; ++bit)
  {
    const std::uint32_t value = (std::uint32_t{_bytes[bit / 8]} >> (7U - bit % 8U)) & 1U;
    signs[bit / SIGN_BITS] =
      static_cast<std::uint8_t>(std::uint32_t{signs[bit / SIGN_BITS]} | (value << (SIGN_BITS - 1 - bit % SIGN_BITS)));
  }
  // The two last signs are what brings both sums to what they have to be: two equations in two unknowns, whose
  // determinant is x^(3a+1) + x^(3a+2) for the first of the two places a, and never zero.
  const Sums sums = SumsOf(std::span(signs).first(DATA_SIGNS));
  const auto first = static_cast<std::uint8_t>(sums.first ^ FirstSumOf(_line % FALLBACK_LINE_COUNT));
  const auto second = static_cast<std::uint8_t>(sums.second ^ KIND_SUM);
  constexpr std::size_t A = DATA_SIGNS;
  constexpr std::size_t B = DATA_SIGNS + 1;
  constexpr std::uint8_t ONE_OVER =
    OneOver(static_cast<std::uint8_t>(Times(PowerOfX(A), PowerOfX(2 * B)) ^ Times(PowerOfX(B), PowerOfX(2 * A))));
  signs[A] = Times(static_cast<std::uint8_t>(Times(first, PowerOfX(2 * B)) ^ Times(second, PowerOfX(B))), ONE_OVER);
  signs[B] = Times(static_cast<std::uint8_t>(Times(first, PowerOfX(2 * A)) ^ Times(second, PowerOfX(A))), ONE_OVER);
  std::size_t at = 0;
  for (std::size_t sign = 0; sign != FALLBACK_LINE_SIGNS; ++sign)
  {
    if (sign != 0 && sign % GROUP_SIGNS == 0)
    {
      _outText[at++] = ' ';
    }
    _outText[at++] = SIGNS[signs[sign]];
  }
  Crypto::SecureWipeObject(signs);
}

FallbackLineRead ReadFallbackKeyLine(std::string_view _text, std::size_t _line,
                                     std::span<std::uint8_t, FALLBACK_LINE_BYTES> _outBytes) noexcept
{
  std::ranges::fill(_outBytes, std::uint8_t{0});
  FallbackLineRead read{.verdict = FallbackLineVerdict::NotALine, .line = _line};
  if (_text.size() > FALLBACK_LINE_TYPED_BYTES_MAX || _line >= FALLBACK_LINE_COUNT)
  {
    return read;
  }
  // A recovery number has 20 or 25 signs and a check of its own, so it is never taken for a line and a line never for it.
  if (ReadIdentityNumberText(_text) || ReadNodeNumberText(_text))
  {
    read.verdict = FallbackLineVerdict::RecoveryNumber;
    return read;
  }
  Signs signs{};
  std::size_t count = 0;
  bool isLine = true;
  for (const char sign : _text)
  {
    if (sign == ' ' || sign == '-')
    {
      continue;
    }
    std::uint8_t value = 0;
    if (!ValueOf(sign, value) || count == FALLBACK_LINE_SIGNS)
    {
      isLine = false;
      break;
    }
    signs[count++] = value;
  }
  if (isLine && count == FALLBACK_LINE_SIGNS)
  {
    const Sums sums = SumsOf(signs);
    const std::uint32_t spare = std::uint32_t{signs[DATA_SIGNS - 1]} & ((1U << SPARE_BITS) - 1U);
    if (sums.second != KIND_SUM || spare != 0 || sums.first == 0 || sums.first > FALLBACK_LINE_COUNT)
    {
      read.verdict = FallbackLineVerdict::Slip;
    }
    else if (sums.first != FirstSumOf(_line))
    {
      read.verdict = FallbackLineVerdict::OtherLine;
      read.line = sums.first - std::size_t{1};
    }
    else
    {
      read.verdict = FallbackLineVerdict::Good;
      for (std::size_t bit = 0; bit != FALLBACK_LINE_BYTES * 8; ++bit)
      {
        const std::uint32_t value = (std::uint32_t{signs[bit / SIGN_BITS]} >> (SIGN_BITS - 1 - bit % SIGN_BITS)) & 1U;
        _outBytes[bit / 8] = static_cast<std::uint8_t>(std::uint32_t{_outBytes[bit / 8]} | (value << (7U - bit % 8U)));
      }
    }
  }
  Crypto::SecureWipeObject(signs);
  return read;
}

} // namespace Neuron::Encoding
