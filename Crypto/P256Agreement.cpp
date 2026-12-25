// Crypto/P256Agreement.cpp
//
// Numbers are four 64-bit limbs, least significant first. No compiler is asked for a product of 128 bits: the one
// place that needs one makes it of four products of 32-bit halves. Arithmetic modulo p and modulo n is Montgomery's,
// with R = 2^256. Points are projective (X : Y : Z) and are added by the complete formula for a = -3 of Renes,
// Costello and Batina, "Complete addition formulas for prime order elliptic curves" (2016), Algorithm 4. It has no
// exception: doubling, adding the point at infinity and adding a point to its negation all take the same path, so no
// number has to be treated in a way of its own.
//
// This is the arithmetic of Crypto/EcdsaP256.cpp written a second time, because that one may branch on its numbers,
// which are public, and this one may not: every number here is a secret or comes from one. A choice between two
// values is made with a mask over both, a carry is a comparison whose answer is added and never asked, and the one
// table is read whole. The exponents of the three powers below are constants of the curve, and their bits are the
// only numbers a branch here looks at, apart from the answer at the end: taken, or refused.
//
// A number is multiplied into a point four bits at a time, most significant first: four doublings, then one addition
// of that many times the point, taken from a table of 0 to 15 times it.
//
// What a function here leaves on the stack is wiped where it is a whole number or point. The limbs that a single
// product passes through are not, as in Crypto/FieldElement25519.cpp: the next product writes over them, and after
// the last one, which holds the answer's y, a product of nothing secret is made for that.
#include "pch.h"
#include "Crypto/P256Agreement.h"

#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <array>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t LIMB_COUNT = 4;
constexpr std::size_t LIMB_BITS = 64;
constexpr std::size_t LIMB_BYTES = 8;
constexpr std::size_t COORDINATE_BYTES = 32;
constexpr std::uint8_t UNCOMPRESSED = 0x04;
constexpr std::uint64_t EVERY_BIT = ~std::uint64_t{0};
constexpr std::uint64_t LOW_HALF = 0xFFFFFFFFu;

using Number = std::array<std::uint64_t, LIMB_COUNT>;
// 1 for yes and 0 for no, as a number and not as a bool, so that it is combined with & and | and never branched on.
using Flag = std::uint64_t;

// A modulus, and what Montgomery's arithmetic needs of it.
struct Modulus
{
  Number value;
  // R^2 mod m, which takes a number into Montgomery's form.
  Number rSquared;
  // R mod m: one, in Montgomery's form.
  Number one;
  // -m^-1 mod 2^64.
  std::uint64_t negativeInverse;
};

// SP 800-186 section 3.2.1.3: the field's prime p, and the group's order n.
constexpr Modulus FIELD{.value = {0xFFFFFFFFFFFFFFFFu, 0x00000000FFFFFFFFu, 0x0000000000000000u, 0xFFFFFFFF00000001u},
                        .rSquared = {0x0000000000000003u, 0xFFFFFFFBFFFFFFFFu, 0xFFFFFFFFFFFFFFFEu, 0x00000004FFFFFFFDu},
                        .one = {0x0000000000000001u, 0xFFFFFFFF00000000u, 0xFFFFFFFFFFFFFFFFu, 0x00000000FFFFFFFEu},
                        .negativeInverse = 0x0000000000000001u};

constexpr Modulus ORDER{.value = {0xF3B9CAC2FC632551u, 0xBCE6FAADA7179E84u, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFF00000000u},
                        .rSquared = {0x83244C95BE79EEA2u, 0x4699799C49BD6FA6u, 0x2845B2392B6BEC59u, 0x66E12D94F3D95620u},
                        .one = {0x0C46353D039CDAAFu, 0x4319055258E8617Bu, 0x0000000000000000u, 0x00000000FFFFFFFFu},
                        .negativeInverse = 0xCCD1C8AAEE00BC4Fu};

constexpr Number CURVE_B{0x3BCE3C3E27D2604Bu, 0x651D06B0CC53B0F6u, 0xB3EBBD55769886BCu, 0x5AC635D8AA3A93E7u};
constexpr Number BASE_X{0xF4A13945D898C296u, 0x77037D812DEB33A0u, 0xF8BCE6E563A440F2u, 0x6B17D1F2E12C4247u};
constexpr Number BASE_Y{0xCBB6406837BF51F5u, 0x2BCE33576B315ECEu, 0x8EE7EB4A7C0F9E16u, 0x4FE342E2FE1A7F9Bu};

// The exponents that are ever used. By Fermat a nonzero number to the power m - 2 is its inverse modulo a prime m.
constexpr Number FIELD_LESS_TWO{0xFFFFFFFFFFFFFFFDu, 0x00000000FFFFFFFFu, 0x0000000000000000u, 0xFFFFFFFF00000001u};
constexpr Number ORDER_LESS_TWO{0xF3B9CAC2FC63254Fu, 0xBCE6FAADA7179E84u, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFF00000000u};
// (p + 1) / 4. p is 3 modulo 4, so a square to this power is one of its two roots.
constexpr Number ROOT_EXPONENT{0x0000000000000000u, 0x0000000040000000u, 0x4000000000000000u, 0x3FFFFFFFC0000000u};

constexpr std::size_t WINDOW_BITS = 4;
constexpr std::size_t WINDOW_COUNT = LIMB_COUNT * LIMB_BITS / WINDOW_BITS;
constexpr std::size_t TABLE_COUNT = std::size_t{1} << WINDOW_BITS;
constexpr std::uint64_t WINDOW_MASK = 0xFu;

// Every bit set when `_flag` is 1, and none when it is 0.
constexpr std::uint64_t MaskOf(Flag _flag) noexcept
{
  return 0u - _flag;
}

// 1 when `_value` is zero. A number or its negative has the top bit set unless the number is zero.
constexpr Flag IsZeroFlag(std::uint64_t _value) noexcept
{
  return ((_value | (0u - _value)) >> 63u) ^ 1u;
}

// 1 when `_left` is below `_right`. The compiler makes a number of a comparison like this one, and no branch; that it
// did is what the suite's record of the steps shows (ADR-101).
constexpr Flag IsBelowFlag(std::uint64_t _left, std::uint64_t _right) noexcept
{
  return static_cast<Flag>(_left < _right);
}

// `_left` + `_right` + `_carry`, where the carry is 0 or 1 on the way in and on the way out.
constexpr std::uint64_t AddWithCarry(std::uint64_t _left, std::uint64_t _right, Flag& _carry) noexcept
{
  const std::uint64_t partial = _left + _right;
  const std::uint64_t sum = partial + _carry;
  // At most one of the two additions runs over.
  _carry = IsBelowFlag(partial, _left) | IsBelowFlag(sum, partial);
  return sum;
}

// `_left` - `_right` - `_borrow`, where the borrow is 0 or 1 on the way in and on the way out.
constexpr std::uint64_t SubtractWithBorrow(std::uint64_t _left, std::uint64_t _right, Flag& _borrow) noexcept
{
  const std::uint64_t partial = _left - _right;
  const std::uint64_t difference = partial - _borrow;
  _borrow = IsBelowFlag(_left, _right) | IsBelowFlag(partial, _borrow);
  return difference;
}

// A product of two limbs, which has 128 bits.
struct Wide
{
  std::uint64_t low;
  std::uint64_t high;
};

// Schoolbook's, on halves of 32 bits, whose products fit in 64.
constexpr Wide MultiplyLimbs(std::uint64_t _left, std::uint64_t _right) noexcept
{
  const std::uint64_t leftLow = _left & LOW_HALF;
  const std::uint64_t leftHigh = _left >> 32u;
  const std::uint64_t rightLow = _right & LOW_HALF;
  const std::uint64_t rightHigh = _right >> 32u;
  const std::uint64_t lowLow = leftLow * rightLow;
  const std::uint64_t lowHigh = leftLow * rightHigh;
  const std::uint64_t highLow = leftHigh * rightLow;
  const std::uint64_t highHigh = leftHigh * rightHigh;
  // Three numbers below 2^32, so the sum is below 2^34.
  const std::uint64_t middle = (lowLow >> 32u) + (lowHigh & LOW_HALF) + (highLow & LOW_HALF);
  return {.low = (lowLow & LOW_HALF) | (middle << 32u), .high = highHigh + (lowHigh >> 32u) + (highLow >> 32u) + (middle >> 32u)};
}

// `_place` + `_left` · `_right` + `_carry`: the low limb is written to `_place` and the high one is the new carry. The
// whole is below 2^128, because (2^64 - 1)^2 + 2·(2^64 - 1) is 2^128 - 1.
constexpr void MultiplyAndAdd(std::uint64_t& _place, std::uint64_t _left, std::uint64_t _right, std::uint64_t& _carry) noexcept
{
  const Wide product = MultiplyLimbs(_left, _right);
  Flag over = 0;
  const std::uint64_t partial = AddWithCarry(_place, product.low, over);
  Flag overAgain = 0;
  _place = AddWithCarry(partial, _carry, overAgain);
  _carry = product.high + over + overAgain;
}

Number FromBytes(std::span<const std::uint8_t, COORDINATE_BYTES> _bytes) noexcept
{
  Number number{};
  for (std::size_t index = 0; index < COORDINATE_BYTES; ++index)
  {
    const std::size_t limb = (COORDINATE_BYTES - 1 - index) / LIMB_BYTES;
    number[limb] = (number[limb] << 8u) | _bytes[index];
  }
  return number;
}

void ToBytes(const Number& _number, std::span<std::uint8_t, COORDINATE_BYTES> _outBytes) noexcept
{
  for (std::size_t index = 0; index < COORDINATE_BYTES; ++index)
  {
    const std::size_t place = COORDINATE_BYTES - 1 - index;
    _outBytes[index] = static_cast<std::uint8_t>((_number[place / LIMB_BYTES] >> (8 * (place % LIMB_BYTES))) & 0xFFu);
  }
}

// 1 when `_number` is below `_bound`: the borrow of the subtraction, of which nothing else is kept.
Flag IsBelowFlag(const Number& _number, const Number& _bound) noexcept
{
  Flag borrow = 0;
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    static_cast<void>(SubtractWithBorrow(_number[limb], _bound[limb], borrow));
  }
  return borrow;
}

Flag IsZeroFlag(const Number& _number) noexcept
{
  std::uint64_t any = 0;
  for (const std::uint64_t limb : _number)
  {
    any |= limb;
  }
  return IsZeroFlag(any);
}

Flag IsEqualFlag(const Number& _left, const Number& _right) noexcept
{
  std::uint64_t any = 0;
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    any |= _left[limb] ^ _right[limb];
  }
  return IsZeroFlag(any);
}

// `_number` - (`_other` where `_mask` has every bit set, and zero where it has none), and whether it borrowed.
Flag SubtractWhere(std::uint64_t _mask, Number& _number, const Number& _other) noexcept
{
  Flag borrow = 0;
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    _number[limb] = SubtractWithBorrow(_number[limb], _other[limb] & _mask, borrow);
  }
  return borrow;
}

Flag AddWhere(std::uint64_t _mask, Number& _number, const Number& _other) noexcept
{
  Flag carry = 0;
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    _number[limb] = AddWithCarry(_number[limb], _other[limb] & _mask, carry);
  }
  return carry;
}

// `_whenSet` where `_mask` has every bit set, and `_whenClear` where it has none.
Number Choose(std::uint64_t _mask, const Number& _whenSet, const Number& _whenClear) noexcept
{
  Number chosen{};
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    chosen[limb] = (_whenSet[limb] & _mask) | (_whenClear[limb] & ~_mask);
  }
  return chosen;
}

// Both below the modulus, and so is the answer.
Number Add(const Modulus& _modulus, Number _left, const Number& _right) noexcept
{
  const Flag carry = AddWhere(EVERY_BIT, _left, _right);
  // The sum is the modulus or more when it ran over 2^256, or when the modulus can be taken from what is left.
  const Flag isOver = carry | (IsBelowFlag(_left, _modulus.value) ^ 1u);
  static_cast<void>(SubtractWhere(MaskOf(isOver), _left, _modulus.value));
  return _left;
}

Number Subtract(const Modulus& _modulus, Number _left, const Number& _right) noexcept
{
  const Flag borrow = SubtractWhere(EVERY_BIT, _left, _right);
  static_cast<void>(AddWhere(MaskOf(borrow), _left, _modulus.value));
  return _left;
}

// Montgomery's product, `_left` · `_right` / R mod m, for numbers below m and any odd m: coarsely integrated operand
// scanning. It is used modulo n, for the one inverse of an unblinding; modulo p there is a shorter way, below. For
// each limb of `_right` the total takes in `_left` times that limb, and then the multiple of m that makes its lowest
// limb zero, which is dropped.
Number Multiply(const Modulus& _modulus, const Number& _left, const Number& _right) noexcept
{
  std::array<std::uint64_t, LIMB_COUNT + 2> total{};
  for (std::size_t outer = 0; outer < LIMB_COUNT; ++outer)
  {
    std::uint64_t carry = 0;
    for (std::size_t inner = 0; inner < LIMB_COUNT; ++inner)
    {
      MultiplyAndAdd(total[inner], _left[inner], _right[outer], carry);
    }
    Flag over = 0;
    total[LIMB_COUNT] = AddWithCarry(total[LIMB_COUNT], carry, over);
    total[LIMB_COUNT + 1] = over;

    const std::uint64_t factor = total[0] * _modulus.negativeInverse;
    carry = 0;
    std::uint64_t lowest = total[0];
    MultiplyAndAdd(lowest, factor, _modulus.value[0], carry);
    for (std::size_t inner = 1; inner < LIMB_COUNT; ++inner)
    {
      std::uint64_t place = total[inner];
      MultiplyAndAdd(place, factor, _modulus.value[inner], carry);
      total[inner - 1] = place;
    }
    over = 0;
    total[LIMB_COUNT - 1] = AddWithCarry(total[LIMB_COUNT], carry, over);
    total[LIMB_COUNT] = total[LIMB_COUNT + 1] + over;
  }
  // The total is below 2m, so its fifth limb is 0 or 1, and one subtraction at most brings it below m.
  Number product{};
  std::copy_n(total.begin(), LIMB_COUNT, product.begin());
  const Flag isOver = total[LIMB_COUNT] | (IsBelowFlag(product, _modulus.value) ^ 1u);
  static_cast<void>(SubtractWhere(MaskOf(isOver), product, _modulus.value));
  return product;
}

// The same product modulo p, which is nearly all of the work here, and for which p's shape saves the half of it that
// multiplies by the modulus. Montgomery's reduction adds, for each limb from the lowest up, the multiple of p that
// makes that limb zero. For p the multiple is the limb itself, f, because -p^-1 is 1 modulo 2^64. And p is
// 2^256 - 2^224 + 2^192 + 2^96 - 1, so f·p + f, which is what is left to add once the limb is counted as cleared, is
// f·2^96 and f·(2^64 - 2^32 + 1)·2^192: shifts, and no product.
Number MultiplyInField(const Number& _left, const Number& _right) noexcept
{
  std::array<std::uint64_t, 2 * LIMB_COUNT + 1> total{};
  for (std::size_t outer = 0; outer < LIMB_COUNT; ++outer)
  {
    std::uint64_t carry = 0;
    for (std::size_t inner = 0; inner < LIMB_COUNT; ++inner)
    {
      MultiplyAndAdd(total[outer + inner], _left[inner], _right[outer], carry);
    }
    total[outer + LIMB_COUNT] = carry;
  }
  for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
  {
    const std::uint64_t factor = total[limb];
    // f·(2^64 - 2^32 + 1) as two limbs: f - f·2^32, of which f's upper half belongs to the limb above.
    Flag borrow = 0;
    const std::uint64_t low = SubtractWithBorrow(factor, factor << 32u, borrow);
    const std::uint64_t high = factor - (factor >> 32u) - borrow;
    Flag carry = 0;
    total[limb + 1] = AddWithCarry(total[limb + 1], factor << 32u, carry);
    total[limb + 2] = AddWithCarry(total[limb + 2], factor >> 32u, carry);
    total[limb + 3] = AddWithCarry(total[limb + 3], low, carry);
    total[limb + 4] = AddWithCarry(total[limb + 4], high, carry);
    for (std::size_t place = limb + LIMB_COUNT + 1; place < total.size(); ++place)
    {
      total[place] = AddWithCarry(total[place], 0, carry);
    }
  }
  // The upper half is what is left, and it is below 2p: its fifth limb is 0 or 1, and one subtraction at most brings
  // it below p.
  Number product{};
  std::copy_n(total.begin() + LIMB_COUNT, LIMB_COUNT, product.begin());
  const Flag isOver = total[2 * LIMB_COUNT] | (IsBelowFlag(product, FIELD.value) ^ 1u);
  static_cast<void>(SubtractWhere(MaskOf(isOver), product, FIELD.value));
  return product;
}

// Into Montgomery's form modulo p, and out of it.
Number IntoField(const Number& _number) noexcept
{
  return MultiplyInField(_number, FIELD.rSquared);
}

Number OutOfField(const Number& _number) noexcept
{
  constexpr Number ONE{1};
  return MultiplyInField(_number, ONE);
}

// `_number` to the power `_exponent`, where `_one` is one and `_multiply` multiplies, all in one Montgomery's form. The
// exponent is one of the three constants above and never a secret: its bits decide which multiplications are made.
template <typename Product>
Number PowerWith(const Number& _one, const Number& _number, const Number& _exponent, const Product& _multiply) noexcept
{
  Number result = _one;
  for (std::size_t bit = LIMB_COUNT * LIMB_BITS; bit-- > 0;)
  {
    result = _multiply(result, result);
    if (((_exponent[bit / LIMB_BITS] >> (bit % LIMB_BITS)) & 1u) != 0)
    {
      result = _multiply(result, _number);
    }
  }
  return result;
}

Number PowerInField(const Number& _number, const Number& _exponent) noexcept
{
  return PowerWith(FIELD.one, _number, _exponent, MultiplyInField);
}

// The inverse of a scalar, both as they are outside Montgomery's form.
Number InvertScalar(const Number& _scalar) noexcept
{
  constexpr Number ONE{1};
  const auto multiply = [](const Number& _a, const Number& _b) { return Multiply(ORDER, _a, _b); };
  Number inverse = PowerWith(ORDER.one, Multiply(ORDER, _scalar, ORDER.rSquared), ORDER_LESS_TWO, multiply);
  const Number plain = Multiply(ORDER, inverse, ONE);
  SecureWipeObject(inverse);
  return plain;
}

// A point (X : Y : Z), each coordinate in Montgomery's form modulo p. The point at infinity is (0 : 1 : 0).
struct Point
{
  Number x;
  Number y;
  Number z;
};

constexpr Point AT_INFINITY{.x = {}, .y = FIELD.one, .z = {}};

// Renes, Costello and Batina, Algorithm 4: P + Q for a = -3, for every P and Q. `_curveB` is b in Montgomery's form.
Point AddPoints(const Point& _left, const Point& _right, const Number& _curveB) noexcept
{
  const auto multiply = [](const Number& _a, const Number& _b) { return MultiplyInField(_a, _b); };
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
  const Point sum{.x = x3, .y = y3, .z = z3};
  SecureWipeObject(t0);
  SecureWipeObject(t1);
  SecureWipeObject(t2);
  SecureWipeObject(t3);
  SecureWipeObject(t4);
  SecureWipeObject(x3);
  SecureWipeObject(y3);
  SecureWipeObject(z3);
  return sum;
}

// `_scalar` times `_point`, for any number below 2^256. Every entry of the table is read for every four bits, and the
// one that is wanted is kept by a mask, so the addresses that are read say nothing about the number.
Point MultiplyPoint(const Number& _scalar, const Point& _point, const Number& _curveB) noexcept
{
  std::array<Point, TABLE_COUNT> table{};
  table[0] = AT_INFINITY;
  table[1] = _point;
  for (std::size_t index = 2; index < TABLE_COUNT; ++index)
  {
    table[index] = AddPoints(table[index - 1], _point, _curveB);
  }

  Point result = AT_INFINITY;
  Point chosen{};
  for (std::size_t window = WINDOW_COUNT; window-- > 0;)
  {
    for (std::size_t doubling = 0; doubling < WINDOW_BITS; ++doubling)
    {
      result = AddPoints(result, result, _curveB);
    }
    const std::size_t bit = window * WINDOW_BITS;
    const std::uint64_t digit = (_scalar[bit / LIMB_BITS] >> (bit % LIMB_BITS)) & WINDOW_MASK;
    chosen = {};
    for (std::size_t index = 0; index < TABLE_COUNT; ++index)
    {
      const std::uint64_t mask = MaskOf(IsZeroFlag(digit ^ index));
      for (std::size_t limb = 0; limb < LIMB_COUNT; ++limb)
      {
        chosen.x[limb] |= table[index].x[limb] & mask;
        chosen.y[limb] |= table[index].y[limb] & mask;
        chosen.z[limb] |= table[index].z[limb] & mask;
      }
    }
    result = AddPoints(result, chosen, _curveB);
  }
  SecureWipeObject(table);
  SecureWipeObject(chosen);
  return result;
}

// Reads a number, and says 1 when it is a scalar: at least 1 and below n.
Flag ReadScalar(std::span<const std::uint8_t, P256_SCALAR_BYTES> _bytes, Number& _outScalar) noexcept
{
  _outScalar = FromBytes(_bytes);
  return IsBelowFlag(_outScalar, ORDER.value) & (IsZeroFlag(_outScalar) ^ 1u);
}

// x^3 - 3x + b, the right side of the curve's equation, with everything in Montgomery's form.
Number CurveRightSide(const Number& _x, const Number& _curveB) noexcept
{
  Number right = MultiplyInField(MultiplyInField(_x, _x), _x);
  const Number threeX = Add(FIELD, Add(FIELD, _x, _x), _x);
  right = Subtract(FIELD, right, threeX);
  return Add(FIELD, right, _curveB);
}

// Reads a point in SEC 1's uncompressed form, and says 1 when it is one of the curve.
Flag ReadPoint(std::span<const std::uint8_t, P256_POINT_BYTES> _bytes, const Number& _curveB, Point& _outPoint) noexcept
{
  Number x = FromBytes(_bytes.subspan<1, COORDINATE_BYTES>());
  Number y = FromBytes(_bytes.subspan<1 + COORDINATE_BYTES, COORDINATE_BYTES>());
  Flag isPoint = IsZeroFlag(std::uint64_t{_bytes[0]} ^ UNCOMPRESSED);
  isPoint &= IsBelowFlag(x, FIELD.value) & IsBelowFlag(y, FIELD.value);
  // A coordinate that is not below p is multiplied all the same, and the answer is then not used.
  _outPoint = {.x = IntoField(x), .y = IntoField(y), .z = FIELD.one};
  Number left = MultiplyInField(_outPoint.y, _outPoint.y);
  Number right = CurveRightSide(_outPoint.x, _curveB);
  isPoint &= IsEqualFlag(left, right);
  SecureWipeObject(x);
  SecureWipeObject(y);
  SecureWipeObject(left);
  SecureWipeObject(right);
  return isPoint;
}

// Reads an x, and says 1 when a point of the curve has it. The point that is written is one of the two that have it.
Flag ReadX(std::span<const std::uint8_t, COORDINATE_BYTES> _bytes, const Number& _curveB, Point& _outPoint) noexcept
{
  Number x = FromBytes(_bytes);
  Flag isPoint = IsBelowFlag(x, FIELD.value);
  _outPoint = {.x = IntoField(x), .y = {}, .z = FIELD.one};
  Number right = CurveRightSide(_outPoint.x, _curveB);
  // If the right side is a square this is a root of it, and if it is none there is no root to find.
  _outPoint.y = PowerInField(right, ROOT_EXPONENT);
  Number left = MultiplyInField(_outPoint.y, _outPoint.y);
  isPoint &= IsEqualFlag(left, right);
  SecureWipeObject(x);
  SecureWipeObject(left);
  SecureWipeObject(right);
  return isPoint;
}

// Writes the x and the y of `_point` as they are outside this file, and says 1 when it is not the point at infinity,
// which has neither.
Flag WritePoint(const Point& _point, std::span<std::uint8_t, COORDINATE_BYTES> _outX,
                std::span<std::uint8_t, COORDINATE_BYTES> _outY) noexcept
{
  Number inverse = PowerInField(_point.z, FIELD_LESS_TWO);
  Number x = OutOfField(MultiplyInField(_point.x, inverse));
  Number y = OutOfField(MultiplyInField(_point.y, inverse));
  ToBytes(x, _outX);
  ToBytes(y, _outY);
  // The limbs that the last product went through are y itself, and no product would come after it to write over
  // them. This one does.
  Number after = OutOfField(FIELD.one);
  SecureWipeObject(after);
  SecureWipeObject(inverse);
  SecureWipeObject(x);
  SecureWipeObject(y);
  return IsZeroFlag(_point.z) ^ 1u;
}

// `_scalar` times `_point` as x and y, and 1 when both were what they have to be. A scalar is below the group's
// order, which is prime, so its product with a point of the curve is never the point at infinity; that is looked at
// all the same, at the end and as a number, because an answer of zeros must never count as a secret.
Flag MultiplyAndWrite(std::span<const std::uint8_t, P256_SCALAR_BYTES> _scalar, const Point& _point, const Number& _curveB,
                      std::span<std::uint8_t, COORDINATE_BYTES> _outX, std::span<std::uint8_t, COORDINATE_BYTES> _outY) noexcept
{
  Number scalar{};
  Flag isDone = ReadScalar(_scalar, scalar);
  Point product = MultiplyPoint(scalar, _point, _curveB);
  isDone &= WritePoint(product, _outX, _outY);
  SecureWipeObject(scalar);
  SecureWipeObject(product);
  return isDone;
}

bool IsSet(Flag _flag) noexcept
{
  return (_flag & 1u) != 0;
}

} // namespace

bool IsP256Scalar(std::span<const std::uint8_t, P256_SCALAR_BYTES> _number) noexcept
{
  Number scalar{};
  const Flag isScalar = ReadScalar(_number, scalar);
  SecureWipeObject(scalar);
  return IsSet(isScalar);
}

bool P256PublicKey(std::span<const std::uint8_t, P256_SCALAR_BYTES> _scalar,
                   std::span<std::uint8_t, P256_POINT_BYTES> _outPublicKey) noexcept
{
  const Number curveB = IntoField(CURVE_B);
  const Point base{.x = IntoField(BASE_X), .y = IntoField(BASE_Y), .z = FIELD.one};
  _outPublicKey[0] = UNCOMPRESSED;
  const Flag isDone = MultiplyAndWrite(_scalar, base, curveB, _outPublicKey.subspan<1, COORDINATE_BYTES>(),
                                       _outPublicKey.subspan<1 + COORDINATE_BYTES, COORDINATE_BYTES>());
  if (!IsSet(isDone))
  {
    SecureWipe(_outPublicKey.data(), _outPublicKey.size());
    return false;
  }
  return true;
}

bool P256Agree(std::span<const std::uint8_t, P256_SCALAR_BYTES> _scalar, std::span<const std::uint8_t, P256_POINT_BYTES> _publicKey,
               SecretBytes<P256_SHARED_BYTES>& _outShared) noexcept
{
  const Number curveB = IntoField(CURVE_B);
  Point point{};
  Flag isDone = ReadPoint(_publicKey, curveB, point);
  SecretBytes<COORDINATE_BYTES> y;
  isDone &= MultiplyAndWrite(_scalar, point, curveB, _outShared.Fill(), y.Fill());
  SecureWipeObject(point);
  if (!IsSet(isDone))
  {
    SecureWipe(_outShared.Fill().data(), P256_SHARED_BYTES);
    return false;
  }
  return true;
}

bool P256Blind(std::span<const std::uint8_t, P256_POINT_BYTES> _point, std::span<const std::uint8_t, P256_SCALAR_BYTES> _blinding,
               std::span<std::uint8_t, P256_POINT_BYTES> _outBlinded) noexcept
{
  const Number curveB = IntoField(CURVE_B);
  Point point{};
  Flag isDone = ReadPoint(_point, curveB, point);
  _outBlinded[0] = UNCOMPRESSED;
  isDone &= MultiplyAndWrite(_blinding, point, curveB, _outBlinded.subspan<1, COORDINATE_BYTES>(),
                             _outBlinded.subspan<1 + COORDINATE_BYTES, COORDINATE_BYTES>());
  SecureWipeObject(point);
  if (!IsSet(isDone))
  {
    SecureWipe(_outBlinded.data(), _outBlinded.size());
    return false;
  }
  return true;
}

bool P256Unblind(std::span<const std::uint8_t, P256_SHARED_BYTES> _blindedShared,
                 std::span<const std::uint8_t, P256_SCALAR_BYTES> _blinding, SecretBytes<P256_SHARED_BYTES>& _outShared) noexcept
{
  const Number curveB = IntoField(CURVE_B);
  Point point{};
  Flag isDone = ReadX(_blindedShared, curveB, point);
  Number blinding{};
  isDone &= ReadScalar(_blinding, blinding);
  // The inverse of a scalar is a scalar. Of a number that is none, this is some number, and the answer is not used.
  Number taken = Choose(MaskOf(isDone), blinding, ORDER.one);
  Number inverse = InvertScalar(taken);
  SecureWipeObject(taken);
  SecretBytes<COORDINATE_BYTES> inverseBytes;
  ToBytes(inverse, inverseBytes.Fill());
  SecretBytes<COORDINATE_BYTES> y;
  isDone &= MultiplyAndWrite(inverseBytes.View(), point, curveB, _outShared.Fill(), y.Fill());
  SecureWipeObject(point);
  SecureWipeObject(blinding);
  SecureWipeObject(inverse);
  if (!IsSet(isDone))
  {
    SecureWipe(_outShared.Fill().data(), P256_SHARED_BYTES);
    return false;
  }
  return true;
}

} // namespace Neuron::Crypto
