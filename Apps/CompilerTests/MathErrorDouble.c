// Apps/CompilerTests/MathErrorDouble.c
//
// erf, erfc and fma of math.h for double (stage 3b), as a compiler test (ADR-015): on special values, poles, edges and
// ordinary arguments of both signs. A line is the function, the bits of its argument or arguments, the result and what
// errno is afterwards, cleared before each call. The result is a hexadecimal floating constant (`nan`, `inf` and `-inf`
// as written, since the sign of a number that is not a number differs from one machine to the next) where it is exact or
// special. Where it is not, it is the word `within` when the result is within one unit in the last place of the double
// that MPFR rounds the exact value to, which the program holds, and `far` and the result when it is not: glibc 2.39 and
// this library differ by a unit in the last place on some inputs, and the test holds both to one.
//
// The inputs are those on which the reference compiler's library, glibc 2.39, meets that and gives the errno C asks for:
// 55 of the 271 inputs tried are not here (erf 0 by value and 11 by errno; erfc 1 by value and 12 by errno; fma 0 by
// value and 31 by errno). In one, erfc just below 7.5, glibc is two units from the exact value; in the rest glibc leaves
// errno at 0 where C says ERANGE (a result that is infinite, zero or subnormal and not exact, from finite arguments: erf
// and erfc of subnormal results, fma that overflows or underflows) or EDOM (fma of an infinity and zero, or of
// infinities that cancel). The known-answer tests of NccCoreTests (MathErrorDoubleTests.cpp) have them all. What it
// prints and the status it ends with are below.
//
// expect status: 0
// expect output: erf 0000000000000000 0x0p+0 0
// expect output: erf 8000000000000000 -0x0p+0 0
// expect output: erf 7ff0000000000000 within 0
// expect output: erf fff0000000000000 within 0
// expect output: erf 7ff8000000000000 nan 0
// expect output: erf 000fffffffffffff within 0
// expect output: erf 0010000000000000 within 0
// expect output: erf 01a56e1fc2f8f359 within 0
// expect output: erf 3c30000000000000 within 0
// expect output: erf 3e10000000000000 within 0
// expect output: erf 3e30000000000000 within 0
// expect output: erf 3e40000000000000 within 0
// expect output: erf 3f847ae147ae147b within 0
// expect output: erf 3fb0000000000000 within 0
// expect output: erf 3fb0000000000001 within 0
// expect output: erf 3fafffffffffffff within 0
// expect output: erf 3fc8000000000000 within 0
// expect output: erf 3fd0000000000000 within 0
// expect output: erf 3fd4000000000000 within 0
// expect output: erf 3fdc000000000000 within 0
// expect output: erf 3fdfffffffffffff within 0
// expect output: erf 3fe0000000000000 within 0
// expect output: erf 3fe0000000000001 within 0
// expect output: erf 3fe8000000000000 within 0
// expect output: erf 3feb000000000000 within 0
// expect output: erf 3ff0000000000000 within 0
// expect output: erf 3ff0000000000001 within 0
// expect output: erf 3fefffffffffffff within 0
// expect output: erf 3ff4000000000000 within 0
// expect output: erf 3ff8000000000000 within 0
// expect output: erf 4000000000000000 within 0
// expect output: erf 4004000000000000 within 0
// expect output: erf 4008000000000000 within 0
// expect output: erf 4010000000000000 within 0
// expect output: erf 4014000000000000 within 0
// expect output: erf 401799999999999a within 0
// expect output: erf 4017afb48dc7c680 within 0
// expect output: erf 4017afb48dc7c681 within 0
// expect output: erf 4017afb48dc7c682 within 0
// expect output: erf 4017ffffffffffff within 0
// expect output: erf 4018000000000000 within 0
// expect output: erf 4018000000000001 within 0
// expect output: erf 401c000000000000 within 0
// expect output: erf 4059000000000000 within 0
// expect output: erf 7fefffffffffffff within 0
// expect output: erf bfb0000000000000 within 0
// expect output: erf bfd3333333333333 within 0
// expect output: erf bfe0000000000000 within 0
// expect output: erf bfeccccccccccccd within 0
// expect output: erf bff0000000000000 within 0
// expect output: erf c000000000000000 within 0
// expect output: erf c00c000000000000 within 0
// expect output: erf c017afb48dc7c681 within 0
// expect output: erf c018000000000000 within 0
// expect output: erf c024000000000000 within 0
// expect output: erf ffefffffffffffff within 0
// expect output: erf bfe2ae1d5546e40c within 0
// expect output: erf bfe13e28ea12ab80 within 0
// expect output: erf 3fe06e0fcef48cf0 within 0
// expect output: erf bfe2d99fd31a2f3e within 0
// expect output: erf 3fe275086f3ee960 within 0
// expect output: erf 3fe187b7fd0ee656 within 0
// expect output: erf 3fe09e3b05e2edce within 0
// expect output: erf 3fe11a5b4c4ec190 within 0
// expect output: erf bfe19c3b498ee398 within 0
// expect output: erf 3fe3387e52b0b3e6 within 0
// expect output: erf bfe1cc4bb55b975e within 0
// expect output: erf bfe160fe1ee08222 within 0
// expect output: erf bfe10594106ae5d0 within 0
// expect output: erf 3fe289af2aa0bbb0 within 0
// expect output: erf bfe2dc38be7172ec within 0
// expect output: erf 3fe192d1b8c40820 within 0
// expect output: erfc 0000000000000000 0x1p+0 0
// expect output: erfc 8000000000000000 0x1p+0 0
// expect output: erfc 7ff0000000000000 0x0p+0 0
// expect output: erfc fff0000000000000 within 0
// expect output: erfc 7ff8000000000000 nan 0
// expect output: erfc 0000000000000001 within 0
// expect output: erfc 0010000000000000 within 0
// expect output: erfc 3c30000000000000 within 0
// expect output: erfc 3c80000000000000 within 0
// expect output: erfc 3c90000000000000 within 0
// expect output: erfc 3c90000000000001 within 0
// expect output: erfc 3ddb7cdfd9d7bdbb within 0
// expect output: erfc 3fb0000000000000 within 0
// expect output: erfc 3fd0000000000000 within 0
// expect output: erfc 3fdfffffffffffff within 0
// expect output: erfc 3fe0000000000000 within 0
// expect output: erfc 3fe0000000000001 within 0
// expect output: erfc 3fe8000000000000 within 0
// expect output: erfc 3ff0000000000000 within 0
// expect output: erfc 3ff8000000000000 within 0
// expect output: erfc 4000000000000000 within 0
// expect output: erfc 4008000000000000 within 0
// expect output: erfc 4010000000000000 within 0
// expect output: erfc 4014000000000000 within 0
// expect output: erfc 4018000000000000 within 0
// expect output: erfc 401c000000000000 within 0
// expect output: erfc 401e000000000000 within 0
// expect output: erfc 401e000000000001 within 0
// expect output: erfc 4020000000000000 within 0
// expect output: erfc 4024000000000000 within 0
// expect output: erfc 402e000000000000 within 0
// expect output: erfc 4034000000000000 within 0
// expect output: erfc 4039000000000000 within 0
// expect output: erfc 403a000000000000 within 0
// expect output: erfc 403a800000000000 within 0
// expect output: erfc 403b39f559b3d07d 0x0p+0 34
// expect output: erfc 403b3ae147ae147b 0x0p+0 34
// expect output: erfc 403b4ccccccccccd 0x0p+0 34
// expect output: erfc 403c000000000000 0x0p+0 34
// expect output: erfc 4059000000000000 0x0p+0 34
// expect output: erfc 7fefffffffffffff 0x0p+0 34
// expect output: erfc 8000000000000001 within 0
// expect output: erfc bc30000000000000 within 0
// expect output: erfc bc90000000000000 within 0
// expect output: erfc bddb7cdfd9d7bdbb within 0
// expect output: erfc bfb0000000000000 within 0
// expect output: erfc bfd3333333333333 within 0
// expect output: erfc bfdfffffffffffff within 0
// expect output: erfc bfe0000000000000 within 0
// expect output: erfc bff0000000000000 within 0
// expect output: erfc c000000000000000 within 0
// expect output: erfc c008000000000000 within 0
// expect output: erfc c014000000000000 within 0
// expect output: erfc c016000000000000 within 0
// expect output: erfc c01799999999999a within 0
// expect output: erfc c018000000000000 within 0
// expect output: erfc c024000000000000 within 0
// expect output: erfc c03b000000000000 within 0
// expect output: erfc ffefffffffffffff within 0
// expect output: erfc 3fe1d0c16334dc7e within 0
// expect output: erfc 3fe0f787c74227f4 within 0
// expect output: erfc 4031bfc94dbe5b12 within 0
// expect output: erfc 40310cd894804ae4 within 0
// expect output: erfc 4032f51967bbf579 within 0
// expect output: erfc 3fe02ad780613ea6 within 0
// expect output: erfc 402d31ff5e4f167c within 0
// expect output: erfc 401cbe524e6c81ce within 0
// expect output: erfc 3fe0d6b0f9577b7a within 0
// expect output: erfc 3fe08e5cb1f5911e within 0
// expect output: erfc 3fe165c6c21a091e within 0
// expect output: erfc 401bf2cef18574b4 within 0
// expect output: erfc 3fe2d37f4b8b5382 within 0
// expect output: erfc 3fe321947507fdae within 0
// expect output: erfc 3fe20a2c9041fa82 within 0
// expect output: erfc 401074216cd819b8 within 0
// expect output: fma 0000000000000000 0000000000000000 0000000000000000 0x0p+0 0
// expect output: fma 0000000000000000 0000000000000000 8000000000000000 0x0p+0 0
// expect output: fma 8000000000000000 0000000000000000 8000000000000000 -0x0p+0 0
// expect output: fma 8000000000000000 3ff0000000000000 8000000000000000 -0x0p+0 0
// expect output: fma 3ff0000000000000 8000000000000000 0000000000000000 0x0p+0 0
// expect output: fma 8000000000000000 8000000000000000 8000000000000000 0x0p+0 0
// expect output: fma 0000000000000000 4014000000000000 c008000000000000 -0x1.8p+1 0
// expect output: fma 8000000000000000 4014000000000000 0000000000000001 0x0.0000000000001p-1022 0
// expect output: fma 0000000000000000 7ff0000000000000 7ff8000000000000 nan 0
// expect output: fma 7ff0000000000000 0000000000000000 7ff8000000000000 nan 0
// expect output: fma 7ff0000000000000 3ff0000000000000 3ff0000000000000 inf 0
// expect output: fma 3ff0000000000000 3ff0000000000000 7ff0000000000000 inf 0
// expect output: fma 7fefffffffffffff 7fefffffffffffff fff0000000000000 -inf 0
// expect output: fma 7ff8000000000000 3ff0000000000000 3ff0000000000000 nan 0
// expect output: fma 3ff0000000000000 7ff8000000000000 3ff0000000000000 nan 0
// expect output: fma 3ff0000000000000 3ff0000000000000 7ff8000000000000 nan 0
// expect output: fma 0000000000000001 3ff0000000000000 0000000000000000 0x0.0000000000001p-1022 0
// expect output: fma 0010000000000000 3fe0000000000000 0000000000000000 0x0.8p-1022 0
// expect output: fma 0010000000000000 3fe0000000000000 8000000000000001 0x0.7ffffffffffffp-1022 0
// expect output: fma 0010000000000000 3ff0000000000000 8000000000000001 0x0.fffffffffffffp-1022 0
// expect output: fma 0010000000000000 3ff0000000000000 800fffffffffffff 0x0.0000000000001p-1022 0
// expect output: fma 000fffffffffffff 3ff0000000000000 0000000000000001 0x1p-1022 0
// expect output: fma 000fffffffffffff 3ff0000000000000 0000000000000000 0x0.fffffffffffffp-1022 0
// expect output: fma 0010000000000000 3fe0000000000000 0000000000000001 0x0.8000000000001p-1022 0
// expect output: fma 000fffffffffffff 4000000000000000 0000000000000000 0x1.ffffffffffffep-1022 0
// expect output: fma 1e60000000000000 1e60000000000000 0000000000000000 0x0.0000000000001p-1022 0
// expect output: fma 7fefffffffffffff 4000000000000000 ffefffffffffffff 0x1.fffffffffffffp+1023 0
// expect output: fma 6570000000000000 6570000000000000 fff0000000000000 -inf 0
// expect output: fma 7fefffffffffffff 3ff0000000000000 7c8fffffffffffff 0x1.fffffffffffffp+1023 0
// expect output: fma 7fefffffffffffff 3ff0000000000000 fc90000000000000 0x1.ffffffffffffep+1023 0
// expect output: fma 3ff0000000000000 3ff0000000000000 3ca0000000000000 0x1p+0 0
// expect output: fma 3ff0000000000001 3ff0000000000000 3ca0000000000000 0x1.0000000000002p+0 0
// expect output: fma 3ff0000000000000 3ff0000000000000 bc90000000000000 0x1p+0 0
// expect output: fma 3ff0000000000000 3ff0000000000000 0000000000000001 0x1p+0 0
// expect output: fma 3ff0000000000000 3ff0000000000000 8000000000000001 0x1p+0 0
// expect output: fma 3ff0000000000001 3fefffffffffffff bff0000000000000 0x1.ffffffffffffep-54 0
// expect output: fma 3ff0000000000001 3ff0000000000001 bff0000000000000 0x1p-51 0
// expect output: fma 3ff0000000000001 3ff0000000000001 bff0000000000002 0x1p-104 0
// expect output: fma 4008000000000000 3fb999999999999a bfd3333333333334 -0x1p-55 0
// expect output: fma 3fb999999999999a 4024000000000000 bff0000000000000 0x1p-54 0
// expect output: fma 3fefffffffffffff 3fefffffffffffff bff0000000000000 -0x1p-52 0
// expect output: fma 5f30000000000001 5f2ffffffffffffe fe70000000000000 -0x1p+896 0
// expect output: fma 3ff0000000000000 4008000000000000 c008000000000000 0x0p+0 0
// expect output: fma 401c000000000000 401c000000000000 c048800000000000 0x0p+0 0
// expect output: fma 386f50574c3ef459 39ef41fce1eca229 b26e966738f3ca09 0x1.6dd143e0ba208p-273 0
// expect output: fma b90b7b3f623dd8df b89e52fe2d752a6a b1ba0ad187d6c5c6 0x1.99e044836c4acp-282 0
// expect output: fma ba343c24094546ce 407d01e1235f461f 3ac257b0e6c279d0 -0x1.22aaf0263cde4p-137 0
// expect output: fma 3e2d8aaad2b6c1ba bd944d0938c20ebb 3bd2bdc8f2231d4e -0x1.7865bb485d76fp-118 0
// expect output: fma 42354dc789f8f6dc b87dd75ea557ce75 3ac3ddde6c3e4786 0x1.87d1fa73895dp-138 0
// expect output: fma bab311460f9eacd3 bb3b8134a4c9027d b60063901ddeffe9 -0x1.7ac824480f6f9p-212 0
// expect output: fma 44c5372ff9524fef c10abda6573231ef 45e1ba9336039e39 -0x1.a7ba5ad35f21p+38 0
// expect output: fma 3f393d54eeee7355 b92c24d0749fc882 387632b3bb41dd00 -0x1.9b37c4fbf92ap-177 0
// expect output: fma 41efa50df12ac1f0 c42657bfc3017403 4626183ff5b785e3 0x1.7ea68eabbe8cp+44 0
// expect output: fma c30047e26e509ddc c450180d945c907b c760605c13552f40 0x1.99880892f3168p+66 0
// expect output: fma bec54920b948c159 41ee06b6cc906e10 40c3f905fbd3539c 0x1.a0117a4fac7p-44 0
// expect output: fma bae0b62af0a3117a bdb085f421323f32 b8a14214324e668b -0x1.d9605760b2058p-170 0
// expect output: fma 55c54ef622229d3c 1b240797b39b14e9 6e92ccaabea44bc0 0x1.2ccaabea44bcp+746 0
// expect output: fma d03d361783cb9775 4bf8a8636757d342 7e5e945ade42a8db 0x1.e945ade42a8dbp+998 0
// expect output: fma 0c8483a0569f62a7 fe3fda1e1bcb9b4f 047afe722833c45b -0x1.46b5755706c72p+174 0
// expect output: fma cc1dc69cd76f4676 b6c77a637bea9505 aa978ad8325ed4c6 0x1.5d8a282903f42p+48 0
// expect output: fma 48b808dc7ce4baba 75ae25d41b880cda 768329ca0deabb15 0x1.6a4b843693c4bp+1000 0
// expect output: fma ac1263999270bcdf ab66fcc4da14e933 b63333403746d484 -0x1.333403746d484p-156 0
// expect output: fma 9d737b084ce7320c ef738a2acdcae3dd a4fcfe9f05ca66e4 0x1.7ca53206f006ep+208 0
// expect output: fma 2ac568403c523aa1 26e956d8cb021d44 98916ed6da5ac048 -0x1.16ed6da5ac048p-630 0
// expect output: fma 2923443f4d19a0b1 ae4016157d36bfa8 59b7ca99ae12d99a 0x1.7ca99ae12d99ap+412 0
// expect output: fma a9fb095a8afc903c 30bf6b16fcc8b633 f66d833833cc6892 -0x1.d833833cc6892p+871 0
// expect output: fma 2bcc35c9430f27e1 241adf087cee04d2 393e0301a2c95219 0x1.e0301a2c95219p-108 0
// expect output: fma b050346d54afab8f afa6ab8d80af15aa 6e8d1672c2ebbcb8 0x1.d1672c2ebbcb8p+745 0
// expect output: fma 30016e3456c007cb 3057dfa3b520ea75 7e3e4d6378977f67 0x1.e4d6378977f67p+996 0
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static double FromBits(uint64_t _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static uint64_t BitsOf(double _value)
{
  uint64_t bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

/// Whether the two doubles are the same sign and within one unit in the last place, infinities and zeros exactly.
static int IsWithinOneUlp(double _result, uint64_t _want)
{
  const uint64_t magnitude = 0x7fffffffffffffffull;
  const uint64_t got = BitsOf(_result);
  if (((got ^ _want) >> 63) != 0 || (got & magnitude) > 0x7ff0000000000000ull)
  {
    return 0;
  }
  const uint64_t a = got & magnitude;
  const uint64_t b = _want & magnitude;
  if (a == 0x7ff0000000000000ull || b == 0x7ff0000000000000ull)
  {
    return a == b;
  }
  return (a > b ? a - b : b - a) <= 1;
}

static void Show(const char* _name, const uint64_t* _in, int _count, double _result, int _error, uint64_t _want, int _isExact)
{
  printf("%s", _name);
  for (int index = 0; index < _count; ++index)
  {
    printf(" %016llx", (unsigned long long)_in[index]);
  }
  if (_result != _result)
  {
    printf(" nan %d\n", _error);
  }
  else if (_result == HUGE_VAL)
  {
    printf(" inf %d\n", _error);
  }
  else if (_result == -HUGE_VAL)
  {
    printf(" -inf %d\n", _error);
  }
  else if (_isExact)
  {
    printf(" %a %d\n", _result, _error);
  }
  else if (IsWithinOneUlp(_result, _want))
  {
    printf(" within %d\n", _error);
  }
  else
  {
    printf(" far %a %d\n", _result, _error);
  }
}

static const uint64_t ERF_CASES[][4] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0u, 1}, {0x8000000000000000ull, 0x8000000000000000ull, 0u, 1},
  {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0u, 0}, {0xfff0000000000000ull, 0xbff0000000000000ull, 0u, 0},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1}, {0x000fffffffffffffull, 0x00120dd750429b6cull, 0u, 0},
  {0x0010000000000000ull, 0x00120dd750429b6dull, 0u, 0}, {0x01a56e1fc2f8f359ull, 0x01a82e6d98711d3aull, 0u, 0},
  {0x3c30000000000000ull, 0x3c320dd750429b6dull, 0u, 0}, {0x3e10000000000000ull, 0x3e120dd750429b6dull, 0u, 0},
  {0x3e30000000000000ull, 0x3e320dd750429b6dull, 0u, 0}, {0x3e40000000000000ull, 0x3e420dd750429b6dull, 0u, 0},
  {0x3f847ae147ae147bull, 0x3f871bc266657b66ull, 0u, 0}, {0x3fb0000000000000ull, 0x3fb207d480e90658ull, 0u, 0},
  {0x3fb0000000000001ull, 0x3fb207d480e90659ull, 0u, 0}, {0x3fafffffffffffffull, 0x3fb207d480e90658ull, 0u, 0},
  {0x3fc8000000000000ull, 0x3fcac45e37fe2526ull, 0u, 0}, {0x3fd0000000000000ull, 0x3fd1af54e232d609ull, 0u, 0},
  {0x3fd4000000000000ull, 0x3fd5da9f415ff23full, 0u, 0}, {0x3fdc000000000000ull, 0x3fddb081ce6e2a48ull, 0u, 0},
  {0x3fdfffffffffffffull, 0x3fe0a7ef5c18edd2ull, 0u, 0}, {0x3fe0000000000000ull, 0x3fe0a7ef5c18edd2ull, 0u, 0},
  {0x3fe0000000000001ull, 0x3fe0a7ef5c18edd3ull, 0u, 0}, {0x3fe8000000000000ull, 0x3fe6c1c9759d0e5full, 0u, 0},
  {0x3feb000000000000ull, 0x3fe88d1cd474a2e0ull, 0u, 0}, {0x3ff0000000000000ull, 0x3feaf767a741088bull, 0u, 0},
  {0x3ff0000000000001ull, 0x3feaf767a741088cull, 0u, 0}, {0x3fefffffffffffffull, 0x3feaf767a741088aull, 0u, 0},
  {0x3ff4000000000000ull, 0x3fed8865d98abe01ull, 0u, 0}, {0x3ff8000000000000ull, 0x3feeea5557137ae0ull, 0u, 0},
  {0x4000000000000000ull, 0x3fefd9ae142795e3ull, 0u, 0}, {0x4004000000000000ull, 0x3feffcaa8f4c9beaull, 0u, 0},
  {0x4008000000000000ull, 0x3fefffd1ac4135f9ull, 0u, 0}, {0x4010000000000000ull, 0x3feffffff7b91176ull, 0u, 0},
  {0x4014000000000000ull, 0x3fefffffffffc9e8ull, 0u, 0}, {0x401799999999999aull, 0x3fefffffffffffffull, 0u, 0},
  {0x4017afb48dc7c680ull, 0x3fefffffffffffffull, 0u, 0}, {0x4017afb48dc7c681ull, 0x3fefffffffffffffull, 0u, 0},
  {0x4017afb48dc7c682ull, 0x3fefffffffffffffull, 0u, 0}, {0x4017ffffffffffffull, 0x3ff0000000000000ull, 0u, 0},
  {0x4018000000000000ull, 0x3ff0000000000000ull, 0u, 0}, {0x4018000000000001ull, 0x3ff0000000000000ull, 0u, 0},
  {0x401c000000000000ull, 0x3ff0000000000000ull, 0u, 0}, {0x4059000000000000ull, 0x3ff0000000000000ull, 0u, 0},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0u, 0}, {0xbfb0000000000000ull, 0xbfb207d480e90658ull, 0u, 0},
  {0xbfd3333333333333ull, 0xbfd50838881dea0full, 0u, 0}, {0xbfe0000000000000ull, 0xbfe0a7ef5c18edd2ull, 0u, 0},
  {0xbfeccccccccccccdull, 0xbfe98045a6c8a2e6ull, 0u, 0}, {0xbff0000000000000ull, 0xbfeaf767a741088bull, 0u, 0},
  {0xc000000000000000ull, 0xbfefd9ae142795e3ull, 0u, 0}, {0xc00c000000000000ull, 0xbfeffffe710d565eull, 0u, 0},
  {0xc017afb48dc7c681ull, 0xbfefffffffffffffull, 0u, 0}, {0xc018000000000000ull, 0xbff0000000000000ull, 0u, 0},
  {0xc024000000000000ull, 0xbff0000000000000ull, 0u, 0}, {0xffefffffffffffffull, 0xbff0000000000000ull, 0u, 0},
  {0xbfe2ae1d5546e40cull, 0xbfe2e8fffa2549bfull, 0u, 0}, {0xbfe13e28ea12ab80ull, 0xbfe1ba08332dc3c7ull, 0u, 0},
  {0x3fe06e0fcef48cf0ull, 0x3fe10800b49dac5bull, 0u, 0}, {0xbfe2d99fd31a2f3eull, 0xbfe30bcf33f4d969ull, 0u, 0},
  {0x3fe275086f3ee960ull, 0x3fe2bb010e3e8875ull, 0u, 0}, {0x3fe187b7fd0ee656ull, 0x3fe1f7d12a04b929ull, 0u, 0},
  {0x3fe09e3b05e2edceull, 0x3fe131a248e2746bull, 0u, 0}, {0x3fe11a5b4c4ec190ull, 0x3fe19bbdec15cb0bull, 0u, 0},
  {0xbfe19c3b498ee398ull, 0xbfe208f05ec9dfa5ull, 0u, 0}, {0x3fe3387e52b0b3e6ull, 0x3fe356f4681bbd53ull, 0u, 0},
  {0xbfe1cc4bb55b975eull, 0xbfe230df75b545f3ull, 0u, 0}, {0xbfe160fe1ee08222ull, 0xbfe1d75d59c3fbabull, 0u, 0},
  {0xbfe10594106ae5d0ull, 0xbfe18a191822a777ull, 0u, 0}, {0x3fe289af2aa0bbb0ull, 0x3fe2cbb00a42cdcbull, 0u, 0},
  {0xbfe2dc38be7172ecull, 0xbfe30de168567173ull, 0u, 0}, {0x3fe192d1b8c40820ull, 0x3fe20116a0697329ull, 0u, 0},
};

static const uint64_t ERFC_CASES[][4] = {
  {0x0000000000000000ull, 0x3ff0000000000000ull, 0u, 1},  {0x8000000000000000ull, 0x3ff0000000000000ull, 0u, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0u, 1},  {0xfff0000000000000ull, 0x4000000000000000ull, 0u, 0},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1},  {0x0000000000000001ull, 0x3ff0000000000000ull, 0u, 0},
  {0x0010000000000000ull, 0x3ff0000000000000ull, 0u, 0},  {0x3c30000000000000ull, 0x3ff0000000000000ull, 0u, 0},
  {0x3c80000000000000ull, 0x3ff0000000000000ull, 0u, 0},  {0x3c90000000000000ull, 0x3fefffffffffffffull, 0u, 0},
  {0x3c90000000000001ull, 0x3fefffffffffffffull, 0u, 0},  {0x3ddb7cdfd9d7bdbbull, 0x3feffffffff07ddeull, 0u, 0},
  {0x3fb0000000000000ull, 0x3fedbf056fe2df35ull, 0u, 0},  {0x3fd0000000000000ull, 0x3fe728558ee694fcull, 0u, 0},
  {0x3fdfffffffffffffull, 0x3fdeb02147ce245dull, 0u, 0},  {0x3fe0000000000000ull, 0x3fdeb02147ce245cull, 0u, 0},
  {0x3fe0000000000001ull, 0x3fdeb02147ce245aull, 0u, 0},  {0x3fe8000000000000ull, 0x3fd27c6d14c5e341ull, 0u, 0},
  {0x3ff0000000000000ull, 0x3fc4226162fbddd5ull, 0u, 0},  {0x3ff8000000000000ull, 0x3fa15aaa8ec85205ull, 0u, 0},
  {0x4000000000000000ull, 0x3f7328f5ec350e67ull, 0u, 0},  {0x4008000000000000ull, 0x3ef729df6503422aull, 0u, 0},
  {0x4010000000000000ull, 0x3e508ddd13bd35e7ull, 0u, 0},  {0x4014000000000000ull, 0x3d7b0c1a759f7739ull, 0u, 0},
  {0x4018000000000000ull, 0x3c78cf81557d20b6ull, 0u, 0},  {0x401c000000000000ull, 0x3b494a28136fa731ull, 0u, 0},
  {0x401e000000000000ull, 0x3aa12fc6cdafd10dull, 0u, 0},  {0x401e000000000001ull, 0x3aa12fc6cdafd0ccull, 0u, 0},
  {0x4020000000000000ull, 0x39ec74fc41217dfbull, 0u, 0},  {0x4024000000000000ull, 0x36a7d8a7f2a8a2d0ull, 0u, 0},
  {0x402e000000000000ull, 0x2b593e1b371520a1ull, 0u, 0},  {0x4034000000000000ull, 0x1b8b54f244df93dfull, 0u, 0},
  {0x4039000000000000ull, 0x073cbcb3935e8707ull, 0u, 0},  {0x403a000000000000ull, 0x02a284bfe1cdea24ull, 0u, 0},
  {0x403a800000000000ull, 0x0043df6725a60cf5ull, 0u, 0},  {0x403b39f559b3d07dull, 0x0000000000000000ull, 34u, 1},
  {0x403b3ae147ae147bull, 0x0000000000000000ull, 34u, 1}, {0x403b4ccccccccccdull, 0x0000000000000000ull, 34u, 1},
  {0x403c000000000000ull, 0x0000000000000000ull, 34u, 1}, {0x4059000000000000ull, 0x0000000000000000ull, 34u, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 34u, 1}, {0x8000000000000001ull, 0x3ff0000000000000ull, 0u, 0},
  {0xbc30000000000000ull, 0x3ff0000000000000ull, 0u, 0},  {0xbc90000000000000ull, 0x3ff0000000000000ull, 0u, 0},
  {0xbddb7cdfd9d7bdbbull, 0x3ff000000007c111ull, 0u, 0},  {0xbfb0000000000000ull, 0x3ff1207d480e9066ull, 0u, 0},
  {0xbfd3333333333333ull, 0x3ff5420e22077a84ull, 0u, 0},  {0xbfdfffffffffffffull, 0x3ff853f7ae0c76e9ull, 0u, 0},
  {0xbfe0000000000000ull, 0x3ff853f7ae0c76e9ull, 0u, 0},  {0xbff0000000000000ull, 0x3ffd7bb3d3a08445ull, 0u, 0},
  {0xc000000000000000ull, 0x3fffecd70a13caf2ull, 0u, 0},  {0xc008000000000000ull, 0x3fffffe8d6209afdull, 0u, 0},
  {0xc014000000000000ull, 0x3fffffffffffe4f4ull, 0u, 0},  {0xc016000000000000ull, 0x3fffffffffffffdfull, 0u, 0},
  {0xc01799999999999aull, 0x4000000000000000ull, 0u, 0},  {0xc018000000000000ull, 0x4000000000000000ull, 0u, 0},
  {0xc024000000000000ull, 0x4000000000000000ull, 0u, 0},  {0xc03b000000000000ull, 0x4000000000000000ull, 0u, 0},
  {0xffefffffffffffffull, 0x4000000000000000ull, 0u, 0},  {0x3fe1d0c16334dc7eull, 0x3fdb96deb1c58303ull, 0u, 0},
  {0x3fe0f787c74227f4ull, 0x3fdd03b737a65079ull, 0u, 0},  {0x4031bfc94dbe5b12ull, 0x233709ab4aadf10bull, 0u, 0},
  {0x40310cd894804ae4ull, 0x256990f50024093dull, 0u, 0},  {0x4032f51967bbf579ull, 0x1f35cd7cc0cd39edull, 0u, 0},
  {0x3fe02ad780613ea6ull, 0x3fde6507ac6c5bf3ull, 0u, 0},  {0x402d31ff5e4f167cull, 0x2c6d63f5f36a2e29ull, 0u, 0},
  {0x401cbe524e6c81ceull, 0x3b0c3d0382d5a27bull, 0u, 0},  {0x3fe0d6b0f9577b7aull, 0x3fdd3bc844d7d135ull, 0u, 0},
  {0x3fe08e5cb1f5911eull, 0x3fddb81b141d1941ull, 0u, 0},  {0x3fe165c6c21a091eull, 0x3fdc493c2be3ab39ull, 0u, 0},
  {0x401bf2cef18574b4ull, 0x3b4e567284bb444full, 0u, 0},  {0x3fe2d37f4b8b5382ull, 0x3fd9f228a514ca53ull, 0u, 0},
  {0x3fe321947507fdaeull, 0x3fd976334021a98bull, 0u, 0},  {0x3fe20a2c9041fa82ull, 0x3fdb3832594c3ea7ull, 0u, 0},
  {0x401074216cd819b8ull, 0x3e39b221fac53505ull, 0u, 0},
};

static const uint64_t FMA_CASES[][6] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0u, 1},
  {0x0000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull, 0u, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0u, 1},
  {0x8000000000000000ull, 0x3ff0000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0u, 1},
  {0x8000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull, 0u, 1},
  {0x0000000000000000ull, 0x4014000000000000ull, 0xc008000000000000ull, 0xc008000000000000ull, 0u, 1},
  {0x8000000000000000ull, 0x4014000000000000ull, 0x0000000000000001ull, 0x0000000000000001ull, 0u, 1},
  {0x0000000000000000ull, 0x7ff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1},
  {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0u, 1},
  {0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0xfff0000000000000ull, 0u, 1},
  {0x7ff8000000000000ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x7ff8000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1},
  {0x0000000000000001ull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0u, 1},
  {0x0010000000000000ull, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x0008000000000000ull, 0u, 1},
  {0x0010000000000000ull, 0x3fe0000000000000ull, 0x8000000000000001ull, 0x0007ffffffffffffull, 0u, 1},
  {0x0010000000000000ull, 0x3ff0000000000000ull, 0x8000000000000001ull, 0x000fffffffffffffull, 0u, 1},
  {0x0010000000000000ull, 0x3ff0000000000000ull, 0x800fffffffffffffull, 0x0000000000000001ull, 0u, 1},
  {0x000fffffffffffffull, 0x3ff0000000000000ull, 0x0000000000000001ull, 0x0010000000000000ull, 0u, 1},
  {0x000fffffffffffffull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x000fffffffffffffull, 0u, 1},
  {0x0010000000000000ull, 0x3fe0000000000000ull, 0x0000000000000001ull, 0x0008000000000001ull, 0u, 1},
  {0x000fffffffffffffull, 0x4000000000000000ull, 0x0000000000000000ull, 0x001ffffffffffffeull, 0u, 1},
  {0x1e60000000000000ull, 0x1e60000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0u, 1},
  {0x7fefffffffffffffull, 0x4000000000000000ull, 0xffefffffffffffffull, 0x7fefffffffffffffull, 0u, 1},
  {0x6570000000000000ull, 0x6570000000000000ull, 0xfff0000000000000ull, 0xfff0000000000000ull, 0u, 1},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x7c8fffffffffffffull, 0x7fefffffffffffffull, 0u, 1},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0xfc90000000000000ull, 0x7feffffffffffffeull, 0u, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x3ca0000000000000ull, 0x3ff0000000000000ull, 0u, 1},
  {0x3ff0000000000001ull, 0x3ff0000000000000ull, 0x3ca0000000000000ull, 0x3ff0000000000002ull, 0u, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0xbc90000000000000ull, 0x3ff0000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x0000000000000001ull, 0x3ff0000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x8000000000000001ull, 0x3ff0000000000000ull, 0u, 1},
  {0x3ff0000000000001ull, 0x3fefffffffffffffull, 0xbff0000000000000ull, 0x3c9ffffffffffffeull, 0u, 1},
  {0x3ff0000000000001ull, 0x3ff0000000000001ull, 0xbff0000000000000ull, 0x3cc0000000000000ull, 0u, 1},
  {0x3ff0000000000001ull, 0x3ff0000000000001ull, 0xbff0000000000002ull, 0x3970000000000000ull, 0u, 1},
  {0x4008000000000000ull, 0x3fb999999999999aull, 0xbfd3333333333334ull, 0xbc80000000000000ull, 0u, 1},
  {0x3fb999999999999aull, 0x4024000000000000ull, 0xbff0000000000000ull, 0x3c90000000000000ull, 0u, 1},
  {0x3fefffffffffffffull, 0x3fefffffffffffffull, 0xbff0000000000000ull, 0xbcb0000000000000ull, 0u, 1},
  {0x5f30000000000001ull, 0x5f2ffffffffffffeull, 0xfe70000000000000ull, 0xf7f0000000000000ull, 0u, 1},
  {0x3ff0000000000000ull, 0x4008000000000000ull, 0xc008000000000000ull, 0x0000000000000000ull, 0u, 1},
  {0x401c000000000000ull, 0x401c000000000000ull, 0xc048800000000000ull, 0x0000000000000000ull, 0u, 1},
  {0x386f50574c3ef459ull, 0x39ef41fce1eca229ull, 0xb26e966738f3ca09ull, 0x2ee6dd143e0ba208ull, 0u, 1},
  {0xb90b7b3f623dd8dfull, 0xb89e52fe2d752a6aull, 0xb1ba0ad187d6c5c6ull, 0x2e599e044836c4acull, 0u, 1},
  {0xba343c24094546ceull, 0x407d01e1235f461full, 0x3ac257b0e6c279d0ull, 0xb7622aaf0263cde4ull, 0u, 1},
  {0x3e2d8aaad2b6c1baull, 0xbd944d0938c20ebbull, 0x3bd2bdc8f2231d4eull, 0xb897865bb485d76full, 0u, 1},
  {0x42354dc789f8f6dcull, 0xb87dd75ea557ce75ull, 0x3ac3ddde6c3e4786ull, 0x37587d1fa73895d0ull, 0u, 1},
  {0xbab311460f9eacd3ull, 0xbb3b8134a4c9027dull, 0xb60063901ddeffe9ull, 0xb2b7ac824480f6f9ull, 0u, 1},
  {0x44c5372ff9524fefull, 0xc10abda6573231efull, 0x45e1ba9336039e39ull, 0xc25a7ba5ad35f210ull, 0u, 1},
  {0x3f393d54eeee7355ull, 0xb92c24d0749fc882ull, 0x387632b3bb41dd00ull, 0xb4e9b37c4fbf92a0ull, 0u, 1},
  {0x41efa50df12ac1f0ull, 0xc42657bfc3017403ull, 0x4626183ff5b785e3ull, 0x42b7ea68eabbe8c0ull, 0u, 1},
  {0xc30047e26e509ddcull, 0xc450180d945c907bull, 0xc760605c13552f40ull, 0x44199880892f3168ull, 0u, 1},
  {0xbec54920b948c159ull, 0x41ee06b6cc906e10ull, 0x40c3f905fbd3539cull, 0x3d3a0117a4fac700ull, 0u, 1},
  {0xbae0b62af0a3117aull, 0xbdb085f421323f32ull, 0xb8a14214324e668bull, 0xb55d9605760b2058ull, 0u, 1},
  {0x55c54ef622229d3cull, 0x1b240797b39b14e9ull, 0x6e92ccaabea44bc0ull, 0x6e92ccaabea44bc0ull, 0u, 1},
  {0xd03d361783cb9775ull, 0x4bf8a8636757d342ull, 0x7e5e945ade42a8dbull, 0x7e5e945ade42a8dbull, 0u, 1},
  {0x0c8483a0569f62a7ull, 0xfe3fda1e1bcb9b4full, 0x047afe722833c45bull, 0xcad46b5755706c72ull, 0u, 1},
  {0xcc1dc69cd76f4676ull, 0xb6c77a637bea9505ull, 0xaa978ad8325ed4c6ull, 0x42f5d8a282903f42ull, 0u, 1},
  {0x48b808dc7ce4babaull, 0x75ae25d41b880cdaull, 0x768329ca0deabb15ull, 0x7e76a4b843693c4bull, 0u, 1},
  {0xac1263999270bcdfull, 0xab66fcc4da14e933ull, 0xb63333403746d484ull, 0xb63333403746d484ull, 0u, 1},
  {0x9d737b084ce7320cull, 0xef738a2acdcae3ddull, 0xa4fcfe9f05ca66e4ull, 0x4cf7ca53206f006eull, 0u, 1},
  {0x2ac568403c523aa1ull, 0x26e956d8cb021d44ull, 0x98916ed6da5ac048ull, 0x98916ed6da5ac048ull, 0u, 1},
  {0x2923443f4d19a0b1ull, 0xae4016157d36bfa8ull, 0x59b7ca99ae12d99aull, 0x59b7ca99ae12d99aull, 0u, 1},
  {0xa9fb095a8afc903cull, 0x30bf6b16fcc8b633ull, 0xf66d833833cc6892ull, 0xf66d833833cc6892ull, 0u, 1},
  {0x2bcc35c9430f27e1ull, 0x241adf087cee04d2ull, 0x393e0301a2c95219ull, 0x393e0301a2c95219ull, 0u, 1},
  {0xb050346d54afab8full, 0xafa6ab8d80af15aaull, 0x6e8d1672c2ebbcb8ull, 0x6e8d1672c2ebbcb8ull, 0u, 1},
  {0x30016e3456c007cbull, 0x3057dfa3b520ea75ull, 0x7e3e4d6378977f67ull, 0x7e3e4d6378977f67ull, 0u, 1},
};

int main(void)
{
  for (size_t index = 0; index < sizeof ERF_CASES / sizeof ERF_CASES[0]; ++index)
  {
    const uint64_t* in = ERF_CASES[index];
    errno = 0;
    const double result = erf(FromBits(in[0]));
    const int error = errno;
    Show("erf", in, 1, result, error, in[1], (int)in[3]);
  }
  for (size_t index = 0; index < sizeof ERFC_CASES / sizeof ERFC_CASES[0]; ++index)
  {
    const uint64_t* in = ERFC_CASES[index];
    errno = 0;
    const double result = erfc(FromBits(in[0]));
    const int error = errno;
    Show("erfc", in, 1, result, error, in[1], (int)in[3]);
  }
  for (size_t index = 0; index < sizeof FMA_CASES / sizeof FMA_CASES[0]; ++index)
  {
    const uint64_t* in = FMA_CASES[index];
    errno = 0;
    const double result = fma(FromBits(in[0]), FromBits(in[1]), FromBits(in[2]));
    const int error = errno;
    Show("fma", in, 3, result, error, in[3], (int)in[5]);
  }
  return 0;
}
