// NcLibc.h — what the library's own files share, and no app includes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "Nc/Nc.h"

/// What `stop` reports when a program aborts.
constexpr uint32_t NC_LIBC_ABORT_CODE = 6;

/// What `stop` reports when free or realloc is handed a pointer the allocator did not give out, or one it has already
/// taken back (ADR-017).
constexpr uint32_t NC_LIBC_HEAP_MISUSE_CODE = 7;

/// Writes what the program has written to standard output and not yet handed to the console.
void NcLibcFlushOutput(void);

// The last step of exit and of abort, which ncc makes `end` and `stop` of (Design/Compiler.md, "What the compiler
// knows beyond a header"). The names are the implementation's to give, which ncc's library is.
NC_BUILTIN [[noreturn]] void __nc_end(int _status);
NC_BUILTIN [[noreturn]] void __nc_stop(int _code);

// Where the heap begins and ends: two addresses ncc knows, and asking for either is what gives a component a heap
// (ADR-017).
NC_BUILTIN void* __nc_heap_begin(void);
NC_BUILTIN void* __nc_heap_end(void);

// The square root as the instruction, correctly rounded, which cannot set errno. `sqrt` and `sqrtf` of math.h put the
// domain error in front of it, and a routine of the library that cannot pass a negative number calls it directly. A
// compiler other than ncc (Build/CheckMath.py builds the library with clang) has a definition of its own.
#ifdef __NCC__
NC_BUILTIN double __nc_sqrt(double _value);
NC_BUILTIN float __nc_sqrtf(float _value);
#else
static inline double __nc_sqrt(double _value)
{
  return __builtin_elementwise_sqrt(_value);
}

static inline float __nc_sqrtf(float _value)
{
  return __builtin_elementwise_sqrt(_value);
}
#endif

/// The most significant digits a value of Decimal.c's can hold, and the most it is ever given to convert. The exact decimal
/// expansion of a double has at most 767 significant digits (the smallest subnormal, 2^-1074, has 751, and the longest
/// is 767), and the midpoint between two neighboring doubles at most 768. 800 holds either, and leaves room beyond the
/// 768 that a conversion of decimal text to binary has to keep before a final digit stands for all that follows.
constexpr int NC_LIBC_DECIMAL_DIGITS_MAX = 800;

/// A positive number as decimal digits: value = 0.d1d2d3... x 10^exponent, with no leading zeros, and the trailing
/// zeros dropped. Zero is a count of 0.
typedef struct NcLibcDecimal NcLibcDecimal;

struct NcLibcDecimal
{
  char digits[NC_LIBC_DECIMAL_DIGITS_MAX]; // '0' to '9', and not a null-terminated string
  int count;
  int exponent;
};

/// Rounds the exact decimal expansion of a finite, non-negative value to the nearest, ties to even: with `_isFixed`
/// at `_count` digits after the decimal point (`_count` is 0 or more), otherwise at `_count` significant digits
/// (`_count` is 1 or more). The count may be as large as INT_MAX: the digits beyond the value's own are zeros, and
/// the caller pads them.
void NcLibcDecimalRound(double _magnitude, bool _isFixed, int _count, NcLibcDecimal* _out);

/// The double, or the float, nearest to the number 0.`_digits` x 10^`_exponent`, ties to even, rounded once from the
/// exact value: a float is never made by way of a double. The digits are '0' to '9', and there are `_count` of them.
/// A caller that has more than NC_LIBC_DECIMAL_DIGITS_MAX of them gives the first one fewer and a '1' after those if
/// any it left out is not '0': that is as good as the whole, because no number halfway between two floating values has
/// as many digits as are kept before the '1', so the '1' tells only "more than the halfway point" and never "equal". A
/// value too large for the format is infinity, one too small is a zero, and both keep the sign.
double NcLibcDecimalToDouble(const char* _digits, int _count, int _exponent, bool _isNegative);
float NcLibcDecimalToFloat(const char* _digits, int _count, int _exponent, bool _isNegative);

/// The double, or the float, nearest to `_mantissa` x 2^`_exponent`, ties to even. With `_isSticky`, the exact value is
/// a little more than that: it has bits below the mantissa's least one. `_mantissa` need not be normalized.
double NcLibcBinaryToDouble(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative);
float NcLibcBinaryToFloat(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative);

/// Each of the four above, and `*_isOutOfRange` says whether the number was out of the format's range as strtod sets ERANGE
/// for it, which is glibc's rule: the result is infinity though the number was finite; or it is zero or a subnormal number
/// and not the value itself; or it is the least normal number from a value that was below it when rounded to the format's
/// full precision with no least exponent.
double NcLibcDecimalToDoubleWithRange(const char* _digits, int _count, int _exponent, bool _isNegative, bool* _isOutOfRange);
float NcLibcDecimalToFloatWithRange(const char* _digits, int _count, int _exponent, bool _isNegative, bool* _isOutOfRange);
double NcLibcBinaryToDoubleWithRange(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative, bool* _isOutOfRange);
float NcLibcBinaryToFloatWithRange(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative, bool* _isOutOfRange);
