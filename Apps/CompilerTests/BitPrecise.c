// Apps/CompilerTests/BitPrecise.c
//
// Bit-precise integers, _BitInt(N) up to 64 bits (C23 6.2.5, 6.3.1.1), as a compiler test (ADR-015, ADR-024): unsigned
// arithmetic that wraps at its width, signed arithmetic that stays inside it, conversions, memory, the usual arithmetic
// conversions, and literals. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 1 0 1 1 0 1 1 1 0 1 0 1 1
// expect output: 7 0 7 1 0 7 4 1 6 1 0 1 1
// expect output: 127 0 127 1 0 127 64 1 126 1 0 1 1
// expect output: 8191 0 8191 1 0 8191 4096 1 8190 1 0 1 2
// expect output: 2147483647 0 2147483647 1 0 2147483647 1073741824 1 2147483646 1 0 1 4
// expect output: 8589934591 0 8589934591 1 0 8589934591 4294967296 1 8589934590 1 0 1 8
// expect output: 9223372036854775807 0 9223372036854775807 1 0 9223372036854775807 4611686018427387904 1 9223372036854775806 1 0 1 8
// expect output: -1 -2 -2 -1 1 -1 1 1
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -4 3 -1 -3 1 -1 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -16 15 -1 -15 5 -5 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -64 63 -1 -63 21 -21 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -128 127 -1 -127 42 -42 -2 1 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -4096 4095 -1 -4095 1365 -1365 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -1073741824 1073741823 -1 -1073741823 357913941 -357913941 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -2147483648 2147483647 -1 -2147483647 715827882 -715827882 -2 1 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -4294967296 4294967295 -1 -4294967295 1431655765 -1431655765 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -549755813888 549755813887 -1 -549755813887 183251937962 -183251937962 -2 1 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -4611686018427387904 4611686018427387903 -1 -4611686018427387903 1537228672809129301 -1537228672809129301 -1 0 -1 0 1 0
// expect output: -1 -3 -2 -2 0 2 1 -1 2 0 -1 -1 1
// expect output: -9223372036854775808 9223372036854775807 -1 -9223372036854775807 3074457345618258602 -3074457345618258602 -2 1 -1 0 1 0
// expect output: -28 44 3192 8191 -1 8589934591 -1 9223372036854775807
// expect output: -5 1099511627771 123 18446744073709551611 4294967291 -5 3 3
// expect output: -1 8589934591 -1 31 -1 1
// expect output: 5 -12 15 488 511
// expect output: -12 4294967295 7 -7 5000 100000000000 4000000000000000000 12 123456792
// expect output: 0 1 1 1 1 1 0 0 1 1
// expect output: 6 -27 1 0 0 100 100 0
// expect output: -60 -20 20 60 -28 -28 5
// expect output: 3000000000 6000000000 410065408 3 24
// expect output: -1 7 2 119 1
// expect output: 13 1048575 120 -4294967296 1 4 12 1048575 13 32 16
// expect output: 4095 1 1099511627775 549755813888
// expect output: -3 4 -4294967290 3 -16 8 8
// expect output: -6 -6 8 2
// expect output: _BitInt(7)
// expect output: _BitInt(7)
// expect output: int
// expect output: -2 2 -4294967291 2 -8 2 0 2 3 1
// expect output: 6 7 0 7 7 6
// expect output: 3 21 28 16 2 10 9 8 2 0
// expect output: 63 -37 54 -23 -12 -12 -10 -10 -12
// expect output: 0 9223372036854775807 0 9223372036854775807 0 8589934591 4 5
// expect output: -4294967289 -4294967291 -4294967292
// expect output: int
// expect output: _BitInt(40)
// expect output: int
// expect output: _BitInt(9)
// expect output: unsigned _BitInt(9)
// expect output: unsigned long
// expect output: unsigned int
// expect output: int
// expect output: unsigned _BitInt(40)
// expect output: _BitInt(40)
// expect output: unsigned long
// expect output: long
// expect output: unsigned long
// expect output: unsigned long long
// expect output: unsigned long long
// expect output: _BitInt(5)
// expect output: _BitInt(5)
// expect output: unsigned _BitInt(8)
// expect output: _BitInt(7)
// expect output: int
// expect output: int
// expect output: _BitInt(7)
// expect output: double
// expect output: float
// expect output: _BitInt(7)
// expect output: _BitInt(2)
// expect output: _BitInt(3)
// expect output: unsigned _BitInt(2)
// expect output: _BitInt(5)
// expect output: unsigned _BitInt(5)
// expect output: 0 127 -64 128 0 255 256 9223372036854775807 18446744073709551615 5 0 0 0 0
// expect output: 1 1 2 1 2 8 8 8 1 4 8
// expect output: 10 20 30 20 30 1 2 3 2 0 1 2 3
// expect output: -991410065418 -991410065349
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>

#define TYPE_NAME(x)                              \
  _Generic((x),                                   \
    int: "int",                                   \
    unsigned int: "unsigned int",                 \
    long: "long",                                 \
    unsigned long: "unsigned long",               \
    long long: "long long",                       \
    unsigned long long: "unsigned long long",     \
    double: "double",                             \
    float: "float",                               \
    _BitInt(2): "_BitInt(2)",                     \
    _BitInt(3): "_BitInt(3)",                     \
    _BitInt(5): "_BitInt(5)",                     \
    _BitInt(7): "_BitInt(7)",                     \
    _BitInt(8): "_BitInt(8)",                     \
    _BitInt(9): "_BitInt(9)",                     \
    _BitInt(32): "_BitInt(32)",                   \
    _BitInt(33): "_BitInt(33)",                   \
    _BitInt(40): "_BitInt(40)",                   \
    _BitInt(64): "_BitInt(64)",                   \
    unsigned _BitInt(1): "unsigned _BitInt(1)",   \
    unsigned _BitInt(2): "unsigned _BitInt(2)",   \
    unsigned _BitInt(5): "unsigned _BitInt(5)",   \
    unsigned _BitInt(7): "unsigned _BitInt(7)",   \
    unsigned _BitInt(8): "unsigned _BitInt(8)",   \
    unsigned _BitInt(9): "unsigned _BitInt(9)",   \
    unsigned _BitInt(31): "unsigned _BitInt(31)", \
    unsigned _BitInt(32): "unsigned _BitInt(32)", \
    unsigned _BitInt(33): "unsigned _BitInt(33)", \
    unsigned _BitInt(40): "unsigned _BitInt(40)", \
    unsigned _BitInt(64): "unsigned _BitInt(64)", \
    default: "other")

// The numbers of a line, with a space between them and none after the last.
static int g_numbersOnLine = 0;

static void Separate(void)
{
  if (g_numbersOnLine > 0)
  {
    putchar(' ');
  }
  ++g_numbersOnLine;
}

static void ShowS(long long _value)
{
  Separate();
  printf("%lld", _value);
}

static void ShowU(unsigned long long _value)
{
  Separate();
  printf("%llu", _value);
}

// A number the compiler cannot see through, so that converting it to a narrower type is not a mistake it can name.
static long long Pass(long long _value)
{
  return _value;
}

static void EndLine(void)
{
  putchar('\n');
  g_numbersOnLine = 0;
}

#define S(v) ShowS((long long)(v))
#define U(v) ShowU((unsigned long long)(v))

// ---- unsigned arithmetic wraps modulo two to the width ----

#define UNSIGNED_WIDTH(N)                                \
  static void UnsignedWidth##N(void)                     \
  {                                                      \
    unsigned _BitInt(N) max = (unsigned _BitInt(N)) - 1; \
    unsigned _BitInt(N) one = 1;                         \
    U(max);                                              \
    U(max + one);                                        \
    U((unsigned _BitInt(N))0 - one);                     \
    U(max * max);                                        \
    U(~max);                                             \
    U(-one);                                             \
    U(max << (N - 1));                                   \
    U(max >> (N - 1));                                   \
    U(max ^ one);                                        \
    U(max & one);                                        \
    U(max - max);                                        \
    S((max + one) < max);                                \
    S(sizeof(max));                                      \
    EndLine();                                           \
  }

UNSIGNED_WIDTH(1)
UNSIGNED_WIDTH(3)
UNSIGNED_WIDTH(7)
UNSIGNED_WIDTH(13)
UNSIGNED_WIDTH(31)
UNSIGNED_WIDTH(33)
UNSIGNED_WIDTH(63)

// ---- signed arithmetic that does not overflow ----

#define SIGNED_WIDTH(N)                                               \
  static void SignedWidth##N(void)                                    \
  {                                                                   \
    _BitInt(N) a = -2;                                                \
    _BitInt(N) b = 1;                                                 \
    _BitInt(N) min = (_BitInt(N))((unsigned _BitInt(N))1 << (N - 1)); \
    _BitInt(N) max = ~min;                                            \
    _BitInt(N) three = 3;                                             \
    S(a + b);                                                         \
    S(a - b);                                                         \
    S(a * b);                                                         \
    S(a / b);                                                         \
    S(a % b);                                                         \
    S(-a);                                                            \
    S(~a);                                                            \
    S(a >> 1);                                                        \
    S(b << 1);                                                        \
    S(a & b);                                                         \
    S(a | b);                                                         \
    S(a ^ b);                                                         \
    S(a < b);                                                         \
    EndLine();                                                        \
    S(min);                                                           \
    S(max);                                                           \
    S(min + max);                                                     \
    S(-max);                                                          \
    S(max / three);                                                   \
    S(min / three);                                                   \
    S(min % three);                                                   \
    S(max % three);                                                   \
    S(min >> (N - 1));                                                \
    S(max >> (N - 1));                                                \
    S(min < max);                                                     \
    S(min == max);                                                    \
    EndLine();                                                        \
  }

SIGNED_WIDTH(3)
SIGNED_WIDTH(5)
SIGNED_WIDTH(7)
SIGNED_WIDTH(8)
SIGNED_WIDTH(13)
SIGNED_WIDTH(31)
SIGNED_WIDTH(32)
SIGNED_WIDTH(33)
SIGNED_WIDTH(40)
SIGNED_WIDTH(63)
SIGNED_WIDTH(64)

static void SignedTwoBits(void)
{
  _BitInt(2) a = -2;
  _BitInt(2) b = 1;
  S(a + b);
  S(a * b);
  S(a / b);
  S(-b);
  S(~a);
  S(a >> 1);
  S(a < b);
  S(sizeof(a));
  EndLine();
}

// ---- conversions ----

static int TakesFive(_BitInt(5) _value)
{
  return _value;
}

static unsigned _BitInt(9) ReturnsNine(int _value)
{
  return _value;
}

static double HalfOf(double _value)
{
  return _value / 2;
}

static void Conversions(void)
{
  S((_BitInt(7))100);
  S((unsigned _BitInt(7))300);
  S((_BitInt(13)) - 5000);
  S((unsigned _BitInt(13)) - 1);
  S((_BitInt(33))0x1FFFFFFFFL);
  U((unsigned _BitInt(33))0x1FFFFFFFFL);
  S((_BitInt(63)) - 1L);
  U((unsigned _BitInt(63)) - 1L);
  EndLine();
  _BitInt(7) small = -5;
  S((_BitInt(40))small);
  U((unsigned _BitInt(40))small);
  U((unsigned _BitInt(7))small);
  U((unsigned long long)small);
  U((unsigned int)small);
  S((long)small);
  S((_BitInt(3))small);
  S((unsigned _BitInt(3))small);
  EndLine();
  unsigned _BitInt(33) wide = 8589934591;
  S((_BitInt(33))wide);
  S((_BitInt(34))wide);
  S((int)wide);
  S((unsigned _BitInt(5))wide);
  S((_BitInt(5))wide);
  S(wide == 8589934591);
  EndLine();
  S(TakesFive(Pass(37)));
  S(TakesFive(Pass(20)));
  S(TakesFive(Pass(-17)));
  S(ReturnsNine(1000));
  S(ReturnsNine(-1));
  EndLine();
  S((long long)((double)small * 2.5));
  S((long long)(HalfOf((double)wide)));
  S((_BitInt(7))7.9);
  S((_BitInt(7)) - 7.9);
  S((unsigned _BitInt(13))5000.5);
  S((_BitInt(40))1e11);
  S((unsigned _BitInt(63))4e18);
  S((_BitInt(5))(float)12.75f);
  S((long long)(float)(_BitInt(63))123456789);
  EndLine();
  S((_Bool)(_BitInt(7))0);
  S((_Bool)(_BitInt(7)) - 1);
  S((_Bool)(unsigned _BitInt(33))4294967296);
  S((_Bool)(_BitInt(40))0x100000000);
  _Bool flag = (unsigned _BitInt(2))2;
  S(flag);
  S(!(_BitInt(9))0);
  S(!(unsigned _BitInt(33))4294967296);
  S((_BitInt(3))1 && (unsigned _BitInt(40))0);
  S((_BitInt(3))0 || (unsigned _BitInt(40))1);
  S((unsigned _BitInt(5))9 ? 1 : 2);
  EndLine();
  int mixed = 9;
  _BitInt(5) five = -3;
  S(mixed + five);
  S(five * mixed);
  S(five < mixed);
  S((unsigned _BitInt(5))9 > (unsigned _BitInt(5))five);
  S((unsigned _BitInt(40))9 > (_BitInt(33)) - 3);
  S((unsigned _BitInt(8))200 + (_BitInt(9)) - 100);
  S((unsigned _BitInt(9))200 + (_BitInt(9)) - 100);
  S((_BitInt(64)) - 1 < 1ul);
  EndLine();
}

// ---- memory ----

struct Mixed
{
  _BitInt(5) small;
  unsigned _BitInt(20) middle;
  char tag;
  _BitInt(33) wide;
  unsigned _BitInt(1) bit;
};

static void Memory(void)
{
  _BitInt(7) array[5];
  for (int index = 0; index < 5; ++index)
  {
    array[index] = (_BitInt(7))(index * 40 - 60);
  }
  _BitInt(7)* cursor = array;
  long long total = 0;
  for (int index = 0; index < 5; ++index)
  {
    S(*cursor);
    total += *cursor;
    ++cursor;
  }
  S(total);
  S(cursor - array);
  EndLine();
  unsigned _BitInt(33) wide[4];
  for (int index = 0; index < 4; ++index)
  {
    wide[index] = (unsigned _BitInt(33))index * 3000000000ul;
  }
  U(wide[1]);
  U(wide[2]);
  U(wide[3]);
  S(&wide[3] - &wide[0]);
  S((char*)&wide[3] - (char*)&wide[0]);
  EndLine();
  _BitInt(3) signedByte;
  unsigned _BitInt(3) unsignedByte;
  *(unsigned char*)&signedByte = 0xFF;
  *(unsigned char*)&unsignedByte = 0xFF;
  S(signedByte);
  U(unsignedByte);
  *(unsigned char*)&signedByte = 0x0A;
  S(signedByte);
  _BitInt(7) seven = -9;
  S(*(unsigned char*)&seven & 0x7F);
  S(sizeof(seven));
  EndLine();
  struct Mixed mixed;
  mixed.small = 13;
  mixed.middle = 1048575;
  mixed.tag = 'x';
  mixed.wide = -4294967296;
  mixed.bit = Pass(3);
  S(mixed.small);
  U(mixed.middle);
  S(mixed.tag);
  S(mixed.wide);
  U(mixed.bit);
  struct Mixed copy = mixed;
  mixed.middle += 5;
  mixed.small -= 1;
  U(mixed.middle);
  S(mixed.small);
  U(copy.middle);
  S(copy.small);
  S(sizeof(struct Mixed));
  S((char*)&mixed.wide - (char*)&mixed);
  EndLine();
  static _BitInt(13) g_cell = 4095;
  static unsigned _BitInt(40) g_table[3] = {1, 1099511627775, 549755813888};
  S(g_cell);
  U(g_table[0]);
  U(g_table[1]);
  U(g_table[2]);
  EndLine();
}

struct Packed
{
  _BitInt(7) first : 3;
  unsigned _BitInt(20) second : 5;
  _BitInt(33) third : 33;
  unsigned _BitInt(2) fourth : 2;
  _BitInt(5) fifth : 5;
};

static void Packing(void)
{
  struct Packed packed = {0};
  packed.first = Pass(5);
  packed.second = Pass(100);
  packed.third = Pass(-4294967290);
  packed.fourth = Pass(7);
  packed.fifth = Pass(-16);
  S(packed.first);
  U(packed.second);
  S(packed.third);
  U(packed.fourth);
  S(packed.fifth);
  S(sizeof(struct Packed));
  S(_Alignof(struct Packed));
  EndLine();
  S(packed.first + packed.first);
  S(packed.first * (_BitInt(7))2);
  U(packed.second + packed.second);
  U(packed.fourth + packed.fourth);
  EndLine();
  puts(TYPE_NAME(packed.first));
  puts(TYPE_NAME(packed.first + packed.first));
  puts(TYPE_NAME(packed.second + 1));
  packed.first++;
  packed.second += 30;
  packed.third--;
  packed.fourth -= 1;
  packed.fifth >>= 1;
  S(packed.first);
  U(packed.second);
  S(packed.third);
  U(packed.fourth);
  S(packed.fifth);
  U(packed.fourth++);
  U(++packed.fourth);
  S(packed.first = 2);
  S(packed.first = Pass(-5));
  U(packed.second = Pass(33));
  EndLine();
}

// ---- increment, decrement and compound assignment ----

static void Stepping(void)
{
  unsigned _BitInt(3) u = 6;
  U(u++);
  U(u);
  U(++u);
  U(--u);
  U(u--);
  U(u);
  EndLine();
  unsigned _BitInt(5) w = 30;
  w += 5;
  U(w);
  w *= 7;
  U(w);
  w -= 25;
  U(w);
  w <<= 2;
  U(w);
  w >>= 3;
  U(w);
  w |= 40;
  U(w);
  w ^= 3;
  U(w);
  w &= 12;
  U(w);
  w /= 3;
  U(w);
  w %= 2;
  U(w);
  EndLine();
  _BitInt(7) s = 60;
  s += 3;
  S(s);
  s -= 100;
  S(s);
  s *= 2;
  S(s);
  s = 1;
  s += (_BitInt(40))1000;
  S(s);
  s >>= 1;
  S(s);
  S(s++);
  S(++s);
  S(s--);
  S(--s);
  EndLine();
  unsigned _BitInt(63) big = 4611686018427387904ull;
  big += big;
  U(big);
  big -= 1;
  U(big);
  big++;
  U(big);
  --big;
  U(big);
  unsigned _BitInt(33) cells[2] = {8589934591, 0};
  cells[0]++;
  cells[1]--;
  U(cells[0]);
  U(cells[1]);
  unsigned _BitInt(33)* where = &cells[1];
  (*where) += 5;
  U((*where)++);
  U(*where);
  EndLine();
  _BitInt(33) negative = -4294967290;
  negative++;
  S(negative);
  negative -= 2;
  S(negative);
  --negative;
  S(negative);
  EndLine();
}

// ---- the usual arithmetic conversions, by the name of the type each gives ----

static void Conversions_Named(void)
{
  _BitInt(7) a = 0;
  _BitInt(40) b = 0;
  _BitInt(32) c = 0;
  unsigned _BitInt(8) d = 0;
  _BitInt(9) e = 0;
  unsigned _BitInt(9) f = 0;
  _BitInt(64) g = 0;
  unsigned _BitInt(32) h = 0;
  unsigned _BitInt(31) i = 0;
  unsigned _BitInt(40) j = 0;
  _BitInt(33) k = 0;
  unsigned _BitInt(33) l = 0;
  unsigned _BitInt(64) m = 0;
  _BitInt(5) n = 0;
  puts(TYPE_NAME(a + 1));
  puts(TYPE_NAME(b + 1));
  puts(TYPE_NAME(c + 1));
  puts(TYPE_NAME(d + e));
  puts(TYPE_NAME(f + e));
  puts(TYPE_NAME(g + 1ul));
  puts(TYPE_NAME(h + 1));
  puts(TYPE_NAME(i + 1));
  puts(TYPE_NAME(j + 1));
  puts(TYPE_NAME(b + 1u));
  puts(TYPE_NAME(k + 1ul));
  puts(TYPE_NAME(l + 1l));
  puts(TYPE_NAME(m + 1l));
  puts(TYPE_NAME(m + 1ll));
  puts(TYPE_NAME(g + 1ull));
  puts(TYPE_NAME(+n));
  puts(TYPE_NAME(-n));
  puts(TYPE_NAME(~d));
  puts(TYPE_NAME(a << 2));
  puts(TYPE_NAME(a == 1));
  puts(TYPE_NAME(!a));
  puts(TYPE_NAME(1 ? n : a));
  puts(TYPE_NAME(n + 1.0));
  puts(TYPE_NAME(g * 1.0f));
  puts(TYPE_NAME(a = 3));
  puts(TYPE_NAME(0wb + 1wb));
  puts(TYPE_NAME(1wb + 2wb));
  puts(TYPE_NAME(1uwb + 2uwb));
  puts(TYPE_NAME((_BitInt(5))1 + (_BitInt(5))1));
  puts(TYPE_NAME((unsigned _BitInt(5))1 - (unsigned _BitInt(2))1));
}

// ---- literals ----

static void Literals(void)
{
  S(0wb);
  S(127wb);
  S(-64wb);
  S(128wb);
  U(0uwb);
  U(255uwb);
  U(256uwb);
  S(0x7FFF'FFFF'FFFF'FFFFwb);
  U(0xFFFF'FFFF'FFFF'FFFFuwb);
  S(0b101wb);
  U(0xFFuwb + 1uwb);
  U(1uwb + 1uwb);
  U(3uwb + 1uwb);
  U(2UWB * 2uwb);
  EndLine();
  S(sizeof(0wb));
  S(sizeof(127wb));
  S(sizeof(128wb));
  S(sizeof(255uwb));
  S(sizeof(256uwb));
  S(sizeof(0x1'0000'0000uwb));
  S(sizeof(0x7FFF'FFFF'FFFFwb));
  S(sizeof(0x7FFF'FFFF'FFFF'FFFFwb));
  S(_Alignof(_BitInt(7)));
  S(_Alignof(_BitInt(17)));
  S(_Alignof(unsigned _BitInt(40)));
  EndLine();
}

// ---- switch ----

static int ClassifyUnsigned(unsigned _BitInt(5) _value)
{
  switch (_value)
  {
  case 0:
    return 10;
  case 5:
    return 20;
  case 31:
    return 30;
  default:
    return 99;
  }
}

static int ClassifySigned(_BitInt(7) _value)
{
  switch (_value)
  {
  case -64:
    return 1;
  case -1:
    return 2;
  case 63:
    return 3;
  default:
    return 0;
  }
}

static int ClassifyWide(unsigned _BitInt(40) _value)
{
  switch (_value)
  {
  case 1:
    return 1;
  case 1099511627775:
    return 2;
  default:
    return 3;
  }
}

static void Switching(void)
{
  S(ClassifyUnsigned(0));
  S(ClassifyUnsigned(5));
  S(ClassifyUnsigned(31));
  S(ClassifyUnsigned(Pass(37)));
  S(ClassifyUnsigned(-1));
  S(ClassifySigned(-64));
  S(ClassifySigned(-1));
  S(ClassifySigned(63));
  S(ClassifySigned(Pass(127)));
  S(ClassifySigned(5));
  S(ClassifyWide(1));
  S(ClassifyWide(-1));
  S(ClassifyWide(Pass(1099511627776)));
  EndLine();
}

// ---- further arguments ----

static long long SumFurther(int _count, ...)
{
  va_list list;
  va_start(list, _count);
  long long total = 0;
  for (int index = 0; index < _count; ++index)
  {
    total += va_arg(list, _BitInt(7));
    total += (long long)va_arg(list, unsigned _BitInt(33));
    total += va_arg(list, _BitInt(64));
  }
  va_end(list);
  return total;
}

static void Variadic(void)
{
  _BitInt(7) a = -9;
  unsigned _BitInt(33) b = 8589934591;
  _BitInt(64) c = -1000000000000;
  S(SumFurther(1, a, b, c));
  S(SumFurther(2, a, b, c, (_BitInt(7))63, (unsigned _BitInt(33))1, (_BitInt(64))5));
  EndLine();
}

int main(void)
{
  UnsignedWidth1();
  UnsignedWidth3();
  UnsignedWidth7();
  UnsignedWidth13();
  UnsignedWidth31();
  UnsignedWidth33();
  UnsignedWidth63();
  SignedTwoBits();
  SignedWidth3();
  SignedWidth5();
  SignedWidth7();
  SignedWidth8();
  SignedWidth13();
  SignedWidth31();
  SignedWidth32();
  SignedWidth33();
  SignedWidth40();
  SignedWidth63();
  SignedWidth64();
  Conversions();
  Memory();
  Packing();
  Stepping();
  Conversions_Named();
  Literals();
  Switching();
  Variadic();
  _Static_assert(BITINT_MAXWIDTH >= 64, "the library says how wide a _BitInt may be");
  return 0;
}
