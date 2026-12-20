// stdbit.h — the library's, stage 3b (Design/Compiler.md, "The stages"): the bit and byte utilities of C23 7.18, on a
// little-endian machine. Each has a function for each of the five unsigned types (`_uc` to `_ull`), and a type-generic
// macro that takes any unsigned standard integer type, or `unsigned _BitInt(N)`, and is evaluated once: a value of
// another type has no meaning there, and is not refused. One library function does the work of all of them. It is told
// the value, widened, and the largest value of the type, which is the type's width as a run of ones: the macros get it
// as `(typeof(x))-1`.
#pragma once

#include <stdbool.h>

#define __STDC_VERSION_STDBIT_H__ 202311L
#define __STDC_ENDIAN_LITTLE__ 1234
#define __STDC_ENDIAN_BIG__ 4321
#define __STDC_ENDIAN_NATIVE__ __STDC_ENDIAN_LITTLE__

/// What the library function is asked to work out, in the order of C23 7.18.
typedef enum NcLibcStdbitOperation : unsigned int
{
  NcLibcStdbitOperationLeadingZeros,
  NcLibcStdbitOperationLeadingOnes,
  NcLibcStdbitOperationTrailingZeros,
  NcLibcStdbitOperationTrailingOnes,
  NcLibcStdbitOperationFirstLeadingZero,
  NcLibcStdbitOperationFirstLeadingOne,
  NcLibcStdbitOperationFirstTrailingZero,
  NcLibcStdbitOperationFirstTrailingOne,
  NcLibcStdbitOperationCountZeros,
  NcLibcStdbitOperationCountOnes,
  NcLibcStdbitOperationHasSingleBit,
  NcLibcStdbitOperationBitWidth,
  NcLibcStdbitOperationBitFloor,
  NcLibcStdbitOperationBitCeil
} NcLibcStdbitOperation;

/// The operation on `_value`, taken as a number of the width that `_maximum` has bits set. The count and the index
/// operations give a number of bits, has_single_bit gives 0 or 1, and bit_floor and bit_ceil give the number itself, in
/// the type's width: a bit_ceil that does not fit is 0.
unsigned long long NcLibcStdbit(NcLibcStdbitOperation _operation, unsigned long long _value, unsigned long long _maximum);

/// leading zeros
unsigned int stdc_leading_zeros_uc(unsigned char _value);
unsigned int stdc_leading_zeros_us(unsigned short _value);
unsigned int stdc_leading_zeros_ui(unsigned int _value);
unsigned int stdc_leading_zeros_ul(unsigned long _value);
unsigned int stdc_leading_zeros_ull(unsigned long long _value);
#define stdc_leading_zeros(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingZeros, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// leading ones
unsigned int stdc_leading_ones_uc(unsigned char _value);
unsigned int stdc_leading_ones_us(unsigned short _value);
unsigned int stdc_leading_ones_ui(unsigned int _value);
unsigned int stdc_leading_ones_ul(unsigned long _value);
unsigned int stdc_leading_ones_ull(unsigned long long _value);
#define stdc_leading_ones(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationLeadingOnes, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// trailing zeros
unsigned int stdc_trailing_zeros_uc(unsigned char _value);
unsigned int stdc_trailing_zeros_us(unsigned short _value);
unsigned int stdc_trailing_zeros_ui(unsigned int _value);
unsigned int stdc_trailing_zeros_ul(unsigned long _value);
unsigned int stdc_trailing_zeros_ull(unsigned long long _value);
#define stdc_trailing_zeros(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingZeros, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// trailing ones
unsigned int stdc_trailing_ones_uc(unsigned char _value);
unsigned int stdc_trailing_ones_us(unsigned short _value);
unsigned int stdc_trailing_ones_ui(unsigned int _value);
unsigned int stdc_trailing_ones_ul(unsigned long _value);
unsigned int stdc_trailing_ones_ull(unsigned long long _value);
#define stdc_trailing_ones(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationTrailingOnes, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// first leading zero
unsigned int stdc_first_leading_zero_uc(unsigned char _value);
unsigned int stdc_first_leading_zero_us(unsigned short _value);
unsigned int stdc_first_leading_zero_ui(unsigned int _value);
unsigned int stdc_first_leading_zero_ul(unsigned long _value);
unsigned int stdc_first_leading_zero_ull(unsigned long long _value);
#define stdc_first_leading_zero(_value)                                                            \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingZero, (unsigned long long)(_value), \
                              (unsigned long long)((typeof(_value))-1)))

/// first leading one
unsigned int stdc_first_leading_one_uc(unsigned char _value);
unsigned int stdc_first_leading_one_us(unsigned short _value);
unsigned int stdc_first_leading_one_ui(unsigned int _value);
unsigned int stdc_first_leading_one_ul(unsigned long _value);
unsigned int stdc_first_leading_one_ull(unsigned long long _value);
#define stdc_first_leading_one(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstLeadingOne, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// first trailing zero
unsigned int stdc_first_trailing_zero_uc(unsigned char _value);
unsigned int stdc_first_trailing_zero_us(unsigned short _value);
unsigned int stdc_first_trailing_zero_ui(unsigned int _value);
unsigned int stdc_first_trailing_zero_ul(unsigned long _value);
unsigned int stdc_first_trailing_zero_ull(unsigned long long _value);
#define stdc_first_trailing_zero(_value)                                                            \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingZero, (unsigned long long)(_value), \
                              (unsigned long long)((typeof(_value))-1)))

/// first trailing one
unsigned int stdc_first_trailing_one_uc(unsigned char _value);
unsigned int stdc_first_trailing_one_us(unsigned short _value);
unsigned int stdc_first_trailing_one_ui(unsigned int _value);
unsigned int stdc_first_trailing_one_ul(unsigned long _value);
unsigned int stdc_first_trailing_one_ull(unsigned long long _value);
#define stdc_first_trailing_one(_value)                                                            \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationFirstTrailingOne, (unsigned long long)(_value), \
                              (unsigned long long)((typeof(_value))-1)))

/// count zeros
unsigned int stdc_count_zeros_uc(unsigned char _value);
unsigned int stdc_count_zeros_us(unsigned short _value);
unsigned int stdc_count_zeros_ui(unsigned int _value);
unsigned int stdc_count_zeros_ul(unsigned long _value);
unsigned int stdc_count_zeros_ull(unsigned long long _value);
#define stdc_count_zeros(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountZeros, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// count ones
unsigned int stdc_count_ones_uc(unsigned char _value);
unsigned int stdc_count_ones_us(unsigned short _value);
unsigned int stdc_count_ones_ui(unsigned int _value);
unsigned int stdc_count_ones_ul(unsigned long _value);
unsigned int stdc_count_ones_ull(unsigned long long _value);
#define stdc_count_ones(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationCountOnes, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// has single bit
bool stdc_has_single_bit_uc(unsigned char _value);
bool stdc_has_single_bit_us(unsigned short _value);
bool stdc_has_single_bit_ui(unsigned int _value);
bool stdc_has_single_bit_ul(unsigned long _value);
bool stdc_has_single_bit_ull(unsigned long long _value);
#define stdc_has_single_bit(_value) \
  ((bool)NcLibcStdbit(NcLibcStdbitOperationHasSingleBit, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// bit width
unsigned int stdc_bit_width_uc(unsigned char _value);
unsigned int stdc_bit_width_us(unsigned short _value);
unsigned int stdc_bit_width_ui(unsigned int _value);
unsigned int stdc_bit_width_ul(unsigned long _value);
unsigned int stdc_bit_width_ull(unsigned long long _value);
#define stdc_bit_width(_value) \
  ((unsigned int)NcLibcStdbit(NcLibcStdbitOperationBitWidth, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// bit floor
unsigned char stdc_bit_floor_uc(unsigned char _value);
unsigned short stdc_bit_floor_us(unsigned short _value);
unsigned int stdc_bit_floor_ui(unsigned int _value);
unsigned long stdc_bit_floor_ul(unsigned long _value);
unsigned long long stdc_bit_floor_ull(unsigned long long _value);
#define stdc_bit_floor(_value) \
  ((typeof(_value))NcLibcStdbit(NcLibcStdbitOperationBitFloor, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))

/// bit ceil
unsigned char stdc_bit_ceil_uc(unsigned char _value);
unsigned short stdc_bit_ceil_us(unsigned short _value);
unsigned int stdc_bit_ceil_ui(unsigned int _value);
unsigned long stdc_bit_ceil_ul(unsigned long _value);
unsigned long long stdc_bit_ceil_ull(unsigned long long _value);
#define stdc_bit_ceil(_value) \
  ((typeof(_value))NcLibcStdbit(NcLibcStdbitOperationBitCeil, (unsigned long long)(_value), (unsigned long long)((typeof(_value))-1)))
