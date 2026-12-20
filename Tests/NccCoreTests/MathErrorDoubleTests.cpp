// Tests/NccCoreTests/MathErrorDoubleTests.cpp
//
// erf, erfc and fma for double of the app's library (Apps/Libc/MathErrorDouble.c, MathFmaDouble.c) as known answers, compiled with
// the library and run on the interpreter. Each function has a table of inputs, the double that MPFR rounds the exact value
// to, and the errno the C standard asks for: the special values, the edges of the methods (a subnormal argument, the
// centers of the tables, where erf reaches 1, where erfc reaches 2, 0 and the subnormal numbers, the greatest double), and
// the inputs of greatest error that Build/CheckMath.py found for each. erf and erfc are held to one unit in the last
// place, and fma to correct rounding, which is the exact double: its tables have products that overflow, cancel or fall
// into the subnormal range, ties and arguments of any exponent. An answer must have the sign, the errno and the size MPFR
// gives; a program prints the first that does not.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include "Tools/NccCore/Program.h"

#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// The program that runs a table through the function `Call` makes. A case of a function of one argument is the bits of
/// the argument, the bits of the double MPFR rounds the exact value to, and the errno the C standard asks for; of three
/// arguments, their bits first. An answer is right when it is within TOLERANCE units in the last place of that double
/// (infinities and zeros exactly, any number that is not a number for one), with its sign and its errno.
constexpr std::string_view PROGRAM_HEAD = R"C(#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static const uint64_t g_cases[][@WIDTH@] = {
)C";

constexpr std::string_view PROGRAM_TAIL = R"C(static double DoubleOf(uint64_t _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}
static int IsRight(uint64_t _got, uint64_t _want)
{
  const uint64_t magnitude = 0x7fffffffffffffffull;
  if ((_want & magnitude) > 0x7ff0000000000000ull)
  {
    return (_got & magnitude) > 0x7ff0000000000000ull;
  }
  if ((_got ^ _want) >> 63 != 0 || (_got & magnitude) > 0x7ff0000000000000ull)
  {
    return 0;
  }
  const uint64_t got = _got & magnitude;
  const uint64_t want = _want & magnitude;
  if (want == 0x7ff0000000000000ull || got == 0x7ff0000000000000ull)
  {
    return got == want;
  }
  return (got > want ? got - want : want - got) <= TOLERANCE;
}
int main(void)
{
  const unsigned int count = sizeof g_cases / sizeof g_cases[0];
  for (unsigned int index = 0; index < count; ++index)
  {
    const uint64_t* test = g_cases[index];
    errno = 0;
    const double result = Call(test);
    const int error = errno;
    uint64_t bits;
    memcpy(&bits, &result, sizeof bits);
    if (!IsRight(bits, test[@WANT@]) || error != (int)test[@WANT@ + 1])
    {
      printf("case %u: %016llx gave %016llx errno %d, want %016llx errno %u\n", index, (unsigned long long)test[0],
             (unsigned long long)bits, error, (unsigned long long)test[@WANT@], (unsigned)test[@WANT@ + 1]);
      return 1;
    }
  }
  puts("ok");
  return 0;
}
)C";

/// Why a run did not end as a program that returned, for the test's log; empty when it did.
std::string WhyNotFinished(const ProgramRun& _run)
{
  switch (_run.end)
  {
  case ProgramEnd::NotCompiled:
    return std::string(NccCore::Describe(_run.error.fault)) + " at line " + std::to_string(_run.error.place.line);
  case ProgramEnd::NotVerified:
    return "not verified";
  case ProgramEnd::Faulted:
    return "fault " + std::to_string(static_cast<std::uint32_t>(_run.fault.kind));
  case ProgramEnd::NotStarted:
    return "not started";
  case ProgramEnd::Hung:
    return "ran past the steps a test allows";
  case ProgramEnd::Returned:
  case ProgramEnd::Ended:
    return {};
  }
  return "an end this test does not know";
}

/// Runs a table through `_call`, an expression of the array `_test` of the case's numbers, and requires every answer to be
/// within `_tolerance` units in the last place. `_width` is the numbers in a case: 3 for one argument, 5 for three.
void CheckTable(std::string_view _call, std::string_view _cases, int _width, int _tolerance)
{
  std::string head(PROGRAM_HEAD);
  head.replace(head.find("@WIDTH@"), 7, std::to_string(_width));
  std::string tail(PROGRAM_TAIL);
  for (std::size_t at = tail.find("@WANT@"); at != std::string::npos; at = tail.find("@WANT@"))
  {
    tail.replace(at, 6, std::to_string(_width - 2));
  }
  std::string text = "#define TOLERANCE " + std::to_string(_tolerance) + "ull\n";
  text += head;
  text += _cases;
  text += "};\n";
  text += "static double DoubleOf(uint64_t _bits);\n";
  text += "static double Call(const uint64_t* _test)\n{\n  (void)_test;\n  return ";
  text += _call;
  text += ";\n}\n";
  text += tail;
  const ProgramRun run = RunProgram(text);
  Logger::WriteMessage((WhyNotFinished(run) + run.output).c_str());
  Assert::IsTrue(run.end == ProgramEnd::Returned);
  Assert::AreEqual(std::string("ok\n"), run.output);
  Assert::AreEqual(std::int64_t{0}, run.status);
}

constexpr std::string_view ERF_CASES = R"C(  {0x0000000000000000ull, 0x0000000000000000ull, 0u},
  {0x8000000000000000ull, 0x8000000000000000ull, 0u},
  {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0u},
  {0xfff0000000000000ull, 0xbff0000000000000ull, 0u},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x0000000000000001ull, 0x0000000000000001ull, 34u},
  {0x8000000000000001ull, 0x8000000000000001ull, 34u},
  {0x000fffffffffffffull, 0x00120dd750429b6cull, 0u},
  {0x0010000000000000ull, 0x00120dd750429b6dull, 0u},
  {0x000a782b94396e73ull, 0x000bd03f8d7711fbull, 34u},
  {0x01a56e1fc2f8f359ull, 0x01a82e6d98711d3aull, 0u},
  {0x3c30000000000000ull, 0x3c320dd750429b6dull, 0u},
  {0x3e10000000000000ull, 0x3e120dd750429b6dull, 0u},
  {0x3e30000000000000ull, 0x3e320dd750429b6dull, 0u},
  {0x3e40000000000000ull, 0x3e420dd750429b6dull, 0u},
  {0x3f847ae147ae147bull, 0x3f871bc266657b66ull, 0u},
  {0x3fb0000000000000ull, 0x3fb207d480e90658ull, 0u},
  {0x3fb0000000000001ull, 0x3fb207d480e90659ull, 0u},
  {0x3fafffffffffffffull, 0x3fb207d480e90658ull, 0u},
  {0x3fc8000000000000ull, 0x3fcac45e37fe2526ull, 0u},
  {0x3fd0000000000000ull, 0x3fd1af54e232d609ull, 0u},
  {0x3fd4000000000000ull, 0x3fd5da9f415ff23full, 0u},
  {0x3fdc000000000000ull, 0x3fddb081ce6e2a48ull, 0u},
  {0x3fdfffffffffffffull, 0x3fe0a7ef5c18edd2ull, 0u},
  {0x3fe0000000000000ull, 0x3fe0a7ef5c18edd2ull, 0u},
  {0x3fe0000000000001ull, 0x3fe0a7ef5c18edd3ull, 0u},
  {0x3fe8000000000000ull, 0x3fe6c1c9759d0e5full, 0u},
  {0x3feb000000000000ull, 0x3fe88d1cd474a2e0ull, 0u},
  {0x3ff0000000000000ull, 0x3feaf767a741088bull, 0u},
  {0x3ff0000000000001ull, 0x3feaf767a741088cull, 0u},
  {0x3fefffffffffffffull, 0x3feaf767a741088aull, 0u},
  {0x3ff4000000000000ull, 0x3fed8865d98abe01ull, 0u},
  {0x3ff8000000000000ull, 0x3feeea5557137ae0ull, 0u},
  {0x4000000000000000ull, 0x3fefd9ae142795e3ull, 0u},
  {0x4004000000000000ull, 0x3feffcaa8f4c9beaull, 0u},
  {0x4008000000000000ull, 0x3fefffd1ac4135f9ull, 0u},
  {0x4010000000000000ull, 0x3feffffff7b91176ull, 0u},
  {0x4014000000000000ull, 0x3fefffffffffc9e8ull, 0u},
  {0x401799999999999aull, 0x3fefffffffffffffull, 0u},
  {0x4017afb48dc7c680ull, 0x3fefffffffffffffull, 0u},
  {0x4017afb48dc7c681ull, 0x3fefffffffffffffull, 0u},
  {0x4017afb48dc7c682ull, 0x3fefffffffffffffull, 0u},
  {0x4017ffffffffffffull, 0x3ff0000000000000ull, 0u},
  {0x4018000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x4018000000000001ull, 0x3ff0000000000000ull, 0u},
  {0x401c000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x4059000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0u},
  {0xbfb0000000000000ull, 0xbfb207d480e90658ull, 0u},
  {0xbfd3333333333333ull, 0xbfd50838881dea0full, 0u},
  {0xbfe0000000000000ull, 0xbfe0a7ef5c18edd2ull, 0u},
  {0xbfeccccccccccccdull, 0xbfe98045a6c8a2e6ull, 0u},
  {0xbff0000000000000ull, 0xbfeaf767a741088bull, 0u},
  {0xc000000000000000ull, 0xbfefd9ae142795e3ull, 0u},
  {0xc00c000000000000ull, 0xbfeffffe710d565eull, 0u},
  {0xc017afb48dc7c681ull, 0xbfefffffffffffffull, 0u},
  {0xc018000000000000ull, 0xbff0000000000000ull, 0u},
  {0xc024000000000000ull, 0xbff0000000000000ull, 0u},
  {0xffefffffffffffffull, 0xbff0000000000000ull, 0u},
  {0x800a782b94396e73ull, 0x800bd03f8d7711fbull, 34u},
  {0x000d93b33801b9b4ull, 0x000f51e85572b827ull, 34u},
  {0x800a67259bda761dull, 0x800bbd0a1c1ccf3dull, 34u},
  {0x800ce9001cea5c80ull, 0x800e914b2c536a23ull, 34u},
  {0x000a9b84a4a741e2ull, 0x000bf82253fe1651ull, 34u},
  {0x800d071e7795a38bull, 0x800eb347604cbcbdull, 34u},
  {0xbfe2ae1d5546e40cull, 0xbfe2e8fffa2549bfull, 0u},
  {0xbfe13e28ea12ab80ull, 0xbfe1ba08332dc3c7ull, 0u},
  {0x0001f5b93fa09be4ull, 0x000236226dd66fc1ull, 34u},
  {0x3fe06e0fcef48cf0ull, 0x3fe10800b49dac5bull, 0u},
  {0xbfe2d99fd31a2f3eull, 0xbfe30bcf33f4d969ull, 0u},
  {0x3fe275086f3ee960ull, 0x3fe2bb010e3e8875ull, 0u},
  {0x3fe187b7fd0ee656ull, 0x3fe1f7d12a04b929ull, 0u},
  {0x3fe09e3b05e2edceull, 0x3fe131a248e2746bull, 0u},
  {0x3fe11a5b4c4ec190ull, 0x3fe19bbdec15cb0bull, 0u},
  {0xbfe19c3b498ee398ull, 0xbfe208f05ec9dfa5ull, 0u},
  {0x3fe3387e52b0b3e6ull, 0x3fe356f4681bbd53ull, 0u},
  {0xbfe1cc4bb55b975eull, 0xbfe230df75b545f3ull, 0u},
  {0xbfe160fe1ee08222ull, 0xbfe1d75d59c3fbabull, 0u},
  {0x0008155548d36fe6ull, 0x00091efe0e6f5d39ull, 34u},
  {0xbfe10594106ae5d0ull, 0xbfe18a191822a777ull, 0u},
  {0x3fe289af2aa0bbb0ull, 0x3fe2cbb00a42cdcbull, 0u},
  {0xbfe2dc38be7172ecull, 0xbfe30de168567173ull, 0u},
  {0x3fe192d1b8c40820ull, 0x3fe20116a0697329ull, 0u},
)C";

constexpr std::string_view ERFC_CASES = R"C(  {0x0000000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x8000000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0u},
  {0xfff0000000000000ull, 0x4000000000000000ull, 0u},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x0000000000000001ull, 0x3ff0000000000000ull, 0u},
  {0x0010000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x3c30000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x3c80000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x3c90000000000000ull, 0x3fefffffffffffffull, 0u},
  {0x3c90000000000001ull, 0x3fefffffffffffffull, 0u},
  {0x3ddb7cdfd9d7bdbbull, 0x3feffffffff07ddeull, 0u},
  {0x3fb0000000000000ull, 0x3fedbf056fe2df35ull, 0u},
  {0x3fd0000000000000ull, 0x3fe728558ee694fcull, 0u},
  {0x3fdfffffffffffffull, 0x3fdeb02147ce245dull, 0u},
  {0x3fe0000000000000ull, 0x3fdeb02147ce245cull, 0u},
  {0x3fe0000000000001ull, 0x3fdeb02147ce245aull, 0u},
  {0x3fe8000000000000ull, 0x3fd27c6d14c5e341ull, 0u},
  {0x3ff0000000000000ull, 0x3fc4226162fbddd5ull, 0u},
  {0x3ff8000000000000ull, 0x3fa15aaa8ec85205ull, 0u},
  {0x4000000000000000ull, 0x3f7328f5ec350e67ull, 0u},
  {0x4008000000000000ull, 0x3ef729df6503422aull, 0u},
  {0x4010000000000000ull, 0x3e508ddd13bd35e7ull, 0u},
  {0x4014000000000000ull, 0x3d7b0c1a759f7739ull, 0u},
  {0x4018000000000000ull, 0x3c78cf81557d20b6ull, 0u},
  {0x401c000000000000ull, 0x3b494a28136fa731ull, 0u},
  {0x401dffffffffffffull, 0x3aa12fc6cdafd14eull, 0u},
  {0x401e000000000000ull, 0x3aa12fc6cdafd10dull, 0u},
  {0x401e000000000001ull, 0x3aa12fc6cdafd0ccull, 0u},
  {0x4020000000000000ull, 0x39ec74fc41217dfbull, 0u},
  {0x4024000000000000ull, 0x36a7d8a7f2a8a2d0ull, 0u},
  {0x402e000000000000ull, 0x2b593e1b371520a1ull, 0u},
  {0x4034000000000000ull, 0x1b8b54f244df93dfull, 0u},
  {0x4039000000000000ull, 0x073cbcb3935e8707ull, 0u},
  {0x403a000000000000ull, 0x02a284bfe1cdea24ull, 0u},
  {0x403a800000000000ull, 0x0043df6725a60cf5ull, 0u},
  {0x403a8ccccccccccdull, 0x000b2ee03853bf84ull, 34u},
  {0x403a99999999999aull, 0x0000c860a467b1a5ull, 34u},
  {0x403b000000000000ull, 0x0000000000019e0full, 34u},
  {0x403b333333333333ull, 0x0000000000000002ull, 34u},
  {0x403b39f559b3d07dull, 0x0000000000000000ull, 34u},
  {0x403b3ae147ae147bull, 0x0000000000000000ull, 34u},
  {0x403b4ccccccccccdull, 0x0000000000000000ull, 34u},
  {0x403c000000000000ull, 0x0000000000000000ull, 34u},
  {0x4059000000000000ull, 0x0000000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 34u},
  {0x8000000000000001ull, 0x3ff0000000000000ull, 0u},
  {0xbc30000000000000ull, 0x3ff0000000000000ull, 0u},
  {0xbc90000000000000ull, 0x3ff0000000000000ull, 0u},
  {0xbddb7cdfd9d7bdbbull, 0x3ff000000007c111ull, 0u},
  {0xbfb0000000000000ull, 0x3ff1207d480e9066ull, 0u},
  {0xbfd3333333333333ull, 0x3ff5420e22077a84ull, 0u},
  {0xbfdfffffffffffffull, 0x3ff853f7ae0c76e9ull, 0u},
  {0xbfe0000000000000ull, 0x3ff853f7ae0c76e9ull, 0u},
  {0xbff0000000000000ull, 0x3ffd7bb3d3a08445ull, 0u},
  {0xc000000000000000ull, 0x3fffecd70a13caf2ull, 0u},
  {0xc008000000000000ull, 0x3fffffe8d6209afdull, 0u},
  {0xc014000000000000ull, 0x3fffffffffffe4f4ull, 0u},
  {0xc016000000000000ull, 0x3fffffffffffffdfull, 0u},
  {0xc01799999999999aull, 0x4000000000000000ull, 0u},
  {0xc018000000000000ull, 0x4000000000000000ull, 0u},
  {0xc024000000000000ull, 0x4000000000000000ull, 0u},
  {0xc03b000000000000ull, 0x4000000000000000ull, 0u},
  {0xffefffffffffffffull, 0x4000000000000000ull, 0u},
  {0x403a8b9950eacc1aull, 0x000e59662d1fad67ull, 34u},
  {0x403a8be9c5203e64ull, 0x000d717447d7baedull, 34u},
  {0x403a8cef8de0e35aull, 0x000adf53d1d262c1ull, 34u},
  {0x3fe1d0c16334dc7eull, 0x3fdb96deb1c58303ull, 0u},
  {0x403a8b6afc8c81c0ull, 0x000ee5fc9b0e506full, 34u},
  {0x403a8ce0712a5de0ull, 0x000b01a4719e4559ull, 34u},
  {0x3fe0f787c74227f4ull, 0x3fdd03b737a65079ull, 0u},
  {0x4031bfc94dbe5b12ull, 0x233709ab4aadf10bull, 0u},
  {0x403a8e15aee3c838ull, 0x000890b593f97049ull, 34u},
  {0x40310cd894804ae4ull, 0x256990f50024093dull, 0u},
  {0x403a8d2673275be4ull, 0x000a6627416ba565ull, 34u},
  {0x4032f51967bbf579ull, 0x1f35cd7cc0cd39edull, 0u},
  {0x3fe02ad780613ea6ull, 0x3fde6507ac6c5bf3ull, 0u},
  {0x403a8e2a87c8c62aull, 0x00086bf3215089b5ull, 34u},
  {0x402d31ff5e4f167cull, 0x2c6d63f5f36a2e29ull, 0u},
  {0x401cbe524e6c81ceull, 0x3b0c3d0382d5a27bull, 0u},
  {0x3fe0d6b0f9577b7aull, 0x3fdd3bc844d7d135ull, 0u},
  {0x3fe08e5cb1f5911eull, 0x3fddb81b141d1941ull, 0u},
  {0x3fe165c6c21a091eull, 0x3fdc493c2be3ab39ull, 0u},
  {0x401bf2cef18574b4ull, 0x3b4e567284bb444full, 0u},
  {0x3fe2d37f4b8b5382ull, 0x3fd9f228a514ca53ull, 0u},
  {0x3fe321947507fdaeull, 0x3fd976334021a98bull, 0u},
  {0x3fe20a2c9041fa82ull, 0x3fdb3832594c3ea7ull, 0u},
  {0x401074216cd819b8ull, 0x3e39b221fac53505ull, 0u},
)C";

constexpr std::string_view FMA_CASES_1 =
  R"C(  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0u},
  {0x0000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull, 0u},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0u},
  {0x8000000000000000ull, 0x3ff0000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0u},
  {0x3ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0u},
  {0x8000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull, 0u},
  {0x0000000000000000ull, 0x4014000000000000ull, 0xc008000000000000ull, 0xc008000000000000ull, 0u},
  {0x8000000000000000ull, 0x4014000000000000ull, 0x0000000000000001ull, 0x0000000000000001ull, 0u},
  {0x0000000000000000ull, 0x7ff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 33u},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0u},
  {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0xfff0000000000000ull, 0xfff8000000000000ull, 33u},
  {0xfff0000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0xfff8000000000000ull, 33u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0u},
  {0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0xfff0000000000000ull, 0u},
  {0x7ff8000000000000ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 0u},
  {0x3ff0000000000000ull, 0x7ff8000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 0u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x7ff0000000000000ull, 0xc000000000000000ull, 0x7ff0000000000000ull, 0xfff8000000000000ull, 33u},
  {0x0000000000000001ull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0u},
  {0x0000000000000001ull, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 34u},
  {0x0000000000000001ull, 0x3fe0000000000000ull, 0x0000000000000001ull, 0x0000000000000002ull, 34u},
  {0x0000000000000001ull, 0xbfe0000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 34u},
  {0x0000000000000001ull, 0x3fe8000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 34u},
  {0x0000000000000001ull, 0x3ff8000000000000ull, 0x0000000000000000ull, 0x0000000000000002ull, 34u},
  {0x0010000000000000ull, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x0008000000000000ull, 0u},
  {0x0010000000000000ull, 0x3fe0000000000000ull, 0x8000000000000001ull, 0x0007ffffffffffffull, 0u},
  {0x0010000000000000ull, 0x3ff0000000000000ull, 0x8000000000000001ull, 0x000fffffffffffffull, 0u},
  {0x0010000000000000ull, 0x3ff0000000000000ull, 0x800fffffffffffffull, 0x0000000000000001ull, 0u},
  {0x000fffffffffffffull, 0x3ff0000000000000ull, 0x0000000000000001ull, 0x0010000000000000ull, 0u},
  {0x000fffffffffffffull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x000fffffffffffffull, 0u},
  {0x0010000000000000ull, 0x3fe0000000000000ull, 0x0000000000000001ull, 0x0008000000000001ull, 0u},
  {0x000fffffffffffffull, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x0008000000000000ull, 34u},
  {0x000fffffffffffffull, 0x4000000000000000ull, 0x0000000000000000ull, 0x001ffffffffffffeull, 0u},
  {0x000fffffffffffffull, 0x000fffffffffffffull, 0x0000000000000000ull, 0x0000000000000000ull, 34u},
  {0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull, 34u},
  {0x1a70000000000000ull, 0x1a70000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 34u},
  {0x1e60000000000000ull, 0x1e60000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0u},
  {0x1e50000000000000ull, 0x1e60000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 34u},
  {0x1e68000000000000ull, 0x1e60000000000000ull, 0x0000000000000001ull, 0x0000000000000002ull, 34u},
  {0x7fefffffffffffffull, 0x4000000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x4000000000000000ull, 0xffefffffffffffffull, 0x7fefffffffffffffull, 0u},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 34u},
  {0x6570000000000000ull, 0x6570000000000000ull, 0xfff0000000000000ull, 0xfff0000000000000ull, 0u},
  {0x6570000000000000ull, 0x6570000000000000ull, 0xffefffffffffffffull, 0x7ff0000000000000ull, 34u},
  {0x6570000000000000ull, 0x6570000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x7c90000000000000ull, 0x7ff0000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x7c8fffffffffffffull, 0x7fefffffffffffffull, 0u},
  {0x7fefffffffffffffull, 0xbff0000000000000ull, 0xfc90000000000000ull, 0xfff0000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0xfc90000000000000ull, 0x7feffffffffffffeull, 0u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x3ca0000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x3ff0000000000001ull, 0x3ff0000000000000ull, 0x3ca0000000000000ull, 0x3ff0000000000002ull, 0u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0xbc90000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x0000000000000001ull, 0x3ff0000000000000ull, 0u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x8000000000000001ull, 0x3ff0000000000000ull, 0u},
  {0x3ff0000000000001ull, 0x3fefffffffffffffull, 0xbff0000000000000ull, 0x3c9ffffffffffffeull, 0u},
  {0x3ff0000000000001ull, 0x3ff0000000000001ull, 0xbff0000000000000ull, 0x3cc0000000000000ull, 0u},
  {0x3ff0000000000001ull, 0x3ff0000000000001ull, 0xbff0000000000002ull, 0x3970000000000000ull, 0u},
  {0x4008000000000000ull, 0x3fb999999999999aull, 0xbfd3333333333334ull, 0xbc80000000000000ull, 0u},
  {0x3fb999999999999aull, 0x4024000000000000ull, 0xbff0000000000000ull, 0x3c90000000000000ull, 0u},
  {0x3fefffffffffffffull, 0x3fefffffffffffffull, 0xbff0000000000000ull, 0xbcb0000000000000ull, 0u},
  {0x5f30000000000001ull, 0x5f2ffffffffffffeull, 0xfe70000000000000ull, 0xf7f0000000000000ull, 0u},
  {0x3ff0000000000000ull, 0x4008000000000000ull, 0xc008000000000000ull, 0x0000000000000000ull, 0u},
  {0x401c000000000000ull, 0x401c000000000000ull, 0xc048800000000000ull, 0x0000000000000000ull, 0u},
  {0x7fe0000000000000ull, 0x7fe0000000000000ull, 0xffefffffffffffffull, 0x7ff0000000000000ull, 34u},
  {0x386f50574c3ef459ull, 0x39ef41fce1eca229ull, 0xb26e966738f3ca09ull, 0x2ee6dd143e0ba208ull, 0u},
  {0xb90b7b3f623dd8dfull, 0xb89e52fe2d752a6aull, 0xb1ba0ad187d6c5c6ull, 0x2e599e044836c4acull, 0u},
  {0xba343c24094546ceull, 0x407d01e1235f461full, 0x3ac257b0e6c279d0ull, 0xb7622aaf0263cde4ull, 0u},
  {0x3e2d8aaad2b6c1baull, 0xbd944d0938c20ebbull, 0x3bd2bdc8f2231d4eull, 0xb897865bb485d76full, 0u},
  {0x42354dc789f8f6dcull, 0xb87dd75ea557ce75ull, 0x3ac3ddde6c3e4786ull, 0x37587d1fa73895d0ull, 0u},
  {0xbab311460f9eacd3ull, 0xbb3b8134a4c9027dull, 0xb60063901ddeffe9ull, 0xb2b7ac824480f6f9ull, 0u},
  {0x44c5372ff9524fefull, 0xc10abda6573231efull, 0x45e1ba9336039e39ull, 0xc25a7ba5ad35f210ull, 0u},
  {0x3f393d54eeee7355ull, 0xb92c24d0749fc882ull, 0x387632b3bb41dd00ull, 0xb4e9b37c4fbf92a0ull, 0u},
  {0x41efa50df12ac1f0ull, 0xc42657bfc3017403ull, 0x4626183ff5b785e3ull, 0x42b7ea68eabbe8c0ull, 0u},
  {0xc30047e26e509ddcull, 0xc450180d945c907bull, 0xc760605c13552f40ull, 0x44199880892f3168ull, 0u},
  {0xbec54920b948c159ull, 0x41ee06b6cc906e10ull, 0x40c3f905fbd3539cull, 0x3d3a0117a4fac700ull, 0u},
  {0xbae0b62af0a3117aull, 0xbdb085f421323f32ull, 0xb8a14214324e668bull, 0xb55d9605760b2058ull, 0u},
  {0x55c54ef622229d3cull, 0x1b240797b39b14e9ull, 0x6e92ccaabea44bc0ull, 0x6e92ccaabea44bc0ull, 0u},
  {0xd03d361783cb9775ull, 0x4bf8a8636757d342ull, 0x7e5e945ade42a8dbull, 0x7e5e945ade42a8dbull, 0u},
  {0x0c8483a0569f62a7ull, 0xfe3fda1e1bcb9b4full, 0x047afe722833c45bull, 0xcad46b5755706c72ull, 0u},
  {0xcc1dc69cd76f4676ull, 0xb6c77a637bea9505ull, 0xaa978ad8325ed4c6ull, 0x42f5d8a282903f42ull, 0u},
  {0x48b808dc7ce4babaull, 0x75ae25d41b880cdaull, 0x768329ca0deabb15ull, 0x7e76a4b843693c4bull, 0u},
  {0xac1263999270bcdfull, 0xab66fcc4da14e933ull, 0xb63333403746d484ull, 0xb63333403746d484ull, 0u},
  {0xe5a8388c60c030e1ull, 0x6a85018c91f3f6afull, 0x89978af5d1fc30edull, 0xfff0000000000000ull, 34u},
  {0x9d737b084ce7320cull, 0xef738a2acdcae3ddull, 0xa4fcfe9f05ca66e4ull, 0x4cf7ca53206f006eull, 0u},
  {0x8326bcb4568a0b40ull, 0x0317a3e864d65078ull, 0x00042ffcf9d18a93ull, 0x00042ffcf9d18a93ull, 34u},
  {0x81cf8dc0088ee5b3ull, 0x03bb61396167b2c8ull, 0x00092a1bd421d75full, 0x00092a1bd421d75full, 34u},
  {0x834f7ca203824d83ull, 0x02c2a5060af8b88cull, 0x00006153e14af0e9ull, 0x00006153e14af0e9ull, 34u},
  {0x8275a5b64f22e077ull, 0x83a77efb6125ecb7ull, 0x000936adbaa606a9ull, 0x000936adbaa606a9ull, 34u},
)C";

constexpr std::string_view FMA_CASES_2 =
  R"C(  {0x035433660dd2a5f5ull, 0x00ff1408ceca266dull, 0x0006e034069442f6ull, 0x0006e034069442f6ull, 34u},
  {0x01044823882b9f24ull, 0x035b82964f8b5b68ull, 0x0009f308bda43120ull, 0x0009f308bda43120ull, 34u},
  {0x036938bbf4c7c51eull, 0x005319ffeed92a17ull, 0x00017bb9bac0d32dull, 0x00017bb9bac0d32dull, 34u},
  {0x806efefdce28a129ull, 0x0038820ca5f6137aull, 0x0000ac9462565b35ull, 0x0000ac9462565b35ull, 34u},
  {0x2ac568403c523aa1ull, 0x26e956d8cb021d44ull, 0x98916ed6da5ac048ull, 0x98916ed6da5ac048ull, 0u},
  {0x2923443f4d19a0b1ull, 0xae4016157d36bfa8ull, 0x59b7ca99ae12d99aull, 0x59b7ca99ae12d99aull, 0u},
  {0xa9fb095a8afc903cull, 0x30bf6b16fcc8b633ull, 0xf66d833833cc6892ull, 0xf66d833833cc6892ull, 0u},
  {0x2bcc35c9430f27e1ull, 0x241adf087cee04d2ull, 0x393e0301a2c95219ull, 0x393e0301a2c95219ull, 0u},
  {0xb050346d54afab8full, 0xafa6ab8d80af15aaull, 0x6e8d1672c2ebbcb8ull, 0x6e8d1672c2ebbcb8ull, 0u},
  {0x30016e3456c007cbull, 0x3057dfa3b520ea75ull, 0x7e3e4d6378977f67ull, 0x7e3e4d6378977f67ull, 0u},
)C";

} // namespace

TEST_CLASS(MathErrorDoubleTests)
{
public:
  TEST_METHOD(ErfIsWithinOneUlpOnTheHardCases)
  {
    CheckTable("erf(DoubleOf(_test[0]))", ERF_CASES, 3, 1);
  }

  TEST_METHOD(ErfcIsWithinOneUlpOnTheHardCases)
  {
    CheckTable("erfc(DoubleOf(_test[0]))", ERFC_CASES, 3, 1);
  }

  TEST_METHOD(FmaIsCorrectlyRounded1)
  {
    CheckTable("fma(DoubleOf(_test[0]), DoubleOf(_test[1]), DoubleOf(_test[2]))", FMA_CASES_1, 5, 0);
  }

  TEST_METHOD(FmaIsCorrectlyRounded2)
  {
    CheckTable("fma(DoubleOf(_test[0]), DoubleOf(_test[1]), DoubleOf(_test[2]))", FMA_CASES_2, 5, 0);
  }
};

} // namespace Neuron::NccCoreTests
