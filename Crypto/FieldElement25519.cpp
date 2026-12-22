// Crypto/FieldElement25519.cpp
#include "pch.h"
#include "Crypto/FieldElement25519.h"
#include "Crypto/ConstantTime.h"
#include "CoreLibrary/LittleEndian.h"

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t LIMB_COUNT = 10;

// Limb i is 26 bits wide where i is even and 25 where it is odd.
constexpr std::uint32_t LimbBits(std::size_t _index) noexcept
{
  return (_index % 2 == 0) ? 26u : 25u;
}

constexpr std::uint64_t LimbMask(std::size_t _index) noexcept
{
  return (std::uint64_t{1} << LimbBits(_index)) - 1u;
}

// 4p, limb by limb. Each limb is larger than any limb of a carried element, so subtracting one from it never wraps.
constexpr std::array<std::uint64_t, LIMB_COUNT> FOUR_P{0xFFFFFB4, 0x7FFFFFC, 0xFFFFFFC, 0x7FFFFFC, 0xFFFFFFC,
                                                       0x7FFFFFC, 0xFFFFFFC, 0x7FFFFFC, 0xFFFFFFC, 0x7FFFFFC};

// Moves what each limb holds above its width into the next. What leaves the top is worth 2^255, which is 19 modulo p.
// With limbs below 2^61 going in, at most 2^36 * 19 is added to limb 0, so at most 2^15 is left on top of limb 1.
FieldElement25519 Carry(FieldElement25519 _a) noexcept
{
  std::uint64_t carry = 0;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    _a.limbs[index] += carry;
    carry = _a.limbs[index] >> LimbBits(index);
    _a.limbs[index] &= LimbMask(index);
  }
  _a.limbs[0] += carry * 19u;
  _a.limbs[1] += _a.limbs[0] >> LimbBits(0);
  _a.limbs[0] &= LimbMask(0);
  return _a;
}

FieldElement25519 SquareTimes(FieldElement25519 _a, std::size_t _count) noexcept
{
  for (std::size_t index = 0; index < _count; ++index)
  {
    _a = FieldSquare(_a);
  }
  return _a;
}

// `_a` to the power 2^250 - 1, and to the power 11 on the way.
FieldElement25519 PowerOf250Ones(const FieldElement25519& _a, FieldElement25519& _outPower11) noexcept
{
  const FieldElement25519 power2 = FieldSquare(_a);
  const FieldElement25519 power9 = FieldMultiply(SquareTimes(power2, 2), _a);
  _outPower11 = FieldMultiply(power9, power2);
  // onesN is `_a` to the power 2^N - 1, a number written as N ones.
  const FieldElement25519 ones5 = FieldMultiply(FieldSquare(_outPower11), power9);
  const FieldElement25519 ones10 = FieldMultiply(SquareTimes(ones5, 5), ones5);
  const FieldElement25519 ones20 = FieldMultiply(SquareTimes(ones10, 10), ones10);
  const FieldElement25519 ones40 = FieldMultiply(SquareTimes(ones20, 20), ones20);
  const FieldElement25519 ones50 = FieldMultiply(SquareTimes(ones40, 10), ones10);
  const FieldElement25519 ones100 = FieldMultiply(SquareTimes(ones50, 50), ones50);
  const FieldElement25519 ones200 = FieldMultiply(SquareTimes(ones100, 100), ones100);
  return FieldMultiply(SquareTimes(ones200, 50), ones50);
}

} // namespace

FieldElement25519 FieldFromBytes(std::span<const std::uint8_t, FIELD_ELEMENT_BYTES> _bytes) noexcept
{
  std::array<std::uint64_t, 4> words{};
  for (std::size_t index = 0; index < words.size(); ++index)
  {
    words[index] = CoreLibrary::LoadLe64(_bytes.data() + index * 8);
  }

  FieldElement25519 result;
  std::size_t bit = 0;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    const std::size_t word = bit / 64;
    const std::size_t shift = bit % 64;
    std::uint64_t value = words[word] >> shift;
    if (shift + LimbBits(index) > 64)
    {
      value |= words[word + 1] << (64 - shift);
    }
    result.limbs[index] = value & LimbMask(index);
    bit += LimbBits(index);
  }
  return result;
}

std::array<std::uint8_t, FIELD_ELEMENT_BYTES> FieldToBytes(const FieldElement25519& _a) noexcept
{
  // A carried element is below 2^255 + 2^45 and so below 2p: p is taken off once or not at all. It is taken off when
  // the number plus 19 reaches 2^255, and taking p off is adding 19 and dropping bit 255.
  FieldElement25519 a = Carry(_a);
  std::uint64_t carry = 19;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    carry = (a.limbs[index] + carry) >> LimbBits(index);
  }
  carry *= 19u;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    a.limbs[index] += carry;
    carry = a.limbs[index] >> LimbBits(index);
    a.limbs[index] &= LimbMask(index);
  }

  std::array<std::uint64_t, 4> words{};
  std::size_t bit = 0;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    const std::size_t word = bit / 64;
    const std::size_t shift = bit % 64;
    words[word] |= a.limbs[index] << shift;
    if (shift + LimbBits(index) > 64)
    {
      words[word + 1] |= a.limbs[index] >> (64 - shift);
    }
    bit += LimbBits(index);
  }

  std::array<std::uint8_t, FIELD_ELEMENT_BYTES> bytes{};
  for (std::size_t index = 0; index < words.size(); ++index)
  {
    CoreLibrary::StoreLe64(bytes.data() + index * 8, words[index]);
  }
  return bytes;
}

FieldElement25519 FieldAdd(const FieldElement25519& _a, const FieldElement25519& _b) noexcept
{
  FieldElement25519 result;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    result.limbs[index] = _a.limbs[index] + _b.limbs[index];
  }
  return Carry(result);
}

FieldElement25519 FieldSubtract(const FieldElement25519& _a, const FieldElement25519& _b) noexcept
{
  FieldElement25519 result;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    result.limbs[index] = _a.limbs[index] + FOUR_P[index] - _b.limbs[index];
  }
  return Carry(result);
}

FieldElement25519 FieldMultiply(const FieldElement25519& _a, const FieldElement25519& _b) noexcept
{
  // Limbs i and j meet at bit 25.5 * (i + j), rounded up for each: where both are odd the product is worth twice what
  // its place says. A term is below 2^26.01 * 2^26.01 * 2 < 2^53.1, and at most ten meet in one place.
  FieldElement25519 doubled = _b;
  for (std::size_t j = 1; j < LIMB_COUNT; j += 2)
  {
    doubled.limbs[j] *= 2u;
  }
  std::array<std::uint64_t, LIMB_COUNT * 2> places{};
  for (std::size_t i = 0; i < LIMB_COUNT; ++i)
  {
    const FieldElement25519& b = (i % 2 == 0) ? _b : doubled;
    for (std::size_t j = 0; j < LIMB_COUNT; ++j)
    {
      places[i + j] += _a.limbs[i] * b.limbs[j];
    }
  }
  // A place from 10 on is 2^255 higher than the one ten below it, which is a factor of 19. The sum stays below 2^61.
  FieldElement25519 result;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    result.limbs[index] = places[index] + places[index + LIMB_COUNT] * 19u;
  }
  return Carry(result);
}

FieldElement25519 FieldSquare(const FieldElement25519& _a) noexcept
{
  return FieldMultiply(_a, _a);
}

FieldElement25519 FieldMultiplySmall(const FieldElement25519& _a, std::uint32_t _factor) noexcept
{
  FieldElement25519 result;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    result.limbs[index] = _a.limbs[index] * _factor;
  }
  return Carry(result);
}

FieldElement25519 FieldInvert(const FieldElement25519& _a) noexcept
{
  // p - 2 = (2^250 - 1) * 2^5 + 11.
  FieldElement25519 power11;
  const FieldElement25519 ones250 = PowerOf250Ones(_a, power11);
  return FieldMultiply(SquareTimes(ones250, 5), power11);
}

FieldElement25519 FieldPowerForRoot(const FieldElement25519& _a) noexcept
{
  // (p - 5) / 8 = (2^250 - 1) * 2^2 + 1.
  FieldElement25519 power11;
  const FieldElement25519 ones250 = PowerOf250Ones(_a, power11);
  return FieldMultiply(SquareTimes(ones250, 2), _a);
}

FieldElement25519 FieldSelect(std::uint64_t _choice, const FieldElement25519& _whenOne, const FieldElement25519& _whenZero) noexcept
{
  const std::uint64_t mask = 0u - _choice;
  FieldElement25519 result;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    result.limbs[index] = (_whenOne.limbs[index] & mask) | (_whenZero.limbs[index] & ~mask);
  }
  return result;
}

void FieldConditionalSwap(std::uint64_t _choice, FieldElement25519& _a, FieldElement25519& _b) noexcept
{
  const std::uint64_t mask = 0u - _choice;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    const std::uint64_t difference = (_a.limbs[index] ^ _b.limbs[index]) & mask;
    _a.limbs[index] ^= difference;
    _b.limbs[index] ^= difference;
  }
}

bool FieldEqual(const FieldElement25519& _a, const FieldElement25519& _b) noexcept
{
  return ConstantTimeEqual(FieldToBytes(_a), FieldToBytes(_b));
}

} // namespace Neuron::Crypto
