// Crypto/EcdsaP256.cpp
//
// Numbers are eight 32-bit limbs, least significant first, so that every product fits in 64 bits on any compiler.
// Arithmetic modulo p and modulo n is Montgomery's, with R = 2^256. Points are projective (X : Y : Z) and are added by
// the complete formula for a = -3 of Renes, Costello and Batina, "Complete addition formulas for prime order elliptic
// curves" (2016), Algorithm 4. It has no exception: doubling, adding a point to its negation and adding the point at
// infinity all take the same path, so a signature made to reach one of those cases is judged like any other.
//
// Nothing here is secret, so nothing here is constant time.
#include "pch.h"
#include "Crypto/EcdsaP256.h"

#include <algorithm>
#include <array>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t LIMB_COUNT = 8;
constexpr std::size_t COORDINATE_BYTES = 32;

using Number = std::array<std::uint32_t, LIMB_COUNT>;

// A modulus, and what Montgomery's arithmetic needs of it.
struct Modulus
{
  Number value;
  // R^2 mod m, which takes a number into Montgomery's form.
  Number rSquared;
  // R mod m: one, in Montgomery's form.
  Number one;
  // -m^-1 mod 2^32.
  std::uint32_t negativeInverse;
};

// SP 800-186 section 3.2.1.3.
constexpr Modulus FIELD{
  .value = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0xFFFFFFFFu},
  .rSquared = {0x00000003u, 0x00000000u, 0xFFFFFFFFu, 0xFFFFFFFBu, 0xFFFFFFFEu, 0xFFFFFFFFu, 0xFFFFFFFDu, 0x00000004u},
  .one = {0x00000001u, 0x00000000u, 0x00000000u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFEu, 0x00000000u},
  .negativeInverse = 0x00000001u};

constexpr Modulus ORDER{
  .value = {0xFC632551u, 0xF3B9CAC2u, 0xA7179E84u, 0xBCE6FAADu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0xFFFFFFFFu},
  .rSquared = {0xBE79EEA2u, 0x83244C95u, 0x49BD6FA6u, 0x4699799Cu, 0x2B6BEC59u, 0x2845B239u, 0xF3D95620u, 0x66E12D94u},
  .one = {0x039CDAAFu, 0x0C46353Du, 0x58E8617Bu, 0x43190552u, 0x00000000u, 0x00000000u, 0xFFFFFFFFu, 0x00000000u},
  .negativeInverse = 0xEE00BC4Fu};

constexpr Number CURVE_B{0x27D2604Bu, 0x3BCE3C3Eu, 0xCC53B0F6u, 0x651D06B0u, 0x769886BCu, 0xB3EBBD55u, 0xAA3A93E7u, 0x5AC635D8u};
constexpr Number BASE_X{0xD898C296u, 0xF4A13945u, 0x2DEB33A0u, 0x77037D81u, 0x63A440F2u, 0xF8BCE6E5u, 0xE12C4247u, 0x6B17D1F2u};
constexpr Number BASE_Y{0x37BF51F5u, 0xCBB64068u, 0x6B315ECEu, 0x2BCE3357u, 0x7C0F9E16u, 0x8EE7EB4Au, 0xFE1A7F9Bu, 0x4FE342E2u};

constexpr std::uint32_t Low(std::uint64_t _value) noexcept
{
  return static_cast<std::uint32_t>(_value & 0xFFFFFFFFu);
}

constexpr std::uint32_t High(std::uint64_t _value) noexcept
{
  return static_cast<std::uint32_t>(_value >> 32u);
}

Number FromBytes(std::span<const std::uint8_t, COORDINATE_BYTES> _bytes) noexcept
{
  Number number{};
  for (std::size_t index = 0; index < COORDINATE_BYTES; ++index)
  {
    const std::size_t limb = (COORDINATE_BYTES - 1 - index) / 4;
    number[limb] = (number[limb] << 8u) | _bytes[index];
  }
  return number;
}

bool IsZero(const Number& _number) noexcept
{
  std::uint32_t any = 0;
  for (const std::uint32_t limb : _number)
  {
    any |= limb;
  }
  return any == 0;
}

bool IsBelow(const Number& _number, const Number& _bound) noexcept
{
  for (std::size_t limb = LIMB_COUNT; limb-- > 0;)
  {
    if (_number[limb] != _bound[limb])
    {
      return _number[limb] < _bound[limb];
    }
  }
  return false;
}

// `_number` - `_other`, and whether it borrowed.
std::uint32_t SubtractInto(Number& _number, const Number& _other) noexcept
{
  std::uint64_t borrow = 0;
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    const std::uint64_t difference = std::uint64_t{_number[limb]} - _other[limb] - borrow;
    _number[limb] = Low(difference);
    borrow = (difference >> 63u);
  }
  return static_cast<std::uint32_t>(borrow);
}

std::uint32_t AddInto(Number& _number, const Number& _other) noexcept
{
  std::uint64_t carry = 0;
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    const std::uint64_t sum = std::uint64_t{_number[limb]} + _other[limb] + carry;
    _number[limb] = Low(sum);
    carry = High(sum);
  }
  return static_cast<std::uint32_t>(carry);
}

// Both below the modulus, and so is the answer.
Number Add(const Modulus& _modulus, Number _left, const Number& _right) noexcept
{
  const std::uint32_t carry = AddInto(_left, _right);
  if (carry != 0 || !IsBelow(_left, _modulus.value))
  {
    (void)SubtractInto(_left, _modulus.value);
  }
  return _left;
}

Number Subtract(const Modulus& _modulus, Number _left, const Number& _right) noexcept
{
  if (SubtractInto(_left, _right) != 0)
  {
    (void)AddInto(_left, _modulus.value);
  }
  return _left;
}

// Montgomery's product, `_left` · `_right` / R mod m, for numbers below m: coarsely integrated operand scanning.
Number Multiply(const Modulus& _modulus, const Number& _left, const Number& _right) noexcept
{
  std::array<std::uint32_t, LIMB_COUNT + 2> total{};
  for (std::size_t outer = 0; outer < LIMB_COUNT; ++outer)
  {
    std::uint64_t carry = 0;
    for (std::size_t inner = 0; inner < LIMB_COUNT; ++inner)
    {
      const std::uint64_t sum = std::uint64_t{total[inner]} + std::uint64_t{_left[inner]} * _right[outer] + carry;
      total[inner] = Low(sum);
      carry = High(sum);
    }
    std::uint64_t sum = std::uint64_t{total[LIMB_COUNT]} + carry;
    total[LIMB_COUNT] = Low(sum);
    total[LIMB_COUNT + 1] = High(sum);

    const std::uint32_t factor = total[0] * _modulus.negativeInverse;
    carry = High(std::uint64_t{total[0]} + std::uint64_t{factor} * _modulus.value[0]);
    for (std::size_t inner = 1; inner < LIMB_COUNT; ++inner)
    {
      sum = std::uint64_t{total[inner]} + std::uint64_t{factor} * _modulus.value[inner] + carry;
      total[inner - 1] = Low(sum);
      carry = High(sum);
    }
    sum = std::uint64_t{total[LIMB_COUNT]} + carry;
    total[LIMB_COUNT - 1] = Low(sum);
    total[LIMB_COUNT] = total[LIMB_COUNT + 1] + High(sum);
  }
  Number product{};
  std::copy_n(total.begin(), LIMB_COUNT, product.begin());
  if (total[LIMB_COUNT] != 0 || !IsBelow(product, _modulus.value))
  {
    (void)SubtractInto(product, _modulus.value);
  }
  return product;
}

Number ToMontgomery(const Modulus& _modulus, const Number& _number) noexcept
{
  return Multiply(_modulus, _number, _modulus.rSquared);
}

Number FromMontgomery(const Modulus& _modulus, const Number& _number) noexcept
{
  constexpr Number ONE{1};
  return Multiply(_modulus, _number, ONE);
}

// The inverse of a nonzero number in Montgomery's form, in that form: Fermat's, as `_number`^(m - 2).
Number Invert(const Modulus& _modulus, const Number& _number) noexcept
{
  Number exponent = _modulus.value;
  constexpr Number TWO{2};
  (void)SubtractInto(exponent, TWO);
  Number result = _modulus.one;
  for (std::size_t bit = LIMB_COUNT * 32; bit-- > 0;)
  {
    result = Multiply(_modulus, result, result);
    if (((exponent[bit / 32] >> (bit % 32)) & 1u) != 0)
    {
      result = Multiply(_modulus, result, _number);
    }
  }
  return result;
}

// A point (X : Y : Z), each coordinate in Montgomery's form modulo p. The point at infinity is (0 : 1 : 0).
struct Point
{
  Number x;
  Number y;
  Number z;
};

// Renes, Costello and Batina, Algorithm 4: P + Q for a = -3, for every P and Q.
Point AddPoints(const Point& _left, const Point& _right, const Number& _curveB) noexcept
{
  const auto multiply = [](const Number& _a, const Number& _b) { return Multiply(FIELD, _a, _b); };
  const auto add = [](const Number& _a, const Number& _b) { return Add(FIELD, _a, _b); };
  const auto subtract = [](const Number& _a, const Number& _b) { return Subtract(FIELD, _a, _b); };

  Number t0 = multiply(_left.x, _right.x);
  Number t1 = multiply(_left.y, _right.y);
  Number t2 = multiply(_left.z, _right.z);
  Number t3 = add(_left.x, _left.y);
  Number t4 = add(_right.x, _right.y);
  t3 = multiply(t3, t4);
  t4 = add(t0, t1);
  t3 = subtract(t3, t4);
  t4 = add(_left.y, _left.z);
  Number x3 = add(_right.y, _right.z);
  t4 = multiply(t4, x3);
  x3 = add(t1, t2);
  t4 = subtract(t4, x3);
  x3 = add(_left.x, _left.z);
  Number y3 = add(_right.x, _right.z);
  x3 = multiply(x3, y3);
  y3 = add(t0, t2);
  y3 = subtract(x3, y3);
  Number z3 = multiply(_curveB, t2);
  x3 = subtract(y3, z3);
  z3 = add(x3, x3);
  x3 = add(x3, z3);
  z3 = subtract(t1, x3);
  x3 = add(t1, x3);
  y3 = multiply(_curveB, y3);
  t1 = add(t2, t2);
  t2 = add(t1, t2);
  y3 = subtract(y3, t2);
  y3 = subtract(y3, t0);
  t1 = add(y3, y3);
  y3 = add(t1, y3);
  t1 = add(t0, t0);
  t0 = add(t1, t0);
  t0 = subtract(t0, t2);
  t1 = multiply(t4, y3);
  t2 = multiply(t0, y3);
  y3 = multiply(x3, z3);
  y3 = add(y3, t2);
  x3 = multiply(t3, x3);
  x3 = subtract(x3, t1);
  z3 = multiply(t4, z3);
  t1 = multiply(t3, t0);
  z3 = add(z3, t1);
  return {.x = x3, .y = y3, .z = z3};
}

// The public key's coordinates, in Montgomery's form, when it is a public key.
bool ReadPublicKey(std::span<const std::uint8_t, ECDSA_P256_PUBLIC_KEY_BYTES> _publicKey, Number& _outX, Number& _outY) noexcept
{
  constexpr std::uint8_t UNCOMPRESSED = 0x04;
  if (_publicKey[0] != UNCOMPRESSED)
  {
    return false;
  }
  const Number x = FromBytes(_publicKey.subspan<1, COORDINATE_BYTES>());
  const Number y = FromBytes(_publicKey.subspan<1 + COORDINATE_BYTES, COORDINATE_BYTES>());
  if (!IsBelow(x, FIELD.value) || !IsBelow(y, FIELD.value))
  {
    return false;
  }
  _outX = ToMontgomery(FIELD, x);
  _outY = ToMontgomery(FIELD, y);

  // y^2 = x^3 - 3x + b.
  const Number ySquared = Multiply(FIELD, _outY, _outY);
  Number right = Multiply(FIELD, Multiply(FIELD, _outX, _outX), _outX);
  const Number threeX = Add(FIELD, Add(FIELD, _outX, _outX), _outX);
  right = Subtract(FIELD, right, threeX);
  right = Add(FIELD, right, ToMontgomery(FIELD, CURVE_B));
  return ySquared == right;
}

bool IsSet(const Number& _number, std::size_t _bit) noexcept
{
  return ((_number[_bit / 32] >> (_bit % 32)) & 1u) != 0;
}

} // namespace

bool IsEcdsaP256PublicKey(std::span<const std::uint8_t, ECDSA_P256_PUBLIC_KEY_BYTES> _publicKey) noexcept
{
  Number x{};
  Number y{};
  return ReadPublicKey(_publicKey, x, y);
}

bool VerifyEcdsaP256(std::span<const std::uint8_t, ECDSA_P256_PUBLIC_KEY_BYTES> _publicKey,
                     std::span<const std::uint8_t, ECDSA_P256_DIGEST_BYTES> _digest,
                     std::span<const std::uint8_t, ECDSA_P256_SIGNATURE_BYTES> _signature) noexcept
{
  Number keyX{};
  Number keyY{};
  if (!ReadPublicKey(_publicKey, keyX, keyY))
  {
    return false;
  }
  const Number r = FromBytes(_signature.first<COORDINATE_BYTES>());
  const Number s = FromBytes(_signature.last<COORDINATE_BYTES>());
  if (IsZero(r) || IsZero(s) || !IsBelow(r, ORDER.value) || !IsBelow(s, ORDER.value))
  {
    return false;
  }

  // e is below 2^256, which is below 2n, so one subtraction reduces it.
  Number e = FromBytes(_digest);
  if (!IsBelow(e, ORDER.value))
  {
    (void)SubtractInto(e, ORDER.value);
  }
  // w = s^-1 in Montgomery's form, so that a product with it leaves e·w and r·w in the ordinary one.
  const Number w = Invert(ORDER, ToMontgomery(ORDER, s));
  const Number u1 = Multiply(ORDER, e, w);
  const Number u2 = Multiply(ORDER, r, w);

  const Number curveB = ToMontgomery(FIELD, CURVE_B);
  const Point base{.x = ToMontgomery(FIELD, BASE_X), .y = ToMontgomery(FIELD, BASE_Y), .z = FIELD.one};
  const Point key{.x = keyX, .y = keyY, .z = FIELD.one};
  const Point both = AddPoints(base, key, curveB);
  Point sum{.x = {}, .y = FIELD.one, .z = {}};
  // Shamir's trick: one doubling for each bit of the two scalars together.
  for (std::size_t bit = LIMB_COUNT * 32; bit-- > 0;)
  {
    sum = AddPoints(sum, sum, curveB);
    const bool first = IsSet(u1, bit);
    const bool second = IsSet(u2, bit);
    if (first && second)
    {
      sum = AddPoints(sum, both, curveB);
    }
    else if (first)
    {
      sum = AddPoints(sum, base, curveB);
    }
    else if (second)
    {
      sum = AddPoints(sum, key, curveB);
    }
  }
  if (IsZero(sum.z))
  {
    return false;
  }
  Number x = FromMontgomery(FIELD, Multiply(FIELD, sum.x, Invert(FIELD, sum.z)));
  // x is below p, which is below 2n.
  if (!IsBelow(x, ORDER.value))
  {
    (void)SubtractInto(x, ORDER.value);
  }
  return x == r;
}

} // namespace Neuron::Crypto
