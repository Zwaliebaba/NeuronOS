// Apps/CompilerTests/BitUtilities.c
//
// <stdbit.h> (C23 7.18): the endian macros, every type-generic macro on each unsigned standard integer type and on an
// unsigned _BitInt(13), and every function of the five types at 0, 1 and the largest value. A line is the type, the
// value, and the results in the order of the standard's list: leading zeros and ones, trailing zeros and ones, the first
// leading and trailing zero and one, count of zeros and ones, whether one bit is set, the bit width, the bit floor, and
// on a second line the bit ceiling for values it can hold. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 1 1 1 202311
// expect output: uchar 0000000000000000 lz 8 lo 0 tz 8 to 0 flz 1 flo 0 ftz 1 fto 0 cz 8 co 0 one 0 bw 0 bf 0
// expect output: uchar 0000000000000001 lz 7 lo 0 tz 0 to 1 flz 1 flo 8 ftz 2 fto 1 cz 7 co 1 one 1 bw 1 bf 1
// expect output: uchar 0000000000000002 lz 6 lo 0 tz 1 to 0 flz 1 flo 7 ftz 1 fto 2 cz 7 co 1 one 1 bw 2 bf 2
// expect output: uchar 0000000000000003 lz 6 lo 0 tz 0 to 2 flz 1 flo 7 ftz 3 fto 1 cz 6 co 2 one 0 bw 2 bf 2
// expect output: uchar 0000000000000040 lz 1 lo 0 tz 6 to 0 flz 1 flo 2 ftz 1 fto 7 cz 7 co 1 one 1 bw 7 bf 40
// expect output: uchar 0000000000000080 lz 0 lo 1 tz 7 to 0 flz 2 flo 1 ftz 1 fto 8 cz 7 co 1 one 1 bw 8 bf 80
// expect output: uchar 000000000000005a lz 1 lo 0 tz 1 to 0 flz 1 flo 2 ftz 1 fto 2 cz 4 co 4 one 0 bw 7 bf 40
// expect output: uchar 000000000000000f lz 4 lo 0 tz 0 to 4 flz 1 flo 5 ftz 5 fto 1 cz 4 co 4 one 0 bw 4 bf 8
// expect output: uchar 00000000000000f0 lz 0 lo 4 tz 4 to 0 flz 5 flo 1 ftz 1 fto 5 cz 4 co 4 one 0 bw 8 bf 80
// expect output: uchar 000000000000007f lz 1 lo 0 tz 0 to 7 flz 1 flo 2 ftz 8 fto 1 cz 1 co 7 one 0 bw 7 bf 40
// expect output: uchar 00000000000000fe lz 0 lo 7 tz 1 to 0 flz 8 flo 1 ftz 1 fto 2 cz 1 co 7 one 0 bw 8 bf 80
// expect output: uchar 00000000000000ff lz 0 lo 8 tz 0 to 8 flz 0 flo 1 ftz 0 fto 1 cz 0 co 8 one 0 bw 8 bf 80
// expect output: ushrt 0000000000000000 lz 16 lo 0 tz 16 to 0 flz 1 flo 0 ftz 1 fto 0 cz 16 co 0 one 0 bw 0 bf 0
// expect output: ushrt 0000000000000001 lz 15 lo 0 tz 0 to 1 flz 1 flo 16 ftz 2 fto 1 cz 15 co 1 one 1 bw 1 bf 1
// expect output: ushrt 0000000000000100 lz 7 lo 0 tz 8 to 0 flz 1 flo 8 ftz 1 fto 9 cz 15 co 1 one 1 bw 9 bf 100
// expect output: ushrt 0000000000008000 lz 0 lo 1 tz 15 to 0 flz 2 flo 1 ftz 1 fto 16 cz 15 co 1 one 1 bw 16 bf 8000
// expect output: ushrt 0000000000007fff lz 1 lo 0 tz 0 to 15 flz 1 flo 2 ftz 16 fto 1 cz 1 co 15 one 0 bw 15 bf 4000
// expect output: ushrt 000000000000ff00 lz 0 lo 8 tz 8 to 0 flz 9 flo 1 ftz 1 fto 9 cz 8 co 8 one 0 bw 16 bf 8000
// expect output: ushrt 00000000000000ff lz 8 lo 0 tz 0 to 8 flz 1 flo 9 ftz 9 fto 1 cz 8 co 8 one 0 bw 8 bf 80
// expect output: ushrt 0000000000001234 lz 3 lo 0 tz 2 to 0 flz 1 flo 4 ftz 1 fto 3 cz 11 co 5 one 0 bw 13 bf 1000
// expect output: ushrt 000000000000ffff lz 0 lo 16 tz 0 to 16 flz 0 flo 1 ftz 0 fto 1 cz 0 co 16 one 0 bw 16 bf 8000
// expect output: uint  0000000000000000 lz 32 lo 0 tz 32 to 0 flz 1 flo 0 ftz 1 fto 0 cz 32 co 0 one 0 bw 0 bf 0
// expect output: uint  0000000000000001 lz 31 lo 0 tz 0 to 1 flz 1 flo 32 ftz 2 fto 1 cz 31 co 1 one 1 bw 1 bf 1
// expect output: uint  0000000000010000 lz 15 lo 0 tz 16 to 0 flz 1 flo 16 ftz 1 fto 17 cz 31 co 1 one 1 bw 17 bf 10000
// expect output: uint  0000000080000000 lz 0 lo 1 tz 31 to 0 flz 2 flo 1 ftz 1 fto 32 cz 31 co 1 one 1 bw 32 bf 80000000
// expect output: uint  000000007fffffff lz 1 lo 0 tz 0 to 31 flz 1 flo 2 ftz 32 fto 1 cz 1 co 31 one 0 bw 31 bf 40000000
// expect output: uint  00000000ffff0000 lz 0 lo 16 tz 16 to 0 flz 17 flo 1 ftz 1 fto 17 cz 16 co 16 one 0 bw 32 bf 80000000
// expect output: uint  000000000000ffff lz 16 lo 0 tz 0 to 16 flz 1 flo 17 ftz 17 fto 1 cz 16 co 16 one 0 bw 16 bf 8000
// expect output: uint  0000000012345678 lz 3 lo 0 tz 3 to 0 flz 1 flo 4 ftz 1 fto 4 cz 19 co 13 one 0 bw 29 bf 10000000
// expect output: uint  00000000ffffffff lz 0 lo 32 tz 0 to 32 flz 0 flo 1 ftz 0 fto 1 cz 0 co 32 one 0 bw 32 bf 80000000
// expect output: ulong 0000000000000000 lz 64 lo 0 tz 64 to 0 flz 1 flo 0 ftz 1 fto 0 cz 64 co 0 one 0 bw 0 bf 0
// expect output: ulong 0000000000000001 lz 63 lo 0 tz 0 to 1 flz 1 flo 64 ftz 2 fto 1 cz 63 co 1 one 1 bw 1 bf 1
// expect output: ulong 0000000100000000 lz 31 lo 0 tz 32 to 0 flz 1 flo 32 ftz 1 fto 33 cz 63 co 1 one 1 bw 33 bf 100000000
// expect output: ulong 8000000000000000 lz 0 lo 1 tz 63 to 0 flz 2 flo 1 ftz 1 fto 64 cz 63 co 1 one 1 bw 64 bf 8000000000000000
// expect output: ulong 7fffffffffffffff lz 1 lo 0 tz 0 to 63 flz 1 flo 2 ftz 64 fto 1 cz 1 co 63 one 0 bw 63 bf 4000000000000000
// expect output: ulong ffffffff00000000 lz 0 lo 32 tz 32 to 0 flz 33 flo 1 ftz 1 fto 33 cz 32 co 32 one 0 bw 64 bf 8000000000000000
// expect output: ulong 00000000ffffffff lz 32 lo 0 tz 0 to 32 flz 1 flo 33 ftz 33 fto 1 cz 32 co 32 one 0 bw 32 bf 80000000
// expect output: ulong 123456789abcdef0 lz 3 lo 0 tz 4 to 0 flz 1 flo 4 ftz 1 fto 5 cz 32 co 32 one 0 bw 61 bf 1000000000000000
// expect output: ulong ffffffffffffffff lz 0 lo 64 tz 0 to 64 flz 0 flo 1 ftz 0 fto 1 cz 0 co 64 one 0 bw 64 bf 8000000000000000
// expect output: ull   0000000000000000 lz 64 lo 0 tz 64 to 0 flz 1 flo 0 ftz 1 fto 0 cz 64 co 0 one 0 bw 0 bf 0
// expect output: ull   0000000000000001 lz 63 lo 0 tz 0 to 1 flz 1 flo 64 ftz 2 fto 1 cz 63 co 1 one 1 bw 1 bf 1
// expect output: ull   0000000100000000 lz 31 lo 0 tz 32 to 0 flz 1 flo 32 ftz 1 fto 33 cz 63 co 1 one 1 bw 33 bf 100000000
// expect output: ull   8000000000000000 lz 0 lo 1 tz 63 to 0 flz 2 flo 1 ftz 1 fto 64 cz 63 co 1 one 1 bw 64 bf 8000000000000000
// expect output: ull   7fffffffffffffff lz 1 lo 0 tz 0 to 63 flz 1 flo 2 ftz 64 fto 1 cz 1 co 63 one 0 bw 63 bf 4000000000000000
// expect output: ull   ffffffff00000000 lz 0 lo 32 tz 32 to 0 flz 33 flo 1 ftz 1 fto 33 cz 32 co 32 one 0 bw 64 bf 8000000000000000
// expect output: ull   00000000ffffffff lz 32 lo 0 tz 0 to 32 flz 1 flo 33 ftz 33 fto 1 cz 32 co 32 one 0 bw 32 bf 80000000
// expect output: ull   123456789abcdef0 lz 3 lo 0 tz 4 to 0 flz 1 flo 4 ftz 1 fto 5 cz 32 co 32 one 0 bw 61 bf 1000000000000000
// expect output: ull   ffffffffffffffff lz 0 lo 64 tz 0 to 64 flz 0 flo 1 ftz 0 fto 1 cz 0 co 64 one 0 bw 64 bf 8000000000000000
// expect output: u13   0000000000000000 lz 13 lo 0 tz 13 to 0 flz 1 flo 0 ftz 1 fto 0 cz 13 co 0 one 0 bw 0 bf 0
// expect output: u13   0000000000000001 lz 12 lo 0 tz 0 to 1 flz 1 flo 13 ftz 2 fto 1 cz 12 co 1 one 1 bw 1 bf 1
// expect output: u13   0000000000000002 lz 11 lo 0 tz 1 to 0 flz 1 flo 12 ftz 1 fto 2 cz 12 co 1 one 1 bw 2 bf 2
// expect output: u13   0000000000001000 lz 0 lo 1 tz 12 to 0 flz 2 flo 1 ftz 1 fto 13 cz 12 co 1 one 1 bw 13 bf 1000
// expect output: u13   0000000000000fff lz 1 lo 0 tz 0 to 12 flz 1 flo 2 ftz 13 fto 1 cz 1 co 12 one 0 bw 12 bf 800
// expect output: u13   0000000000001fff lz 0 lo 13 tz 0 to 13 flz 0 flo 1 ftz 0 fto 1 cz 0 co 13 one 0 bw 13 bf 1000
// expect output: u13   0000000000001555 lz 0 lo 1 tz 0 to 1 flz 2 flo 1 ftz 2 fto 1 cz 6 co 7 one 0 bw 13 bf 1000
// expect output: u13   0000000000000aaa lz 1 lo 0 tz 1 to 0 flz 1 flo 2 ftz 1 fto 2 cz 7 co 6 one 0 bw 12 bf 800
// expect output: u13   0000000000001800 lz 0 lo 2 tz 11 to 0 flz 3 flo 1 ftz 1 fto 12 cz 11 co 2 one 0 bw 13 bf 1000
// expect output: u13   0000000000000007 lz 10 lo 0 tz 0 to 3 flz 1 flo 11 ftz 4 fto 1 cz 10 co 3 one 0 bw 3 bf 4
// expect output: uchar 0000000000000000 bc 1
// expect output: uchar 0000000000000001 bc 1
// expect output: uchar 0000000000000002 bc 2
// expect output: uchar 0000000000000003 bc 4
// expect output: uchar 0000000000000005 bc 8
// expect output: uchar 0000000000000040 bc 40
// expect output: uchar 0000000000000041 bc 80
// expect output: uchar 0000000000000080 bc 80
// expect output: ushrt 0000000000004001 bc 8000
// expect output: ushrt 0000000000008000 bc 8000
// expect output: uint  0000000040000001 bc 80000000
// expect output: uint  0000000080000000 bc 80000000
// expect output: ulong 4000000000000001 bc 8000000000000000
// expect output: ulong 8000000000000000 bc 8000000000000000
// expect output: ull   0000000100000001 bc 200000000
// expect output: ull   8000000000000000 bc 8000000000000000
// expect output: u13   0000000000000000 bc 1
// expect output: u13   0000000000000001 bc 1
// expect output: u13   0000000000000801 bc 1000
// expect output: u13   0000000000001000 bc 1000
// expect output: uc  0000000000000000 lz 8 lo 0 tz 8 to 0 flz 1 flo 0 ftz 1 fto 0 cz 8 co 0 one 0 bw 0 bf 0
// expect output: uc  0000000000000001 lz 7 lo 0 tz 0 to 1 flz 1 flo 8 ftz 2 fto 1 cz 7 co 1 one 1 bw 1 bf 1
// expect output: uc  00000000000000ff lz 0 lo 8 tz 0 to 8 flz 0 flo 1 ftz 0 fto 1 cz 0 co 8 one 0 bw 8 bf 80
// expect output: uc  0000000000000000 bc 1
// expect output: uc  0000000000000001 bc 1
// expect output: uc  0000000000000080 bc 80
// expect output: us  0000000000000000 lz 16 lo 0 tz 16 to 0 flz 1 flo 0 ftz 1 fto 0 cz 16 co 0 one 0 bw 0 bf 0
// expect output: us  0000000000000001 lz 15 lo 0 tz 0 to 1 flz 1 flo 16 ftz 2 fto 1 cz 15 co 1 one 1 bw 1 bf 1
// expect output: us  000000000000ffff lz 0 lo 16 tz 0 to 16 flz 0 flo 1 ftz 0 fto 1 cz 0 co 16 one 0 bw 16 bf 8000
// expect output: us  0000000000000000 bc 1
// expect output: us  0000000000000001 bc 1
// expect output: us  0000000000008000 bc 8000
// expect output: ui  0000000000000000 lz 32 lo 0 tz 32 to 0 flz 1 flo 0 ftz 1 fto 0 cz 32 co 0 one 0 bw 0 bf 0
// expect output: ui  0000000000000001 lz 31 lo 0 tz 0 to 1 flz 1 flo 32 ftz 2 fto 1 cz 31 co 1 one 1 bw 1 bf 1
// expect output: ui  00000000ffffffff lz 0 lo 32 tz 0 to 32 flz 0 flo 1 ftz 0 fto 1 cz 0 co 32 one 0 bw 32 bf 80000000
// expect output: ui  0000000000000000 bc 1
// expect output: ui  0000000000000001 bc 1
// expect output: ui  0000000080000000 bc 80000000
// expect output: ul  0000000000000000 lz 64 lo 0 tz 64 to 0 flz 1 flo 0 ftz 1 fto 0 cz 64 co 0 one 0 bw 0 bf 0
// expect output: ul  0000000000000001 lz 63 lo 0 tz 0 to 1 flz 1 flo 64 ftz 2 fto 1 cz 63 co 1 one 1 bw 1 bf 1
// expect output: ul  ffffffffffffffff lz 0 lo 64 tz 0 to 64 flz 0 flo 1 ftz 0 fto 1 cz 0 co 64 one 0 bw 64 bf 8000000000000000
// expect output: ul  0000000000000000 bc 1
// expect output: ul  0000000000000001 bc 1
// expect output: ul  8000000000000000 bc 8000000000000000
// expect output: ull 0000000000000000 lz 64 lo 0 tz 64 to 0 flz 1 flo 0 ftz 1 fto 0 cz 64 co 0 one 0 bw 0 bf 0
// expect output: ull 0000000000000001 lz 63 lo 0 tz 0 to 1 flz 1 flo 64 ftz 2 fto 1 cz 63 co 1 one 1 bw 1 bf 1
// expect output: ull ffffffffffffffff lz 0 lo 64 tz 0 to 64 flz 0 flo 1 ftz 0 fto 1 cz 0 co 64 one 0 bw 64 bf 8000000000000000
// expect output: ull 0000000000000000 bc 1
// expect output: ull 0000000000000001 bc 1
// expect output: ull 8000000000000000 bc 8000000000000000
// expect output: 7 16 32
// expect output: 0 3 7
// expect output: 1 2 4 1
// expect output: 1 1

#include <stdbit.h>
#include <stdbool.h>
#include <stdio.h>

typedef unsigned _BitInt(13) Bits13;

#define GENERIC(name, type, value)                                                                                            \
  do                                                                                                                          \
  {                                                                                                                           \
    const type x = (type)(value);                                                                                             \
    printf("%-5s %016llx lz %u lo %u tz %u to %u flz %u flo %u ftz %u fto %u cz %u co %u one %d bw %u bf %llx\n", name,       \
           (unsigned long long)x, stdc_leading_zeros(x), stdc_leading_ones(x), stdc_trailing_zeros(x), stdc_trailing_ones(x), \
           stdc_first_leading_zero(x), stdc_first_leading_one(x), stdc_first_trailing_zero(x), stdc_first_trailing_one(x),    \
           stdc_count_zeros(x), stdc_count_ones(x), (int)stdc_has_single_bit(x), stdc_bit_width(x),                           \
           (unsigned long long)stdc_bit_floor(x));                                                                            \
  } while (0)

#define CEILING(name, type, value)                                                                       \
  do                                                                                                     \
  {                                                                                                      \
    const type x = (type)(value);                                                                        \
    printf("%-5s %016llx bc %llx\n", name, (unsigned long long)x, (unsigned long long)stdc_bit_ceil(x)); \
  } while (0)

#define FUNCTIONS(suffix, value)                                                                                                    \
  printf("%-3s %016llx lz %u lo %u tz %u to %u flz %u flo %u ftz %u fto %u cz %u co %u one %d bw %u bf %llx\n", #suffix,            \
         (unsigned long long)(value), stdc_leading_zeros_##suffix(value), stdc_leading_ones_##suffix(value),                        \
         stdc_trailing_zeros_##suffix(value), stdc_trailing_ones_##suffix(value), stdc_first_leading_zero_##suffix(value),          \
         stdc_first_leading_one_##suffix(value), stdc_first_trailing_zero_##suffix(value), stdc_first_trailing_one_##suffix(value), \
         stdc_count_zeros_##suffix(value), stdc_count_ones_##suffix(value), (int)stdc_has_single_bit_##suffix(value),               \
         stdc_bit_width_##suffix(value), (unsigned long long)stdc_bit_floor_##suffix(value))

#define CEILING_FUNCTION(suffix, value) \
  printf("%-3s %016llx bc %llx\n", #suffix, (unsigned long long)(value), (unsigned long long)stdc_bit_ceil_##suffix(value))

int main(void)
{
  printf("%d %d %d %ld\n", __STDC_ENDIAN_NATIVE__ == __STDC_ENDIAN_LITTLE__, __STDC_ENDIAN_LITTLE__ != __STDC_ENDIAN_BIG__,
         __STDC_ENDIAN_NATIVE__ != __STDC_ENDIAN_BIG__, (long)__STDC_VERSION_STDBIT_H__);

  const unsigned char bytes[] = {0, 1, 2, 3, 0x40, 0x80, 0x5A, 0x0F, 0xF0, 0x7F, 0xFE, 0xFF};
  for (unsigned index = 0; index < sizeof bytes; ++index)
  {
    GENERIC("uchar", unsigned char, bytes[index]);
  }
  const unsigned short shorts[] = {0, 1, 0x100, 0x8000, 0x7FFF, 0xFF00, 0x00FF, 0x1234, 0xFFFF};
  for (unsigned index = 0; index < sizeof shorts / sizeof shorts[0]; ++index)
  {
    GENERIC("ushrt", unsigned short, shorts[index]);
  }
  const unsigned ints[] = {0, 1, 0x10000, 0x80000000u, 0x7FFFFFFFu, 0xFFFF0000u, 0x0000FFFFu, 0x12345678u, 0xFFFFFFFFu};
  for (unsigned index = 0; index < sizeof ints / sizeof ints[0]; ++index)
  {
    GENERIC("uint", unsigned int, ints[index]);
  }
  const unsigned long longs[] = {0,
                                 1,
                                 0x100000000ul,
                                 0x8000000000000000ul,
                                 0x7FFFFFFFFFFFFFFFul,
                                 0xFFFFFFFF00000000ul,
                                 0x00000000FFFFFFFFul,
                                 0x123456789ABCDEF0ul,
                                 0xFFFFFFFFFFFFFFFFul};
  for (unsigned index = 0; index < sizeof longs / sizeof longs[0]; ++index)
  {
    GENERIC("ulong", unsigned long, longs[index]);
  }
  const unsigned long long longLongs[] = {0,
                                          1,
                                          0x100000000ull,
                                          0x8000000000000000ull,
                                          0x7FFFFFFFFFFFFFFFull,
                                          0xFFFFFFFF00000000ull,
                                          0x00000000FFFFFFFFull,
                                          0x123456789ABCDEF0ull,
                                          0xFFFFFFFFFFFFFFFFull};
  for (unsigned index = 0; index < sizeof longLongs / sizeof longLongs[0]; ++index)
  {
    GENERIC("ull", unsigned long long, longLongs[index]);
  }
  const unsigned bits13[] = {0, 1, 2, 0x1000, 0x0FFF, 0x1FFF, 0x1555, 0x0AAA, 0x1800, 0x0007};
  for (unsigned index = 0; index < sizeof bits13 / sizeof bits13[0]; ++index)
  {
    GENERIC("u13", Bits13, bits13[index]);
  }

  // The bit ceiling of values that have one.
  const unsigned char ceilBytes[] = {0, 1, 2, 3, 5, 0x40, 0x41, 0x80};
  for (unsigned index = 0; index < sizeof ceilBytes; ++index)
  {
    CEILING("uchar", unsigned char, ceilBytes[index]);
  }
  CEILING("ushrt", unsigned short, 0x4001);
  CEILING("ushrt", unsigned short, 0x8000);
  CEILING("uint", unsigned int, 0x40000001u);
  CEILING("uint", unsigned int, 0x80000000u);
  CEILING("ulong", unsigned long, 0x4000000000000001ul);
  CEILING("ulong", unsigned long, 0x8000000000000000ul);
  CEILING("ull", unsigned long long, 0x100000001ull);
  CEILING("ull", unsigned long long, 0x8000000000000000ull);
  CEILING("u13", Bits13, 0);
  CEILING("u13", Bits13, 1);
  CEILING("u13", Bits13, 0x0801);
  CEILING("u13", Bits13, 0x1000);

  // The functions of each type, at zero, one and the largest value.
  // (The bit ceiling of the largest value is not one the type can hold, and C leaves it undefined.)
  FUNCTIONS(uc, 0);
  FUNCTIONS(uc, 1);
  FUNCTIONS(uc, 255);
  CEILING_FUNCTION(uc, 0);
  CEILING_FUNCTION(uc, 1);
  CEILING_FUNCTION(uc, 128);
  FUNCTIONS(us, 0);
  FUNCTIONS(us, 1);
  FUNCTIONS(us, 65535);
  CEILING_FUNCTION(us, 0);
  CEILING_FUNCTION(us, 1);
  CEILING_FUNCTION(us, 32768);
  FUNCTIONS(ui, 0);
  FUNCTIONS(ui, 1);
  FUNCTIONS(ui, 4294967295u);
  CEILING_FUNCTION(ui, 0);
  CEILING_FUNCTION(ui, 1);
  CEILING_FUNCTION(ui, 2147483648u);
  FUNCTIONS(ul, 0);
  FUNCTIONS(ul, 1);
  FUNCTIONS(ul, 18446744073709551615ul);
  CEILING_FUNCTION(ul, 0);
  CEILING_FUNCTION(ul, 1);
  CEILING_FUNCTION(ul, 9223372036854775808ul);
  FUNCTIONS(ull, 0);
  FUNCTIONS(ull, 1);
  FUNCTIONS(ull, 18446744073709551615ull);
  CEILING_FUNCTION(ull, 0);
  CEILING_FUNCTION(ull, 1);
  CEILING_FUNCTION(ull, 9223372036854775808ull);

  // A function's argument is converted to its type, and a macro's operand is evaluated once.
  printf("%u %u %u\n", stdc_leading_zeros_uc(256 + 1), stdc_count_ones_us(0x1FFFF), stdc_trailing_zeros_ui(0x100000000ull));
  unsigned counter = 0;
  const unsigned width = stdc_bit_width(counter++);
  const unsigned ones = stdc_count_ones((unsigned char)(counter += 6));
  printf("%u %u %u\n", width, ones, counter);

  // The result's type: bit_floor and bit_ceil give the operand's own, the counts an unsigned int, has_single_bit a bool.
  const unsigned char small = 0xC0;
  printf("%zu %zu %zu %zu\n", sizeof stdc_bit_floor(small), sizeof stdc_bit_ceil((unsigned short)3), sizeof stdc_count_ones(0xFFull),
         sizeof stdc_has_single_bit(small));
  printf("%d %d\n", stdc_bit_floor(small) == 0x80, stdc_bit_ceil((unsigned char)0x41) == 0x80);
  return 0;
}
