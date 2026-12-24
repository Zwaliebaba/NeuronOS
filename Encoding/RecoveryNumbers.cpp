// Encoding/RecoveryNumbers.cpp
#include "pch.h"
#include "Encoding/RecoveryNumbers.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <span>
#include <vector>

namespace Neuron::Encoding
{
namespace
{

constexpr std::string_view SIGNS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr std::size_t SIGN_BITS = 5;
constexpr std::size_t GROUP_SIGNS = 5;
constexpr std::size_t SIGNS_MAX = IDENTITY_NUMBER_SIGNS;
// The field of 32 elements as polynomials over one bit, modulo x^5 + x^2 + 1.
constexpr std::uint8_t FIELD_OVERFLOW = 0x20;
constexpr std::uint8_t FIELD_MODULUS = 0x25;

static_assert(SIGNS.size() == std::size_t{1} << SIGN_BITS);
static_assert(IDENTITY_NUMBER_BYTES * 8 + SIGN_BITS == IDENTITY_NUMBER_SIGNS * SIGN_BITS);
static_assert(NODE_NUMBER_BITS + SIGN_BITS == NODE_NUMBER_SIGNS * SIGN_BITS && NODE_NUMBER_BITS + 1 == NODE_NUMBER_BYTES * 8);
// Each sign counts with another power of x, and they differ for as long as there are no more than 31 of them.
static_assert(SIGNS_MAX <= 31);

/// An element of the field times x.
[[nodiscard]] constexpr std::uint8_t TimesX(std::uint8_t _element) noexcept
{
  const auto shifted = static_cast<std::uint8_t>(_element << 1U);
  return (shifted & FIELD_OVERFLOW) != 0 ? static_cast<std::uint8_t>(shifted ^ FIELD_MODULUS) : shifted;
}

/// The sign that goes last. Counted from the end, the check itself is times 1 and each sign before it times the next
/// power of x, and all of them sum to zero. One wrong sign changes one term. Two neighbors that change places, the
/// last sign and the check among them, change the sum by their difference times the difference of two powers. Neither
/// is zero, so both are always caught.
[[nodiscard]] constexpr std::uint8_t CheckOf(std::span<const std::uint8_t> _signs) noexcept
{
  std::uint8_t sum = 0;
  for (const std::uint8_t sign : _signs)
  {
    sum = TimesX(static_cast<std::uint8_t>(sum ^ sign));
  }
  return sum;
}

/// The first `_bitCount` bits of the bytes, five at a time, the first bit of a byte being its highest.
void ToSigns(std::span<const std::uint8_t> _bytes, std::size_t _bitCount, std::span<std::uint8_t> _outSigns) noexcept
{
  for (std::size_t sign = 0; sign != _bitCount / SIGN_BITS; ++sign)
  {
    std::uint8_t value = 0;
    for (std::size_t bit = sign * SIGN_BITS; bit != (sign + 1) * SIGN_BITS; ++bit)
    {
      value = static_cast<std::uint8_t>((std::uint32_t{value} << 1U) | ((std::uint32_t{_bytes[bit / 8]} >> (7U - bit % 8U)) & 1U));
    }
    _outSigns[sign] = value;
  }
}

void FromSigns(std::span<const std::uint8_t> _signs, std::span<std::uint8_t> _outBytes) noexcept
{
  std::ranges::fill(_outBytes, std::uint8_t{0});
  for (std::size_t bit = 0; bit != _signs.size() * SIGN_BITS; ++bit)
  {
    const std::uint32_t value = (std::uint32_t{_signs[bit / SIGN_BITS]} >> (SIGN_BITS - 1 - bit % SIGN_BITS)) & 1U;
    _outBytes[bit / 8] = static_cast<std::uint8_t>(std::uint32_t{_outBytes[bit / 8]} | (value << (7U - bit % 8U)));
  }
}

[[nodiscard]] std::string Written(std::span<const std::uint8_t> _bytes, std::size_t _bitCount) noexcept
{
  std::array<std::uint8_t, SIGNS_MAX> signs{};
  const std::size_t count = _bitCount / SIGN_BITS;
  ToSigns(_bytes, _bitCount, signs);
  signs[count] = CheckOf(std::span(signs).first(count));
  std::string text;
  for (std::size_t sign = 0; sign != count + 1; ++sign)
  {
    if (sign != 0 && sign % GROUP_SIGNS == 0)
    {
      text.push_back(' ');
    }
    text.push_back(SIGNS[signs[sign]]);
  }
  return text;
}

/// The value of a sign as typed, or nothing.
[[nodiscard]] std::optional<std::uint8_t> ValueOf(char _sign) noexcept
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
  return value == std::string_view::npos ? std::nullopt : std::optional(static_cast<std::uint8_t>(value));
}

/// The bytes that `_signCount` signs stand for, the last of them the check.
[[nodiscard]] bool Read(std::string_view _text, std::size_t _signCount, std::span<std::uint8_t> _outBytes) noexcept
{
  if (_text.size() > NUMBER_TEXT_BYTES_MAX)
  {
    return false;
  }
  std::array<std::uint8_t, SIGNS_MAX> signs{};
  std::size_t count = 0;
  for (const char sign : _text)
  {
    if (sign == ' ' || sign == '-')
    {
      continue;
    }
    const auto value = ValueOf(sign);
    if (!value || count == _signCount)
    {
      return false;
    }
    signs[count++] = *value;
  }
  if (count != _signCount || CheckOf(std::span(signs).first(count - 1)) != signs[count - 1])
  {
    return false;
  }
  FromSigns(std::span(signs).first(count - 1), _outBytes);
  return true;
}

} // namespace

IdentityNumber IdentityNumberOf(const Crypto::Hash256& _identity) noexcept
{
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::IdentityNumber, _identity);
  IdentityNumber number;
  std::copy_n(hash.begin(), IDENTITY_NUMBER_BYTES, number.bytes.begin());
  return number;
}

NodeNumber NodeNumberOf(const Crypto::Hash256& _nodeKeys) noexcept
{
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::NodeNumber, _nodeKeys);
  NodeNumber number;
  std::copy_n(hash.begin(), NODE_NUMBER_BYTES, number.bytes.begin());
  number.bytes.back() = static_cast<std::uint8_t>(std::uint32_t{number.bytes.back()} & 0xFEU);
  return number;
}

Crypto::Hash256 RecoveryProofOf(const IdentityNumber& _number, const Crypto::Hash256& _nodeKeys,
                                const Crypto::Hash256& _readerKeys) noexcept
{
  std::vector<std::uint8_t> bytes;
  bytes.reserve(_number.bytes.size() + _nodeKeys.size() + _readerKeys.size());
  bytes.insert(bytes.end(), _number.bytes.begin(), _number.bytes.end());
  bytes.insert(bytes.end(), _nodeKeys.begin(), _nodeKeys.end());
  bytes.insert(bytes.end(), _readerKeys.begin(), _readerKeys.end());
  return Crypto::HashOf(Crypto::HashKind::RecoveryProof, bytes);
}

std::string WriteNumberText(const IdentityNumber& _number) noexcept
{
  return Written(_number.bytes, IDENTITY_NUMBER_BYTES * 8);
}

std::string WriteNumberText(const NodeNumber& _number) noexcept
{
  return Written(_number.bytes, NODE_NUMBER_BITS);
}

std::optional<IdentityNumber> ReadIdentityNumberText(std::string_view _text) noexcept
{
  IdentityNumber number;
  return Read(_text, IDENTITY_NUMBER_SIGNS, number.bytes) ? std::optional(number) : std::nullopt;
}

std::optional<NodeNumber> ReadNodeNumberText(std::string_view _text) noexcept
{
  NodeNumber number;
  return Read(_text, NODE_NUMBER_SIGNS, number.bytes) ? std::optional(number) : std::nullopt;
}

} // namespace Neuron::Encoding
