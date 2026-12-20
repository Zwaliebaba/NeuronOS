// Tests/NccCoreTests/MathGammaDoubleTests.cpp
//
// lgamma and tgamma for double of the app's library (Apps/Libc/MathGammaDouble.c) as known answers, compiled with the library
// and run on the interpreter. Each function has a table of inputs, the double that MPFR rounds the exact value to, and the
// errno the C standard asks for: the special values, the zeros of lgamma at 1 and 2 and near the negative ones, the poles, the
// edges of each method (the series about 1 and 2, the shift to 16, the arguments above 2^60, where tgamma overflows and
// underflows), and the inputs of greatest error that Build/CheckMath.py found for each. Both are held to one unit in the last
// place; a program prints the first answer that is further, or has a sign or errno MPFR does not give.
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

constexpr std::string_view LGAMMA_CASES_1 = R"C(  {0x0000000000000000ull, 0x7ff0000000000000ull, 34u},
  {0x8000000000000000ull, 0x7ff0000000000000ull, 34u},
  {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0u},
  {0xfff0000000000000ull, 0x7ff0000000000000ull, 0u},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x0000000000000001ull, 0x40874385446d71c3ull, 0u},
  {0x01a56e1fc2f8f359ull, 0x4085963447f87fb5ull, 0u},
  {0x39b0000000000000ull, 0x4051542457337d43ull, 0u},
  {0x3c30000000000000ull, 0x4044cb5ecf0a9650ull, 0u},
  {0x3ddb7cdfd9d7bdbbull, 0x4037069e2aa26ae4ull, 0u},
  {0x3fb999999999999aull, 0x4002058e35f3deeeull, 0u},
  {0x3fd0000000000000ull, 0x3ff49bbd81c16efbull, 0u},
  {0x3fe0000000000000ull, 0x3fe250d048e7a1bdull, 0u},
  {0x3fe3333333333333ull, 0x3fd97ca9dd244e26ull, 0u},
  {0x3fe4cccccccccccdull, 0x3fd4d5d8d8107671ull, 0u},
  {0x3fe4ccccccccccceull, 0x3fd4d5d8d810766eull, 0u},
  {0x3feccccccccccccdull, 0x3fb0fe0882e465b1ull, 0u},
  {0x3fefffffffffffffull, 0x3c92788cfc6fb61aull, 0u},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0u},
  {0x3ff0000000000001ull, 0xbca2788cfc6fb617ull, 0u},
  {0x3ff0000000400000ull, 0xbe02788cfc066f7full, 0u},
  {0x3ff4000000000000ull, 0xbfb92857d38caf41ull, 0u},
  {0x3ff599999999999aull, 0xbfbd806d6d4a5a98ull, 0u},
  {0x3ff599999999999bull, 0xbfbd806d6d4a5a9aull, 0u},
  {0x3ff762d86356be3full, 0xbfbf19b9bcc38a42ull, 0u},
  {0x3ff8000000000000ull, 0xbfbeeb95b094c191ull, 0u},
  {0x4000000000000000ull, 0x0000000000000000ull, 0u},
  {0x3fffffffffffffffull, 0xbc9b0ee6072093cdull, 0u},
  {0x4000000000000001ull, 0x3cab0ee6072093d1ull, 0u},
  {0x4000000000200000ull, 0x3dfb0ee607732101ull, 0u},
  {0x4004000000000000ull, 0x3fd2383e809a67e8ull, 0u},
  {0x4005333333333333ull, 0x3fd9509a210c666bull, 0u},
  {0x4005333333333334ull, 0x3fd9509a210c6672ull, 0u},
  {0x4008000000000000ull, 0x3fe62e42fefa39efull, 0u},
  {0x4010000000000000ull, 0x3ffcab0bfa2a2002ull, 0u},
  {0x4016000000000000ull, 0x400fa99a5e94985aull, 0u},
  {0x4024000000000000ull, 0x40299a8921a7f7cfull, 0u},
  {0x402fffffffffffffull, 0x403be636a63fd345ull, 0u},
  {0x4030000000000000ull, 0x403be636a63fd346ull, 0u},
  {0x4031000000000000ull, 0x403eabff061f1a84ull, 0u},
  {0x4059000000000000ull, 0x40767225b4879462ull, 0u},
  {0x408f440000000000ull, 0x40b714ac96c9d5d3ull, 0u},
  {0x4202a05f20000000ull, 0x4249a43710f467c1ull, 0u},
  {0x4330000000000000ull, 0x438185966f2b4f12ull, 0u},
  {0x43b0000000000000ull, 0x44044b5ecf0a9650ull, 0u},
  {0x43c0000000000000ull, 0x4414a417db067f38ull, 0u},
  {0x54b249ad2594c37dull, 0x553060a2246099aeull, 0u},
  {0x7e37e43c8800759cull, 0x7ed017f38e7a1ab5ull, 0u},
  {0x7f56c8e5ca239029ull, 0x7fef3fc83052cbf4ull, 0u},
  {0x7f570ee4737a0181ull, 0x7fef9feab9be8971ull, 0u},
  {0x7f57b236a943b4a5ull, 0x7ff0000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x7ff0000000000000ull, 34u},
  {0x8000000000000001ull, 0x40874385446d71c3ull, 0u},
  {0x81a56e1fc2f8f359ull, 0x4085963447f87fb5ull, 0u},
  {0xbc30000000000000ull, 0x4044cb5ecf0a9650ull, 0u},
  {0xbddb7cdfd9d7bdbbull, 0x4037069e2aa2e9d2ull, 0u},
  {0xbfd0000000000000ull, 0x3ff96ee685defb2dull, 0u},
  {0xbfe0000000000000ull, 0x3ff43f89a3f0edd6ull, 0u},
  {0xbfe8000000000000ull, 0x3ff93616060ea5e0ull, 0u},
  {0xbfefffffffffffffull, 0x40425e4f7b2737faull, 0u},
  {0xbff0000000000001ull, 0x404205966f2b4f12ull, 0u},
  {0xbff8000000000000ull, 0x3feb858151820f86ull, 0u},
  {0xc004000000000000ull, 0xbfaccbf9f5ed0f16ull, 0u},
  {0xc00c000000000000ull, 0xbff4f1b0fe64a5d8ull, 0u},
  {0xc012000000000000ull, 0xc00681323a20c77bull, 0u},
  {0xc025000000000000ull, 0xc02e4b670d05976aull, 0u},
  {0xc033800000000000ull, 0xc043d7e81d72dccaull, 0u},
  {0xc202a05f20040000ull, 0xc249a43711051a31ull, 0u},
  {0xc32fffffffffffffull, 0xc38185966f2b4f12ull, 0u},
  {0xbff0000000000000ull, 0x7ff0000000000000ull, 34u},
  {0xc000000000000000ull, 0x7ff0000000000000ull, 34u},
  {0xc008000000000000ull, 0x7ff0000000000000ull, 34u},
  {0xc034000000000000ull, 0x7ff0000000000000ull, 34u},
  {0xc330000000000000ull, 0x7ff0000000000000ull, 34u},
  {0xfe37e43c8800759cull, 0x7ff0000000000000ull, 34u},
  {0xc003a7fc9600f86cull, 0x3c90323b6d1fe86dull, 0u},
  {0xc005fb410a1bd901ull, 0x3ca8fb8530ba7689ull, 0u},
  {0xc003a7fc9600f86bull, 0x3cca4630d4535078ull, 0u},
  {0xc003a7fc9600f86dull, 0xbcc639a1f90b5649ull, 0u},
  {0xc005fb410a1bd900ull, 0xbcc8624c5cd613dfull, 0u},
  {0xc009260dbc9e59afull, 0x3cde9605e3ae7a62ull, 0u},
  {0xc00fa471547c2fe5ull, 0xbcbddc0336980b58ull, 0u},
  {0xc010284e78599581ull, 0xbcf982d05a2f456bull, 0u},
  {0xc014086a57f0b6d9ull, 0x3cf867827fdc0e93ull, 0u},
  {0xc0240000093f2777ull, 0x3e15c377c9a79b5aull, 0u},
  {0xc02e0000000001aeull, 0x3f52ed7d82bf7333ull, 0u},
  {0xc02fffffffffffe5ull, 0xbf6c8cd60c47431aull, 0u},
  {0xc03000000000000dull, 0x3fa189e5e41567feull, 0u},
  {0xc030800000000000ull, 0xc03eefb6ed92d5d8ull, 0u},
  {0xc031000000000001ull, 0xbfcdf3fff389c7c3ull, 0u},
)C";

constexpr std::string_view LGAMMA_CASES_2 = R"C(  {0xc030ffffffffffffull, 0xbfcdf3fff389c4e6ull, 0u},
  {0x4230382fb324173full, 0x42784bb20e313c55ull, 0u},
  {0xa309cc4f49c6c0b1ull, 0x40740730e0b94739ull, 0u},
  {0x42e3e56928a6de14ull, 0x4333c4eac684b111ull, 0u},
  {0x7cc6577f12a1b77dull, 0x7d5d66915137211bull, 0u},
  {0x65a2c7ea1d0fc785ull, 0x662e9a0bc60ab302ull, 0u},
  {0x52b0cccb2bc6c247ull, 0x532b2af3dce94b93ull, 0u},
  {0xbfdd69cd78dc94c0ull, 0x3ff4638573e4e969ull, 0u},
  {0x2cabe325f5665136ull, 0x406ab40f889ef6ceull, 0u},
  {0xaac0d1d524af0333ull, 0x406d5da972b3f5b8ull, 0u},
  {0x6291b7d182558480ull, 0x631a83e11f500514ull, 0u},
  {0xc0319a0b52c5f01eull, 0xc041053e79977eaaull, 0u},
  {0x1f885649f8a52540ull, 0x4076752f004a4cc9ull, 0u},
  {0x4061bd0508ef6de3ull, 0x40817da9ad566ba5ull, 0u},
  {0x406347ac8acb498dull, 0x40836a646c7299c3ull, 0u},
  {0x7e462c3ff1997d8aull, 0x7edde60072f35bf3ull, 0u},
  {0x40603b1467a3a1c0ull, 0x407f4847de988181ull, 0u},
  {0x9e31f3f089432069ull, 0x407762f2f4779611ull, 0u},
  {0x91ddcccfd72bfc4cull, 0x407feebb2dda3509ull, 0u},
  {0x5504139c171a42d7ull, 0x5582422f6d715c81ull, 0u},
  {0x7c5faa1168f85fb7ull, 0x7cf4b1f0663a9b1aull, 0u},
  {0x73a0674d8ad19fbfull, 0x743255858dd21d61ull, 0u},
  {0x69e0d3ae74af9356ull, 0x6a6e823b9a31d53cull, 0u},
  {0xc0049559b1275160ull, 0xbfbc702abf3d18cdull, 0u},
  {0x700ee167dc961cfbull, 0x70a0106a21a00ca8ull, 0u},
)C";

constexpr std::string_view TGAMMA_CASES_1 = R"C(  {0x0000000000000000ull, 0x7ff0000000000000ull, 34u},
  {0x8000000000000000ull, 0xfff0000000000000ull, 34u},
  {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0u},
  {0xfff0000000000000ull, 0xfff8000000000000ull, 33u},
  {0x7ff8000000000000ull, 0xfff8000000000000ull, 0u},
  {0x0000000000000001ull, 0x7ff0000000000000ull, 34u},
  {0x8000000000000001ull, 0xfff0000000000000ull, 34u},
  {0x000012688b70e62bull, 0x7ff0000000000000ull, 34u},
  {0x0003ff817c1eca27ull, 0x7ff0000000000000ull, 34u},
  {0x000406de80b2596bull, 0x7fefc969b8499d21ull, 0u},
  {0x01a56e1fc2f8f359ull, 0x7e37e43c8800759bull, 0u},
  {0x81a56e1fc2f8f359ull, 0xfe37e43c8800759bull, 0u},
  {0x3c30000000000000ull, 0x43b0000000000000ull, 0u},
  {0x3c2fffffffffffffull, 0x43b0000000000000ull, 0u},
  {0xbc30000000000000ull, 0xc3b0000000000000ull, 0u},
  {0x3fb999999999999aull, 0x402306ea7b280d87ull, 0u},
  {0x3fd0000000000000ull, 0x400d013fc47eeeeaull, 0u},
  {0x3fe0000000000000ull, 0x3ffc5bf891b4ef6bull, 0u},
  {0x3fdfffffffffffffull, 0x3ffc5bf891b4ef6cull, 0u},
  {0x3fe8000000000000ull, 0x3ff39b4e8b50f62cull, 0u},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x3ff0000000000001ull, 0x3fefffffffffffffull, 0u},
  {0x3fefffffffffffffull, 0x3ff0000000000000ull, 0u},
  {0x3ff8000000000000ull, 0x3fec5bf891b4ef6bull, 0u},
  {0x4000000000000000ull, 0x3ff0000000000000ull, 0u},
  {0x4004000000000000ull, 0x3ff544fa6d47b390ull, 0u},
  {0x4008000000000000ull, 0x4000000000000000ull, 0u},
  {0x4010000000000000ull, 0x4018000000000000ull, 0u},
  {0x4014000000000000ull, 0x4038000000000000ull, 0u},
  {0x4024000000000000ull, 0x4116260000000000ull, 0u},
  {0x4036000000000000ull, 0x4406283be9b5c620ull, 0u},
  {0x4037000000000000ull, 0x444e77526159f06cull, 0u},
  {0x4049400000000000ull, 0x4d24dbec5a259b68ull, 0u},
  {0x4059000000000000ull, 0x605166c698cf183bull, 0u},
  {0x4062d00000000000ull, 0x7642f26c34c6c256ull, 0u},
  {0x4065400000000000ull, 0x7f2f2054eb4d96ecull, 0u},
  {0x4065600000000000ull, 0x7fa4ab7864418639ull, 0u},
  {0x4065700000000000ull, 0x7fe0e1863dcad789ull, 0u},
  {0x406573d70a3d70a4ull, 0x7fef49ac9f1924ccull, 0u},
  {0x406573fae561f647ull, 0x7feffffffffffe51ull, 0u},
  {0x406573fae561f648ull, 0x7ff0000000000000ull, 34u},
  {0x4065766666666666ull, 0x7ff0000000000000ull, 34u},
  {0x40657fae147ae148ull, 0x7ff0000000000000ull, 34u},
  {0x4065800000000000ull, 0x7ff0000000000000ull, 34u},
  {0x4072c00000000000ull, 0x7ff0000000000000ull, 34u},
  {0x7fefffffffffffffull, 0x7ff0000000000000ull, 34u},
  {0xbfb999999999999aull, 0xc0255f61032f6357ull, 0u},
  {0xbfe0000000000000ull, 0xc00c5bf891b4ef6bull, 0u},
  {0xbfe8000000000000ull, 0xc013562a82ff49f1ull, 0u},
  {0xbfefffffffffffffull, 0xc340000000000000ull, 0u},
  {0xbff0000000000001ull, 0x432fffffffffffffull, 0u},
  {0xbff0000000000000ull, 0xfff8000000000000ull, 33u},
  {0xc000000000000000ull, 0xfff8000000000000ull, 33u},
  {0xbff8000000000000ull, 0x4002e7fb0bcdf4f2ull, 0u},
  {0xc004000000000000ull, 0xbfee3ff812e32183ull, 0u},
  {0xc00c000000000000ull, 0x3fd149200acaee94ull, 0u},
  {0xc025000000000000ull, 0xbe91b7b1db2e47f1ull, 0u},
  {0xc059200000000000ull, 0x9f07932fb5136292ull, 0u},
  {0xc065500000000000ull, 0x8017d2374dfcda7aull, 0u},
  {0xc065700000000000ull, 0x0000238ee05c879eull, 34u},
  {0xc065900000000000ull, 0x80000034c532409aull, 34u},
  {0xc065f00000000000ull, 0x000000000000a6a0ull, 34u},
  {0xc066300000000000ull, 0x0000000000000001ull, 34u},
  {0xc066500000000000ull, 0x8000000000000000ull, 34u},
  {0xc066900000000000ull, 0x8000000000000000ull, 34u},
  {0xc066f00000000000ull, 0x0000000000000000ull, 34u},
  {0xc067100000000000ull, 0x8000000000000000ull, 34u},
  {0xc0671ccccccccccdull, 0x8000000000000000ull, 34u},
  {0xc067200000000000ull, 0xfff8000000000000ull, 33u},
  {0xc067300000000000ull, 0x0000000000000000ull, 34u},
  {0xc067d00000000000ull, 0x8000000000000000ull, 34u},
  {0xc32fffffffffffffull, 0x0000000000000000ull, 34u},
  {0xc330000000000000ull, 0xfff8000000000000ull, 33u},
  {0xfe37e43c8800759cull, 0xfff8000000000000ull, 33u},
  {0xc0655d0852c7b2c6ull, 0x800a36364b7f15c3ull, 34u},
  {0xc06553b65ebf8b6bull, 0x800e0a7e8368a93dull, 34u},
  {0xc06556615b54588eull, 0x800a8bfba6f966d5ull, 34u},
  {0xc0655399f133a80aull, 0x800e3c45f162dfafull, 34u},
  {0xc0655afac72a1af2ull, 0x80089f5dc62deb93ull, 34u},
  {0xc06556bc19205352ull, 0x800a39f7328dac9dull, 34u},
  {0xc0655d24fdcb8ce5ull, 0x800a6974edc4b701ull, 34u},
  {0xc0655bfd44d38815ull, 0x80090a82b6461955ull, 34u},
  {0xc06557c0628f7f14ull, 0x80097739ac218425ull, 34u},
  {0xc06556e3288e14b0ull, 0x800a18f685dc6f4full, 34u},
  {0xc0655706b0e43725ull, 0x8009fc1ed459c7efull, 34u},
  {0xc0655988692c04beull, 0x8008ae00db5d1e05ull, 34u},
  {0xc06561424f45b5a3ull, 0x000c0f1d10e5077bull, 34u},
  {0xc0655ce947c0bed0ull, 0x800a040f3ffd6687ull, 34u},
  {0xc06557a890dabae9ull, 0x8009869f485b2f13ull, 34u},
  {0xc0655e3dc0736ccfull, 0x800e0e9497b0148dull, 34u},
)C";

constexpr std::string_view TGAMMA_CASES_2 = R"C(  {0xc0655c13160cd500ull, 0x80091a06bd361e97ull, 34u},
  {0xc06555edfa77b2caull, 0x800aff73158b9701ull, 34u},
  {0xc065570c8b44b1acull, 0x8009f779eadb9049ull, 34u},
  {0xc065582a0bb8c4bbull, 0x800938b4c2531839ull, 34u},
  {0xc0655daa45585695ull, 0x800ba908b144e053ull, 34u},
  {0xc0655c589eaaa3d0ull, 0x8009544e51a49027ull, 34u},
  {0xc065564c6738ac8eull, 0x800aa001b72a8cc3ull, 34u},
  {0xc065568e9d5872aeull, 0x800a622194a72b7dull, 34u},
)C";

} // namespace

TEST_CLASS(MathGammaDoubleTests)
{
public:
  TEST_METHOD(LgammaIsWithinOneUlpOnTheHardCases1)
  {
    CheckTable("lgamma(DoubleOf(_test[0]))", LGAMMA_CASES_1, 3, 1);
  }

  TEST_METHOD(LgammaIsWithinOneUlpOnTheHardCases2)
  {
    CheckTable("lgamma(DoubleOf(_test[0]))", LGAMMA_CASES_2, 3, 1);
  }

  TEST_METHOD(TgammaIsWithinOneUlpOnTheHardCases1)
  {
    CheckTable("tgamma(DoubleOf(_test[0]))", TGAMMA_CASES_1, 3, 1);
  }

  TEST_METHOD(TgammaIsWithinOneUlpOnTheHardCases2)
  {
    CheckTable("tgamma(DoubleOf(_test[0]))", TGAMMA_CASES_2, 3, 1);
  }
};

} // namespace Neuron::NccCoreTests
