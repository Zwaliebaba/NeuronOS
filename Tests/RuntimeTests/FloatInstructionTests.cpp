// Tests/RuntimeTests/FloatInstructionTests.cpp
//
// Known answers for the floating-point instructions (Design/Components.md, "The instructions"): comparing,
// arithmetic, the square root and every conversion. A number is written as its bits. Each answer was worked out apart
// from the interpreter and from this machine's floating point, in exact fractions rounded to nearest with ties to
// even, and is what IEEE 754 gives; a result that is not a number is the one bit pattern. The comment beside a line
// says the same in decimal, as near as a short number can.
#include "pch.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

TEST_CLASS(FloatInstructionTests)
{
public:
  // Arithmetic. A 32-bit instruction reads the low half of its slots, whatever the upper half holds.
  TEST_METHOD(FAdd32)
  {
    ExpectBinary("fadd32", 0x3F800000u, 0x3F800000u, 0x40000000u); // 1 + 1 = 2
    ExpectBinary("fadd32", 0x3DCCCCCDu, 0x3E4CCCCDu, 0x3E99999Au); // 0.100000001 + 0.200000003 = 0.300000012
    ExpectBinary("fadd32", 0x7F7FFFFFu, 0x7F7FFFFFu, 0x7F800000u); // 3.40282347e+38 + 3.40282347e+38 = infinity
    ExpectBinary("fadd32", 0x7F800000u, 0xFF800000u, 0x7FC00000u); // infinity + -infinity = not a number
    ExpectBinary("fadd32", 0xFFC12345u, 0x3F800000u, 0x7FC00000u); // not a number + 1 = not a number
    ExpectBinary("fadd32", 0x3F800000u, 0x7FA00000u, 0x7FC00000u); // 1 + not a number = not a number
    ExpectBinary("fadd32", 0x0u, 0x80000000u, 0x0u);               // 0 + -0 = 0
    ExpectBinary("fadd32", 0x80000000u, 0x80000000u, 0x80000000u); // -0 + -0 = -0
    ExpectBinary("fadd32", 0x3F800000u, 0xBF800000u, 0x0u);        // 1 + -1 = 0
    ExpectBinary("fadd32", 0x4B800000u, 0x3F800000u, 0x4B800000u); // 16777216 + 1 = 16777216
    ExpectBinary("fadd32", 0x4B800000u, 0x40400000u, 0x4B800002u); // 16777216 + 3 = 16777220
    ExpectBinary("fadd32", 0x1u, 0x1u, 0x2u);                      // 1.40129846e-45 + 1.40129846e-45 = 2.80259693e-45
    ExpectBinary("fadd32", 0x7FFFFFu, 0x1u, 0x800000u);            // 1.17549421e-38 + 1.40129846e-45 = 1.17549435e-38
    ExpectBinary("fadd32", 0x7F800000u, 0x3F800000u, 0x7F800000u); // infinity + 1 = infinity
    ExpectBinary("fadd32", 0x7F7FFFFFu, 0x73000000u, 0x7F800000u); // 3.40282347e+38 + 1.01412048e+31 = infinity
    ExpectBinary("fadd32", 0x7F7FFFFFu, 0x72FFFFFFu, 0x7F7FFFFFu); // 3.40282347e+38 + 1.01412042e+31 = 3.40282347e+38
    ExpectBinary("fadd32", 0xDEADBEEF3F800000u, 0xDEADBEEF40000000u, 0x40400000u);
  }

  TEST_METHOD(FAdd64)
  {
    ExpectBinary("fadd64", 0x3FF0000000000000u, 0x3FF0000000000000u, 0x4000000000000000u); // 1 + 1 = 2
    ExpectBinary("fadd64", 0x3FB999999999999Au, 0x3FC999999999999Au, 0x3FD3333333333334u); // 0.1 + 0.2 = 0.3
    ExpectBinary("fadd64", 0x7FEFFFFFFFFFFFFFu, 0x7FEFFFFFFFFFFFFFu, 0x7FF0000000000000u); // 1.79769313e+308 + 1.79769313e+308 = infinity
    ExpectBinary("fadd64", 0x7FF0000000000000u, 0xFFF0000000000000u, 0x7FF8000000000000u); // infinity + -infinity = not a number
    ExpectBinary("fadd64", 0xFFF8000000012345u, 0x3FF0000000000000u, 0x7FF8000000000000u); // not a number + 1 = not a number
    ExpectBinary("fadd64", 0x3FF0000000000000u, 0x7FF4000000000000u, 0x7FF8000000000000u); // 1 + not a number = not a number
    ExpectBinary("fadd64", 0x0u, 0x8000000000000000u, 0x0u);                               // 0 + -0 = 0
    ExpectBinary("fadd64", 0x8000000000000000u, 0x8000000000000000u, 0x8000000000000000u); // -0 + -0 = -0
    ExpectBinary("fadd64", 0x3FF0000000000000u, 0xBFF0000000000000u, 0x0u);                // 1 + -1 = 0
    ExpectBinary("fadd64", 0x4340000000000000u, 0x3FF0000000000000u, 0x4340000000000000u); // 9.00719925e+15 + 1 = 9.00719925e+15
    ExpectBinary("fadd64", 0x4340000000000000u, 0x4008000000000000u, 0x4340000000000002u); // 9.00719925e+15 + 3 = 9.00719925e+15
    ExpectBinary("fadd64", 0x1u, 0x1u, 0x2u);                          // 4.94065646e-324 + 4.94065646e-324 = 9.88131292e-324
    ExpectBinary("fadd64", 0xFFFFFFFFFFFFFu, 0x1u, 0x10000000000000u); // 2.22507386e-308 + 4.94065646e-324 = 2.22507386e-308
    ExpectBinary("fadd64", 0x7FF0000000000000u, 0x3FF0000000000000u, 0x7FF0000000000000u); // infinity + 1 = infinity
    ExpectBinary("fadd64", 0x7FEFFFFFFFFFFFFFu, 0x7C90000000000000u, 0x7FF0000000000000u); // 1.79769313e+308 + 9.97920155e+291 = infinity
    ExpectBinary("fadd64", 0x7FEFFFFFFFFFFFFFu, 0x7C8FFFFFFFFFFFFFu,
                 0x7FEFFFFFFFFFFFFFu); // 1.79769313e+308 + 9.97920155e+291 = 1.79769313e+308
  }

  TEST_METHOD(FSub32)
  {
    ExpectBinary("fsub32", 0x3F800000u, 0x3F800000u, 0x0u);        // 1 - 1 = 0
    ExpectBinary("fsub32", 0x0u, 0x0u, 0x0u);                      // 0 - 0 = 0
    ExpectBinary("fsub32", 0x80000000u, 0x0u, 0x80000000u);        // -0 - 0 = -0
    ExpectBinary("fsub32", 0x0u, 0x80000000u, 0x0u);               // 0 - -0 = 0
    ExpectBinary("fsub32", 0x7F800000u, 0x7F800000u, 0x7FC00000u); // infinity - infinity = not a number
    ExpectBinary("fsub32", 0x3F800001u, 0x3F800000u, 0x34000000u); // 1.00000012 - 1 = 1.1920929e-07
    ExpectBinary("fsub32", 0x3DCCCCCDu, 0x3E4CCCCDu, 0xBDCCCCCDu); // 0.100000001 - 0.200000003 = -0.100000001
    ExpectBinary("fsub32", 0xFF800000u, 0x7F800000u, 0xFF800000u); // -infinity - infinity = -infinity
    ExpectBinary("fsub32", 0x800000u, 0x1u, 0x7FFFFFu);            // 1.17549435e-38 - 1.40129846e-45 = 1.17549421e-38
    ExpectBinary("fsub32", 0xFF7FFFFFu, 0x7F7FFFFFu, 0xFF800000u); // -3.40282347e+38 - 3.40282347e+38 = -infinity
    ExpectBinary("fsub32", 0x7FC00000u, 0x3F800000u, 0x7FC00000u); // not a number - 1 = not a number
    ExpectBinary("fsub32", 0x4B800000u, 0x3F800000u, 0x4B7FFFFFu); // 16777216 - 1 = 16777215
    ExpectBinary("fsub32", 0xDEADBEEF3F800000u, 0xDEADBEEF40000000u, 0xBF800000u);
  }

  TEST_METHOD(FSub64)
  {
    ExpectBinary("fsub64", 0x3FF0000000000000u, 0x3FF0000000000000u, 0x0u);                // 1 - 1 = 0
    ExpectBinary("fsub64", 0x0u, 0x0u, 0x0u);                                              // 0 - 0 = 0
    ExpectBinary("fsub64", 0x8000000000000000u, 0x0u, 0x8000000000000000u);                // -0 - 0 = -0
    ExpectBinary("fsub64", 0x0u, 0x8000000000000000u, 0x0u);                               // 0 - -0 = 0
    ExpectBinary("fsub64", 0x7FF0000000000000u, 0x7FF0000000000000u, 0x7FF8000000000000u); // infinity - infinity = not a number
    ExpectBinary("fsub64", 0x3FF0000000000001u, 0x3FF0000000000000u, 0x3CB0000000000000u); // 1 - 1 = 2.22044605e-16
    ExpectBinary("fsub64", 0x3FB999999999999Au, 0x3FC999999999999Au, 0xBFB999999999999Au); // 0.1 - 0.2 = -0.1
    ExpectBinary("fsub64", 0xFFF0000000000000u, 0x7FF0000000000000u, 0xFFF0000000000000u); // -infinity - infinity = -infinity
    ExpectBinary("fsub64", 0x10000000000000u, 0x1u, 0xFFFFFFFFFFFFFu); // 2.22507386e-308 - 4.94065646e-324 = 2.22507386e-308
    ExpectBinary("fsub64", 0xFFEFFFFFFFFFFFFFu, 0x7FEFFFFFFFFFFFFFu, 0xFFF0000000000000u); // -1.79769313e+308 - 1.79769313e+308 = -infinity
    ExpectBinary("fsub64", 0x7FF8000000000000u, 0x3FF0000000000000u, 0x7FF8000000000000u); // not a number - 1 = not a number
    ExpectBinary("fsub64", 0x4340000000000000u, 0x3FF0000000000000u, 0x433FFFFFFFFFFFFFu); // 9.00719925e+15 - 1 = 9.00719925e+15
  }

  TEST_METHOD(FMul32)
  {
    ExpectBinary("fmul32", 0x40000000u, 0x40400000u, 0x40C00000u); // 2 * 3 = 6
    ExpectBinary("fmul32", 0x7F7FFFFFu, 0x40000000u, 0x7F800000u); // 3.40282347e+38 * 2 = infinity
    ExpectBinary("fmul32", 0x1u, 0x3F000000u, 0x0u);               // 1.40129846e-45 * 0.5 = 0
    ExpectBinary("fmul32", 0x1u, 0x3F400000u, 0x1u);               // 1.40129846e-45 * 0.75 = 1.40129846e-45
    ExpectBinary("fmul32", 0x0u, 0x7F800000u, 0x7FC00000u);        // 0 * infinity = not a number
    ExpectBinary("fmul32", 0xBF800000u, 0x0u, 0x80000000u);        // -1 * 0 = -0
    ExpectBinary("fmul32", 0xBF800000u, 0x80000000u, 0x0u);        // -1 * -0 = 0
    ExpectBinary("fmul32", 0x3DCCCCCDu, 0x3DCCCCCDu, 0x3C23D70Bu); // 0.100000001 * 0.100000001 = 0.0100000007
    ExpectBinary("fmul32", 0x7F800000u, 0xBF800000u, 0xFF800000u); // infinity * -1 = -infinity
    ExpectBinary("fmul32", 0x800000u, 0x3F000000u, 0x400000u);     // 1.17549435e-38 * 0.5 = 5.87747175e-39
    ExpectBinary("fmul32", 0x7FA00000u, 0x40000000u, 0x7FC00000u); // not a number * 2 = not a number
    ExpectBinary("fmul32", 0x3F800001u, 0x3F800001u, 0x3F800002u); // 1.00000012 * 1.00000012 = 1.00000024
    ExpectBinary("fmul32", 0x7F7FFFFFu, 0xFF7FFFFFu, 0xFF800000u); // 3.40282347e+38 * -3.40282347e+38 = -infinity
    ExpectBinary("fmul32", 0xDEADBEEF3F800000u, 0xDEADBEEF40000000u, 0x40000000u);
  }

  TEST_METHOD(FMul64)
  {
    ExpectBinary("fmul64", 0x4000000000000000u, 0x4008000000000000u, 0x4018000000000000u); // 2 * 3 = 6
    ExpectBinary("fmul64", 0x7FEFFFFFFFFFFFFFu, 0x4000000000000000u, 0x7FF0000000000000u); // 1.79769313e+308 * 2 = infinity
    ExpectBinary("fmul64", 0x1u, 0x3FE0000000000000u, 0x0u);                               // 4.94065646e-324 * 0.5 = 0
    ExpectBinary("fmul64", 0x1u, 0x3FE8000000000000u, 0x1u);                               // 4.94065646e-324 * 0.75 = 4.94065646e-324
    ExpectBinary("fmul64", 0x0u, 0x7FF0000000000000u, 0x7FF8000000000000u);                // 0 * infinity = not a number
    ExpectBinary("fmul64", 0xBFF0000000000000u, 0x0u, 0x8000000000000000u);                // -1 * 0 = -0
    ExpectBinary("fmul64", 0xBFF0000000000000u, 0x8000000000000000u, 0x0u);                // -1 * -0 = 0
    ExpectBinary("fmul64", 0x3FB999999999999Au, 0x3FB999999999999Au, 0x3F847AE147AE147Cu); // 0.1 * 0.1 = 0.01
    ExpectBinary("fmul64", 0x7FF0000000000000u, 0xBFF0000000000000u, 0xFFF0000000000000u); // infinity * -1 = -infinity
    ExpectBinary("fmul64", 0x10000000000000u, 0x3FE0000000000000u, 0x8000000000000u);      // 2.22507386e-308 * 0.5 = 1.11253693e-308
    ExpectBinary("fmul64", 0x7FF4000000000000u, 0x4000000000000000u, 0x7FF8000000000000u); // not a number * 2 = not a number
    ExpectBinary("fmul64", 0x3FF0000000000001u, 0x3FF0000000000001u, 0x3FF0000000000002u); // 1 * 1 = 1
    ExpectBinary("fmul64", 0x7FEFFFFFFFFFFFFFu, 0xFFEFFFFFFFFFFFFFu, 0xFFF0000000000000u); // 1.79769313e+308 * -1.79769313e+308 = -infinity
  }

  TEST_METHOD(FDiv32)
  {
    ExpectBinary("fdiv32", 0x3F800000u, 0x40400000u, 0x3EAAAAABu); // 1 / 3 = 0.333333343
    ExpectBinary("fdiv32", 0x3F800000u, 0x0u, 0x7F800000u);        // 1 / 0 = infinity
    ExpectBinary("fdiv32", 0xBF800000u, 0x0u, 0xFF800000u);        // -1 / 0 = -infinity
    ExpectBinary("fdiv32", 0x3F800000u, 0x80000000u, 0xFF800000u); // 1 / -0 = -infinity
    ExpectBinary("fdiv32", 0x0u, 0x0u, 0x7FC00000u);               // 0 / 0 = not a number
    ExpectBinary("fdiv32", 0x7F800000u, 0x7F800000u, 0x7FC00000u); // infinity / infinity = not a number
    ExpectBinary("fdiv32", 0x0u, 0x3F800000u, 0x0u);               // 0 / 1 = 0
    ExpectBinary("fdiv32", 0x80000000u, 0x3F800000u, 0x80000000u); // -0 / 1 = -0
    ExpectBinary("fdiv32", 0x3F800000u, 0x7F800000u, 0x0u);        // 1 / infinity = 0
    ExpectBinary("fdiv32", 0x7F7FFFFFu, 0x3F000000u, 0x7F800000u); // 3.40282347e+38 / 0.5 = infinity
    ExpectBinary("fdiv32", 0x1u, 0x40000000u, 0x0u);               // 1.40129846e-45 / 2 = 0
    ExpectBinary("fdiv32", 0x800000u, 0x40000000u, 0x400000u);     // 1.17549435e-38 / 2 = 5.87747175e-39
    ExpectBinary("fdiv32", 0x3DCCCCCDu, 0x40400000u, 0x3D088889u); // 0.100000001 / 3 = 0.0333333351
    ExpectBinary("fdiv32", 0xFFC12345u, 0x3F800000u, 0x7FC00000u); // not a number / 1 = not a number
    ExpectBinary("fdiv32", 0x40000000u, 0x3DCCCCCDu, 0x41A00000u); // 2 / 0.100000001 = 20
    ExpectBinary("fdiv32", 0xDEADBEEF3F800000u, 0xDEADBEEF40000000u, 0x3F000000u);
    // A divisor of zero, in every case the dividend and the two signs give.
    ExpectBinary("fdiv32", 0xBF800000u, 0x80000000u, 0x7F800000u); // -1 / -0 = infinity
    ExpectBinary("fdiv32", 0x7F800000u, 0x0u, 0x7F800000u);        // infinity / 0 = infinity
    ExpectBinary("fdiv32", 0xFF800000u, 0x0u, 0xFF800000u);        // -infinity / 0 = -infinity
    ExpectBinary("fdiv32", 0x1u, 0x80000000u, 0xFF800000u);        // 1.40129846e-45 / -0 = -infinity
    ExpectBinary("fdiv32", 0x80000000u, 0x0u, 0x7FC00000u);        // -0 / 0 = not a number
    ExpectBinary("fdiv32", 0x0u, 0x80000000u, 0x7FC00000u);        // 0 / -0 = not a number
    ExpectBinary("fdiv32", 0xFFC12345u, 0x0u, 0x7FC00000u);        // not a number / 0 = not a number
    ExpectBinary("fdiv32", 0x3F800000u, 0x7FC00000u, 0x7FC00000u); // 1 / not a number = not a number
  }

  TEST_METHOD(FDiv64)
  {
    ExpectBinary("fdiv64", 0x3FF0000000000000u, 0x4008000000000000u, 0x3FD5555555555555u); // 1 / 3 = 0.333333333
    ExpectBinary("fdiv64", 0x3FF0000000000000u, 0x0u, 0x7FF0000000000000u);                // 1 / 0 = infinity
    ExpectBinary("fdiv64", 0xBFF0000000000000u, 0x0u, 0xFFF0000000000000u);                // -1 / 0 = -infinity
    ExpectBinary("fdiv64", 0x3FF0000000000000u, 0x8000000000000000u, 0xFFF0000000000000u); // 1 / -0 = -infinity
    ExpectBinary("fdiv64", 0x0u, 0x0u, 0x7FF8000000000000u);                               // 0 / 0 = not a number
    ExpectBinary("fdiv64", 0x7FF0000000000000u, 0x7FF0000000000000u, 0x7FF8000000000000u); // infinity / infinity = not a number
    ExpectBinary("fdiv64", 0x0u, 0x3FF0000000000000u, 0x0u);                               // 0 / 1 = 0
    ExpectBinary("fdiv64", 0x8000000000000000u, 0x3FF0000000000000u, 0x8000000000000000u); // -0 / 1 = -0
    ExpectBinary("fdiv64", 0x3FF0000000000000u, 0x7FF0000000000000u, 0x0u);                // 1 / infinity = 0
    ExpectBinary("fdiv64", 0x7FEFFFFFFFFFFFFFu, 0x3FE0000000000000u, 0x7FF0000000000000u); // 1.79769313e+308 / 0.5 = infinity
    ExpectBinary("fdiv64", 0x1u, 0x4000000000000000u, 0x0u);                               // 4.94065646e-324 / 2 = 0
    ExpectBinary("fdiv64", 0x10000000000000u, 0x4000000000000000u, 0x8000000000000u);      // 2.22507386e-308 / 2 = 1.11253693e-308
    ExpectBinary("fdiv64", 0x3FB999999999999Au, 0x4008000000000000u, 0x3FA1111111111111u); // 0.1 / 3 = 0.0333333333
    ExpectBinary("fdiv64", 0xFFF8000000012345u, 0x3FF0000000000000u, 0x7FF8000000000000u); // not a number / 1 = not a number
    ExpectBinary("fdiv64", 0x4000000000000000u, 0x3FB999999999999Au, 0x4034000000000000u); // 2 / 0.1 = 20
    // A divisor of zero, in every case the dividend and the two signs give.
    ExpectBinary("fdiv64", 0xBFF0000000000000u, 0x8000000000000000u, 0x7FF0000000000000u); // -1 / -0 = infinity
    ExpectBinary("fdiv64", 0x7FF0000000000000u, 0x0u, 0x7FF0000000000000u);                // infinity / 0 = infinity
    ExpectBinary("fdiv64", 0xFFF0000000000000u, 0x0u, 0xFFF0000000000000u);                // -infinity / 0 = -infinity
    ExpectBinary("fdiv64", 0x1u, 0x8000000000000000u, 0xFFF0000000000000u);                // 4.94065646e-324 / -0 = -infinity
    ExpectBinary("fdiv64", 0x8000000000000000u, 0x0u, 0x7FF8000000000000u);                // -0 / 0 = not a number
    ExpectBinary("fdiv64", 0x0u, 0x8000000000000000u, 0x7FF8000000000000u);                // 0 / -0 = not a number
    ExpectBinary("fdiv64", 0xFFF8000000012345u, 0x0u, 0x7FF8000000000000u);                // not a number / 0 = not a number
    ExpectBinary("fdiv64", 0x3FF0000000000000u, 0x7FF8000000000000u, 0x7FF8000000000000u); // 1 / not a number = not a number
  }

  TEST_METHOD(FSqrt32)
  {
    ExpectUnary("fsqrt32", 0x40800000u, 0x40000000u); // the square root of 4 = 2
    ExpectUnary("fsqrt32", 0x40000000u, 0x3FB504F3u); // the square root of 2 = 1.41421354
    ExpectUnary("fsqrt32", 0x0u, 0x0u);               // the square root of 0 = 0
    ExpectUnary("fsqrt32", 0x80000000u, 0x80000000u); // the square root of -0 = -0
    ExpectUnary("fsqrt32", 0xBF800000u, 0x7FC00000u); // the square root of -1 = not a number
    ExpectUnary("fsqrt32", 0x7F800000u, 0x7F800000u); // the square root of infinity = infinity
    ExpectUnary("fsqrt32", 0xFF800000u, 0x7FC00000u); // the square root of -infinity = not a number
    ExpectUnary("fsqrt32", 0x1u, 0x1A3504F3u);        // the square root of 1.40129846e-45 = 3.74339207e-23
    ExpectUnary("fsqrt32", 0x7F7FFFFFu, 0x5F7FFFFFu); // the square root of 3.40282347e+38 = 1.8446743e+19
    ExpectUnary("fsqrt32", 0xFFC12345u, 0x7FC00000u); // the square root of not a number = not a number
    ExpectUnary("fsqrt32", 0x7FA00000u, 0x7FC00000u); // the square root of not a number = not a number
    ExpectUnary("fsqrt32", 0x3E800000u, 0x3F000000u); // the square root of 0.25 = 0.5
    ExpectUnary("fsqrt32", 0x3F800001u, 0x3F800000u); // the square root of 1.00000012 = 1
    ExpectUnary("fsqrt32", 0x40400000u, 0x3FDDB3D7u); // the square root of 3 = 1.73205078
    ExpectUnary("fsqrt32", 0x800000u, 0x20000000u);   // the square root of 1.17549435e-38 = 1.08420217e-19
    ExpectUnary("fsqrt32", 0xDEADBEEF40800000u, 0x40000000u);
  }

  TEST_METHOD(FSqrt64)
  {
    ExpectUnary("fsqrt64", 0x4010000000000000u, 0x4000000000000000u); // the square root of 4 = 2
    ExpectUnary("fsqrt64", 0x4000000000000000u, 0x3FF6A09E667F3BCDu); // the square root of 2 = 1.41421356
    ExpectUnary("fsqrt64", 0x0u, 0x0u);                               // the square root of 0 = 0
    ExpectUnary("fsqrt64", 0x8000000000000000u, 0x8000000000000000u); // the square root of -0 = -0
    ExpectUnary("fsqrt64", 0xBFF0000000000000u, 0x7FF8000000000000u); // the square root of -1 = not a number
    ExpectUnary("fsqrt64", 0x7FF0000000000000u, 0x7FF0000000000000u); // the square root of infinity = infinity
    ExpectUnary("fsqrt64", 0xFFF0000000000000u, 0x7FF8000000000000u); // the square root of -infinity = not a number
    ExpectUnary("fsqrt64", 0x1u, 0x1E60000000000000u);                // the square root of 4.94065646e-324 = 2.22275875e-162
    ExpectUnary("fsqrt64", 0x7FEFFFFFFFFFFFFFu, 0x5FEFFFFFFFFFFFFFu); // the square root of 1.79769313e+308 = 1.34078079e+154
    ExpectUnary("fsqrt64", 0xFFF8000000012345u, 0x7FF8000000000000u); // the square root of not a number = not a number
    ExpectUnary("fsqrt64", 0x7FF4000000000000u, 0x7FF8000000000000u); // the square root of not a number = not a number
    ExpectUnary("fsqrt64", 0x3FD0000000000000u, 0x3FE0000000000000u); // the square root of 0.25 = 0.5
    ExpectUnary("fsqrt64", 0x3FF0000000000001u, 0x3FF0000000000000u); // the square root of 1 = 1
    ExpectUnary("fsqrt64", 0x4008000000000000u, 0x3FFBB67AE8584CAAu); // the square root of 3 = 1.73205081
    ExpectUnary("fsqrt64", 0x10000000000000u, 0x2000000000000000u);   // the square root of 2.22507386e-308 = 1.49166815e-154
  }

  // Comparing. When either number is not a number, `fne` gives 1 and the other three give 0.
  TEST_METHOD(FEq32)
  {
    ExpectBinary("feq32", 0x3F800000u, 0x3F800000u, 0x1u); // 1, 1
    ExpectBinary("feq32", 0x3F800000u, 0x40000000u, 0x0u); // 1, 2
    ExpectBinary("feq32", 0x40000000u, 0x3F800000u, 0x0u); // 2, 1
    ExpectBinary("feq32", 0x0u, 0x80000000u, 0x1u);        // 0, -0
    ExpectBinary("feq32", 0x80000000u, 0x0u, 0x1u);        // -0, 0
    ExpectBinary("feq32", 0x7FC00000u, 0x7FC00000u, 0x0u); // not a number, not a number
    ExpectBinary("feq32", 0x7FC00000u, 0x3F800000u, 0x0u); // not a number, 1
    ExpectBinary("feq32", 0x3F800000u, 0xFFC12345u, 0x0u); // 1, not a number
    ExpectBinary("feq32", 0xFF800000u, 0x7F800000u, 0x0u); // -infinity, infinity
    ExpectBinary("feq32", 0x7F800000u, 0x7F800000u, 0x1u); // infinity, infinity
    ExpectBinary("feq32", 0x1u, 0x0u, 0x0u);               // 1.40129846e-45, 0
    ExpectBinary("feq32", 0xBF800000u, 0x1u, 0x0u);        // -1, 1.40129846e-45
    ExpectBinary("feq32", 0xFF800000u, 0xFF7FFFFFu, 0x0u); // -infinity, -3.40282347e+38
    ExpectBinary("feq32", 0xDEADBEEF3F800000u, 0xCAFEF00D3F800000u, 0x1u);
  }

  TEST_METHOD(FEq64)
  {
    ExpectBinary("feq64", 0x3FF0000000000000u, 0x3FF0000000000000u, 0x1u); // 1, 1
    ExpectBinary("feq64", 0x3FF0000000000000u, 0x4000000000000000u, 0x0u); // 1, 2
    ExpectBinary("feq64", 0x4000000000000000u, 0x3FF0000000000000u, 0x0u); // 2, 1
    ExpectBinary("feq64", 0x0u, 0x8000000000000000u, 0x1u);                // 0, -0
    ExpectBinary("feq64", 0x8000000000000000u, 0x0u, 0x1u);                // -0, 0
    ExpectBinary("feq64", 0x7FF8000000000000u, 0x7FF8000000000000u, 0x0u); // not a number, not a number
    ExpectBinary("feq64", 0x7FF8000000000000u, 0x3FF0000000000000u, 0x0u); // not a number, 1
    ExpectBinary("feq64", 0x3FF0000000000000u, 0xFFF8000000012345u, 0x0u); // 1, not a number
    ExpectBinary("feq64", 0xFFF0000000000000u, 0x7FF0000000000000u, 0x0u); // -infinity, infinity
    ExpectBinary("feq64", 0x7FF0000000000000u, 0x7FF0000000000000u, 0x1u); // infinity, infinity
    ExpectBinary("feq64", 0x1u, 0x0u, 0x0u);                               // 4.94065646e-324, 0
    ExpectBinary("feq64", 0xBFF0000000000000u, 0x1u, 0x0u);                // -1, 4.94065646e-324
    ExpectBinary("feq64", 0xFFF0000000000000u, 0xFFEFFFFFFFFFFFFFu, 0x0u); // -infinity, -1.79769313e+308
  }

  TEST_METHOD(FNe32)
  {
    ExpectBinary("fne32", 0x3F800000u, 0x3F800000u, 0x0u); // 1, 1
    ExpectBinary("fne32", 0x3F800000u, 0x40000000u, 0x1u); // 1, 2
    ExpectBinary("fne32", 0x40000000u, 0x3F800000u, 0x1u); // 2, 1
    ExpectBinary("fne32", 0x0u, 0x80000000u, 0x0u);        // 0, -0
    ExpectBinary("fne32", 0x80000000u, 0x0u, 0x0u);        // -0, 0
    ExpectBinary("fne32", 0x7FC00000u, 0x7FC00000u, 0x1u); // not a number, not a number
    ExpectBinary("fne32", 0x7FC00000u, 0x3F800000u, 0x1u); // not a number, 1
    ExpectBinary("fne32", 0x3F800000u, 0xFFC12345u, 0x1u); // 1, not a number
    ExpectBinary("fne32", 0xFF800000u, 0x7F800000u, 0x1u); // -infinity, infinity
    ExpectBinary("fne32", 0x7F800000u, 0x7F800000u, 0x0u); // infinity, infinity
    ExpectBinary("fne32", 0x1u, 0x0u, 0x1u);               // 1.40129846e-45, 0
    ExpectBinary("fne32", 0xBF800000u, 0x1u, 0x1u);        // -1, 1.40129846e-45
    ExpectBinary("fne32", 0xFF800000u, 0xFF7FFFFFu, 0x1u); // -infinity, -3.40282347e+38
    ExpectBinary("fne32", 0xDEADBEEF3F800000u, 0xCAFEF00D3F800000u, 0x0u);
  }

  TEST_METHOD(FNe64)
  {
    ExpectBinary("fne64", 0x3FF0000000000000u, 0x3FF0000000000000u, 0x0u); // 1, 1
    ExpectBinary("fne64", 0x3FF0000000000000u, 0x4000000000000000u, 0x1u); // 1, 2
    ExpectBinary("fne64", 0x4000000000000000u, 0x3FF0000000000000u, 0x1u); // 2, 1
    ExpectBinary("fne64", 0x0u, 0x8000000000000000u, 0x0u);                // 0, -0
    ExpectBinary("fne64", 0x8000000000000000u, 0x0u, 0x0u);                // -0, 0
    ExpectBinary("fne64", 0x7FF8000000000000u, 0x7FF8000000000000u, 0x1u); // not a number, not a number
    ExpectBinary("fne64", 0x7FF8000000000000u, 0x3FF0000000000000u, 0x1u); // not a number, 1
    ExpectBinary("fne64", 0x3FF0000000000000u, 0xFFF8000000012345u, 0x1u); // 1, not a number
    ExpectBinary("fne64", 0xFFF0000000000000u, 0x7FF0000000000000u, 0x1u); // -infinity, infinity
    ExpectBinary("fne64", 0x7FF0000000000000u, 0x7FF0000000000000u, 0x0u); // infinity, infinity
    ExpectBinary("fne64", 0x1u, 0x0u, 0x1u);                               // 4.94065646e-324, 0
    ExpectBinary("fne64", 0xBFF0000000000000u, 0x1u, 0x1u);                // -1, 4.94065646e-324
    ExpectBinary("fne64", 0xFFF0000000000000u, 0xFFEFFFFFFFFFFFFFu, 0x1u); // -infinity, -1.79769313e+308
  }

  TEST_METHOD(FLt32)
  {
    ExpectBinary("flt32", 0x3F800000u, 0x3F800000u, 0x0u); // 1, 1
    ExpectBinary("flt32", 0x3F800000u, 0x40000000u, 0x1u); // 1, 2
    ExpectBinary("flt32", 0x40000000u, 0x3F800000u, 0x0u); // 2, 1
    ExpectBinary("flt32", 0x0u, 0x80000000u, 0x0u);        // 0, -0
    ExpectBinary("flt32", 0x80000000u, 0x0u, 0x0u);        // -0, 0
    ExpectBinary("flt32", 0x7FC00000u, 0x7FC00000u, 0x0u); // not a number, not a number
    ExpectBinary("flt32", 0x7FC00000u, 0x3F800000u, 0x0u); // not a number, 1
    ExpectBinary("flt32", 0x3F800000u, 0xFFC12345u, 0x0u); // 1, not a number
    ExpectBinary("flt32", 0xFF800000u, 0x7F800000u, 0x1u); // -infinity, infinity
    ExpectBinary("flt32", 0x7F800000u, 0x7F800000u, 0x0u); // infinity, infinity
    ExpectBinary("flt32", 0x1u, 0x0u, 0x0u);               // 1.40129846e-45, 0
    ExpectBinary("flt32", 0xBF800000u, 0x1u, 0x1u);        // -1, 1.40129846e-45
    ExpectBinary("flt32", 0xFF800000u, 0xFF7FFFFFu, 0x1u); // -infinity, -3.40282347e+38
    ExpectBinary("flt32", 0xDEADBEEF3F800000u, 0xCAFEF00D3F800000u, 0x0u);
  }

  TEST_METHOD(FLt64)
  {
    ExpectBinary("flt64", 0x3FF0000000000000u, 0x3FF0000000000000u, 0x0u); // 1, 1
    ExpectBinary("flt64", 0x3FF0000000000000u, 0x4000000000000000u, 0x1u); // 1, 2
    ExpectBinary("flt64", 0x4000000000000000u, 0x3FF0000000000000u, 0x0u); // 2, 1
    ExpectBinary("flt64", 0x0u, 0x8000000000000000u, 0x0u);                // 0, -0
    ExpectBinary("flt64", 0x8000000000000000u, 0x0u, 0x0u);                // -0, 0
    ExpectBinary("flt64", 0x7FF8000000000000u, 0x7FF8000000000000u, 0x0u); // not a number, not a number
    ExpectBinary("flt64", 0x7FF8000000000000u, 0x3FF0000000000000u, 0x0u); // not a number, 1
    ExpectBinary("flt64", 0x3FF0000000000000u, 0xFFF8000000012345u, 0x0u); // 1, not a number
    ExpectBinary("flt64", 0xFFF0000000000000u, 0x7FF0000000000000u, 0x1u); // -infinity, infinity
    ExpectBinary("flt64", 0x7FF0000000000000u, 0x7FF0000000000000u, 0x0u); // infinity, infinity
    ExpectBinary("flt64", 0x1u, 0x0u, 0x0u);                               // 4.94065646e-324, 0
    ExpectBinary("flt64", 0xBFF0000000000000u, 0x1u, 0x1u);                // -1, 4.94065646e-324
    ExpectBinary("flt64", 0xFFF0000000000000u, 0xFFEFFFFFFFFFFFFFu, 0x1u); // -infinity, -1.79769313e+308
  }

  TEST_METHOD(FLe32)
  {
    ExpectBinary("fle32", 0x3F800000u, 0x3F800000u, 0x1u); // 1, 1
    ExpectBinary("fle32", 0x3F800000u, 0x40000000u, 0x1u); // 1, 2
    ExpectBinary("fle32", 0x40000000u, 0x3F800000u, 0x0u); // 2, 1
    ExpectBinary("fle32", 0x0u, 0x80000000u, 0x1u);        // 0, -0
    ExpectBinary("fle32", 0x80000000u, 0x0u, 0x1u);        // -0, 0
    ExpectBinary("fle32", 0x7FC00000u, 0x7FC00000u, 0x0u); // not a number, not a number
    ExpectBinary("fle32", 0x7FC00000u, 0x3F800000u, 0x0u); // not a number, 1
    ExpectBinary("fle32", 0x3F800000u, 0xFFC12345u, 0x0u); // 1, not a number
    ExpectBinary("fle32", 0xFF800000u, 0x7F800000u, 0x1u); // -infinity, infinity
    ExpectBinary("fle32", 0x7F800000u, 0x7F800000u, 0x1u); // infinity, infinity
    ExpectBinary("fle32", 0x1u, 0x0u, 0x0u);               // 1.40129846e-45, 0
    ExpectBinary("fle32", 0xBF800000u, 0x1u, 0x1u);        // -1, 1.40129846e-45
    ExpectBinary("fle32", 0xFF800000u, 0xFF7FFFFFu, 0x1u); // -infinity, -3.40282347e+38
    ExpectBinary("fle32", 0xDEADBEEF3F800000u, 0xCAFEF00D3F800000u, 0x1u);
  }

  TEST_METHOD(FLe64)
  {
    ExpectBinary("fle64", 0x3FF0000000000000u, 0x3FF0000000000000u, 0x1u); // 1, 1
    ExpectBinary("fle64", 0x3FF0000000000000u, 0x4000000000000000u, 0x1u); // 1, 2
    ExpectBinary("fle64", 0x4000000000000000u, 0x3FF0000000000000u, 0x0u); // 2, 1
    ExpectBinary("fle64", 0x0u, 0x8000000000000000u, 0x1u);                // 0, -0
    ExpectBinary("fle64", 0x8000000000000000u, 0x0u, 0x1u);                // -0, 0
    ExpectBinary("fle64", 0x7FF8000000000000u, 0x7FF8000000000000u, 0x0u); // not a number, not a number
    ExpectBinary("fle64", 0x7FF8000000000000u, 0x3FF0000000000000u, 0x0u); // not a number, 1
    ExpectBinary("fle64", 0x3FF0000000000000u, 0xFFF8000000012345u, 0x0u); // 1, not a number
    ExpectBinary("fle64", 0xFFF0000000000000u, 0x7FF0000000000000u, 0x1u); // -infinity, infinity
    ExpectBinary("fle64", 0x7FF0000000000000u, 0x7FF0000000000000u, 0x1u); // infinity, infinity
    ExpectBinary("fle64", 0x1u, 0x0u, 0x0u);                               // 4.94065646e-324, 0
    ExpectBinary("fle64", 0xBFF0000000000000u, 0x1u, 0x1u);                // -1, 4.94065646e-324
    ExpectBinary("fle64", 0xFFF0000000000000u, 0xFFEFFFFFFFFFFFFFu, 0x1u); // -infinity, -1.79769313e+308
  }

  // Between the two formats.
  TEST_METHOD(F32To64)
  {
    ExpectUnary("f32to64", 0x3F800000u, 0x3FF0000000000000u); // 1
    ExpectUnary("f32to64", 0x3DCCCCCDu, 0x3FB99999A0000000u); // 0.100000001
    ExpectUnary("f32to64", 0x1u, 0x36A0000000000000u);        // 1.40129846e-45
    ExpectUnary("f32to64", 0x7F7FFFFFu, 0x47EFFFFFE0000000u); // 3.40282347e+38
    ExpectUnary("f32to64", 0x7F800000u, 0x7FF0000000000000u); // infinity
    ExpectUnary("f32to64", 0xFF800000u, 0xFFF0000000000000u); // -infinity
    ExpectUnary("f32to64", 0x80000000u, 0x8000000000000000u); // -0
    ExpectUnary("f32to64", 0x0u, 0x0u);                       // 0
    ExpectUnary("f32to64", 0xFFC12345u, 0x7FF8000000000000u); // not a number
    ExpectUnary("f32to64", 0x7FA00000u, 0x7FF8000000000000u); // not a number
    ExpectUnary("f32to64", 0x7FC00000u, 0x7FF8000000000000u); // not a number
    ExpectUnary("f32to64", 0xBF800000u, 0xBFF0000000000000u); // -1
    ExpectUnary("f32to64", 0xDEADBEEF3F800000u, 0x3FF0000000000000u);
  }

  TEST_METHOD(F64To32)
  {
    // Rounded once, to nearest with ties to even; a number too large for binary32 is infinity.
    ExpectUnary("f64to32", 0x3FF8000000000000u, 0x3FC00000u); // 1.5 = 1.5
    ExpectUnary("f64to32", 0x3FB999999999999Au, 0x3DCCCCCDu); // 0.1 = 0.100000001
    ExpectUnary("f64to32", 0x483D6329F1C35CA5u, 0x7F800000u); // 1e+40 = infinity
    ExpectUnary("f64to32", 0xC83D6329F1C35CA5u, 0xFF800000u); // -1e+40 = -infinity
    ExpectUnary("f64to32", 0x7FEFFFFFFFFFFFFFu, 0x7F800000u); // 1.79769313e+308 = infinity
    ExpectUnary("f64to32", 0xFFEFFFFFFFFFFFFFu, 0xFF800000u); // -1.79769313e+308 = -infinity
    ExpectUnary("f64to32", 0x47EFFFFFF0000000u, 0x7F800000u); // 3.40282357e+38 = infinity
    ExpectUnary("f64to32", 0x47EFFFFFEFFFFFFFu, 0x7F7FFFFFu); // 3.40282357e+38 = 3.40282347e+38
    ExpectUnary("f64to32", 0xC7EFFFFFF0000000u, 0xFF800000u); // -3.40282357e+38 = -infinity
    ExpectUnary("f64to32", 0x358DEE7A4AD4B81Fu, 0x0u);        // 1e-50 = 0
    ExpectUnary("f64to32", 0xB58DEE7A4AD4B81Fu, 0x80000000u); // -1e-50 = -0
    ExpectUnary("f64to32", 0x37A16C262777579Cu, 0x116C2u);    // 1e-40 = 9.9999461e-41
    ExpectUnary("f64to32", 0x3FF0000010000000u, 0x3F800000u); // 1.00000006 = 1
    ExpectUnary("f64to32", 0x3FF0000030000000u, 0x3F800002u); // 1.00000018 = 1.00000024
    ExpectUnary("f64to32", 0x3FF0000010000001u, 0x3F800001u); // 1.00000006 = 1.00000012
    ExpectUnary("f64to32", 0x3690000000000000u, 0x0u);        // 7.00649232e-46 = 0
    ExpectUnary("f64to32", 0x3690000000000001u, 0x1u);        // 7.00649232e-46 = 1.40129846e-45
    ExpectUnary("f64to32", 0x36A8000000000000u, 0x2u);        // 2.1019477e-45 = 2.80259693e-45
    ExpectUnary("f64to32", 0x7FF0000000000000u, 0x7F800000u); // infinity = infinity
    ExpectUnary("f64to32", 0xFFF0000000000000u, 0xFF800000u); // -infinity = -infinity
    ExpectUnary("f64to32", 0x8000000000000000u, 0x80000000u); // -0 = -0
    ExpectUnary("f64to32", 0xFFF8000000012345u, 0x7FC00000u); // not a number = not a number
    ExpectUnary("f64to32", 0x7FF4000000000000u, 0x7FC00000u); // not a number = not a number
  }

  // An integer as a floating-point number, rounded once.
  TEST_METHOD(I32SToF32)
  {
    // Above 2 to the power of 24 not every integer is a binary32 number, and a tie goes to the even one.
    ExpectUnary("i32stof32", 0x0u, 0x0u);                       // 0 = 0
    ExpectUnary("i32stof32", 0x1u, 0x3F800000u);                // 1 = 1
    ExpectUnary("i32stof32", 0xFFFFFFFFu, 0xBF800000u);         // -1 = -1
    ExpectUnary("i32stof32", 0x1000000u, 0x4B800000u);          // 16777216 = 16777216
    ExpectUnary("i32stof32", 0x1000001u, 0x4B800000u);          // 16777217 = 16777216
    ExpectUnary("i32stof32", 0x1000003u, 0x4B800002u);          // 16777219 = 16777220
    ExpectUnary("i32stof32", 0x7FFFFFFFu, 0x4F000000u);         // 2147483647 = 2.14748365e+09
    ExpectUnary("i32stof32", 0x80000000u, 0xCF000000u);         // -2147483648 = -2.14748365e+09
    ExpectUnary("i32stof32", 0x80000001u, 0xCF000000u);         // -2147483647 = -2.14748365e+09
    ExpectUnary("i32stof32", 0xFFFFFF7Fu, 0xC3010000u);         // -129 = -129
    ExpectUnary("i32stof32", 0xFFFFFF80u, 0xC3000000u);         // -128 = -128
    ExpectUnary("i32stof32", 0xDEADBEEF00000002u, 0x40000000u); // 2 = 2
    ExpectUnary("i32stof32", 0x75BCD15u, 0x4CEB79A3u);          // 123456789 = 123456792
  }

  TEST_METHOD(I32UToF32)
  {
    ExpectUnary("i32utof32", 0x0u, 0x0u);                       // 0 = 0
    ExpectUnary("i32utof32", 0x1u, 0x3F800000u);                // 1 = 1
    ExpectUnary("i32utof32", 0xFFFFFFFFu, 0x4F800000u);         // 4294967295 = 4.2949673e+09
    ExpectUnary("i32utof32", 0x1000000u, 0x4B800000u);          // 16777216 = 16777216
    ExpectUnary("i32utof32", 0x1000001u, 0x4B800000u);          // 16777217 = 16777216
    ExpectUnary("i32utof32", 0x1000003u, 0x4B800002u);          // 16777219 = 16777220
    ExpectUnary("i32utof32", 0x7FFFFFFFu, 0x4F000000u);         // 2147483647 = 2.14748365e+09
    ExpectUnary("i32utof32", 0x80000000u, 0x4F000000u);         // 2147483648 = 2.14748365e+09
    ExpectUnary("i32utof32", 0x80000001u, 0x4F000000u);         // 2147483649 = 2.14748365e+09
    ExpectUnary("i32utof32", 0xFFFFFF7Fu, 0x4F7FFFFFu);         // 4294967167 = 4.29496704e+09
    ExpectUnary("i32utof32", 0xFFFFFF80u, 0x4F800000u);         // 4294967168 = 4.2949673e+09
    ExpectUnary("i32utof32", 0xDEADBEEF00000002u, 0x40000000u); // 2 = 2
    ExpectUnary("i32utof32", 0x75BCD15u, 0x4CEB79A3u);          // 123456789 = 123456792
  }

  TEST_METHOD(I64SToF32)
  {
    // Rounded once: going through binary64 first would round some of these the other way.
    ExpectUnary("i64stof32", 0x0u, 0x0u);                       // 0 = 0
    ExpectUnary("i64stof32", 0x1u, 0x3F800000u);                // 1 = 1
    ExpectUnary("i64stof32", 0xFFFFFFFFFFFFFFFFu, 0xBF800000u); // -1 = -1
    ExpectUnary("i64stof32", 0x1000001u, 0x4B800000u);          // 16777217 = 16777216
    ExpectUnary("i64stof32", 0x1000003u, 0x4B800002u);          // 16777219 = 16777220
    ExpectUnary("i64stof32", 0x40000040000001u, 0x5A800001u);   // 18014399583223809 = 1.80144007e+16
    ExpectUnary("i64stof32", 0x40000040000000u, 0x5A800000u);   // 18014399583223808 = 1.80143985e+16
    ExpectUnary("i64stof32", 0x20000000000001u, 0x5A000000u);   // 9007199254740993 = 9.00719925e+15
    ExpectUnary("i64stof32", 0x20000000000003u, 0x5A000000u);   // 9007199254740995 = 9.00719925e+15
    ExpectUnary("i64stof32", 0x7FFFFFFFFFFFFFFFu, 0x5F000000u); // 9223372036854775807 = 9.22337204e+18
    ExpectUnary("i64stof32", 0x8000000000000000u, 0xDF000000u); // -9223372036854775808 = -9.22337204e+18
    ExpectUnary("i64stof32", 0x8000008000000000u, 0xDEFFFFFFu); // -9223371487098961920 = -9.22337149e+18
    ExpectUnary("i64stof32", 0x8000008000000001u, 0xDEFFFFFFu); // -9223371487098961919 = -9.22337149e+18
    ExpectUnary("i64stof32", 0x8000018000000000u, 0xDEFFFFFDu); // -9223370387587334144 = -9.22337039e+18
    ExpectUnary("i64stof32", 0x8000000000000400u, 0xDF000000u); // -9223372036854774784 = -9.22337204e+18
    ExpectUnary("i64stof32", 0x8000000000000401u, 0xDF000000u); // -9223372036854774783 = -9.22337204e+18
    ExpectUnary("i64stof32", 0x8000000000000C00u, 0xDF000000u); // -9223372036854772736 = -9.22337204e+18
    ExpectUnary("i64stof32", 0xFFFFFFFFFFFFFBFFu, 0xC4802000u); // -1025 = -1025
    ExpectUnary("i64stof32", 0xFFFFFFFFFFFFFC00u, 0xC4800000u); // -1024 = -1024
    ExpectUnary("i64stof32", 0xFFFFFF7FFFFFFFFFu, 0xD3000000u); // -549755813889 = -5.49755814e+11
    ExpectUnary("i64stof32", 0xFFFFFF8000000000u, 0xD3000000u); // -549755813888 = -5.49755814e+11
    ExpectUnary("i64stof32", 0xFFFFFFFFu, 0x4F800000u);         // 4294967295 = 4.2949673e+09
    ExpectUnary("i64stof32", 0x112210F47DE98115u, 0x5D891088u); // 1234567890123456789 = 1.23456794e+18
  }

  TEST_METHOD(I64UToF32)
  {
    // From 2 to the power of 63 up, where the processor has no conversion of its own to lean on.
    ExpectUnary("i64utof32", 0x0u, 0x0u);                       // 0 = 0
    ExpectUnary("i64utof32", 0x1u, 0x3F800000u);                // 1 = 1
    ExpectUnary("i64utof32", 0xFFFFFFFFFFFFFFFFu, 0x5F800000u); // 18446744073709551615 = 1.84467441e+19
    ExpectUnary("i64utof32", 0x1000001u, 0x4B800000u);          // 16777217 = 16777216
    ExpectUnary("i64utof32", 0x1000003u, 0x4B800002u);          // 16777219 = 16777220
    ExpectUnary("i64utof32", 0x40000040000001u, 0x5A800001u);   // 18014399583223809 = 1.80144007e+16
    ExpectUnary("i64utof32", 0x40000040000000u, 0x5A800000u);   // 18014399583223808 = 1.80143985e+16
    ExpectUnary("i64utof32", 0x20000000000001u, 0x5A000000u);   // 9007199254740993 = 9.00719925e+15
    ExpectUnary("i64utof32", 0x20000000000003u, 0x5A000000u);   // 9007199254740995 = 9.00719925e+15
    ExpectUnary("i64utof32", 0x7FFFFFFFFFFFFFFFu, 0x5F000000u); // 9223372036854775807 = 9.22337204e+18
    ExpectUnary("i64utof32", 0x8000000000000000u, 0x5F000000u); // 9223372036854775808 = 9.22337204e+18
    ExpectUnary("i64utof32", 0x8000008000000000u, 0x5F000000u); // 9223372586610589696 = 9.22337204e+18
    ExpectUnary("i64utof32", 0x8000008000000001u, 0x5F000001u); // 9223372586610589697 = 9.22337314e+18
    ExpectUnary("i64utof32", 0x8000018000000000u, 0x5F000002u); // 9223373686122217472 = 9.22337424e+18
    ExpectUnary("i64utof32", 0x8000000000000400u, 0x5F000000u); // 9223372036854776832 = 9.22337204e+18
    ExpectUnary("i64utof32", 0x8000000000000401u, 0x5F000000u); // 9223372036854776833 = 9.22337204e+18
    ExpectUnary("i64utof32", 0x8000000000000C00u, 0x5F000000u); // 9223372036854778880 = 9.22337204e+18
    ExpectUnary("i64utof32", 0xFFFFFFFFFFFFFBFFu, 0x5F800000u); // 18446744073709550591 = 1.84467441e+19
    ExpectUnary("i64utof32", 0xFFFFFFFFFFFFFC00u, 0x5F800000u); // 18446744073709550592 = 1.84467441e+19
    ExpectUnary("i64utof32", 0xFFFFFF7FFFFFFFFFu, 0x5F7FFFFFu); // 18446743523953737727 = 1.8446743e+19
    ExpectUnary("i64utof32", 0xFFFFFF8000000000u, 0x5F800000u); // 18446743523953737728 = 1.84467441e+19
    ExpectUnary("i64utof32", 0xFFFFFFFFu, 0x4F800000u);         // 4294967295 = 4.2949673e+09
    ExpectUnary("i64utof32", 0x112210F47DE98115u, 0x5D891088u); // 1234567890123456789 = 1.23456794e+18
  }

  TEST_METHOD(I32SToF64)
  {
    // Every 32-bit integer is a binary64 number.
    ExpectUnary("i32stof64", 0x0u, 0x0u);                               // 0 = 0
    ExpectUnary("i32stof64", 0x1u, 0x3FF0000000000000u);                // 1 = 1
    ExpectUnary("i32stof64", 0xFFFFFFFFu, 0xBFF0000000000000u);         // -1 = -1
    ExpectUnary("i32stof64", 0x1000000u, 0x4170000000000000u);          // 16777216 = 16777216
    ExpectUnary("i32stof64", 0x1000001u, 0x4170000010000000u);          // 16777217 = 16777217
    ExpectUnary("i32stof64", 0x1000003u, 0x4170000030000000u);          // 16777219 = 16777219
    ExpectUnary("i32stof64", 0x7FFFFFFFu, 0x41DFFFFFFFC00000u);         // 2147483647 = 2.14748365e+09
    ExpectUnary("i32stof64", 0x80000000u, 0xC1E0000000000000u);         // -2147483648 = -2.14748365e+09
    ExpectUnary("i32stof64", 0x80000001u, 0xC1DFFFFFFFC00000u);         // -2147483647 = -2.14748365e+09
    ExpectUnary("i32stof64", 0xFFFFFF7Fu, 0xC060200000000000u);         // -129 = -129
    ExpectUnary("i32stof64", 0xFFFFFF80u, 0xC060000000000000u);         // -128 = -128
    ExpectUnary("i32stof64", 0xDEADBEEF00000002u, 0x4000000000000000u); // 2 = 2
    ExpectUnary("i32stof64", 0x75BCD15u, 0x419D6F3454000000u);          // 123456789 = 123456789
  }

  TEST_METHOD(I32UToF64)
  {
    ExpectUnary("i32utof64", 0x0u, 0x0u);                               // 0 = 0
    ExpectUnary("i32utof64", 0x1u, 0x3FF0000000000000u);                // 1 = 1
    ExpectUnary("i32utof64", 0xFFFFFFFFu, 0x41EFFFFFFFE00000u);         // 4294967295 = 4.2949673e+09
    ExpectUnary("i32utof64", 0x1000000u, 0x4170000000000000u);          // 16777216 = 16777216
    ExpectUnary("i32utof64", 0x1000001u, 0x4170000010000000u);          // 16777217 = 16777217
    ExpectUnary("i32utof64", 0x1000003u, 0x4170000030000000u);          // 16777219 = 16777219
    ExpectUnary("i32utof64", 0x7FFFFFFFu, 0x41DFFFFFFFC00000u);         // 2147483647 = 2.14748365e+09
    ExpectUnary("i32utof64", 0x80000000u, 0x41E0000000000000u);         // 2147483648 = 2.14748365e+09
    ExpectUnary("i32utof64", 0x80000001u, 0x41E0000000200000u);         // 2147483649 = 2.14748365e+09
    ExpectUnary("i32utof64", 0xFFFFFF7Fu, 0x41EFFFFFEFE00000u);         // 4294967167 = 4.29496717e+09
    ExpectUnary("i32utof64", 0xFFFFFF80u, 0x41EFFFFFF0000000u);         // 4294967168 = 4.29496717e+09
    ExpectUnary("i32utof64", 0xDEADBEEF00000002u, 0x4000000000000000u); // 2 = 2
    ExpectUnary("i32utof64", 0x75BCD15u, 0x419D6F3454000000u);          // 123456789 = 123456789
  }

  TEST_METHOD(I64SToF64)
  {
    ExpectUnary("i64stof64", 0x0u, 0x0u);                               // 0 = 0
    ExpectUnary("i64stof64", 0x1u, 0x3FF0000000000000u);                // 1 = 1
    ExpectUnary("i64stof64", 0xFFFFFFFFFFFFFFFFu, 0xBFF0000000000000u); // -1 = -1
    ExpectUnary("i64stof64", 0x1000001u, 0x4170000010000000u);          // 16777217 = 16777217
    ExpectUnary("i64stof64", 0x1000003u, 0x4170000030000000u);          // 16777219 = 16777219
    ExpectUnary("i64stof64", 0x40000040000001u, 0x4350000010000000u);   // 18014399583223809 = 1.80143996e+16
    ExpectUnary("i64stof64", 0x40000040000000u, 0x4350000010000000u);   // 18014399583223808 = 1.80143996e+16
    ExpectUnary("i64stof64", 0x20000000000001u, 0x4340000000000000u);   // 9007199254740993 = 9.00719925e+15
    ExpectUnary("i64stof64", 0x20000000000003u, 0x4340000000000002u);   // 9007199254740995 = 9.00719925e+15
    ExpectUnary("i64stof64", 0x7FFFFFFFFFFFFFFFu, 0x43E0000000000000u); // 9223372036854775807 = 9.22337204e+18
    ExpectUnary("i64stof64", 0x8000000000000000u, 0xC3E0000000000000u); // -9223372036854775808 = -9.22337204e+18
    ExpectUnary("i64stof64", 0x8000008000000000u, 0xC3DFFFFFE0000000u); // -9223371487098961920 = -9.22337149e+18
    ExpectUnary("i64stof64", 0x8000008000000001u, 0xC3DFFFFFE0000000u); // -9223371487098961919 = -9.22337149e+18
    ExpectUnary("i64stof64", 0x8000018000000000u, 0xC3DFFFFFA0000000u); // -9223370387587334144 = -9.22337039e+18
    ExpectUnary("i64stof64", 0x8000000000000400u, 0xC3DFFFFFFFFFFFFFu); // -9223372036854774784 = -9.22337204e+18
    ExpectUnary("i64stof64", 0x8000000000000401u, 0xC3DFFFFFFFFFFFFFu); // -9223372036854774783 = -9.22337204e+18
    ExpectUnary("i64stof64", 0x8000000000000C00u, 0xC3DFFFFFFFFFFFFDu); // -9223372036854772736 = -9.22337204e+18
    ExpectUnary("i64stof64", 0xFFFFFFFFFFFFFBFFu, 0xC090040000000000u); // -1025 = -1025
    ExpectUnary("i64stof64", 0xFFFFFFFFFFFFFC00u, 0xC090000000000000u); // -1024 = -1024
    ExpectUnary("i64stof64", 0xFFFFFF7FFFFFFFFFu, 0xC260000000002000u); // -549755813889 = -5.49755814e+11
    ExpectUnary("i64stof64", 0xFFFFFF8000000000u, 0xC260000000000000u); // -549755813888 = -5.49755814e+11
    ExpectUnary("i64stof64", 0xFFFFFFFFu, 0x41EFFFFFFFE00000u);         // 4294967295 = 4.2949673e+09
    ExpectUnary("i64stof64", 0x112210F47DE98115u, 0x43B12210F47DE981u); // 1234567890123456789 = 1.23456789e+18
  }

  TEST_METHOD(I64UToF64)
  {
    ExpectUnary("i64utof64", 0x0u, 0x0u);                               // 0 = 0
    ExpectUnary("i64utof64", 0x1u, 0x3FF0000000000000u);                // 1 = 1
    ExpectUnary("i64utof64", 0xFFFFFFFFFFFFFFFFu, 0x43F0000000000000u); // 18446744073709551615 = 1.84467441e+19
    ExpectUnary("i64utof64", 0x1000001u, 0x4170000010000000u);          // 16777217 = 16777217
    ExpectUnary("i64utof64", 0x1000003u, 0x4170000030000000u);          // 16777219 = 16777219
    ExpectUnary("i64utof64", 0x40000040000001u, 0x4350000010000000u);   // 18014399583223809 = 1.80143996e+16
    ExpectUnary("i64utof64", 0x40000040000000u, 0x4350000010000000u);   // 18014399583223808 = 1.80143996e+16
    ExpectUnary("i64utof64", 0x20000000000001u, 0x4340000000000000u);   // 9007199254740993 = 9.00719925e+15
    ExpectUnary("i64utof64", 0x20000000000003u, 0x4340000000000002u);   // 9007199254740995 = 9.00719925e+15
    ExpectUnary("i64utof64", 0x7FFFFFFFFFFFFFFFu, 0x43E0000000000000u); // 9223372036854775807 = 9.22337204e+18
    ExpectUnary("i64utof64", 0x8000000000000000u, 0x43E0000000000000u); // 9223372036854775808 = 9.22337204e+18
    ExpectUnary("i64utof64", 0x8000008000000000u, 0x43E0000010000000u); // 9223372586610589696 = 9.22337259e+18
    ExpectUnary("i64utof64", 0x8000008000000001u, 0x43E0000010000000u); // 9223372586610589697 = 9.22337259e+18
    ExpectUnary("i64utof64", 0x8000018000000000u, 0x43E0000030000000u); // 9223373686122217472 = 9.22337369e+18
    ExpectUnary("i64utof64", 0x8000000000000400u, 0x43E0000000000000u); // 9223372036854776832 = 9.22337204e+18
    ExpectUnary("i64utof64", 0x8000000000000401u, 0x43E0000000000001u); // 9223372036854776833 = 9.22337204e+18
    ExpectUnary("i64utof64", 0x8000000000000C00u, 0x43E0000000000002u); // 9223372036854778880 = 9.22337204e+18
    ExpectUnary("i64utof64", 0xFFFFFFFFFFFFFBFFu, 0x43EFFFFFFFFFFFFFu); // 18446744073709550591 = 1.84467441e+19
    ExpectUnary("i64utof64", 0xFFFFFFFFFFFFFC00u, 0x43F0000000000000u); // 18446744073709550592 = 1.84467441e+19
    ExpectUnary("i64utof64", 0xFFFFFF7FFFFFFFFFu, 0x43EFFFFFF0000000u); // 18446743523953737727 = 1.84467435e+19
    ExpectUnary("i64utof64", 0xFFFFFF8000000000u, 0x43EFFFFFF0000000u); // 18446743523953737728 = 1.84467435e+19
    ExpectUnary("i64utof64", 0xFFFFFFFFu, 0x41EFFFFFFFE00000u);         // 4294967295 = 4.2949673e+09
    ExpectUnary("i64utof64", 0x112210F47DE98115u, 0x43B12210F47DE981u); // 1234567890123456789 = 1.23456789e+18
  }

  // A floating-point number as an integer: rounded towards zero, saturating, and zero for one that is not a number.
  TEST_METHOD(F32ToI32S)
  {
    ExpectUnary("f32toi32s", 0x0u, 0x0u);                // 0
    ExpectUnary("f32toi32s", 0x80000000u, 0x0u);         // -0
    ExpectUnary("f32toi32s", 0x3FF33333u, 0x1u);         // 1.89999998
    ExpectUnary("f32toi32s", 0xBFF33333u, 0xFFFFFFFFu);  // -1.89999998
    ExpectUnary("f32toi32s", 0x3F000000u, 0x0u);         // 0.5
    ExpectUnary("f32toi32s", 0xBF000000u, 0x0u);         // -0.5
    ExpectUnary("f32toi32s", 0xBF800000u, 0xFFFFFFFFu);  // -1
    ExpectUnary("f32toi32s", 0x4EFFFFFFu, 0x7FFFFF80u);  // 2.14748352e+09
    ExpectUnary("f32toi32s", 0x4F000000u, 0x7FFFFFFFu);  // 2.14748365e+09
    ExpectUnary("f32toi32s", 0x4F000001u, 0x7FFFFFFFu);  // 2.1474839e+09
    ExpectUnary("f32toi32s", 0xCF000000u, 0x80000000u);  // -2.14748365e+09
    ExpectUnary("f32toi32s", 0xCF000001u, 0x80000000u);  // -2.1474839e+09
    ExpectUnary("f32toi32s", 0x4F7FFFFFu, 0x7FFFFFFFu);  // 4.29496704e+09
    ExpectUnary("f32toi32s", 0x4F800000u, 0x7FFFFFFFu);  // 4.2949673e+09
    ExpectUnary("f32toi32s", 0x4F32D05Eu, 0x7FFFFFFFu);  // 3e+09
    ExpectUnary("f32toi32s", 0x5EFFFFFFu, 0x7FFFFFFFu);  // 9.22337149e+18
    ExpectUnary("f32toi32s", 0x5F000000u, 0x7FFFFFFFu);  // 9.22337204e+18
    ExpectUnary("f32toi32s", 0x5F000001u, 0x7FFFFFFFu);  // 9.22337314e+18
    ExpectUnary("f32toi32s", 0xDF000000u, 0x80000000u);  // -9.22337204e+18
    ExpectUnary("f32toi32s", 0xDF000001u, 0x80000000u);  // -9.22337314e+18
    ExpectUnary("f32toi32s", 0x5F7FFFFFu, 0x7FFFFFFFu);  // 1.8446743e+19
    ExpectUnary("f32toi32s", 0x5F800000u, 0x7FFFFFFFu);  // 1.84467441e+19
    ExpectUnary("f32toi32s", 0x5F400000u, 0x7FFFFFFFu);  // 1.38350581e+19
    ExpectUnary("f32toi32s", 0x7F7FFFFFu, 0x7FFFFFFFu);  // 3.40282347e+38
    ExpectUnary("f32toi32s", 0xFF7FFFFFu, 0x80000000u);  // -3.40282347e+38
    ExpectUnary("f32toi32s", 0x7F800000u, 0x7FFFFFFFu);  // infinity
    ExpectUnary("f32toi32s", 0xFF800000u, 0x80000000u);  // -infinity
    ExpectUnary("f32toi32s", 0x7FC00000u, 0x0u);         // not a number
    ExpectUnary("f32toi32s", 0xFFC12345u, 0x0u);         // not a number
    ExpectUnary("f32toi32s", 0x7FA00000u, 0x0u);         // not a number
    ExpectUnary("f32toi32s", 0x1u, 0x0u);                // 1.40129846e-45
    ExpectUnary("f32toi32s", 0xDEADBEEF40E00000u, 0x7u); // 7
  }

  TEST_METHOD(F32ToI32U)
  {
    ExpectUnary("f32toi32u", 0x0u, 0x0u);                // 0
    ExpectUnary("f32toi32u", 0x80000000u, 0x0u);         // -0
    ExpectUnary("f32toi32u", 0x3FF33333u, 0x1u);         // 1.89999998
    ExpectUnary("f32toi32u", 0xBFF33333u, 0x0u);         // -1.89999998
    ExpectUnary("f32toi32u", 0x3F000000u, 0x0u);         // 0.5
    ExpectUnary("f32toi32u", 0xBF000000u, 0x0u);         // -0.5
    ExpectUnary("f32toi32u", 0xBF800000u, 0x0u);         // -1
    ExpectUnary("f32toi32u", 0x4EFFFFFFu, 0x7FFFFF80u);  // 2.14748352e+09
    ExpectUnary("f32toi32u", 0x4F000000u, 0x80000000u);  // 2.14748365e+09
    ExpectUnary("f32toi32u", 0x4F000001u, 0x80000100u);  // 2.1474839e+09
    ExpectUnary("f32toi32u", 0xCF000000u, 0x0u);         // -2.14748365e+09
    ExpectUnary("f32toi32u", 0xCF000001u, 0x0u);         // -2.1474839e+09
    ExpectUnary("f32toi32u", 0x4F7FFFFFu, 0xFFFFFF00u);  // 4.29496704e+09
    ExpectUnary("f32toi32u", 0x4F800000u, 0xFFFFFFFFu);  // 4.2949673e+09
    ExpectUnary("f32toi32u", 0x4F32D05Eu, 0xB2D05E00u);  // 3e+09
    ExpectUnary("f32toi32u", 0x5EFFFFFFu, 0xFFFFFFFFu);  // 9.22337149e+18
    ExpectUnary("f32toi32u", 0x5F000000u, 0xFFFFFFFFu);  // 9.22337204e+18
    ExpectUnary("f32toi32u", 0x5F000001u, 0xFFFFFFFFu);  // 9.22337314e+18
    ExpectUnary("f32toi32u", 0xDF000000u, 0x0u);         // -9.22337204e+18
    ExpectUnary("f32toi32u", 0xDF000001u, 0x0u);         // -9.22337314e+18
    ExpectUnary("f32toi32u", 0x5F7FFFFFu, 0xFFFFFFFFu);  // 1.8446743e+19
    ExpectUnary("f32toi32u", 0x5F800000u, 0xFFFFFFFFu);  // 1.84467441e+19
    ExpectUnary("f32toi32u", 0x5F400000u, 0xFFFFFFFFu);  // 1.38350581e+19
    ExpectUnary("f32toi32u", 0x7F7FFFFFu, 0xFFFFFFFFu);  // 3.40282347e+38
    ExpectUnary("f32toi32u", 0xFF7FFFFFu, 0x0u);         // -3.40282347e+38
    ExpectUnary("f32toi32u", 0x7F800000u, 0xFFFFFFFFu);  // infinity
    ExpectUnary("f32toi32u", 0xFF800000u, 0x0u);         // -infinity
    ExpectUnary("f32toi32u", 0x7FC00000u, 0x0u);         // not a number
    ExpectUnary("f32toi32u", 0xFFC12345u, 0x0u);         // not a number
    ExpectUnary("f32toi32u", 0x7FA00000u, 0x0u);         // not a number
    ExpectUnary("f32toi32u", 0x1u, 0x0u);                // 1.40129846e-45
    ExpectUnary("f32toi32u", 0xDEADBEEF40E00000u, 0x7u); // 7
  }

  TEST_METHOD(F32ToI64S)
  {
    ExpectUnary("f32toi64s", 0x0u, 0x0u);                       // 0
    ExpectUnary("f32toi64s", 0x80000000u, 0x0u);                // -0
    ExpectUnary("f32toi64s", 0x3FF33333u, 0x1u);                // 1.89999998
    ExpectUnary("f32toi64s", 0xBFF33333u, 0xFFFFFFFFFFFFFFFFu); // -1.89999998
    ExpectUnary("f32toi64s", 0x3F000000u, 0x0u);                // 0.5
    ExpectUnary("f32toi64s", 0xBF000000u, 0x0u);                // -0.5
    ExpectUnary("f32toi64s", 0xBF800000u, 0xFFFFFFFFFFFFFFFFu); // -1
    ExpectUnary("f32toi64s", 0x4EFFFFFFu, 0x7FFFFF80u);         // 2.14748352e+09
    ExpectUnary("f32toi64s", 0x4F000000u, 0x80000000u);         // 2.14748365e+09
    ExpectUnary("f32toi64s", 0x4F000001u, 0x80000100u);         // 2.1474839e+09
    ExpectUnary("f32toi64s", 0xCF000000u, 0xFFFFFFFF80000000u); // -2.14748365e+09
    ExpectUnary("f32toi64s", 0xCF000001u, 0xFFFFFFFF7FFFFF00u); // -2.1474839e+09
    ExpectUnary("f32toi64s", 0x4F7FFFFFu, 0xFFFFFF00u);         // 4.29496704e+09
    ExpectUnary("f32toi64s", 0x4F800000u, 0x100000000u);        // 4.2949673e+09
    ExpectUnary("f32toi64s", 0x4F32D05Eu, 0xB2D05E00u);         // 3e+09
    ExpectUnary("f32toi64s", 0x5EFFFFFFu, 0x7FFFFF8000000000u); // 9.22337149e+18
    ExpectUnary("f32toi64s", 0x5F000000u, 0x7FFFFFFFFFFFFFFFu); // 9.22337204e+18
    ExpectUnary("f32toi64s", 0x5F000001u, 0x7FFFFFFFFFFFFFFFu); // 9.22337314e+18
    ExpectUnary("f32toi64s", 0xDF000000u, 0x8000000000000000u); // -9.22337204e+18
    ExpectUnary("f32toi64s", 0xDF000001u, 0x8000000000000000u); // -9.22337314e+18
    ExpectUnary("f32toi64s", 0x5F7FFFFFu, 0x7FFFFFFFFFFFFFFFu); // 1.8446743e+19
    ExpectUnary("f32toi64s", 0x5F800000u, 0x7FFFFFFFFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f32toi64s", 0x5F400000u, 0x7FFFFFFFFFFFFFFFu); // 1.38350581e+19
    ExpectUnary("f32toi64s", 0x7F7FFFFFu, 0x7FFFFFFFFFFFFFFFu); // 3.40282347e+38
    ExpectUnary("f32toi64s", 0xFF7FFFFFu, 0x8000000000000000u); // -3.40282347e+38
    ExpectUnary("f32toi64s", 0x7F800000u, 0x7FFFFFFFFFFFFFFFu); // infinity
    ExpectUnary("f32toi64s", 0xFF800000u, 0x8000000000000000u); // -infinity
    ExpectUnary("f32toi64s", 0x7FC00000u, 0x0u);                // not a number
    ExpectUnary("f32toi64s", 0xFFC12345u, 0x0u);                // not a number
    ExpectUnary("f32toi64s", 0x7FA00000u, 0x0u);                // not a number
    ExpectUnary("f32toi64s", 0x1u, 0x0u);                       // 1.40129846e-45
    ExpectUnary("f32toi64s", 0xDEADBEEF40E00000u, 0x7u);        // 7
  }

  TEST_METHOD(F32ToI64U)
  {
    ExpectUnary("f32toi64u", 0x0u, 0x0u);                       // 0
    ExpectUnary("f32toi64u", 0x80000000u, 0x0u);                // -0
    ExpectUnary("f32toi64u", 0x3FF33333u, 0x1u);                // 1.89999998
    ExpectUnary("f32toi64u", 0xBFF33333u, 0x0u);                // -1.89999998
    ExpectUnary("f32toi64u", 0x3F000000u, 0x0u);                // 0.5
    ExpectUnary("f32toi64u", 0xBF000000u, 0x0u);                // -0.5
    ExpectUnary("f32toi64u", 0xBF800000u, 0x0u);                // -1
    ExpectUnary("f32toi64u", 0x4EFFFFFFu, 0x7FFFFF80u);         // 2.14748352e+09
    ExpectUnary("f32toi64u", 0x4F000000u, 0x80000000u);         // 2.14748365e+09
    ExpectUnary("f32toi64u", 0x4F000001u, 0x80000100u);         // 2.1474839e+09
    ExpectUnary("f32toi64u", 0xCF000000u, 0x0u);                // -2.14748365e+09
    ExpectUnary("f32toi64u", 0xCF000001u, 0x0u);                // -2.1474839e+09
    ExpectUnary("f32toi64u", 0x4F7FFFFFu, 0xFFFFFF00u);         // 4.29496704e+09
    ExpectUnary("f32toi64u", 0x4F800000u, 0x100000000u);        // 4.2949673e+09
    ExpectUnary("f32toi64u", 0x4F32D05Eu, 0xB2D05E00u);         // 3e+09
    ExpectUnary("f32toi64u", 0x5EFFFFFFu, 0x7FFFFF8000000000u); // 9.22337149e+18
    ExpectUnary("f32toi64u", 0x5F000000u, 0x8000000000000000u); // 9.22337204e+18
    ExpectUnary("f32toi64u", 0x5F000001u, 0x8000010000000000u); // 9.22337314e+18
    ExpectUnary("f32toi64u", 0xDF000000u, 0x0u);                // -9.22337204e+18
    ExpectUnary("f32toi64u", 0xDF000001u, 0x0u);                // -9.22337314e+18
    ExpectUnary("f32toi64u", 0x5F7FFFFFu, 0xFFFFFF0000000000u); // 1.8446743e+19
    ExpectUnary("f32toi64u", 0x5F800000u, 0xFFFFFFFFFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f32toi64u", 0x5F400000u, 0xC000000000000000u); // 1.38350581e+19
    ExpectUnary("f32toi64u", 0x7F7FFFFFu, 0xFFFFFFFFFFFFFFFFu); // 3.40282347e+38
    ExpectUnary("f32toi64u", 0xFF7FFFFFu, 0x0u);                // -3.40282347e+38
    ExpectUnary("f32toi64u", 0x7F800000u, 0xFFFFFFFFFFFFFFFFu); // infinity
    ExpectUnary("f32toi64u", 0xFF800000u, 0x0u);                // -infinity
    ExpectUnary("f32toi64u", 0x7FC00000u, 0x0u);                // not a number
    ExpectUnary("f32toi64u", 0xFFC12345u, 0x0u);                // not a number
    ExpectUnary("f32toi64u", 0x7FA00000u, 0x0u);                // not a number
    ExpectUnary("f32toi64u", 0x1u, 0x0u);                       // 1.40129846e-45
    ExpectUnary("f32toi64u", 0xDEADBEEF40E00000u, 0x7u);        // 7
  }

  TEST_METHOD(F64ToI32S)
  {
    ExpectUnary("f64toi32s", 0x0u, 0x0u);                       // 0
    ExpectUnary("f64toi32s", 0x8000000000000000u, 0x0u);        // -0
    ExpectUnary("f64toi32s", 0x3FFE666666666666u, 0x1u);        // 1.9
    ExpectUnary("f64toi32s", 0xBFFE666666666666u, 0xFFFFFFFFu); // -1.9
    ExpectUnary("f64toi32s", 0x3FE0000000000000u, 0x0u);        // 0.5
    ExpectUnary("f64toi32s", 0xBFE0000000000000u, 0x0u);        // -0.5
    ExpectUnary("f64toi32s", 0xBFF0000000000000u, 0xFFFFFFFFu); // -1
    ExpectUnary("f64toi32s", 0xBFECCCCCCCCCCCCDu, 0x0u);        // -0.9
    ExpectUnary("f64toi32s", 0x41DFFFFFFFC00000u, 0x7FFFFFFFu); // 2.14748365e+09
    ExpectUnary("f64toi32s", 0x41DFFFFFFFE00000u, 0x7FFFFFFFu); // 2.14748365e+09
    ExpectUnary("f64toi32s", 0x41E0000000000000u, 0x7FFFFFFFu); // 2.14748365e+09
    ExpectUnary("f64toi32s", 0xC1E0000000000000u, 0x80000000u); // -2.14748365e+09
    ExpectUnary("f64toi32s", 0xC1E0000000100000u, 0x80000000u); // -2.14748365e+09
    ExpectUnary("f64toi32s", 0xC1E0000000200000u, 0x80000000u); // -2.14748365e+09
    ExpectUnary("f64toi32s", 0x41EFFFFFFFE00000u, 0x7FFFFFFFu); // 4.2949673e+09
    ExpectUnary("f64toi32s", 0x41EFFFFFFFF00000u, 0x7FFFFFFFu); // 4.2949673e+09
    ExpectUnary("f64toi32s", 0x41F0000000000000u, 0x7FFFFFFFu); // 4.2949673e+09
    ExpectUnary("f64toi32s", 0x41E65A0BC0000000u, 0x7FFFFFFFu); // 3e+09
    ExpectUnary("f64toi32s", 0x43DFFFFFFFFFFFFFu, 0x7FFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi32s", 0x43E0000000000000u, 0x7FFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi32s", 0x43E0000000000001u, 0x7FFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi32s", 0xC3E0000000000000u, 0x80000000u); // -9.22337204e+18
    ExpectUnary("f64toi32s", 0xC3E0000000000001u, 0x80000000u); // -9.22337204e+18
    ExpectUnary("f64toi32s", 0x43EFFFFFFFFFFFFFu, 0x7FFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi32s", 0x43F0000000000000u, 0x7FFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi32s", 0x43E158E460913D00u, 0x7FFFFFFFu); // 1e+19
    ExpectUnary("f64toi32s", 0x81A56E1FC2F8F359u, 0x0u);        // -1e-300
    ExpectUnary("f64toi32s", 0x7FEFFFFFFFFFFFFFu, 0x7FFFFFFFu); // 1.79769313e+308
    ExpectUnary("f64toi32s", 0xFFEFFFFFFFFFFFFFu, 0x80000000u); // -1.79769313e+308
    ExpectUnary("f64toi32s", 0x7FF0000000000000u, 0x7FFFFFFFu); // infinity
    ExpectUnary("f64toi32s", 0xFFF0000000000000u, 0x80000000u); // -infinity
    ExpectUnary("f64toi32s", 0x7FF8000000000000u, 0x0u);        // not a number
    ExpectUnary("f64toi32s", 0xFFF8000000012345u, 0x0u);        // not a number
    ExpectUnary("f64toi32s", 0x7FF4000000000000u, 0x0u);        // not a number
    ExpectUnary("f64toi32s", 0x1u, 0x0u);                       // 4.94065646e-324
  }

  TEST_METHOD(F64ToI32U)
  {
    ExpectUnary("f64toi32u", 0x0u, 0x0u);                       // 0
    ExpectUnary("f64toi32u", 0x8000000000000000u, 0x0u);        // -0
    ExpectUnary("f64toi32u", 0x3FFE666666666666u, 0x1u);        // 1.9
    ExpectUnary("f64toi32u", 0xBFFE666666666666u, 0x0u);        // -1.9
    ExpectUnary("f64toi32u", 0x3FE0000000000000u, 0x0u);        // 0.5
    ExpectUnary("f64toi32u", 0xBFE0000000000000u, 0x0u);        // -0.5
    ExpectUnary("f64toi32u", 0xBFF0000000000000u, 0x0u);        // -1
    ExpectUnary("f64toi32u", 0xBFECCCCCCCCCCCCDu, 0x0u);        // -0.9
    ExpectUnary("f64toi32u", 0x41DFFFFFFFC00000u, 0x7FFFFFFFu); // 2.14748365e+09
    ExpectUnary("f64toi32u", 0x41DFFFFFFFE00000u, 0x7FFFFFFFu); // 2.14748365e+09
    ExpectUnary("f64toi32u", 0x41E0000000000000u, 0x80000000u); // 2.14748365e+09
    ExpectUnary("f64toi32u", 0xC1E0000000000000u, 0x0u);        // -2.14748365e+09
    ExpectUnary("f64toi32u", 0xC1E0000000100000u, 0x0u);        // -2.14748365e+09
    ExpectUnary("f64toi32u", 0xC1E0000000200000u, 0x0u);        // -2.14748365e+09
    ExpectUnary("f64toi32u", 0x41EFFFFFFFE00000u, 0xFFFFFFFFu); // 4.2949673e+09
    ExpectUnary("f64toi32u", 0x41EFFFFFFFF00000u, 0xFFFFFFFFu); // 4.2949673e+09
    ExpectUnary("f64toi32u", 0x41F0000000000000u, 0xFFFFFFFFu); // 4.2949673e+09
    ExpectUnary("f64toi32u", 0x41E65A0BC0000000u, 0xB2D05E00u); // 3e+09
    ExpectUnary("f64toi32u", 0x43DFFFFFFFFFFFFFu, 0xFFFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi32u", 0x43E0000000000000u, 0xFFFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi32u", 0x43E0000000000001u, 0xFFFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi32u", 0xC3E0000000000000u, 0x0u);        // -9.22337204e+18
    ExpectUnary("f64toi32u", 0xC3E0000000000001u, 0x0u);        // -9.22337204e+18
    ExpectUnary("f64toi32u", 0x43EFFFFFFFFFFFFFu, 0xFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi32u", 0x43F0000000000000u, 0xFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi32u", 0x43E158E460913D00u, 0xFFFFFFFFu); // 1e+19
    ExpectUnary("f64toi32u", 0x81A56E1FC2F8F359u, 0x0u);        // -1e-300
    ExpectUnary("f64toi32u", 0x7FEFFFFFFFFFFFFFu, 0xFFFFFFFFu); // 1.79769313e+308
    ExpectUnary("f64toi32u", 0xFFEFFFFFFFFFFFFFu, 0x0u);        // -1.79769313e+308
    ExpectUnary("f64toi32u", 0x7FF0000000000000u, 0xFFFFFFFFu); // infinity
    ExpectUnary("f64toi32u", 0xFFF0000000000000u, 0x0u);        // -infinity
    ExpectUnary("f64toi32u", 0x7FF8000000000000u, 0x0u);        // not a number
    ExpectUnary("f64toi32u", 0xFFF8000000012345u, 0x0u);        // not a number
    ExpectUnary("f64toi32u", 0x7FF4000000000000u, 0x0u);        // not a number
    ExpectUnary("f64toi32u", 0x1u, 0x0u);                       // 4.94065646e-324
  }

  TEST_METHOD(F64ToI64S)
  {
    ExpectUnary("f64toi64s", 0x0u, 0x0u);                               // 0
    ExpectUnary("f64toi64s", 0x8000000000000000u, 0x0u);                // -0
    ExpectUnary("f64toi64s", 0x3FFE666666666666u, 0x1u);                // 1.9
    ExpectUnary("f64toi64s", 0xBFFE666666666666u, 0xFFFFFFFFFFFFFFFFu); // -1.9
    ExpectUnary("f64toi64s", 0x3FE0000000000000u, 0x0u);                // 0.5
    ExpectUnary("f64toi64s", 0xBFE0000000000000u, 0x0u);                // -0.5
    ExpectUnary("f64toi64s", 0xBFF0000000000000u, 0xFFFFFFFFFFFFFFFFu); // -1
    ExpectUnary("f64toi64s", 0xBFECCCCCCCCCCCCDu, 0x0u);                // -0.9
    ExpectUnary("f64toi64s", 0x41DFFFFFFFC00000u, 0x7FFFFFFFu);         // 2.14748365e+09
    ExpectUnary("f64toi64s", 0x41DFFFFFFFE00000u, 0x7FFFFFFFu);         // 2.14748365e+09
    ExpectUnary("f64toi64s", 0x41E0000000000000u, 0x80000000u);         // 2.14748365e+09
    ExpectUnary("f64toi64s", 0xC1E0000000000000u, 0xFFFFFFFF80000000u); // -2.14748365e+09
    ExpectUnary("f64toi64s", 0xC1E0000000100000u, 0xFFFFFFFF80000000u); // -2.14748365e+09
    ExpectUnary("f64toi64s", 0xC1E0000000200000u, 0xFFFFFFFF7FFFFFFFu); // -2.14748365e+09
    ExpectUnary("f64toi64s", 0x41EFFFFFFFE00000u, 0xFFFFFFFFu);         // 4.2949673e+09
    ExpectUnary("f64toi64s", 0x41EFFFFFFFF00000u, 0xFFFFFFFFu);         // 4.2949673e+09
    ExpectUnary("f64toi64s", 0x41F0000000000000u, 0x100000000u);        // 4.2949673e+09
    ExpectUnary("f64toi64s", 0x41E65A0BC0000000u, 0xB2D05E00u);         // 3e+09
    ExpectUnary("f64toi64s", 0x43DFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFC00u); // 9.22337204e+18
    ExpectUnary("f64toi64s", 0x43E0000000000000u, 0x7FFFFFFFFFFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi64s", 0x43E0000000000001u, 0x7FFFFFFFFFFFFFFFu); // 9.22337204e+18
    ExpectUnary("f64toi64s", 0xC3E0000000000000u, 0x8000000000000000u); // -9.22337204e+18
    ExpectUnary("f64toi64s", 0xC3E0000000000001u, 0x8000000000000000u); // -9.22337204e+18
    ExpectUnary("f64toi64s", 0x43EFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi64s", 0x43F0000000000000u, 0x7FFFFFFFFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi64s", 0x43E158E460913D00u, 0x7FFFFFFFFFFFFFFFu); // 1e+19
    ExpectUnary("f64toi64s", 0x81A56E1FC2F8F359u, 0x0u);                // -1e-300
    ExpectUnary("f64toi64s", 0x7FEFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFFFFu); // 1.79769313e+308
    ExpectUnary("f64toi64s", 0xFFEFFFFFFFFFFFFFu, 0x8000000000000000u); // -1.79769313e+308
    ExpectUnary("f64toi64s", 0x7FF0000000000000u, 0x7FFFFFFFFFFFFFFFu); // infinity
    ExpectUnary("f64toi64s", 0xFFF0000000000000u, 0x8000000000000000u); // -infinity
    ExpectUnary("f64toi64s", 0x7FF8000000000000u, 0x0u);                // not a number
    ExpectUnary("f64toi64s", 0xFFF8000000012345u, 0x0u);                // not a number
    ExpectUnary("f64toi64s", 0x7FF4000000000000u, 0x0u);                // not a number
    ExpectUnary("f64toi64s", 0x1u, 0x0u);                               // 4.94065646e-324
  }

  TEST_METHOD(F64ToI64U)
  {
    ExpectUnary("f64toi64u", 0x0u, 0x0u);                               // 0
    ExpectUnary("f64toi64u", 0x8000000000000000u, 0x0u);                // -0
    ExpectUnary("f64toi64u", 0x3FFE666666666666u, 0x1u);                // 1.9
    ExpectUnary("f64toi64u", 0xBFFE666666666666u, 0x0u);                // -1.9
    ExpectUnary("f64toi64u", 0x3FE0000000000000u, 0x0u);                // 0.5
    ExpectUnary("f64toi64u", 0xBFE0000000000000u, 0x0u);                // -0.5
    ExpectUnary("f64toi64u", 0xBFF0000000000000u, 0x0u);                // -1
    ExpectUnary("f64toi64u", 0xBFECCCCCCCCCCCCDu, 0x0u);                // -0.9
    ExpectUnary("f64toi64u", 0x41DFFFFFFFC00000u, 0x7FFFFFFFu);         // 2.14748365e+09
    ExpectUnary("f64toi64u", 0x41DFFFFFFFE00000u, 0x7FFFFFFFu);         // 2.14748365e+09
    ExpectUnary("f64toi64u", 0x41E0000000000000u, 0x80000000u);         // 2.14748365e+09
    ExpectUnary("f64toi64u", 0xC1E0000000000000u, 0x0u);                // -2.14748365e+09
    ExpectUnary("f64toi64u", 0xC1E0000000100000u, 0x0u);                // -2.14748365e+09
    ExpectUnary("f64toi64u", 0xC1E0000000200000u, 0x0u);                // -2.14748365e+09
    ExpectUnary("f64toi64u", 0x41EFFFFFFFE00000u, 0xFFFFFFFFu);         // 4.2949673e+09
    ExpectUnary("f64toi64u", 0x41EFFFFFFFF00000u, 0xFFFFFFFFu);         // 4.2949673e+09
    ExpectUnary("f64toi64u", 0x41F0000000000000u, 0x100000000u);        // 4.2949673e+09
    ExpectUnary("f64toi64u", 0x41E65A0BC0000000u, 0xB2D05E00u);         // 3e+09
    ExpectUnary("f64toi64u", 0x43DFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFC00u); // 9.22337204e+18
    ExpectUnary("f64toi64u", 0x43E0000000000000u, 0x8000000000000000u); // 9.22337204e+18
    ExpectUnary("f64toi64u", 0x43E0000000000001u, 0x8000000000000800u); // 9.22337204e+18
    ExpectUnary("f64toi64u", 0xC3E0000000000000u, 0x0u);                // -9.22337204e+18
    ExpectUnary("f64toi64u", 0xC3E0000000000001u, 0x0u);                // -9.22337204e+18
    ExpectUnary("f64toi64u", 0x43EFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFF800u); // 1.84467441e+19
    ExpectUnary("f64toi64u", 0x43F0000000000000u, 0xFFFFFFFFFFFFFFFFu); // 1.84467441e+19
    ExpectUnary("f64toi64u", 0x43E158E460913D00u, 0x8AC7230489E80000u); // 1e+19
    ExpectUnary("f64toi64u", 0x81A56E1FC2F8F359u, 0x0u);                // -1e-300
    ExpectUnary("f64toi64u", 0x7FEFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu); // 1.79769313e+308
    ExpectUnary("f64toi64u", 0xFFEFFFFFFFFFFFFFu, 0x0u);                // -1.79769313e+308
    ExpectUnary("f64toi64u", 0x7FF0000000000000u, 0xFFFFFFFFFFFFFFFFu); // infinity
    ExpectUnary("f64toi64u", 0xFFF0000000000000u, 0x0u);                // -infinity
    ExpectUnary("f64toi64u", 0x7FF8000000000000u, 0x0u);                // not a number
    ExpectUnary("f64toi64u", 0xFFF8000000012345u, 0x0u);                // not a number
    ExpectUnary("f64toi64u", 0x7FF4000000000000u, 0x0u);                // not a number
    ExpectUnary("f64toi64u", 0x1u, 0x0u);                               // 4.94065646e-324
  }
};

} // namespace Neuron::RuntimeTests
