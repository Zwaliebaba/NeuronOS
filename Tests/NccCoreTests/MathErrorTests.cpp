// Tests/NccCoreTests/MathErrorTests.cpp
//
// erff, erfcf and fmaf of the app's library (Apps/Libc/MathError.c, MathFma.c) on the inputs that decide whether they
// round correctly: the special values, the edges of each method (a subnormal argument, the centers of the tables, where
// erf reaches 1 and where erfc reaches 2 and 0 and goes subnormal, the largest floats, a product that overflows or
// cancels or falls into the subnormal range) and the 24 floats nearest a midpoint between two floats that
// Build/CheckMath.py found for each (for fmaf among 20 million random inputs, for erff and erfcf among all 2^32), which
// are the ones an accurate result must be accurate enough for. Each expected result and errno is MPFR's, written out as
// bits. The program each test runs is compiled with the library and run on the interpreter, and prints the first case
// that gave another answer, or ok.
//
// And what the other routines of math.h set errno to (Math.c), and the square root's domain error: every call is made
// with errno cleared and its errno compared. Where C says an error occurs the library does as C asks; where it says one
// may, it does what glibc 2.39 does (the table is at the top of Math.c). The forms for long double are the ones for
// double, and are here because the compiler tests cannot hold them to the reference.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// The program text before the cases of a function.
constexpr std::string_view PROGRAM_START = R"C(#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const uint32_t CASES[][5] = {
)C";

/// The program text after the cases, where `CALL` is the call under test. A case is the bits of its three arguments (the
/// ones a function does not take are 0), the bits it must give (any number that is not a number is written 0x7fc00000,
/// and any will do) and the errno it must leave.
constexpr std::string_view PROGRAM_END = R"C(
static float FromBits(uint32_t _bits)
{
  float value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

int main(void)
{
  for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; ++index)
  {
    const uint32_t* test = CASES[index];
    errno = 0;
    const float result = CALL;
    const int error = errno;
    uint32_t bits;
    memcpy(&bits, &result, sizeof bits);
    const int isNumber = (test[3] & 0x7fffffffu) <= 0x7f800000u;
    const int same = isNumber ? bits == test[3] : result != result;
    if (!same || error != (int)test[4])
    {
      printf("case %u: %08x %08x %08x gave %08x errno %d, expected %08x errno %u\n", (unsigned)index, (unsigned)test[0],
             (unsigned)test[1], (unsigned)test[2], (unsigned)bits, error, (unsigned)test[3], (unsigned)test[4]);
      return 1;
    }
  }
  puts("ok");
  return 0;
}
)C";

/// Runs the call over the cases and asserts that every one gave what MPFR does.
void AssertCases(std::string_view _call, std::string_view _cases)
{
  std::string text(PROGRAM_START);
  text += _cases;
  text += "};\n#define CALL ";
  text += _call;
  text += '\n';
  text += PROGRAM_END;
  const ProgramRun run = RunProgram(text);
  Logger::WriteMessage(run.output.c_str());
  Assert::IsTrue(run.end == ProgramEnd::Returned);
  Assert::AreEqual(std::string("ok\n"), run.output);
}

/// The cases of erff.
constexpr std::string_view ERFF_CASES =
  R"C(
{0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0u}, {0x00000001u, 0x00000000u, 0x00000000u, 0x00000001u, 34u},
{0x007fffffu, 0x00000000u, 0x00000000u, 0x00906eb9u, 0u}, {0x00800000u, 0x00000000u, 0x00000000u, 0x00906ebbu, 0u},
{0x2edbe6ffu, 0x00000000u, 0x00000000u, 0x2ef8221au, 0u}, {0x33800000u, 0x00000000u, 0x00000000u, 0x33906ebbu, 0u},
{0x39800000u, 0x00000000u, 0x00000000u, 0x39906ebau, 0u}, {0x3a800000u, 0x00000000u, 0x00000000u, 0x3a906eb7u, 0u},
{0x3c800000u, 0x00000000u, 0x00000000u, 0x3c906bb8u, 0u}, {0x3d800000u, 0x00000000u, 0x00000000u, 0x3d903ea4u, 0u},
{0x3d800001u, 0x00000000u, 0x00000000u, 0x3d903ea5u, 0u}, {0x3dffffffu, 0x00000000u, 0x00000000u, 0x3e0faf0du, 0u},
{0x3e000000u, 0x00000000u, 0x00000000u, 0x3e0faf0du, 0u}, {0x3e400000u, 0x00000000u, 0x00000000u, 0x3e5622f2u, 0u},
{0x3e800000u, 0x00000000u, 0x00000000u, 0x3e8d7aa7u, 0u}, {0x3effffffu, 0x00000000u, 0x00000000u, 0x3f053f7au, 0u},
{0x3f000000u, 0x00000000u, 0x00000000u, 0x3f053f7bu, 0u}, {0x3f000001u, 0x00000000u, 0x00000000u, 0x3f053f7cu, 0u},
{0x3f400000u, 0x00000000u, 0x00000000u, 0x3f360e4cu, 0u}, {0x3f7fffffu, 0x00000000u, 0x00000000u, 0x3f57bb3du, 0u},
{0x3f800000u, 0x00000000u, 0x00000000u, 0x3f57bb3du, 0u}, {0x3f800001u, 0x00000000u, 0x00000000u, 0x3f57bb3eu, 0u},
{0x3fc00000u, 0x00000000u, 0x00000000u, 0x3f7752abu, 0u}, {0x40000000u, 0x00000000u, 0x00000000u, 0x3f7ecd71u, 0u},
{0x40200000u, 0x00000000u, 0x00000000u, 0x3f7fe554u, 0u}, {0x40400000u, 0x00000000u, 0x00000000u, 0x3f7ffe8du, 0u},
{0x40600000u, 0x00000000u, 0x00000000u, 0x3f7ffff4u, 0u}, {0x407ad444u, 0x00000000u, 0x00000000u, 0x3f7fffffu, 0u},
{0x407ad445u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x407ad446u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x407fffffu, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x40800000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x40800001u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x40a00000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x41200000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x7f7fffffu, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x7f800000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x7fc00000u, 0x00000000u, 0x00000000u, 0x7fc00000u, 0u},
{0x80000000u, 0x00000000u, 0x00000000u, 0x80000000u, 0u}, {0x80000001u, 0x00000000u, 0x00000000u, 0x80000001u, 34u},
{0x807fffffu, 0x00000000u, 0x00000000u, 0x80906eb9u, 0u}, {0x80800000u, 0x00000000u, 0x00000000u, 0x80906ebbu, 0u},
{0xbd800000u, 0x00000000u, 0x00000000u, 0xbd903ea4u, 0u}, {0xbe800000u, 0x00000000u, 0x00000000u, 0xbe8d7aa7u, 0u},
{0xbf000000u, 0x00000000u, 0x00000000u, 0xbf053f7bu, 0u}, {0xbf800000u, 0x00000000u, 0x00000000u, 0xbf57bb3du, 0u},
{0xc0000000u, 0x00000000u, 0x00000000u, 0xbf7ecd71u, 0u}, {0xc0400000u, 0x00000000u, 0x00000000u, 0xbf7ffe8du, 0u},
{0xc07fffffu, 0x00000000u, 0x00000000u, 0xbf800000u, 0u}, {0xc0800000u, 0x00000000u, 0x00000000u, 0xbf800000u, 0u},
{0xc1200000u, 0x00000000u, 0x00000000u, 0xbf800000u, 0u}, {0xff800000u, 0x00000000u, 0x00000000u, 0xbf800000u, 0u},
{0x3940ead6u, 0x00000000u, 0x00000000u, 0x3959af14u, 0u}, {0xb940ead6u, 0x00000000u, 0x00000000u, 0xb959af14u, 0u},
{0x39c0057du, 0x00000000u, 0x00000000u, 0x39d8ac49u, 0u}, {0xb9c0057du, 0x00000000u, 0x00000000u, 0xb9d8ac49u, 0u},
{0x358e9d2du, 0x00000000u, 0x00000000u, 0x35a0ec32u, 0u}, {0xb58e9d2du, 0x00000000u, 0x00000000u, 0xb5a0ec32u, 0u},
{0x36aea466u, 0x00000000u, 0x00000000u, 0x36c51007u, 0u}, {0xb6aea466u, 0x00000000u, 0x00000000u, 0xb6c51007u, 0u},
{0x00aa320cu, 0x00000000u, 0x00000000u, 0x00c00b88u, 0u}, {0x012a320cu, 0x00000000u, 0x00000000u, 0x01400b88u, 0u},
{0x01aa320cu, 0x00000000u, 0x00000000u, 0x01c00b88u, 0u}, {0x022a320cu, 0x00000000u, 0x00000000u, 0x02400b88u, 0u},
{0x02aa320cu, 0x00000000u, 0x00000000u, 0x02c00b88u, 0u}, {0x032a320cu, 0x00000000u, 0x00000000u, 0x03400b88u, 0u},
{0x03aa320cu, 0x00000000u, 0x00000000u, 0x03c00b88u, 0u}, {0x042a320cu, 0x00000000u, 0x00000000u, 0x04400b88u, 0u},
{0x04aa320cu, 0x00000000u, 0x00000000u, 0x04c00b88u, 0u}, {0x052a320cu, 0x00000000u, 0x00000000u, 0x05400b88u, 0u},
{0x05aa320cu, 0x00000000u, 0x00000000u, 0x05c00b88u, 0u}, {0x062a320cu, 0x00000000u, 0x00000000u, 0x06400b88u, 0u},
{0x06aa320cu, 0x00000000u, 0x00000000u, 0x06c00b88u, 0u}, {0x072a320cu, 0x00000000u, 0x00000000u, 0x07400b88u, 0u},
{0x07aa320cu, 0x00000000u, 0x00000000u, 0x07c00b88u, 0u}, {0x082a320cu, 0x00000000u, 0x00000000u, 0x08400b88u, 0u},
)C";

/// The cases of erfcf.
constexpr std::string_view ERFCF_CASES =
  R"C(
{0x00000000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x00000001u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x007fffffu, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x00800000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x2edbe6ffu, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x33800000u, 0x00000000u, 0x00000000u, 0x3f7fffffu, 0u},
{0x39800000u, 0x00000000u, 0x00000000u, 0x3f7fedf2u, 0u}, {0x3a800000u, 0x00000000u, 0x00000000u, 0x3f7fb7c9u, 0u},
{0x3c800000u, 0x00000000u, 0x00000000u, 0x3f7b7ca2u, 0u}, {0x3d800000u, 0x00000000u, 0x00000000u, 0x3f6df82bu, 0u},
{0x3d800001u, 0x00000000u, 0x00000000u, 0x3f6df82bu, 0u}, {0x3dffffffu, 0x00000000u, 0x00000000u, 0x3f5c143du, 0u},
{0x3e000000u, 0x00000000u, 0x00000000u, 0x3f5c143du, 0u}, {0x3e400000u, 0x00000000u, 0x00000000u, 0x3f4a7744u, 0u},
{0x3e800000u, 0x00000000u, 0x00000000u, 0x3f3942acu, 0u}, {0x3effffffu, 0x00000000u, 0x00000000u, 0x3ef5810bu, 0u},
{0x3f000000u, 0x00000000u, 0x00000000u, 0x3ef5810au, 0u}, {0x3f000001u, 0x00000000u, 0x00000000u, 0x3ef58108u, 0u},
{0x3f400000u, 0x00000000u, 0x00000000u, 0x3e93e369u, 0u}, {0x3f7fffffu, 0x00000000u, 0x00000000u, 0x3e21130du, 0u},
{0x3f800000u, 0x00000000u, 0x00000000u, 0x3e21130bu, 0u}, {0x3f800001u, 0x00000000u, 0x00000000u, 0x3e211308u, 0u},
{0x3fc00000u, 0x00000000u, 0x00000000u, 0x3d0ad554u, 0u}, {0x40000000u, 0x00000000u, 0x00000000u, 0x3b9947afu, 0u},
{0x40200000u, 0x00000000u, 0x00000000u, 0x39d55c2du, 0u}, {0x40400000u, 0x00000000u, 0x00000000u, 0x37b94efbu, 0u},
{0x40600000u, 0x00000000u, 0x00000000u, 0x35477955u, 0u}, {0x407fffffu, 0x00000000u, 0x00000000u, 0x32846efau, 0u},
{0x40800000u, 0x00000000u, 0x00000000u, 0x32846ee9u, 0u}, {0x40800001u, 0x00000000u, 0x00000000u, 0x32846ec7u, 0u},
{0x40a00000u, 0x00000000u, 0x00000000u, 0x2bd860d4u, 0u}, {0x40c00000u, 0x00000000u, 0x00000000u, 0x23c67c0bu, 0u},
{0x41000000u, 0x00000000u, 0x00000000u, 0x0f63a7e2u, 0u}, {0x41100000u, 0x00000000u, 0x00000000u, 0x030cc6a1u, 0u},
{0x4111999au, 0x00000000u, 0x00000000u, 0x01b64e42u, 0u}, {0x41133333u, 0x00000000u, 0x00000000u, 0x0073b8bdu, 34u},
{0x41180000u, 0x00000000u, 0x00000000u, 0x00006912u, 34u}, {0x41200000u, 0x00000000u, 0x00000000u, 0x00000001u, 34u},
{0x4120ddfau, 0x00000000u, 0x00000000u, 0x00000001u, 34u}, {0x4120ddfbu, 0x00000000u, 0x00000000u, 0x00000001u, 34u},
{0x4120ddfcu, 0x00000000u, 0x00000000u, 0x00000000u, 34u}, {0x4120ddfdu, 0x00000000u, 0x00000000u, 0x00000000u, 34u},
{0x7f7fffffu, 0x00000000u, 0x00000000u, 0x00000000u, 34u}, {0x7f800000u, 0x00000000u, 0x00000000u, 0x00000000u, 0u},
{0x7fc00000u, 0x00000000u, 0x00000000u, 0x7fc00000u, 0u}, {0x80000000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x80000001u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0x807fffffu, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0x80800000u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0xbd800000u, 0x00000000u, 0x00000000u, 0x3f8903eau, 0u},
{0xbe800000u, 0x00000000u, 0x00000000u, 0x3fa35eaau, 0u}, {0xbeffffffu, 0x00000000u, 0x00000000u, 0x3fc29fbdu, 0u},
{0xbf000000u, 0x00000000u, 0x00000000u, 0x3fc29fbdu, 0u}, {0xbf000001u, 0x00000000u, 0x00000000u, 0x3fc29fbeu, 0u},
{0xbf800000u, 0x00000000u, 0x00000000u, 0x3febdd9fu, 0u}, {0xc0000000u, 0x00000000u, 0x00000000u, 0x3fff66b8u, 0u},
{0xc0400000u, 0x00000000u, 0x00000000u, 0x3fffff47u, 0u}, {0xc0600000u, 0x00000000u, 0x00000000u, 0x3ffffffau, 0u},
{0xc0751eb8u, 0x00000000u, 0x00000000u, 0x3fffffffu, 0u}, {0xc07547cbu, 0x00000000u, 0x00000000u, 0x40000000u, 0u},
{0xc079999au, 0x00000000u, 0x00000000u, 0x40000000u, 0u}, {0xc07fffffu, 0x00000000u, 0x00000000u, 0x40000000u, 0u},
{0xc0800000u, 0x00000000u, 0x00000000u, 0x40000000u, 0u}, {0xc0800001u, 0x00000000u, 0x00000000u, 0x40000000u, 0u},
{0xc0a00000u, 0x00000000u, 0x00000000u, 0x40000000u, 0u}, {0xc1200000u, 0x00000000u, 0x00000000u, 0x40000000u, 0u},
{0xff800000u, 0x00000000u, 0x00000000u, 0x40000000u, 0u}, {0xb76c9f62u, 0x00000000u, 0x00000000u, 0x3f800085u, 0u},
{0xbb6c9b37u, 0x00000000u, 0x00000000u, 0x3f80857du, 0u}, {0xb4c683ccu, 0x00000000u, 0x00000000u, 0x3f800004u, 0u},
{0x344683ccu, 0x00000000u, 0x00000000u, 0x3f7ffffcu, 0u}, {0x37ca4803u, 0x00000000u, 0x00000000u, 0x3f7ffe37u, 0u},
{0x36ec9f62u, 0x00000000u, 0x00000000u, 0x3f7fff7au, 0u}, {0x3e05c13fu, 0x00000000u, 0x00000000u, 0x3f5a7b60u, 0u},
{0x400df51au, 0x00000000u, 0x00000000u, 0x3adfd6edu, 0u}, {0xb594e2d9u, 0x00000000u, 0x00000000u, 0x3f80000bu, 0u},
{0x3514e2d9u, 0x00000000u, 0x00000000u, 0x3f7ffff5u, 0u}, {0xbce492e9u, 0x00000000u, 0x00000000u, 0x3f840768u, 0u},
{0x32e2dfc5u, 0x00000000u, 0x00000000u, 0x3f7fffffu, 0u}, {0xb362dfc5u, 0x00000000u, 0x00000000u, 0x3f800001u, 0u},
{0xbde0b0cau, 0x00000000u, 0x00000000u, 0x3f8fc85du, 0u}, {0x3cfa05d7u, 0x00000000u, 0x00000000u, 0x3f772fbdu, 0u},
{0x32e2dfc4u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u}, {0xb362dfc4u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u},
{0xbbbfcf4bu, 0x00000000u, 0x00000000u, 0x3f80d86eu, 0u}, {0xb5f824bfu, 0x00000000u, 0x00000000u, 0x3f800012u, 0u},
{0x357824bfu, 0x00000000u, 0x00000000u, 0x3f7fffeeu, 0u}, {0xbf857a68u, 0x00000000u, 0x00000000u, 0x3fee0b38u, 0u},
{0x38707ff5u, 0x00000000u, 0x00000000u, 0x3f7ffbc3u, 0u}, {0x3a73ad88u, 0x00000000u, 0x00000000u, 0x3f7fbb43u, 0u},
{0xbe83501cu, 0x00000000u, 0x00000000u, 0x3fa43f0du, 0u},
)C";

/// The cases of fmaf.
constexpr std::string_view FMAF_CASES =
  R"C(
{0x00000000u, 0x7f800000u, 0x3f800000u, 0x7fc00000u, 33u}, {0x7f800000u, 0x00000000u, 0x3f800000u, 0x7fc00000u, 33u},
{0x80000000u, 0x7f800000u, 0x3f800000u, 0x7fc00000u, 33u}, {0x7f800000u, 0x3f800000u, 0xff800000u, 0x7fc00000u, 33u},
{0x7f800000u, 0x3f800000u, 0x7f800000u, 0x7f800000u, 0u}, {0x7f800000u, 0x3f800000u, 0x3f800000u, 0x7f800000u, 0u},
{0x40000000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 33u}, {0x7fc00000u, 0x3f800000u, 0x3f800000u, 0x7fc00000u, 0u},
{0x3f800000u, 0x7fc00000u, 0x3f800000u, 0x7fc00000u, 0u}, {0x3f800000u, 0x3f800000u, 0x7fc00000u, 0x7fc00000u, 0u},
{0x00000000u, 0x7f800000u, 0x7fc00000u, 0x7fc00000u, 0u}, {0x7f800000u, 0x00000000u, 0x7fc00000u, 0x7fc00000u, 0u},
{0x3f800000u, 0x40000000u, 0x40400000u, 0x40a00000u, 0u}, {0x40000000u, 0x40400000u, 0xc0c00000u, 0x00000000u, 0u},
{0xbf800000u, 0x3f800000u, 0x3f800000u, 0x00000000u, 0u}, {0x3f800000u, 0x3f800000u, 0xbf800000u, 0x00000000u, 0u},
{0x40400000u, 0x40a00000u, 0xc1700000u, 0x00000000u, 0u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0u},
{0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0u}, {0x80000000u, 0x00000000u, 0x80000000u, 0x80000000u, 0u},
{0x80000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0u}, {0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0u},
{0x00000000u, 0x3f800000u, 0x80000000u, 0x00000000u, 0u}, {0x80000000u, 0x3f800000u, 0x00000000u, 0x00000000u, 0u},
{0xbf800000u, 0x00000000u, 0x00000000u, 0x00000000u, 0u}, {0x7f7fffffu, 0x40000000u, 0x00000000u, 0x7f800000u, 34u},
{0x7f7fffffu, 0x40000000u, 0xff7fffffu, 0x7f7fffffu, 0u}, {0x7f7fffffu, 0x3f800000u, 0x3f800000u, 0x7f7fffffu, 0u},
{0x7f7fffffu, 0x7f7fffffu, 0xff800000u, 0xff800000u, 0u}, {0x7f7fffffu, 0x7f7fffffu, 0x3f800000u, 0x7f800000u, 34u},
{0xff7fffffu, 0x40000000u, 0x00000000u, 0xff800000u, 34u}, {0x7f7fffffu, 0x40000000u, 0xf3000000u, 0x7f800000u, 34u},
{0x7f7fffffu, 0x40000000u, 0xf2ffffffu, 0x7f800000u, 34u}, {0x7f7fffffu, 0x40000000u, 0xf3000001u, 0x7f800000u, 34u},
{0x3f800001u, 0x3f800001u, 0xbf800000u, 0x34800000u, 0u}, {0x3f800001u, 0x3f800001u, 0xbf800001u, 0x34000001u, 0u},
{0x3f800001u, 0x3f7fffffu, 0xbf800000u, 0x337ffffeu, 0u}, {0x3f7fffffu, 0x3f7fffffu, 0xbf800000u, 0xb4000000u, 0u},
{0x1e000000u, 0x1e000000u, 0x00000000u, 0x00008000u, 0u}, {0x1e000000u, 0x1e000000u, 0x80000000u, 0x00008000u, 0u},
{0x9e000000u, 0x1e000000u, 0x00000000u, 0x80008000u, 0u}, {0x00000001u, 0x3f000000u, 0x00000000u, 0x00000000u, 34u},
{0x00000001u, 0x3f000001u, 0x00000000u, 0x00000001u, 34u}, {0x00000001u, 0x3f800000u, 0x00000000u, 0x00000001u, 0u},
{0x00800000u, 0x3f000000u, 0x00000000u, 0x00400000u, 0u}, {0x00800000u, 0x3f000000u, 0x80000001u, 0x003fffffu, 0u},
{0x00800000u, 0x3f7fffffu, 0x00000000u, 0x00800000u, 0u}, {0x007fffffu, 0x3f800000u, 0x00000001u, 0x00800000u, 0u},
{0x00000001u, 0x00000001u, 0x00000001u, 0x00000001u, 34u}, {0x00400000u, 0x3f000000u, 0x00000000u, 0x00200000u, 0u},
{0x00400000u, 0x3f000000u, 0x00000001u, 0x00200001u, 0u}, {0x20000000u, 0x20000000u, 0x00000001u, 0x00800001u, 0u},
{0x2b000000u, 0x2b000000u, 0x80000000u, 0x16800000u, 0u}, {0x7149f2cau, 0x7149f2cau, 0xfe967699u, 0x7f800000u, 34u},
{0x60ad78ecu, 0x60ad78ecu, 0xbf800000u, 0x7f800000u, 34u}, {0x40400000u, 0x3dcccccdu, 0x3f333333u, 0x3f800000u, 0u},
{0x3fc00000u, 0x40200000u, 0xc0700000u, 0x00000000u, 0u}, {0x3f800000u, 0x3f800000u, 0x33800000u, 0x3f800000u, 0u},
{0x4b000000u, 0x3f800001u, 0xcb000000u, 0x3f800000u, 0u}, {0x4b800000u, 0x4b800000u, 0xd7000000u, 0x57000000u, 0u},
{0x4f000000u, 0x3f800001u, 0xcf000000u, 0x43800000u, 0u}, {0x40eec000u, 0x40c7a600u, 0x16940000u, 0x423a3211u, 0u},
{0xbe508000u, 0x3dce9700u, 0x10080000u, 0xbca841fbu, 0u}, {0xbeb86400u, 0x414ba000u, 0xa53c0000u, 0xc092aa8bu, 0u},
{0xc1610400u, 0x3f1d6000u, 0x22b00000u, 0xc10a53d5u, 0u}, {0x41ff7000u, 0x426d5800u, 0x24fc0000u, 0x44ecd27fu, 0u},
{0x3f4194e2u, 0x3ec00000u, 0x96200000u, 0x3e912fa9u, 0u}, {0x427dc000u, 0x412a5e00u, 0x27c80000u, 0x4428deadu, 0u},
{0x3d2e0000u, 0x3e5e5640u, 0x9e2c0000u, 0x3c171e9fu, 0u}, {0x3da00000u, 0x40734e94u, 0x13ec0000u, 0x3e98111du, 0u},
{0xc0e00000u, 0x3eb8913cu, 0x97180000u, 0xc0217f15u, 0u}, {0x4070acc0u, 0x3e9a0000u, 0xa0180000u, 0x3f90c7ebu, 0u},
{0xc1d68000u, 0x40a85f00u, 0x26a00000u, 0xc30d1399u, 0u}, {0x3e4f0000u, 0x407f9780u, 0x16880000u, 0x3f4eab81u, 0u},
{0x3f7d9000u, 0x410b3800u, 0xa5200000u, 0x4109e4a7u, 0u}, {0xc034c000u, 0x3f75de00u, 0x9a100000u, 0xc02d987fu, 0u},
{0xbedc9c00u, 0x41ad6000u, 0xa25c0000u, 0xc1156827u, 0u}, {0x3e4e0000u, 0x3ecb1740u, 0x9cf00000u, 0x3da36cb5u, 0u},
{0xbe71c9d0u, 0x3d980000u, 0x14340000u, 0xbc8f8fd3u, 0u}, {0xbe660000u, 0x3eda3840u, 0x1c0c0000u, 0xbdc40e89u, 0u},
{0x3fd40000u, 0x3dadc560u, 0x9cc00000u, 0x3e0fe773u, 0u}, {0x40f9ca90u, 0x3dd80000u, 0x95300000u, 0x3f52c2e9u, 0u},
{0x3fca76aeu, 0x3dc00000u, 0x13b40000u, 0x3e17d903u, 0u}, {0xc1b94178u, 0x3ef00000u, 0xa1300000u, 0xc12dad61u, 0u},
{0x3dbe8000u, 0x41c4c700u, 0x99e00000u, 0x40126e15u, 0u}, {0x3dc00000u, 0x4066b03eu, 0x1e1c0000u, 0x3ead042fu, 0u},
{0xbd7c2100u, 0x40f18000u, 0x1ea40000u, 0xbeedd921u, 0u}, {0x3d600000u, 0x409e6a24u, 0x9be40000u, 0x3e8a9cdfu, 0u},
{0xbe400000u, 0x404d93ceu, 0x9b900000u, 0xbf1a2edbu, 0u}, {0x4218a000u, 0x3df55c00u, 0xa4180000u, 0x409247f9u, 0u},
{0x40b60000u, 0x3e434940u, 0x9aa80000u, 0x3f8ad613u, 0u}, {0xbdb032c0u, 0x3fde0000u, 0x93c80000u, 0xbe18cc03u, 0u},
{0x3eff0000u, 0x41db9180u, 0x23600000u, 0x415ab5efu, 0u}, {0x40400000u, 0x3de99d62u, 0x92c00000u, 0x3eaf3609u, 0u},
{0x408fed80u, 0x3eed0000u, 0xa37c0000u, 0x40053edfu, 0u}, {0xbd25cdc0u, 0x3eee0000u, 0x92700000u, 0xbc9a2549u, 0u},
{0xbde6e000u, 0x3e48c400u, 0x1b9c0000u, 0xbcb50fc3u, 0u}, {0x3d5df900u, 0x3e468000u, 0x1ffc0000u, 0x3c2c1d93u, 0u},
{0xc1b80000u, 0x40754cf0u, 0xa1840000u, 0xc2b04f4du, 0u}, {0xc2472b2cu, 0x3fe00000u, 0xa6640000u, 0xc2ae45c7u, 0u},
{0xc1f92400u, 0x3efda000u, 0xa4480000u, 0xc176d44bu, 0u},
)C";

/// The program that makes each call of the other routines with errno cleared, and compares what it is afterwards.
constexpr std::string_view ERRNO_START = R"C(#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdio.h>

#define CHECK(call, expected)                                                                      \
  do                                                                                               \
  {                                                                                                \
    errno = 0;                                                                                     \
    (void)(call);                                                                                  \
    if (errno != (expected))                                                                       \
    {                                                                                              \
      printf("line %d: %s set errno %d, expected %d\n", __LINE__, #call, errno, (int)(expected)); \
      return 1;                                                                                    \
    }                                                                                              \
  } while (0)

int main(void)
{
  int quotient = 0;
  (void)quotient;
)C";

/// What is checked besides errno: the values the square root and not-a-number come to, and math_errhandling.
constexpr std::string_view ERRNO_END = R"C(
  if ((math_errhandling & MATH_ERRNO) == 0 || (math_errhandling & MATH_ERREXCEPT) != 0)
  {
    puts("math_errhandling is not MATH_ERRNO alone");
    return 1;
  }
  const double minusOne = -1.0;
  const double minusZero = -0.0;
  const double negativeRoot = sqrt(minusOne);
  const float negativeRootFloat = sqrtf((float)minusOne);
  if (negativeRoot == negativeRoot || negativeRootFloat == negativeRootFloat)
  {
    puts("the square root of -1 is a number");
    return 1;
  }
  if (sqrt(minusZero) != 0.0 || !signbit(sqrt(minusZero)) || sqrtf((float)minusZero) != 0.0f || !signbit(sqrtf((float)minusZero)))
  {
    puts("the square root of -0 is not -0");
    return 1;
  }
  if (sqrt(2.0) != 1.4142135623730951 || sqrtf(2.0f) != 1.41421354f || sqrtl(2.0L) != 1.4142135623730951L)
  {
    puts("a square root is wrong");
    return 1;
  }
  const double quiet = nan("");
  const double quietWithText = nan("1234");
  const float quietFloat = nanf("");
  const float quietFloatWithText = nanf("quiet");
  const long double quietLong = nanl("");
  if (quiet == quiet || quietWithText == quietWithText || quietFloat == quietFloat || quietFloatWithText == quietFloatWithText ||
      quietLong == quietLong || !isnan(quiet) || !isnan(quietFloat) || !isnan(quietLong))
  {
    puts("nan is a number");
    return 1;
  }
  puts("ok");
  return 0;
}
)C";

std::string ErrnoProgram()
{
  std::string text(ERRNO_START);
  text += R"C(
  CHECK(sqrt(-1.0), EDOM);
  CHECK(sqrt(-INFINITY), EDOM);
  CHECK(sqrt(-5e-324), EDOM);
  CHECK(sqrt(-0.0), 0);
  CHECK(sqrt(NAN), 0);
  CHECK(sqrt(0.0), 0);
  CHECK(sqrt(INFINITY), 0);
  CHECK(sqrt(4.0), 0);
  CHECK(sqrt(2.0), 0);
  CHECK(sqrtf(-1.0f), EDOM);
  CHECK(sqrtf(-INFINITY), EDOM);
  CHECK(sqrtf(-1e-45f), EDOM);
  CHECK(sqrtf(-0.0f), 0);
  CHECK(sqrtf(NAN), 0);
  CHECK(sqrtf(0.0f), 0);
  CHECK(sqrtf(INFINITY), 0);
  CHECK(sqrtf(2.0f), 0);
  CHECK(sqrtl(-1.0L), EDOM);
  CHECK(sqrtl(-0.0L), 0);
  CHECK(sqrtl(NAN), 0);
  CHECK(sqrtl(9.0L), 0);
  CHECK(fmod(1.0, 0.0), EDOM);
  CHECK(fmod(0.0, 0.0), EDOM);
  CHECK(fmod(INFINITY, 1.0), EDOM);
  CHECK(fmod(-INFINITY, 1.0), EDOM);
  CHECK(fmod(NAN, 1.0), 0);
  CHECK(fmod(1.0, NAN), 0);
  CHECK(fmod(NAN, 0.0), 0);
  CHECK(fmod(INFINITY, NAN), 0);
  CHECK(fmod(1.0, INFINITY), 0);
  CHECK(fmod(5.0, 3.0), 0);
  CHECK(fmod(-5.0, 3.0), 0);
  CHECK(fmod(0.0, 3.0), 0);
  CHECK(fmodf(1.0f, 0.0f), EDOM);
  CHECK(fmodf(INFINITY, 1.0f), EDOM);
  CHECK(fmodf(NAN, 1.0f), 0);
  CHECK(fmodf(5.5f, 2.0f), 0);
  CHECK(fmodl(1.0L, 0.0L), EDOM);
  CHECK(fmodl(INFINITY, 2.0L), EDOM);
  CHECK(fmodl(NAN, 2.0L), 0);
  CHECK(fmodl(7.0L, 4.0L), 0);
  CHECK(remainder(1.0, 0.0), EDOM);
  CHECK(remainder(0.0, 0.0), EDOM);
  CHECK(remainder(INFINITY, 1.0), EDOM);
  CHECK(remainder(-INFINITY, 1.0), EDOM);
  CHECK(remainder(NAN, 1.0), 0);
  CHECK(remainder(1.0, NAN), 0);
  CHECK(remainder(1.0, INFINITY), 0);
  CHECK(remainder(5.0, 3.0), 0);
  CHECK(remainder(0.0, 3.0), 0);
  CHECK(remainderf(1.0f, 0.0f), EDOM);
  CHECK(remainderf(INFINITY, 1.0f), EDOM);
  CHECK(remainderf(NAN, 1.0f), 0);
  CHECK(remainderf(5.5f, 2.0f), 0);
  CHECK(remainderl(1.0L, 0.0L), EDOM);
  CHECK(remainderl(INFINITY, 2.0L), EDOM);
  CHECK(remainderl(NAN, 2.0L), 0);
  CHECK(remainderl(7.0L, 4.0L), 0);
  CHECK(remquo(1.0, 0.0, &quotient), 0);
  CHECK(remquo(INFINITY, 1.0, &quotient), 0);
  CHECK(remquo(NAN, 1.0, &quotient), 0);
  CHECK(remquo(5.0, 3.0, &quotient), 0);
  CHECK(remquof(1.0f, 0.0f, &quotient), 0);
  CHECK(remquof(INFINITY, 1.0f, &quotient), 0);
  CHECK(remquol(1.0L, 0.0L, &quotient), 0);
  CHECK(remquol(INFINITY, 1.0L, &quotient), 0);
  CHECK(ldexp(DBL_MAX, 1), ERANGE);
  CHECK(ldexp(-DBL_MAX, 1), ERANGE);
  CHECK(ldexp(1.0, 2000), ERANGE);
  CHECK(ldexp(1.0, -2000), ERANGE);
  CHECK(ldexp(1.0, -1075), ERANGE);
  CHECK(ldexp(0.5, -1074), ERANGE);
  CHECK(ldexp(-0.5, -1074), ERANGE);
  CHECK(ldexp(5e-324, -1), ERANGE);
  CHECK(ldexp(1.0, -1074), 0);
  CHECK(ldexp(0.75, -1074), 0);
  CHECK(ldexp(3.0, -1075), 0);
  CHECK(ldexp(DBL_MIN, -1), 0);
  CHECK(ldexp(1.0000000000000002, -1074), 0);
  CHECK(ldexp(DBL_MAX, 0), 0);
  CHECK(ldexp(0.0, 5000), 0);
  CHECK(ldexp(-0.0, -5000), 0);
  CHECK(ldexp(INFINITY, 5), 0);
  CHECK(ldexp(-INFINITY, -5), 0);
  CHECK(ldexp(NAN, 5), 0);
  CHECK(ldexp(1.5, 10), 0);
  CHECK(scalbn(DBL_MAX, 1), ERANGE);
  CHECK(scalbn(1.0, -2000), ERANGE);
  CHECK(scalbn(0.5, -1074), ERANGE);
  CHECK(scalbn(0.75, -1074), 0);
  CHECK(scalbn(0.0, 3), 0);
  CHECK(scalbn(INFINITY, 3), 0);
  CHECK(scalbln(DBL_MAX, 1), ERANGE);
  CHECK(scalbln(1.0, -2000), ERANGE);
  CHECK(scalbln(1.0, 5000000000L), ERANGE);
  CHECK(scalbln(1.0, -5000000000L), ERANGE);
  CHECK(scalbln(0.5, -1074), ERANGE);
  CHECK(scalbln(0.75, -1074), 0);
  CHECK(scalbln(NAN, 3), 0);
  CHECK(ldexpf(FLT_MAX, 1), ERANGE);
  CHECK(ldexpf(-FLT_MAX, 1), ERANGE);
  CHECK(ldexpf(1.0f, 200), ERANGE);
  CHECK(ldexpf(1.0f, -200), ERANGE);
  CHECK(ldexpf(1.0f, -149), 0);
  CHECK(ldexpf(0.5f, -149), ERANGE);
  CHECK(ldexpf(0.75f, -149), 0);
  CHECK(ldexpf(1e-45f, -1), ERANGE);
  CHECK(ldexpf(FLT_MIN, -1), 0);
  CHECK(ldexpf(1.5f, 4), 0);
  CHECK(ldexpf(0.0f, 500), 0);
  CHECK(ldexpf(INFINITY, 5), 0);
  CHECK(ldexpf(NAN, 5), 0);
  CHECK(scalbnf(FLT_MAX, 1), ERANGE);
  CHECK(scalbnf(1.0f, -200), ERANGE);
  CHECK(scalbnf(0.5f, -149), ERANGE);
  CHECK(scalbnf(0.75f, -149), 0);
  CHECK(scalbnf(1.0f, 3), 0);
  CHECK(scalblnf(FLT_MAX, 1), ERANGE);
  CHECK(scalblnf(1.0f, -200), ERANGE);
  CHECK(scalblnf(0.5f, -149), ERANGE);
  CHECK(scalblnf(0.75f, -149), 0);
  CHECK(scalblnf(1.0f, 3), 0);
  CHECK(ldexpl(DBL_MAX, 1), ERANGE);
  CHECK(ldexpl(1.0L, -2000), ERANGE);
  CHECK(ldexpl(0.75L, -1074), 0);
  CHECK(ldexpl(1.5L, 3), 0);
  CHECK(scalbnl(DBL_MAX, 1), ERANGE);
  CHECK(scalbnl(1.0L, -2000), ERANGE);
  CHECK(scalbnl(0.75L, -1074), 0);
  CHECK(scalblnl(DBL_MAX, 1), ERANGE);
  CHECK(scalblnl(1.0L, -2000), ERANGE);
  CHECK(scalblnl(0.5L, -1074), ERANGE);
  CHECK(scalblnl(1.0L, 3), 0);
  CHECK(ilogb(0.0), EDOM);
  CHECK(ilogb(-0.0), EDOM);
  CHECK(ilogb(INFINITY), EDOM);
  CHECK(ilogb(-INFINITY), EDOM);
  CHECK(ilogb(NAN), EDOM);
  CHECK(ilogb(1.0), 0);
  CHECK(ilogb(5e-324), 0);
  CHECK(ilogb(1e300), 0);
  CHECK(ilogbf(0.0f), EDOM);
  CHECK(ilogbf(INFINITY), EDOM);
  CHECK(ilogbf(NAN), EDOM);
  CHECK(ilogbf(8.0f), 0);
  CHECK(ilogbf(1e-45f), 0);
  CHECK(ilogbl(0.0L), EDOM);
  CHECK(ilogbl(INFINITY), EDOM);
  CHECK(ilogbl(NAN), EDOM);
  CHECK(ilogbl(0.1L), 0);
  CHECK(logb(0.0), 0);
  CHECK(logb(-0.0), 0);
  CHECK(logb(INFINITY), 0);
  CHECK(logb(-INFINITY), 0);
  CHECK(logb(NAN), 0);
  CHECK(logb(1.0), 0);
  CHECK(logb(5e-324), 0);
  CHECK(logbf(0.0f), 0);
  CHECK(logbf(INFINITY), 0);
  CHECK(logbf(NAN), 0);
  CHECK(logbf(12.0f), 0);
  CHECK(logbl(0.0L), 0);
  CHECK(logbl(INFINITY), 0);
  CHECK(logbl(NAN), 0);
  CHECK(logbl(0.3L), 0);
  CHECK(nextafter(DBL_MAX, INFINITY), ERANGE);
  CHECK(nextafter(-DBL_MAX, -INFINITY), ERANGE);
  CHECK(nextafter(INFINITY, 0.0), 0);
  CHECK(nextafter(-INFINITY, 0.0), 0);
  CHECK(nextafter(INFINITY, INFINITY), 0);
  CHECK(nextafter(5e-324, 0.0), ERANGE);
  CHECK(nextafter(-5e-324, 0.0), ERANGE);
  CHECK(nextafter(5e-324, 1.0), ERANGE);
  CHECK(nextafter(1e-310, 0.0), ERANGE);
  CHECK(nextafter(1e-310, 1.0), ERANGE);
  CHECK(nextafter(DBL_MIN, 0.0), ERANGE);
  CHECK(nextafter(-DBL_MIN, 0.0), ERANGE);
  CHECK(nextafter(DBL_MIN, 1.0), 0);
  CHECK(nextafter(-DBL_MIN, -1.0), 0);
  CHECK(nextafter(0.0, 1.0), 0);
  CHECK(nextafter(-0.0, -1.0), 0);
  CHECK(nextafter(0.0, 0.0), 0);
  CHECK(nextafter(0.0, NAN), 0);
  CHECK(nextafter(NAN, 1.0), 0);
  CHECK(nextafter(1.0, 2.0), 0);
  CHECK(nextafter(1.0, 1.0), 0);
  CHECK(nextafter(1.0, 0.0), 0);
  CHECK(nextafter(DBL_MAX, 0.0), 0);
  CHECK(nextafterf(FLT_MAX, INFINITY), ERANGE);
  CHECK(nextafterf(-FLT_MAX, -INFINITY), ERANGE);
  CHECK(nextafterf(INFINITY, 0.0f), 0);
  CHECK(nextafterf(1e-45f, 0.0f), ERANGE);
  CHECK(nextafterf(1e-45f, 1.0f), ERANGE);
  CHECK(nextafterf(1e-40f, 0.0f), ERANGE);
  CHECK(nextafterf(FLT_MIN, 0.0f), ERANGE);
  CHECK(nextafterf(-FLT_MIN, 0.0f), ERANGE);
  CHECK(nextafterf(FLT_MIN, 1.0f), 0);
  CHECK(nextafterf(0.0f, 1.0f), 0);
  CHECK(nextafterf(0.0f, -1.0f), 0);
  CHECK(nextafterf(0.0f, NAN), 0);
  CHECK(nextafterf(1.0f, 2.0f), 0);
  CHECK(nextafterf(1.0f, 1.0f), 0);
  CHECK(nexttoward(DBL_MAX, (long double)INFINITY), ERANGE);
  CHECK(nexttoward(5e-324, 0.0L), ERANGE);
  CHECK(nexttoward(DBL_MIN, 0.0L), ERANGE);
  CHECK(nexttoward(0.0, 1.0L), 0);
  CHECK(nexttoward(1.0, 2.0L), 0);
  CHECK(nexttoward(1.0, 1.0L), 0);
  CHECK(nexttowardf(FLT_MAX, (long double)INFINITY), ERANGE);
  CHECK(nexttowardf(FLT_MAX, 1e39L), ERANGE);
  CHECK(nexttowardf(1e-45f, 0.0L), ERANGE);
  CHECK(nexttowardf(FLT_MIN, 0.0L), ERANGE);
  CHECK(nexttowardf(0.0f, 1.0L), 0);
  CHECK(nexttowardf(1.0f, 2.0L), 0);
  CHECK(nexttowardf(1.0f, 1.0L), 0);
  CHECK(nextafterl(DBL_MAX, (long double)INFINITY), ERANGE);
  CHECK(nextafterl(5e-324, 0.0L), ERANGE);
  CHECK(nextafterl(0.0L, 1.0L), 0);
  CHECK(nextafterl(1.0L, 2.0L), 0);
  CHECK(nexttowardl(DBL_MAX, (long double)INFINITY), ERANGE);
  CHECK(nexttowardl(DBL_MIN, 0.0L), ERANGE);
  CHECK(nexttowardl(1.0L, 0.0L), 0);
  CHECK(fdim(DBL_MAX, -DBL_MAX), ERANGE);
  CHECK(fdim(DBL_MAX, -1e292), ERANGE);
  CHECK(fdim(INFINITY, 1.0), 0);
  CHECK(fdim(INFINITY, -INFINITY), 0);
  CHECK(fdim(INFINITY, INFINITY), 0);
  CHECK(fdim(1.0, INFINITY), 0);
  CHECK(fdim(1.0, 2.0), 0);
  CHECK(fdim(5.0, 3.0), 0);
  CHECK(fdim(NAN, 1.0), 0);
  CHECK(fdim(1.0, NAN), 0);
  CHECK(fdimf(FLT_MAX, -FLT_MAX), ERANGE);
  CHECK(fdimf(INFINITY, -INFINITY), 0);
  CHECK(fdimf(1.0f, 2.0f), 0);
  CHECK(fdimf(5.0f, 3.0f), 0);
  CHECK(fdimf(NAN, 1.0f), 0);
  CHECK(fdiml(DBL_MAX, -DBL_MAX), ERANGE);
  CHECK(fdiml(INFINITY, -INFINITY), 0);
  CHECK(fdiml(5.0L, 3.0L), 0);
  CHECK(lrint(2.5), 0);
  CHECK(lround(2.5), 0);
  CHECK(llrint(-3.5), 0);
  CHECK(llround(-3.5), 0);
  CHECK(lrintf(0.5f), 0);
  CHECK(lroundf(0.5f), 0);
  CHECK(llrintf(1.5f), 0);
  CHECK(llroundf(1.5f), 0);
  CHECK(lrintl(7.5L), 0);
  CHECK(llroundl(7.5L), 0);
  CHECK(nan(""), 0);
  CHECK(nan("1"), 0);
  CHECK(nan("quiet"), 0);
  CHECK(nanf(""), 0);
  CHECK(nanf("7"), 0);
  CHECK(nanl(""), 0);
  CHECK(nanl("12"), 0);
)C";
  text += ERRNO_END;
  return text;
}

} // namespace

TEST_CLASS(MathErrorTests)
{
public:
  TEST_METHOD(ErfRoundsCorrectlyOnTheHardCases)
  {
    AssertCases("erff(FromBits(test[0]))", ERFF_CASES);
  }

  TEST_METHOD(ErfcRoundsCorrectlyOnTheHardCases)
  {
    AssertCases("erfcf(FromBits(test[0]))", ERFCF_CASES);
  }

  TEST_METHOD(FmaRoundsCorrectlyOnTheHardCases)
  {
    AssertCases("fmaf(FromBits(test[0]), FromBits(test[1]), FromBits(test[2]))", FMAF_CASES);
  }

  TEST_METHOD(TheRoutinesOfMathSetErrnoWhereCAndGlibcDo)
  {
    const ProgramRun run = RunProgram(ErrnoProgram());
    Logger::WriteMessage(run.output.c_str());
    Assert::IsTrue(run.end == ProgramEnd::Returned);
    Assert::AreEqual(std::string("ok\n"), run.output);
  }
};

} // namespace Neuron::NccCoreTests
