// BitUtilities.c — the bit and byte utilities of stdbit.h (stage 3b). One function, which knows the width of the type it is
// asked about, does all the work; each of the 70 named functions is a call of it with its type's width.
#include <stdbit.h>

/// How many bits a number needs: 0 for 0.
static unsigned int BitsNeeded(unsigned long long _value)
{
  unsigned int count = 0;
  while (_value != 0)
  {
    ++count;
    _value >>= 1;
  }
  return count;
}

static unsigned int OnesIn(unsigned long long _value)
{
  unsigned int count = 0;
  while (_value != 0)
  {
    count += (unsigned int)(_value & 1);
    _value >>= 1;
  }
  return count;
}

/// How many zero bits are below the lowest one, which is `_width` if there is none.
static unsigned int ZerosBelowLowestOne(unsigned long long _value, unsigned int _width)
{
  if (_value == 0)
  {
    return _width;
  }
  unsigned int count = 0;
  while ((_value & 1) == 0)
  {
    ++count;
    _value >>= 1;
  }
  return count;
}

unsigned long long NcLibcStdbit(NcLibcStdbitOperation _operation, unsigned long long _value, unsigned long long _maximum)
{
  const unsigned int width = OnesIn(_maximum);
  const unsigned long long bits = _value & _maximum;
  const unsigned long long inverse = ~bits & _maximum;
  switch (_operation)
  {
  case NcLibcStdbitOperationLeadingZeros:
    return width - BitsNeeded(bits);
  case NcLibcStdbitOperationLeadingOnes:
    return width - BitsNeeded(inverse);
  case NcLibcStdbitOperationTrailingZeros:
    return ZerosBelowLowestOne(bits, width);
  case NcLibcStdbitOperationTrailingOnes:
    return ZerosBelowLowestOne(inverse, width);
  case NcLibcStdbitOperationFirstLeadingZero:
    return inverse == 0 ? 0 : width - BitsNeeded(inverse) + 1;
  case NcLibcStdbitOperationFirstLeadingOne:
    return bits == 0 ? 0 : width - BitsNeeded(bits) + 1;
  case NcLibcStdbitOperationFirstTrailingZero:
    return inverse == 0 ? 0 : ZerosBelowLowestOne(inverse, width) + 1;
  case NcLibcStdbitOperationFirstTrailingOne:
    return bits == 0 ? 0 : ZerosBelowLowestOne(bits, width) + 1;
  case NcLibcStdbitOperationCountZeros:
    return width - OnesIn(bits);
  case NcLibcStdbitOperationCountOnes:
    return OnesIn(bits);
  case NcLibcStdbitOperationHasSingleBit:
    return OnesIn(bits) == 1;
  case NcLibcStdbitOperationBitWidth:
    return BitsNeeded(bits);
  case NcLibcStdbitOperationBitFloor:
    return bits == 0 ? 0 : 1ULL << (BitsNeeded(bits) - 1);
  case NcLibcStdbitOperationBitCeil:
  {
    if (bits <= 1)
    {
      return 1;
    }
    const unsigned int shift = BitsNeeded(bits - 1);
    return shift >= 64 ? 0 : (1ULL << shift) & _maximum;
  }
  }
  return 0;
}

unsigned int stdc_leading_zeros_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingZeros, _value, 255ULL);
}

unsigned int stdc_leading_zeros_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingZeros, _value, 65535ULL);
}

unsigned int stdc_leading_zeros_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingZeros, _value, 4294967295ULL);
}

unsigned int stdc_leading_zeros_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingZeros, _value, 18446744073709551615ULL);
}

unsigned int stdc_leading_zeros_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingZeros, _value, 18446744073709551615ULL);
}

unsigned int stdc_leading_ones_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingOnes, _value, 255ULL);
}

unsigned int stdc_leading_ones_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingOnes, _value, 65535ULL);
}

unsigned int stdc_leading_ones_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingOnes, _value, 4294967295ULL);
}

unsigned int stdc_leading_ones_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingOnes, _value, 18446744073709551615ULL);
}

unsigned int stdc_leading_ones_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingOnes, _value, 18446744073709551615ULL);
}

unsigned int stdc_trailing_zeros_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingZeros, _value, 255ULL);
}

unsigned int stdc_trailing_zeros_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingZeros, _value, 65535ULL);
}

unsigned int stdc_trailing_zeros_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingZeros, _value, 4294967295ULL);
}

unsigned int stdc_trailing_zeros_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingZeros, _value, 18446744073709551615ULL);
}

unsigned int stdc_trailing_zeros_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingZeros, _value, 18446744073709551615ULL);
}

unsigned int stdc_trailing_ones_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingOnes, _value, 255ULL);
}

unsigned int stdc_trailing_ones_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingOnes, _value, 65535ULL);
}

unsigned int stdc_trailing_ones_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingOnes, _value, 4294967295ULL);
}

unsigned int stdc_trailing_ones_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingOnes, _value, 18446744073709551615ULL);
}

unsigned int stdc_trailing_ones_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingOnes, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_leading_zero_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingZero, _value, 255ULL);
}

unsigned int stdc_first_leading_zero_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingZero, _value, 65535ULL);
}

unsigned int stdc_first_leading_zero_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingZero, _value, 4294967295ULL);
}

unsigned int stdc_first_leading_zero_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingZero, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_leading_zero_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingZero, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_leading_one_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingOne, _value, 255ULL);
}

unsigned int stdc_first_leading_one_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingOne, _value, 65535ULL);
}

unsigned int stdc_first_leading_one_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingOne, _value, 4294967295ULL);
}

unsigned int stdc_first_leading_one_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingOne, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_leading_one_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingOne, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_trailing_zero_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingZero, _value, 255ULL);
}

unsigned int stdc_first_trailing_zero_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingZero, _value, 65535ULL);
}

unsigned int stdc_first_trailing_zero_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingZero, _value, 4294967295ULL);
}

unsigned int stdc_first_trailing_zero_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingZero, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_trailing_zero_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingZero, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_trailing_one_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingOne, _value, 255ULL);
}

unsigned int stdc_first_trailing_one_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingOne, _value, 65535ULL);
}

unsigned int stdc_first_trailing_one_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingOne, _value, 4294967295ULL);
}

unsigned int stdc_first_trailing_one_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingOne, _value, 18446744073709551615ULL);
}

unsigned int stdc_first_trailing_one_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingOne, _value, 18446744073709551615ULL);
}

unsigned int stdc_count_zeros_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountZeros, _value, 255ULL);
}

unsigned int stdc_count_zeros_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountZeros, _value, 65535ULL);
}

unsigned int stdc_count_zeros_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountZeros, _value, 4294967295ULL);
}

unsigned int stdc_count_zeros_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountZeros, _value, 18446744073709551615ULL);
}

unsigned int stdc_count_zeros_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountZeros, _value, 18446744073709551615ULL);
}

unsigned int stdc_count_ones_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountOnes, _value, 255ULL);
}

unsigned int stdc_count_ones_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountOnes, _value, 65535ULL);
}

unsigned int stdc_count_ones_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountOnes, _value, 4294967295ULL);
}

unsigned int stdc_count_ones_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountOnes, _value, 18446744073709551615ULL);
}

unsigned int stdc_count_ones_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountOnes, _value, 18446744073709551615ULL);
}

bool stdc_has_single_bit_uc(unsigned char _value)
{
  return NcLibcStdbit(NcLibcStdbitOperationHasSingleBit, _value, 255ULL) != 0;
}

bool stdc_has_single_bit_us(unsigned short _value)
{
  return NcLibcStdbit(NcLibcStdbitOperationHasSingleBit, _value, 65535ULL) != 0;
}

bool stdc_has_single_bit_ui(unsigned int _value)
{
  return NcLibcStdbit(NcLibcStdbitOperationHasSingleBit, _value, 4294967295ULL) != 0;
}

bool stdc_has_single_bit_ul(unsigned long _value)
{
  return NcLibcStdbit(NcLibcStdbitOperationHasSingleBit, _value, 18446744073709551615ULL) != 0;
}

bool stdc_has_single_bit_ull(unsigned long long _value)
{
  return NcLibcStdbit(NcLibcStdbitOperationHasSingleBit, _value, 18446744073709551615ULL) != 0;
}

unsigned int stdc_bit_width_uc(unsigned char _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitWidth, _value, 255ULL);
}

unsigned int stdc_bit_width_us(unsigned short _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitWidth, _value, 65535ULL);
}

unsigned int stdc_bit_width_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitWidth, _value, 4294967295ULL);
}

unsigned int stdc_bit_width_ul(unsigned long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitWidth, _value, 18446744073709551615ULL);
}

unsigned int stdc_bit_width_ull(unsigned long long _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitWidth, _value, 18446744073709551615ULL);
}

unsigned char stdc_bit_floor_uc(unsigned char _value)
{
  return (unsigned char)NcLibcStdbit(NcLibcStdbitOperationBitFloor, _value, 255ULL);
}

unsigned short stdc_bit_floor_us(unsigned short _value)
{
  return (unsigned short)NcLibcStdbit(NcLibcStdbitOperationBitFloor, _value, 65535ULL);
}

unsigned int stdc_bit_floor_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitFloor, _value, 4294967295ULL);
}

unsigned long stdc_bit_floor_ul(unsigned long _value)
{
  return (unsigned long)NcLibcStdbit(NcLibcStdbitOperationBitFloor, _value, 18446744073709551615ULL);
}

unsigned long long stdc_bit_floor_ull(unsigned long long _value)
{
  return (unsigned long long)NcLibcStdbit(NcLibcStdbitOperationBitFloor, _value, 18446744073709551615ULL);
}

unsigned char stdc_bit_ceil_uc(unsigned char _value)
{
  return (unsigned char)NcLibcStdbit(NcLibcStdbitOperationBitCeil, _value, 255ULL);
}

unsigned short stdc_bit_ceil_us(unsigned short _value)
{
  return (unsigned short)NcLibcStdbit(NcLibcStdbitOperationBitCeil, _value, 65535ULL);
}

unsigned int stdc_bit_ceil_ui(unsigned int _value)
{
  return (unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitCeil, _value, 4294967295ULL);
}

unsigned long stdc_bit_ceil_ul(unsigned long _value)
{
  return (unsigned long)NcLibcStdbit(NcLibcStdbitOperationBitCeil, _value, 18446744073709551615ULL);
}

unsigned long long stdc_bit_ceil_ull(unsigned long long _value)
{
  return (unsigned long long)NcLibcStdbit(NcLibcStdbitOperationBitCeil, _value, 18446744073709551615ULL);
}
