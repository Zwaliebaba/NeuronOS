// Apps/CompilerTests/MathGammaDouble.c
//
// lgamma and tgamma of math.h for double (stage 3b), as a compiler test (ADR-015): on special values, poles, edges and
// ordinary arguments of both signs. A line is the function, the bits of its argument or arguments, the result and what
// errno is afterwards, cleared before each call. The result is a hexadecimal floating constant (`nan`, `inf` and `-inf`
// as written, since the sign of a number that is not a number differs from one machine to the next) where it is exact or
// special. Where it is not, it is the word `within` when the result is within one unit in the last place of the double
// that MPFR rounds the exact value to, which the program holds, and `far` and the result when it is not: glibc 2.39 and
// this library differ by a unit in the last place on some inputs, and the test holds both to one.
//
// The inputs are those on which the reference compiler's library, glibc 2.39, meets that and gives the errno C asks for:
// 31 of the 213 inputs tried are not here (lgamma 1 by value and 0 by errno; tgamma 2 by value and 28 by errno). In
// lgamma(-2.5) glibc is two units from the exact value, and in tgamma(22) and tgamma(23), whose exact results are whole
// numbers a double holds, it is a unit away from them; in the others glibc leaves errno at 0 where tgamma underflows to
// a subnormal number or to zero, though C says ERANGE. The known-answer tests of NccCoreTests (MathGammaDoubleTests.cpp)
// have them all. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: lgamma 0000000000000000 inf 34
// expect output: lgamma 8000000000000000 inf 34
// expect output: lgamma 7ff0000000000000 inf 0
// expect output: lgamma fff0000000000000 inf 0
// expect output: lgamma 7ff8000000000000 nan 0
// expect output: lgamma 0000000000000001 within 0
// expect output: lgamma 01a56e1fc2f8f359 within 0
// expect output: lgamma 39b0000000000000 within 0
// expect output: lgamma 3c30000000000000 within 0
// expect output: lgamma 3ddb7cdfd9d7bdbb within 0
// expect output: lgamma 3fb999999999999a within 0
// expect output: lgamma 3fd0000000000000 within 0
// expect output: lgamma 3fe0000000000000 within 0
// expect output: lgamma 3fe3333333333333 within 0
// expect output: lgamma 3fe4cccccccccccd within 0
// expect output: lgamma 3fe4ccccccccccce within 0
// expect output: lgamma 3feccccccccccccd within 0
// expect output: lgamma 3fefffffffffffff within 0
// expect output: lgamma 3ff0000000000000 0x0p+0 0
// expect output: lgamma 3ff0000000000001 within 0
// expect output: lgamma 3ff0000000400000 within 0
// expect output: lgamma 3ff4000000000000 within 0
// expect output: lgamma 3ff599999999999a within 0
// expect output: lgamma 3ff599999999999b within 0
// expect output: lgamma 3ff762d86356be3f within 0
// expect output: lgamma 3ff8000000000000 within 0
// expect output: lgamma 4000000000000000 0x0p+0 0
// expect output: lgamma 3fffffffffffffff within 0
// expect output: lgamma 4000000000000001 within 0
// expect output: lgamma 4000000000200000 within 0
// expect output: lgamma 4004000000000000 within 0
// expect output: lgamma 4005333333333333 within 0
// expect output: lgamma 4005333333333334 within 0
// expect output: lgamma 4008000000000000 within 0
// expect output: lgamma 4010000000000000 within 0
// expect output: lgamma 4016000000000000 within 0
// expect output: lgamma 4024000000000000 within 0
// expect output: lgamma 402fffffffffffff within 0
// expect output: lgamma 4030000000000000 within 0
// expect output: lgamma 4031000000000000 within 0
// expect output: lgamma 4059000000000000 within 0
// expect output: lgamma 408f440000000000 within 0
// expect output: lgamma 4202a05f20000000 within 0
// expect output: lgamma 4330000000000000 within 0
// expect output: lgamma 43b0000000000000 within 0
// expect output: lgamma 43c0000000000000 within 0
// expect output: lgamma 54b249ad2594c37d within 0
// expect output: lgamma 7e37e43c8800759c within 0
// expect output: lgamma 7f56c8e5ca239029 within 0
// expect output: lgamma 7f570ee4737a0181 within 0
// expect output: lgamma 7f57b236a943b4a5 inf 34
// expect output: lgamma 7fefffffffffffff inf 34
// expect output: lgamma 8000000000000001 within 0
// expect output: lgamma 81a56e1fc2f8f359 within 0
// expect output: lgamma bc30000000000000 within 0
// expect output: lgamma bddb7cdfd9d7bdbb within 0
// expect output: lgamma bfd0000000000000 within 0
// expect output: lgamma bfe0000000000000 within 0
// expect output: lgamma bfe8000000000000 within 0
// expect output: lgamma bfefffffffffffff within 0
// expect output: lgamma bff0000000000001 within 0
// expect output: lgamma bff8000000000000 within 0
// expect output: lgamma c00c000000000000 within 0
// expect output: lgamma c012000000000000 within 0
// expect output: lgamma c025000000000000 within 0
// expect output: lgamma c033800000000000 within 0
// expect output: lgamma c202a05f20040000 within 0
// expect output: lgamma c32fffffffffffff within 0
// expect output: lgamma bff0000000000000 inf 34
// expect output: lgamma c000000000000000 inf 34
// expect output: lgamma c008000000000000 inf 34
// expect output: lgamma c034000000000000 inf 34
// expect output: lgamma c330000000000000 inf 34
// expect output: lgamma fe37e43c8800759c inf 34
// expect output: lgamma c003a7fc9600f86c within 0
// expect output: lgamma c005fb410a1bd901 within 0
// expect output: lgamma c003a7fc9600f86b within 0
// expect output: lgamma c003a7fc9600f86d within 0
// expect output: lgamma c005fb410a1bd900 within 0
// expect output: lgamma c009260dbc9e59af within 0
// expect output: lgamma c00fa471547c2fe5 within 0
// expect output: lgamma c010284e78599581 within 0
// expect output: lgamma c014086a57f0b6d9 within 0
// expect output: lgamma c0240000093f2777 within 0
// expect output: lgamma c02e0000000001ae within 0
// expect output: lgamma c02fffffffffffe5 within 0
// expect output: lgamma c03000000000000d within 0
// expect output: lgamma c030800000000000 within 0
// expect output: lgamma c031000000000001 within 0
// expect output: lgamma c030ffffffffffff within 0
// expect output: lgamma 4230382fb324173f within 0
// expect output: lgamma a309cc4f49c6c0b1 within 0
// expect output: lgamma 42e3e56928a6de14 within 0
// expect output: lgamma 7cc6577f12a1b77d within 0
// expect output: lgamma 65a2c7ea1d0fc785 within 0
// expect output: lgamma 52b0cccb2bc6c247 within 0
// expect output: lgamma bfdd69cd78dc94c0 within 0
// expect output: lgamma 2cabe325f5665136 within 0
// expect output: lgamma aac0d1d524af0333 within 0
// expect output: lgamma 6291b7d182558480 within 0
// expect output: lgamma c0319a0b52c5f01e within 0
// expect output: lgamma 1f885649f8a52540 within 0
// expect output: lgamma 4061bd0508ef6de3 within 0
// expect output: lgamma 406347ac8acb498d within 0
// expect output: lgamma 7e462c3ff1997d8a within 0
// expect output: lgamma 40603b1467a3a1c0 within 0
// expect output: lgamma 9e31f3f089432069 within 0
// expect output: lgamma 91ddcccfd72bfc4c within 0
// expect output: lgamma 5504139c171a42d7 within 0
// expect output: lgamma 7c5faa1168f85fb7 within 0
// expect output: lgamma 73a0674d8ad19fbf within 0
// expect output: lgamma 69e0d3ae74af9356 within 0
// expect output: lgamma c0049559b1275160 within 0
// expect output: lgamma 700ee167dc961cfb within 0
// expect output: tgamma 0000000000000000 inf 34
// expect output: tgamma 8000000000000000 -inf 34
// expect output: tgamma 7ff0000000000000 inf 0
// expect output: tgamma fff0000000000000 nan 33
// expect output: tgamma 7ff8000000000000 nan 0
// expect output: tgamma 0000000000000001 inf 34
// expect output: tgamma 8000000000000001 -inf 34
// expect output: tgamma 000012688b70e62b inf 34
// expect output: tgamma 0003ff817c1eca27 inf 34
// expect output: tgamma 000406de80b2596b within 0
// expect output: tgamma 01a56e1fc2f8f359 within 0
// expect output: tgamma 81a56e1fc2f8f359 within 0
// expect output: tgamma 3c30000000000000 within 0
// expect output: tgamma 3c2fffffffffffff within 0
// expect output: tgamma bc30000000000000 within 0
// expect output: tgamma 3fb999999999999a within 0
// expect output: tgamma 3fd0000000000000 within 0
// expect output: tgamma 3fe0000000000000 within 0
// expect output: tgamma 3fdfffffffffffff within 0
// expect output: tgamma 3fe8000000000000 within 0
// expect output: tgamma 3ff0000000000000 0x1p+0 0
// expect output: tgamma 3ff0000000000001 within 0
// expect output: tgamma 3fefffffffffffff within 0
// expect output: tgamma 3ff8000000000000 within 0
// expect output: tgamma 4000000000000000 0x1p+0 0
// expect output: tgamma 4004000000000000 within 0
// expect output: tgamma 4008000000000000 0x1p+1 0
// expect output: tgamma 4010000000000000 0x1.8p+2 0
// expect output: tgamma 4014000000000000 0x1.8p+4 0
// expect output: tgamma 4024000000000000 0x1.626p+18 0
// expect output: tgamma 4049400000000000 within 0
// expect output: tgamma 4059000000000000 within 0
// expect output: tgamma 4062d00000000000 within 0
// expect output: tgamma 4065400000000000 within 0
// expect output: tgamma 4065600000000000 within 0
// expect output: tgamma 4065700000000000 within 0
// expect output: tgamma 406573d70a3d70a4 within 0
// expect output: tgamma 406573fae561f647 within 0
// expect output: tgamma 406573fae561f648 inf 34
// expect output: tgamma 4065766666666666 inf 34
// expect output: tgamma 40657fae147ae148 inf 34
// expect output: tgamma 4065800000000000 inf 34
// expect output: tgamma 4072c00000000000 inf 34
// expect output: tgamma 7fefffffffffffff inf 34
// expect output: tgamma bfb999999999999a within 0
// expect output: tgamma bfe0000000000000 within 0
// expect output: tgamma bfe8000000000000 within 0
// expect output: tgamma bfefffffffffffff within 0
// expect output: tgamma bff0000000000001 within 0
// expect output: tgamma bff0000000000000 nan 33
// expect output: tgamma c000000000000000 nan 33
// expect output: tgamma bff8000000000000 within 0
// expect output: tgamma c004000000000000 within 0
// expect output: tgamma c00c000000000000 within 0
// expect output: tgamma c025000000000000 within 0
// expect output: tgamma c059200000000000 within 0
// expect output: tgamma c065500000000000 within 0
// expect output: tgamma c066500000000000 -0x0p+0 34
// expect output: tgamma c066900000000000 -0x0p+0 34
// expect output: tgamma c066f00000000000 0x0p+0 34
// expect output: tgamma c067100000000000 -0x0p+0 34
// expect output: tgamma c0671ccccccccccd -0x0p+0 34
// expect output: tgamma c067200000000000 nan 33
// expect output: tgamma c067300000000000 0x0p+0 34
// expect output: tgamma c067d00000000000 -0x0p+0 34
// expect output: tgamma c32fffffffffffff 0x0p+0 34
// expect output: tgamma c330000000000000 nan 33
// expect output: tgamma fe37e43c8800759c nan 33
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

static const uint64_t LGAMMA_CASES[][4] = {
  {0x0000000000000000ull, 0x7ff0000000000000ull, 34u, 1}, {0x8000000000000000ull, 0x7ff0000000000000ull, 34u, 1},
  {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0u, 1},  {0xfff0000000000000ull, 0x7ff0000000000000ull, 0u, 1},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1},  {0x0000000000000001ull, 0x40874385446d71c3ull, 0u, 0},
  {0x01a56e1fc2f8f359ull, 0x4085963447f87fb5ull, 0u, 0},  {0x39b0000000000000ull, 0x4051542457337d43ull, 0u, 0},
  {0x3c30000000000000ull, 0x4044cb5ecf0a9650ull, 0u, 0},  {0x3ddb7cdfd9d7bdbbull, 0x4037069e2aa26ae4ull, 0u, 0},
  {0x3fb999999999999aull, 0x4002058e35f3deeeull, 0u, 0},  {0x3fd0000000000000ull, 0x3ff49bbd81c16efbull, 0u, 0},
  {0x3fe0000000000000ull, 0x3fe250d048e7a1bdull, 0u, 0},  {0x3fe3333333333333ull, 0x3fd97ca9dd244e26ull, 0u, 0},
  {0x3fe4cccccccccccdull, 0x3fd4d5d8d8107671ull, 0u, 0},  {0x3fe4ccccccccccceull, 0x3fd4d5d8d810766eull, 0u, 0},
  {0x3feccccccccccccdull, 0x3fb0fe0882e465b1ull, 0u, 0},  {0x3fefffffffffffffull, 0x3c92788cfc6fb61aull, 0u, 0},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0u, 1},  {0x3ff0000000000001ull, 0xbca2788cfc6fb617ull, 0u, 0},
  {0x3ff0000000400000ull, 0xbe02788cfc066f7full, 0u, 0},  {0x3ff4000000000000ull, 0xbfb92857d38caf41ull, 0u, 0},
  {0x3ff599999999999aull, 0xbfbd806d6d4a5a98ull, 0u, 0},  {0x3ff599999999999bull, 0xbfbd806d6d4a5a9aull, 0u, 0},
  {0x3ff762d86356be3full, 0xbfbf19b9bcc38a42ull, 0u, 0},  {0x3ff8000000000000ull, 0xbfbeeb95b094c191ull, 0u, 0},
  {0x4000000000000000ull, 0x0000000000000000ull, 0u, 1},  {0x3fffffffffffffffull, 0xbc9b0ee6072093cdull, 0u, 0},
  {0x4000000000000001ull, 0x3cab0ee6072093d1ull, 0u, 0},  {0x4000000000200000ull, 0x3dfb0ee607732101ull, 0u, 0},
  {0x4004000000000000ull, 0x3fd2383e809a67e8ull, 0u, 0},  {0x4005333333333333ull, 0x3fd9509a210c666bull, 0u, 0},
  {0x4005333333333334ull, 0x3fd9509a210c6672ull, 0u, 0},  {0x4008000000000000ull, 0x3fe62e42fefa39efull, 0u, 0},
  {0x4010000000000000ull, 0x3ffcab0bfa2a2002ull, 0u, 0},  {0x4016000000000000ull, 0x400fa99a5e94985aull, 0u, 0},
  {0x4024000000000000ull, 0x40299a8921a7f7cfull, 0u, 0},  {0x402fffffffffffffull, 0x403be636a63fd345ull, 0u, 0},
  {0x4030000000000000ull, 0x403be636a63fd346ull, 0u, 0},  {0x4031000000000000ull, 0x403eabff061f1a84ull, 0u, 0},
  {0x4059000000000000ull, 0x40767225b4879462ull, 0u, 0},  {0x408f440000000000ull, 0x40b714ac96c9d5d3ull, 0u, 0},
  {0x4202a05f20000000ull, 0x4249a43710f467c1ull, 0u, 0},  {0x4330000000000000ull, 0x438185966f2b4f12ull, 0u, 0},
  {0x43b0000000000000ull, 0x44044b5ecf0a9650ull, 0u, 0},  {0x43c0000000000000ull, 0x4414a417db067f38ull, 0u, 0},
  {0x54b249ad2594c37dull, 0x553060a2246099aeull, 0u, 0},  {0x7e37e43c8800759cull, 0x7ed017f38e7a1ab5ull, 0u, 0},
  {0x7f56c8e5ca239029ull, 0x7fef3fc83052cbf4ull, 0u, 0},  {0x7f570ee4737a0181ull, 0x7fef9feab9be8971ull, 0u, 0},
  {0x7f57b236a943b4a5ull, 0x7ff0000000000000ull, 34u, 1}, {0x7fefffffffffffffull, 0x7ff0000000000000ull, 34u, 1},
  {0x8000000000000001ull, 0x40874385446d71c3ull, 0u, 0},  {0x81a56e1fc2f8f359ull, 0x4085963447f87fb5ull, 0u, 0},
  {0xbc30000000000000ull, 0x4044cb5ecf0a9650ull, 0u, 0},  {0xbddb7cdfd9d7bdbbull, 0x4037069e2aa2e9d2ull, 0u, 0},
  {0xbfd0000000000000ull, 0x3ff96ee685defb2dull, 0u, 0},  {0xbfe0000000000000ull, 0x3ff43f89a3f0edd6ull, 0u, 0},
  {0xbfe8000000000000ull, 0x3ff93616060ea5e0ull, 0u, 0},  {0xbfefffffffffffffull, 0x40425e4f7b2737faull, 0u, 0},
  {0xbff0000000000001ull, 0x404205966f2b4f12ull, 0u, 0},  {0xbff8000000000000ull, 0x3feb858151820f86ull, 0u, 0},
  {0xc00c000000000000ull, 0xbff4f1b0fe64a5d8ull, 0u, 0},  {0xc012000000000000ull, 0xc00681323a20c77bull, 0u, 0},
  {0xc025000000000000ull, 0xc02e4b670d05976aull, 0u, 0},  {0xc033800000000000ull, 0xc043d7e81d72dccaull, 0u, 0},
  {0xc202a05f20040000ull, 0xc249a43711051a31ull, 0u, 0},  {0xc32fffffffffffffull, 0xc38185966f2b4f12ull, 0u, 0},
  {0xbff0000000000000ull, 0x7ff0000000000000ull, 34u, 1}, {0xc000000000000000ull, 0x7ff0000000000000ull, 34u, 1},
  {0xc008000000000000ull, 0x7ff0000000000000ull, 34u, 1}, {0xc034000000000000ull, 0x7ff0000000000000ull, 34u, 1},
  {0xc330000000000000ull, 0x7ff0000000000000ull, 34u, 1}, {0xfe37e43c8800759cull, 0x7ff0000000000000ull, 34u, 1},
  {0xc003a7fc9600f86cull, 0x3c90323b6d1fe86dull, 0u, 0},  {0xc005fb410a1bd901ull, 0x3ca8fb8530ba7689ull, 0u, 0},
  {0xc003a7fc9600f86bull, 0x3cca4630d4535078ull, 0u, 0},  {0xc003a7fc9600f86dull, 0xbcc639a1f90b5649ull, 0u, 0},
  {0xc005fb410a1bd900ull, 0xbcc8624c5cd613dfull, 0u, 0},  {0xc009260dbc9e59afull, 0x3cde9605e3ae7a62ull, 0u, 0},
  {0xc00fa471547c2fe5ull, 0xbcbddc0336980b58ull, 0u, 0},  {0xc010284e78599581ull, 0xbcf982d05a2f456bull, 0u, 0},
  {0xc014086a57f0b6d9ull, 0x3cf867827fdc0e93ull, 0u, 0},  {0xc0240000093f2777ull, 0x3e15c377c9a79b5aull, 0u, 0},
  {0xc02e0000000001aeull, 0x3f52ed7d82bf7333ull, 0u, 0},  {0xc02fffffffffffe5ull, 0xbf6c8cd60c47431aull, 0u, 0},
  {0xc03000000000000dull, 0x3fa189e5e41567feull, 0u, 0},  {0xc030800000000000ull, 0xc03eefb6ed92d5d8ull, 0u, 0},
  {0xc031000000000001ull, 0xbfcdf3fff389c7c3ull, 0u, 0},  {0xc030ffffffffffffull, 0xbfcdf3fff389c4e6ull, 0u, 0},
  {0x4230382fb324173full, 0x42784bb20e313c55ull, 0u, 0},  {0xa309cc4f49c6c0b1ull, 0x40740730e0b94739ull, 0u, 0},
  {0x42e3e56928a6de14ull, 0x4333c4eac684b111ull, 0u, 0},  {0x7cc6577f12a1b77dull, 0x7d5d66915137211bull, 0u, 0},
  {0x65a2c7ea1d0fc785ull, 0x662e9a0bc60ab302ull, 0u, 0},  {0x52b0cccb2bc6c247ull, 0x532b2af3dce94b93ull, 0u, 0},
  {0xbfdd69cd78dc94c0ull, 0x3ff4638573e4e969ull, 0u, 0},  {0x2cabe325f5665136ull, 0x406ab40f889ef6ceull, 0u, 0},
  {0xaac0d1d524af0333ull, 0x406d5da972b3f5b8ull, 0u, 0},  {0x6291b7d182558480ull, 0x631a83e11f500514ull, 0u, 0},
  {0xc0319a0b52c5f01eull, 0xc041053e79977eaaull, 0u, 0},  {0x1f885649f8a52540ull, 0x4076752f004a4cc9ull, 0u, 0},
  {0x4061bd0508ef6de3ull, 0x40817da9ad566ba5ull, 0u, 0},  {0x406347ac8acb498dull, 0x40836a646c7299c3ull, 0u, 0},
  {0x7e462c3ff1997d8aull, 0x7edde60072f35bf3ull, 0u, 0},  {0x40603b1467a3a1c0ull, 0x407f4847de988181ull, 0u, 0},
  {0x9e31f3f089432069ull, 0x407762f2f4779611ull, 0u, 0},  {0x91ddcccfd72bfc4cull, 0x407feebb2dda3509ull, 0u, 0},
  {0x5504139c171a42d7ull, 0x5582422f6d715c81ull, 0u, 0},  {0x7c5faa1168f85fb7ull, 0x7cf4b1f0663a9b1aull, 0u, 0},
  {0x73a0674d8ad19fbfull, 0x743255858dd21d61ull, 0u, 0},  {0x69e0d3ae74af9356ull, 0x6a6e823b9a31d53cull, 0u, 0},
  {0xc0049559b1275160ull, 0xbfbc702abf3d18cdull, 0u, 0},  {0x700ee167dc961cfbull, 0x70a0106a21a00ca8ull, 0u, 0},
};

static const uint64_t TGAMMA_CASES[][4] = {
  {0x0000000000000000ull, 0x7ff0000000000000ull, 34u, 1}, {0x8000000000000000ull, 0xfff0000000000000ull, 34u, 1},
  {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0u, 1},  {0xfff0000000000000ull, 0xfff8000000000000ull, 33u, 1},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u, 1},  {0x0000000000000001ull, 0x7ff0000000000000ull, 34u, 1},
  {0x8000000000000001ull, 0xfff0000000000000ull, 34u, 1}, {0x000012688b70e62bull, 0x7ff0000000000000ull, 34u, 1},
  {0x0003ff817c1eca27ull, 0x7ff0000000000000ull, 34u, 1}, {0x000406de80b2596bull, 0x7fefc969b8499d21ull, 0u, 0},
  {0x01a56e1fc2f8f359ull, 0x7e37e43c8800759bull, 0u, 0},  {0x81a56e1fc2f8f359ull, 0xfe37e43c8800759bull, 0u, 0},
  {0x3c30000000000000ull, 0x43b0000000000000ull, 0u, 0},  {0x3c2fffffffffffffull, 0x43b0000000000000ull, 0u, 0},
  {0xbc30000000000000ull, 0xc3b0000000000000ull, 0u, 0},  {0x3fb999999999999aull, 0x402306ea7b280d87ull, 0u, 0},
  {0x3fd0000000000000ull, 0x400d013fc47eeeeaull, 0u, 0},  {0x3fe0000000000000ull, 0x3ffc5bf891b4ef6bull, 0u, 0},
  {0x3fdfffffffffffffull, 0x3ffc5bf891b4ef6cull, 0u, 0},  {0x3fe8000000000000ull, 0x3ff39b4e8b50f62cull, 0u, 0},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0u, 1},  {0x3ff0000000000001ull, 0x3fefffffffffffffull, 0u, 0},
  {0x3fefffffffffffffull, 0x3ff0000000000000ull, 0u, 0},  {0x3ff8000000000000ull, 0x3fec5bf891b4ef6bull, 0u, 0},
  {0x4000000000000000ull, 0x3ff0000000000000ull, 0u, 1},  {0x4004000000000000ull, 0x3ff544fa6d47b390ull, 0u, 0},
  {0x4008000000000000ull, 0x4000000000000000ull, 0u, 1},  {0x4010000000000000ull, 0x4018000000000000ull, 0u, 1},
  {0x4014000000000000ull, 0x4038000000000000ull, 0u, 1},  {0x4024000000000000ull, 0x4116260000000000ull, 0u, 1},
  {0x4049400000000000ull, 0x4d24dbec5a259b68ull, 0u, 0},  {0x4059000000000000ull, 0x605166c698cf183bull, 0u, 0},
  {0x4062d00000000000ull, 0x7642f26c34c6c256ull, 0u, 0},  {0x4065400000000000ull, 0x7f2f2054eb4d96ecull, 0u, 0},
  {0x4065600000000000ull, 0x7fa4ab7864418639ull, 0u, 0},  {0x4065700000000000ull, 0x7fe0e1863dcad789ull, 0u, 0},
  {0x406573d70a3d70a4ull, 0x7fef49ac9f1924ccull, 0u, 0},  {0x406573fae561f647ull, 0x7feffffffffffe51ull, 0u, 0},
  {0x406573fae561f648ull, 0x7ff0000000000000ull, 34u, 1}, {0x4065766666666666ull, 0x7ff0000000000000ull, 34u, 1},
  {0x40657fae147ae148ull, 0x7ff0000000000000ull, 34u, 1}, {0x4065800000000000ull, 0x7ff0000000000000ull, 34u, 1},
  {0x4072c00000000000ull, 0x7ff0000000000000ull, 34u, 1}, {0x7fefffffffffffffull, 0x7ff0000000000000ull, 34u, 1},
  {0xbfb999999999999aull, 0xc0255f61032f6357ull, 0u, 0},  {0xbfe0000000000000ull, 0xc00c5bf891b4ef6bull, 0u, 0},
  {0xbfe8000000000000ull, 0xc013562a82ff49f1ull, 0u, 0},  {0xbfefffffffffffffull, 0xc340000000000000ull, 0u, 0},
  {0xbff0000000000001ull, 0x432fffffffffffffull, 0u, 0},  {0xbff0000000000000ull, 0xfff8000000000000ull, 33u, 1},
  {0xc000000000000000ull, 0xfff8000000000000ull, 33u, 1}, {0xbff8000000000000ull, 0x4002e7fb0bcdf4f2ull, 0u, 0},
  {0xc004000000000000ull, 0xbfee3ff812e32183ull, 0u, 0},  {0xc00c000000000000ull, 0x3fd149200acaee94ull, 0u, 0},
  {0xc025000000000000ull, 0xbe91b7b1db2e47f1ull, 0u, 0},  {0xc059200000000000ull, 0x9f07932fb5136292ull, 0u, 0},
  {0xc065500000000000ull, 0x8017d2374dfcda7aull, 0u, 0},  {0xc066500000000000ull, 0x8000000000000000ull, 34u, 1},
  {0xc066900000000000ull, 0x8000000000000000ull, 34u, 1}, {0xc066f00000000000ull, 0x0000000000000000ull, 34u, 1},
  {0xc067100000000000ull, 0x8000000000000000ull, 34u, 1}, {0xc0671ccccccccccdull, 0x8000000000000000ull, 34u, 1},
  {0xc067200000000000ull, 0xfff8000000000000ull, 33u, 1}, {0xc067300000000000ull, 0x0000000000000000ull, 34u, 1},
  {0xc067d00000000000ull, 0x8000000000000000ull, 34u, 1}, {0xc32fffffffffffffull, 0x0000000000000000ull, 34u, 1},
  {0xc330000000000000ull, 0xfff8000000000000ull, 33u, 1}, {0xfe37e43c8800759cull, 0xfff8000000000000ull, 33u, 1},
};

int main(void)
{
  for (size_t index = 0; index < sizeof LGAMMA_CASES / sizeof LGAMMA_CASES[0]; ++index)
  {
    const uint64_t* in = LGAMMA_CASES[index];
    errno = 0;
    const double result = lgamma(FromBits(in[0]));
    const int error = errno;
    Show("lgamma", in, 1, result, error, in[1], (int)in[3]);
  }
  for (size_t index = 0; index < sizeof TGAMMA_CASES / sizeof TGAMMA_CASES[0]; ++index)
  {
    const uint64_t* in = TGAMMA_CASES[index];
    errno = 0;
    const double result = tgamma(FromBits(in[0]));
    const int error = errno;
    Show("tgamma", in, 1, result, error, in[1], (int)in[3]);
  }
  return 0;
}
