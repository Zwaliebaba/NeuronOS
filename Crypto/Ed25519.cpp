// Crypto/Ed25519.cpp
//
// Written from RFC 8032 section 5.1. Points are held in its extended homogeneous coordinates (section 5.1.4): x = X/Z,
// y = Y/Z, x * y = T/Z. The addition is complete on this curve: it has no special case for equal points or for the
// neutral one, so nothing has to ask which points it was given.
#include "pch.h"
#include "Crypto/Ed25519.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/FieldElement25519.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/Sha512.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace Neuron::Crypto
{

namespace
{

struct Point
{
  FieldElement25519 x;
  FieldElement25519 y;
  FieldElement25519 z;
  FieldElement25519 t;
};

// A number below 2^256, as eight 32-bit words, the lowest first.
constexpr std::size_t SCALAR_WORDS = 8;
using ScalarWords = std::array<std::uint32_t, SCALAR_WORDS>;
using ScalarBytes = std::array<std::uint8_t, 32>;

constexpr Point NEUTRAL_POINT{.x = FIELD_ZERO, .y = FIELD_ONE, .z = FIELD_ONE, .t = FIELD_ZERO};

// RFC 8032 section 5.1: d = -121665/121666, here with 2d; the square root of -1 is 2^((p-1)/4) (section 5.1.3); and
// the base point B, whose y is 4/5 and whose x is even. Ed25519Tests works each out again from what defines it.
constexpr FieldElement25519 CURVE_D{
  {0x35978A3, 0x0D37284, 0x3156EBD, 0x06A0A0E, 0x001C029, 0x179E898, 0x3A03CBB, 0x1CE7198, 0x2E2B6FF, 0x1480DB3}};
constexpr FieldElement25519 CURVE_2D{
  {0x2B2F159, 0x1A6E509, 0x22ADD7A, 0x0D4141D, 0x0038052, 0x0F3D130, 0x3407977, 0x19CE331, 0x1C56DFF, 0x0901B67}};
constexpr FieldElement25519 ROOT_OF_MINUS_ONE{
  {0x20EA0B0, 0x186C9D2, 0x08F189D, 0x035697F, 0x0BD0C60, 0x1FBD7A7, 0x2804C9E, 0x1E16569, 0x004FC1D, 0x0AE0C92}};
constexpr Point BASE_POINT{
  .x = {{0x325D51A, 0x18B5823, 0x0F6592A, 0x104A92D, 0x1A4B31D, 0x1D6DC5C, 0x27118FE, 0x07FD814, 0x13CD6E5, 0x085A4DB}},
  .y = {{0x2666658, 0x1999999, 0x0CCCCCC, 0x1333333, 0x1999999, 0x0666666, 0x3333333, 0x0CCCCCC, 0x2666666, 0x1999999}},
  .z = FIELD_ONE,
  .t = {{0x1B7DDA3, 0x1A2ACE9, 0x25EADBB, 0x003BA8A, 0x083C27E, 0x0ABE37D, 0x1274732, 0x0CCACDD, 0x0FD78B7, 0x19E1D7C}}};

// The order of the base point: L = 2^252 + 27742317777372353535851937790883648493.
constexpr ScalarWords ORDER{0x5CF5D3ED, 0x5812631A, 0xA2F79CD6, 0x14DEF9DE, 0, 0, 0, 0x10000000};

// Section 5.1.4's addition.
Point AddPoints(const Point& _p, const Point& _q) noexcept
{
  const FieldElement25519 a = FieldMultiply(FieldSubtract(_p.y, _p.x), FieldSubtract(_q.y, _q.x));
  const FieldElement25519 b = FieldMultiply(FieldAdd(_p.y, _p.x), FieldAdd(_q.y, _q.x));
  const FieldElement25519 c = FieldMultiply(FieldMultiply(_p.t, CURVE_2D), _q.t);
  const FieldElement25519 zz = FieldMultiply(_p.z, _q.z);
  const FieldElement25519 d = FieldAdd(zz, zz);
  const FieldElement25519 e = FieldSubtract(b, a);
  const FieldElement25519 f = FieldSubtract(d, c);
  const FieldElement25519 g = FieldAdd(d, c);
  const FieldElement25519 h = FieldAdd(b, a);
  return {.x = FieldMultiply(e, f), .y = FieldMultiply(g, h), .z = FieldMultiply(f, g), .t = FieldMultiply(e, h)};
}

// Section 5.1.4's doubling.
Point DoublePoint(const Point& _p) noexcept
{
  const FieldElement25519 a = FieldSquare(_p.x);
  const FieldElement25519 b = FieldSquare(_p.y);
  const FieldElement25519 zz = FieldSquare(_p.z);
  const FieldElement25519 c = FieldAdd(zz, zz);
  const FieldElement25519 h = FieldAdd(a, b);
  const FieldElement25519 e = FieldSubtract(h, FieldSquare(FieldAdd(_p.x, _p.y)));
  const FieldElement25519 g = FieldSubtract(a, b);
  const FieldElement25519 f = FieldAdd(c, g);
  return {.x = FieldMultiply(e, f), .y = FieldMultiply(g, h), .z = FieldMultiply(f, g), .t = FieldMultiply(e, h)};
}

Point NegatePoint(const Point& _p) noexcept
{
  return {.x = FieldSubtract(FIELD_ZERO, _p.x), .y = _p.y, .z = _p.z, .t = FieldSubtract(FIELD_ZERO, _p.t)};
}

Point SelectPoint(std::uint64_t _choice, const Point& _whenOne, const Point& _whenZero) noexcept
{
  return {.x = FieldSelect(_choice, _whenOne.x, _whenZero.x),
          .y = FieldSelect(_choice, _whenOne.y, _whenZero.y),
          .z = FieldSelect(_choice, _whenOne.z, _whenZero.z),
          .t = FieldSelect(_choice, _whenOne.t, _whenZero.t)};
}

// [_scalar]_point, for any scalar below 2^256, four bits at a time from the top. The scalar may be secret: every step
// doubles four times, reads all sixteen multiples to take one, and adds it, whatever the four bits are.
Point MultiplyPoint(const ScalarBytes& _scalar, const Point& _point) noexcept
{
  std::array<Point, 16> multiples{};
  multiples[0] = NEUTRAL_POINT;
  for (std::size_t index = 1; index < multiples.size(); ++index)
  {
    multiples[index] = AddPoints(multiples[index - 1], _point);
  }

  Point result = NEUTRAL_POINT;
  Point chosen = NEUTRAL_POINT;
  for (std::size_t step = 0; step < _scalar.size() * 2; ++step)
  {
    for (std::size_t count = 0; count < 4; ++count)
    {
      result = DoublePoint(result);
    }
    const std::size_t nibbleIndex = _scalar.size() * 2 - 1 - step;
    const std::uint64_t nibble = (static_cast<std::uint64_t>(_scalar[nibbleIndex / 2]) >> (4 * (nibbleIndex % 2))) & 0xFu;
    chosen = NEUTRAL_POINT;
    for (std::uint64_t index = 0; index < multiples.size(); ++index)
    {
      // 1 where index is the nibble: only then does taking 1 away borrow from the bits above.
      const std::uint64_t isChosen = ((index ^ nibble) - 1u) >> 63u;
      chosen = SelectPoint(isChosen, multiples[index], chosen);
    }
    result = AddPoints(result, chosen);
  }
  SecureWipeObject(chosen);
  return result;
}

// Section 5.1.2: y, with the lowest bit of x in the top bit.
std::array<std::uint8_t, 32> EncodePoint(const Point& _p) noexcept
{
  const FieldElement25519 inverseOfZ = FieldInvert(_p.z);
  const std::array<std::uint8_t, 32> x = FieldToBytes(FieldMultiply(_p.x, inverseOfZ));
  std::array<std::uint8_t, 32> encoded = FieldToBytes(FieldMultiply(_p.y, inverseOfZ));
  encoded[31] = static_cast<std::uint8_t>(encoded[31] | ((x[0] & 1u) << 7u));
  return encoded;
}

// Section 5.1.3. False, with nothing written, for anything but the one encoding of a point: a y that is not below p, a
// y that no point has, or a sign for an x of zero. The bytes are public.
bool DecodePoint(std::span<const std::uint8_t, 32> _bytes, Point& _outPoint) noexcept
{
  const std::uint32_t sign = static_cast<std::uint32_t>(_bytes[31]) >> 7u;
  const FieldElement25519 y = FieldFromBytes(_bytes);
  std::array<std::uint8_t, 32> canonical = FieldToBytes(y);
  canonical[31] = static_cast<std::uint8_t>(canonical[31] | (sign << 7u));
  if (!std::ranges::equal(canonical, _bytes))
  {
    return false;
  }

  // x^2 = (y^2 - 1) / (d y^2 + 1) = u / v, and a root of it, if it has one, is u v^3 (u v^7)^((p-5)/8), or that times
  // the square root of -1.
  const FieldElement25519 ySquared = FieldSquare(y);
  const FieldElement25519 u = FieldSubtract(ySquared, FIELD_ONE);
  const FieldElement25519 v = FieldAdd(FieldMultiply(CURVE_D, ySquared), FIELD_ONE);
  const FieldElement25519 v3 = FieldMultiply(FieldSquare(v), v);
  const FieldElement25519 v7 = FieldMultiply(FieldSquare(v3), v);
  FieldElement25519 x = FieldMultiply(FieldMultiply(u, v3), FieldPowerForRoot(FieldMultiply(u, v7)));
  const FieldElement25519 check = FieldMultiply(v, FieldSquare(x));
  if (!FieldEqual(check, u))
  {
    if (!FieldEqual(check, FieldSubtract(FIELD_ZERO, u)))
    {
      return false;
    }
    x = FieldMultiply(x, ROOT_OF_MINUS_ONE);
  }

  if (FieldEqual(x, FIELD_ZERO) && sign == 1)
  {
    return false;
  }
  if ((FieldToBytes(x)[0] & 1u) != sign)
  {
    x = FieldSubtract(FIELD_ZERO, x);
  }
  _outPoint = {.x = x, .y = y, .z = FIELD_ONE, .t = FieldMultiply(x, y)};
  return true;
}

// Whether [8]_p is the neutral point: x = 0 and y = 1, which is Y = Z.
bool IsNeutralTimesEight(const Point& _p) noexcept
{
  const Point eightfold = DoublePoint(DoublePoint(DoublePoint(_p)));
  return FieldEqual(eightfold.x, FIELD_ZERO) && FieldEqual(eightfold.y, eightfold.z);
}

ScalarWords LoadScalar(std::span<const std::uint8_t, 32> _bytes) noexcept
{
  ScalarWords words{};
  for (std::size_t index = 0; index < SCALAR_WORDS; ++index)
  {
    words[index] = CoreLibrary::LoadLe32(_bytes.data() + index * 4);
  }
  return words;
}

// `_a` - L into `_outDifference`, modulo 2^256. Returns 1 if that wrapped, so if `_a` is below L, and 0 if not.
std::uint32_t SubtractOrder(const ScalarWords& _a, ScalarWords& _outDifference) noexcept
{
  std::uint64_t borrow = 0;
  for (std::size_t index = 0; index < SCALAR_WORDS; ++index)
  {
    const std::uint64_t difference = static_cast<std::uint64_t>(_a[index]) - ORDER[index] - borrow;
    _outDifference[index] = static_cast<std::uint32_t>(difference & 0xFFFFFFFFu);
    borrow = difference >> 63u;
  }
  return static_cast<std::uint32_t>(borrow);
}

// A 512-bit number, little-endian, modulo L. One bit at a time from the top: double what there is, add the bit, and
// take L off if it fits, by selecting and not by asking. It is slow for a reduction and small beside the point
// arithmetic, and it has no estimate in it that could be wrong for a rare input.
ScalarBytes ReduceModuloOrder(std::span<const std::uint8_t, 64> _number) noexcept
{
  ScalarWords remainder{};
  ScalarWords difference{};
  for (std::size_t step = 0; step < _number.size() * 8; ++step)
  {
    const std::size_t bitIndex = _number.size() * 8 - 1 - step;
    // The remainder is below L < 2^253, so doubling it does not reach past the top word.
    std::uint32_t carry = (static_cast<std::uint32_t>(_number[bitIndex / 8]) >> (bitIndex % 8)) & 1u;
    for (std::uint32_t& word : remainder)
    {
      const std::uint32_t next = word >> 31u;
      word = (word << 1u) | carry;
      carry = next;
    }
    const std::uint32_t keepMask = 0u - SubtractOrder(remainder, difference);
    for (std::size_t index = 0; index < SCALAR_WORDS; ++index)
    {
      remainder[index] = (remainder[index] & keepMask) | (difference[index] & ~keepMask);
    }
  }

  ScalarBytes bytes{};
  for (std::size_t index = 0; index < SCALAR_WORDS; ++index)
  {
    CoreLibrary::StoreLe32(bytes.data() + index * 4, remainder[index]);
  }
  SecureWipeObject(remainder);
  SecureWipeObject(difference);
  return bytes;
}

// (_a * _b + _c) modulo L. The product of two numbers below 2^256 and one more below 2^256 stay below 2^512.
ScalarBytes MultiplyAddModuloOrder(const ScalarBytes& _a, const ScalarBytes& _b, const ScalarBytes& _c) noexcept
{
  ScalarWords a = LoadScalar(_a);
  ScalarWords b = LoadScalar(_b);
  ScalarWords c = LoadScalar(_c);
  std::array<std::uint32_t, SCALAR_WORDS * 2> sum{};
  std::ranges::copy(c, sum.begin());
  for (std::size_t i = 0; i < SCALAR_WORDS; ++i)
  {
    std::uint64_t carry = 0;
    for (std::size_t j = 0; j < SCALAR_WORDS; ++j)
    {
      const std::uint64_t term = static_cast<std::uint64_t>(a[i]) * b[j] + sum[i + j] + carry;
      sum[i + j] = static_cast<std::uint32_t>(term & 0xFFFFFFFFu);
      carry = term >> 32u;
    }
    // Adding c leaves a carry that can run past this word, so it is taken to the end. How far is not asked.
    for (std::size_t place = i + SCALAR_WORDS; place < sum.size(); ++place)
    {
      const std::uint64_t term = sum[place] + carry;
      sum[place] = static_cast<std::uint32_t>(term & 0xFFFFFFFFu);
      carry = term >> 32u;
    }
  }

  std::array<std::uint8_t, 64> sumBytes{};
  for (std::size_t index = 0; index < sum.size(); ++index)
  {
    CoreLibrary::StoreLe32(sumBytes.data() + index * 4, sum[index]);
  }
  const ScalarBytes result = ReduceModuloOrder(sumBytes);
  SecureWipeObject(a);
  SecureWipeObject(b);
  SecureWipeObject(c);
  SecureWipeObject(sum);
  SecureWipeObject(sumBytes);
  return result;
}

// The hash of the three parts as one message, modulo L.
ScalarBytes HashToScalar(std::span<const std::uint8_t> _first, std::span<const std::uint8_t> _second,
                         std::span<const std::uint8_t> _third) noexcept
{
  Sha512 sha;
  sha.Update(_first);
  sha.Update(_second);
  sha.Update(_third);
  std::array<std::uint8_t, SHA512_HASH_BYTES> hash{};
  sha.Finish(hash);
  const ScalarBytes scalar = ReduceModuloOrder(hash);
  SecureWipeObject(hash);
  return scalar;
}

} // namespace

void ExpandEd25519(std::span<const std::uint8_t, ED25519_SEED_BYTES> _seed, Ed25519Secret& _outSecret) noexcept
{
  Sha512 sha;
  sha.Update(_seed);
  std::array<std::uint8_t, SHA512_HASH_BYTES> hash{};
  sha.Finish(hash);
  std::copy_n(hash.begin(), 32, _outSecret.scalar.begin());
  std::copy_n(hash.begin() + 32, 32, _outSecret.prefix.begin());
  SecureWipeObject(hash);

  // Section 5.1.5: the scalar is a multiple of 8, and its highest bit is bit 254.
  _outSecret.scalar[0] = static_cast<std::uint8_t>(_outSecret.scalar[0] & 0xF8u);
  _outSecret.scalar[31] = static_cast<std::uint8_t>((_outSecret.scalar[31] & 0x7Fu) | 0x40u);

  Point publicPoint = MultiplyPoint(_outSecret.scalar, BASE_POINT);
  _outSecret.publicKey = EncodePoint(publicPoint);
  SecureWipeObject(publicPoint);
}

void SignEd25519(const Ed25519Secret& _secret, std::span<const std::uint8_t> _message,
                 std::span<std::uint8_t, ED25519_SIGNATURE_BYTES> _outSignature) noexcept
{
  // Section 5.1.6: r = H(prefix, M), R = [r]B, k = H(R, A, M), S = r + k s.
  ScalarBytes r = HashToScalar(_secret.prefix, _message, {});
  Point rPoint = MultiplyPoint(r, BASE_POINT);
  const std::array<std::uint8_t, 32> encodedR = EncodePoint(rPoint);
  const ScalarBytes k = HashToScalar(encodedR, _secret.publicKey, _message);
  const ScalarBytes s = MultiplyAddModuloOrder(k, _secret.scalar, r);
  std::ranges::copy(encodedR, _outSignature.begin());
  std::ranges::copy(s, _outSignature.begin() + 32);
  SecureWipeObject(r);
  SecureWipeObject(rPoint);
}

bool VerifyEd25519(std::span<const std::uint8_t, ED25519_PUBLIC_KEY_BYTES> _publicKey, std::span<const std::uint8_t> _message,
                   std::span<const std::uint8_t, ED25519_SIGNATURE_BYTES> _signature) noexcept
{
  const std::span<const std::uint8_t, 32> encodedR = _signature.first<32>();
  const std::span<const std::uint8_t, 32> encodedS = _signature.last<32>();
  ScalarWords unused{};
  if (SubtractOrder(LoadScalar(encodedS), unused) == 0)
  {
    return false;
  }
  Point a;
  Point r;
  if (!DecodePoint(_publicKey, a) || !DecodePoint(encodedR, r) || IsNeutralTimesEight(a))
  {
    return false;
  }

  // [8]([S]B - [k]A - R) is the neutral point. The multiplication by 8 comes last: k is reduced modulo L, which leaves
  // [k]A the same only up to a point of small order, and the 8 removes that.
  ScalarBytes s{};
  std::ranges::copy(encodedS, s.begin());
  const ScalarBytes k = HashToScalar(encodedR, _publicKey, _message);
  const Point left = MultiplyPoint(s, BASE_POINT);
  const Point right = AddPoints(MultiplyPoint(k, a), r);
  return IsNeutralTimesEight(AddPoints(left, NegatePoint(right)));
}

} // namespace Neuron::Crypto
