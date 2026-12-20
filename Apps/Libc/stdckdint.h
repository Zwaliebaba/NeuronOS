// stdckdint.h — the library's, stage 3b (Design/Compiler.md, "The stages"): checked integer arithmetic, C23 7.20. Each
// macro adds, subtracts or multiplies two integers as if their types had no limits, stores the result wrapped into the
// type `_result` points to, and is true if that changed the value. An operand is any integer type but plain char and
// bool, and so is the result's: a macro that is given another is refused by the compiler, since the `_Generic` that
// names the type has no default. (A bit-precise integer is refused too. An enumerated type is not: it is its own
// underlying type for `_Generic`, so it is taken as that.) Each argument is evaluated once.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define __STDC_VERSION_STDCKDINT_H__ 202311L

typedef enum NcLibcCheckedOperation : unsigned int
{
  NcLibcCheckedOperationAdd,
  NcLibcCheckedOperationSubtract,
  NcLibcCheckedOperationMultiply
} NcLibcCheckedOperation;

/// The operation on two integers, each given as its 64 bits and whether it is signed (the bits of a signed one are
/// its two's complement). The exact result is stored into the `_resultBytes` bytes at `_result`, little-endian,
/// wrapped to that many bytes as a signed or an unsigned integer, and the function is true when the result is not the
/// exact one.
bool NcLibcChecked(NcLibcCheckedOperation _operation, unsigned long long _left, bool _isLeftSigned, unsigned long long _right,
                   bool _isRightSigned, void* _result, size_t _resultBytes, bool _isResultSigned);

/// Whether an operand or a result is of a signed type, by the type it has.
#define NC_LIBC_IS_SIGNED_TYPE(_value) \
  _Generic((_value),                   \
    signed char: true,                 \
    short: true,                       \
    int: true,                         \
    long: true,                        \
    long long: true,                   \
    unsigned char: false,              \
    unsigned short: false,             \
    unsigned int: false,               \
    unsigned long: false,              \
    unsigned long long: false)

#define NC_LIBC_CHECKED(_operation, _result, _left, _right)                                                             \
  NcLibcChecked((_operation), (unsigned long long)(_left), NC_LIBC_IS_SIGNED_TYPE(_left), (unsigned long long)(_right), \
                NC_LIBC_IS_SIGNED_TYPE(_right), (_result), sizeof(*(_result)), NC_LIBC_IS_SIGNED_TYPE(*(_result)))

#define ckd_add(_result, _left, _right) NC_LIBC_CHECKED(NcLibcCheckedOperationAdd, _result, _left, _right)
#define ckd_sub(_result, _left, _right) NC_LIBC_CHECKED(NcLibcCheckedOperationSubtract, _result, _left, _right)
#define ckd_mul(_result, _left, _right) NC_LIBC_CHECKED(NcLibcCheckedOperationMultiply, _result, _left, _right)
