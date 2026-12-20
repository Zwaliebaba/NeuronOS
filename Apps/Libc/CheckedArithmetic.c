// CheckedArithmetic.c — what the macros of stdckdint.h call (stage 3b). The exact result of the operation is worked out
// as a sign and a magnitude of 128 bits, which holds any sum, difference or product of two 64-bit integers, and is
// then compared with the range of the result's type and stored, wrapped.
#include <stdbool.h>
#include <stddef.h>
#include <stdckdint.h>
#include <stdint.h>

typedef struct Wide Wide;

/// A sign and a magnitude of 128 bits. Zero is never negative.
struct Wide
{
  bool isNegative;
  uint64_t high;
  uint64_t low;
};

/// An operand as a number: its bits are a two's complement if it is signed.
static Wide WideFrom(uint64_t _bits, bool _isSigned)
{
  Wide wide;
  wide.high = 0;
  wide.isNegative = _isSigned && (_bits >> 63) != 0;
  wide.low = wide.isNegative ? 0 - _bits : _bits;
  return wide;
}

/// Compares the magnitudes: negative, zero or positive as `_left` is less than, equal to or greater than `_right`.
static int CompareMagnitudes(Wide _left, Wide _right)
{
  if (_left.high != _right.high)
  {
    return _left.high < _right.high ? -1 : 1;
  }
  if (_left.low != _right.low)
  {
    return _left.low < _right.low ? -1 : 1;
  }
  return 0;
}

/// The sum of the magnitudes, which cannot carry out of 128 bits when each is under 2^65, as these are.
static Wide AddMagnitudes(Wide _left, Wide _right)
{
  Wide sum;
  sum.isNegative = _left.isNegative;
  sum.low = _left.low + _right.low;
  sum.high = _left.high + _right.high + (sum.low < _left.low ? 1 : 0);
  return sum;
}

/// The magnitude `_large` less the magnitude `_small`, which is no more than it, with the sign of `_large`.
static Wide SubtractMagnitudes(Wide _large, Wide _small)
{
  Wide difference;
  difference.low = _large.low - _small.low;
  difference.high = _large.high - _small.high - (_large.low < _small.low ? 1 : 0);
  difference.isNegative = _large.isNegative && (difference.high != 0 || difference.low != 0);
  return difference;
}

static Wide Add(Wide _left, Wide _right)
{
  if (_left.isNegative == _right.isNegative)
  {
    return AddMagnitudes(_left, _right);
  }
  return CompareMagnitudes(_left, _right) >= 0 ? SubtractMagnitudes(_left, _right) : SubtractMagnitudes(_right, _left);
}

static Wide Multiply(Wide _left, Wide _right)
{
  // The operands are 64 bits and the product 128: four products of 32-bit halves.
  const uint64_t leftLow = _left.low & 0xFFFFFFFFu;
  const uint64_t leftHigh = _left.low >> 32;
  const uint64_t rightLow = _right.low & 0xFFFFFFFFu;
  const uint64_t rightHigh = _right.low >> 32;
  const uint64_t lowLow = leftLow * rightLow;
  const uint64_t lowHigh = leftLow * rightHigh;
  const uint64_t highLow = leftHigh * rightLow;
  const uint64_t highHigh = leftHigh * rightHigh;
  // The middle column is the sum of three numbers under 2^32, so it fits, and what it carries past 32 bits goes on to the
  // high word.
  const uint64_t middle = (lowLow >> 32) + (lowHigh & 0xFFFFFFFFu) + (highLow & 0xFFFFFFFFu);
  Wide product;
  product.low = (lowLow & 0xFFFFFFFFu) | (middle << 32);
  product.high = highHigh + (lowHigh >> 32) + (highLow >> 32) + (middle >> 32);
  product.isNegative = _left.isNegative != _right.isNegative && (product.high != 0 || product.low != 0);
  return product;
}

bool NcLibcChecked(NcLibcCheckedOperation _operation, unsigned long long _left, bool _isLeftSigned, unsigned long long _right,
                   bool _isRightSigned, void* _result, size_t _resultBytes, bool _isResultSigned)
{
  const Wide left = WideFrom(_left, _isLeftSigned);
  Wide right = WideFrom(_right, _isRightSigned);
  Wide exact;
  if (_operation == NcLibcCheckedOperationMultiply)
  {
    exact = Multiply(left, right);
  }
  else
  {
    if (_operation == NcLibcCheckedOperationSubtract && (right.high != 0 || right.low != 0))
    {
      right.isNegative = !right.isNegative;
    }
    exact = Add(left, right);
  }

  // The result's range: the largest magnitude a positive result may have, and a negative one.
  const unsigned int width = (unsigned int)_resultBytes * 8u;
  const uint64_t unsignedMax = width == 64 ? UINT64_MAX : (1ULL << width) - 1;
  const uint64_t positiveMax = _isResultSigned ? unsignedMax >> 1 : unsignedMax;
  const uint64_t negativeMax = _isResultSigned ? positiveMax + 1 : 0;
  const uint64_t limit = exact.isNegative ? negativeMax : positiveMax;
  const bool isOverflow = exact.high != 0 || exact.low > limit;

  // The exact result's low 64 bits in two's complement, and the low bytes of those.
  const uint64_t wrapped = exact.isNegative ? 0 - exact.low : exact.low;
  switch (_resultBytes)
  {
  case 1:
    *(uint8_t*)_result = (uint8_t)wrapped;
    break;
  case 2:
    *(uint16_t*)_result = (uint16_t)wrapped;
    break;
  case 4:
    *(uint32_t*)_result = (uint32_t)wrapped;
    break;
  default:
    *(uint64_t*)_result = wrapped;
    break;
  }
  return isOverflow;
}
