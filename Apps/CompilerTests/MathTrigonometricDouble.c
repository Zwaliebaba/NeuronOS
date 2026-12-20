// Apps/CompilerTests/MathTrigonometricDouble.c
//
// The trigonometric functions of math.h for double (stage 3b), as a compiler test (ADR-015): sin, cos, tan, asin, acos,
// atan and atan2, each within one unit in the last place, on special values, the edges of each method, huge arguments and
// ordinary ones. The reference compiler's library, glibc 2.39, and the library in this tree may differ by a unit in the last
// place, so a line says only what both must agree on. A line is a call: the function, the bits of its argument or arguments,
// and then either the bits of the result, for a special value, a result that is exact and an angle that C asks for as the
// nearest double (pi, pi/2, pi/4, 3pi/4), or `near` when the result is within one unit of the last place of the double
// MPFR rounds the exact value to, which the program holds each result to; and errno as the call left it, cleared before. A
// result that is not a number is printed as `nan`, since its sign differs from one machine to the next. The inputs left
// out are those on which glibc is not within one unit or sets errno differently from C:
//
//   - sin, tan, asin and atan of a subnormal number, and atan2 of a quotient that is subnormal: glibc leaves errno alone
//     where the result is subnormal and not exact, though C says ERANGE (19 of the inputs tried);
//   - cos and tan of 0x1.6ac5b262ca1ffp+849 and its negative, the double nearest of all to a multiple of pi/2: glibc's
//     result is several units off (cos: -0x1.14ae72e6ba227p-61 against the exact -0x1.14ae72e6ba22fp-61).
//
// The known-answer tests of NccCoreTests (MathTrigonometricDoubleTests.cpp) have them all, with the inputs of the greatest
// error. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: sin 0000000000000000 = 0000000000000000 errno 0
// expect output: cos 0000000000000000 = 3ff0000000000000 errno 0
// expect output: tan 0000000000000000 = 0000000000000000 errno 0
// expect output: sin 8000000000000000 = 8000000000000000 errno 0
// expect output: cos 8000000000000000 = 3ff0000000000000 errno 0
// expect output: tan 8000000000000000 = 8000000000000000 errno 0
// expect output: sin 7ff0000000000000 = nan errno 33
// expect output: cos 7ff0000000000000 = nan errno 33
// expect output: tan 7ff0000000000000 = nan errno 33
// expect output: sin fff0000000000000 = nan errno 33
// expect output: cos fff0000000000000 = nan errno 33
// expect output: tan fff0000000000000 = nan errno 33
// expect output: sin 7ff8000000000000 = nan errno 0
// expect output: cos 7ff8000000000000 = nan errno 0
// expect output: tan 7ff8000000000000 = nan errno 0
// expect output: sin 0010000000000000 = near errno 0
// expect output: cos 0010000000000000 = near errno 0
// expect output: tan 0010000000000000 = near errno 0
// expect output: sin 8010000000000000 = near errno 0
// expect output: cos 8010000000000000 = near errno 0
// expect output: tan 8010000000000000 = near errno 0
// expect output: cos 0000000000000001 = near errno 0
// expect output: cos 8000000000000001 = near errno 0
// expect output: cos 000fffffffffffff = near errno 0
// expect output: cos 0000000000abcdef = near errno 0
// expect output: sin 0028000000000000 = near errno 0
// expect output: cos 0028000000000000 = near errno 0
// expect output: tan 0028000000000000 = near errno 0
// expect output: sin 01a56e1fc2f8f359 = near errno 0
// expect output: cos 01a56e1fc2f8f359 = near errno 0
// expect output: tan 01a56e1fc2f8f359 = near errno 0
// expect output: sin 3c30000000000000 = near errno 0
// expect output: cos 3c30000000000000 = near errno 0
// expect output: tan 3c30000000000000 = near errno 0
// expect output: sin 3e10000000000000 = near errno 0
// expect output: cos 3e10000000000000 = near errno 0
// expect output: tan 3e10000000000000 = near errno 0
// expect output: sin 3e3fffffffffffff = near errno 0
// expect output: cos 3e3fffffffffffff = near errno 0
// expect output: tan 3e3fffffffffffff = near errno 0
// expect output: sin 3e40000000000000 = near errno 0
// expect output: cos 3e40000000000000 = near errno 0
// expect output: tan 3e40000000000000 = near errno 0
// expect output: sin 3e40000000000001 = near errno 0
// expect output: cos 3e40000000000001 = near errno 0
// expect output: tan 3e40000000000001 = near errno 0
// expect output: sin be40000000000000 = near errno 0
// expect output: cos be40000000000000 = near errno 0
// expect output: tan be40000000000000 = near errno 0
// expect output: sin 3e50000000000000 = near errno 0
// expect output: cos 3e50000000000000 = near errno 0
// expect output: tan 3e50000000000000 = near errno 0
// expect output: sin 3ee4f8b588e368f1 = near errno 0
// expect output: cos 3ee4f8b588e368f1 = near errno 0
// expect output: tan 3ee4f8b588e368f1 = near errno 0
// expect output: sin 3f847ae147ae147b = near errno 0
// expect output: cos 3f847ae147ae147b = near errno 0
// expect output: tan 3f847ae147ae147b = near errno 0
// expect output: sin 3fb999999999999a = near errno 0
// expect output: cos 3fb999999999999a = near errno 0
// expect output: tan 3fb999999999999a = near errno 0
// expect output: sin 3fc999999999999a = near errno 0
// expect output: cos 3fc999999999999a = near errno 0
// expect output: tan 3fc999999999999a = near errno 0
// expect output: sin 3fcfffffffffffff = near errno 0
// expect output: cos 3fcfffffffffffff = near errno 0
// expect output: tan 3fcfffffffffffff = near errno 0
// expect output: sin 3fd0000000000000 = near errno 0
// expect output: cos 3fd0000000000000 = near errno 0
// expect output: tan 3fd0000000000000 = near errno 0
// expect output: sin 3fd0000000000001 = near errno 0
// expect output: cos 3fd0000000000001 = near errno 0
// expect output: tan 3fd0000000000001 = near errno 0
// expect output: sin 3fd3333333333333 = near errno 0
// expect output: cos 3fd3333333333333 = near errno 0
// expect output: tan 3fd3333333333333 = near errno 0
// expect output: sin 3fa8000000000000 = near errno 0
// expect output: cos 3fa8000000000000 = near errno 0
// expect output: tan 3fa8000000000000 = near errno 0
// expect output: sin 3fe0000000000000 = near errno 0
// expect output: cos 3fe0000000000000 = near errno 0
// expect output: tan 3fe0000000000000 = near errno 0
// expect output: sin 3fe6666666666666 = near errno 0
// expect output: cos 3fe6666666666666 = near errno 0
// expect output: tan 3fe6666666666666 = near errno 0
// expect output: sin 3fe921fb54442d17 = near errno 0
// expect output: cos 3fe921fb54442d17 = near errno 0
// expect output: tan 3fe921fb54442d17 = near errno 0
// expect output: sin 3fe921fb54442d18 = near errno 0
// expect output: cos 3fe921fb54442d18 = near errno 0
// expect output: tan 3fe921fb54442d18 = near errno 0
// expect output: sin 3fe921fb54442d19 = near errno 0
// expect output: cos 3fe921fb54442d19 = near errno 0
// expect output: tan 3fe921fb54442d19 = near errno 0
// expect output: sin 3fe921fb54cd9d77 = near errno 0
// expect output: cos 3fe921fb54cd9d77 = near errno 0
// expect output: tan 3fe921fb54cd9d77 = near errno 0
// expect output: sin 3ff0000000000000 = near errno 0
// expect output: cos 3ff0000000000000 = near errno 0
// expect output: tan 3ff0000000000000 = near errno 0
// expect output: sin 3ff8000000000000 = near errno 0
// expect output: cos 3ff8000000000000 = near errno 0
// expect output: tan 3ff8000000000000 = near errno 0
// expect output: sin 3ff921fb54442d18 = near errno 0
// expect output: cos 3ff921fb54442d18 = near errno 0
// expect output: tan 3ff921fb54442d18 = near errno 0
// expect output: sin 3ff921fb54442d19 = near errno 0
// expect output: cos 3ff921fb54442d19 = near errno 0
// expect output: tan 3ff921fb54442d19 = near errno 0
// expect output: sin 4000000000000000 = near errno 0
// expect output: cos 4000000000000000 = near errno 0
// expect output: tan 4000000000000000 = near errno 0
// expect output: sin 4004000000000000 = near errno 0
// expect output: cos 4004000000000000 = near errno 0
// expect output: tan 4004000000000000 = near errno 0
// expect output: sin 4008000000000000 = near errno 0
// expect output: cos 4008000000000000 = near errno 0
// expect output: tan 4008000000000000 = near errno 0
// expect output: sin 400921fb54442d18 = near errno 0
// expect output: cos 400921fb54442d18 = near errno 0
// expect output: tan 400921fb54442d18 = near errno 0
// expect output: sin 400921fb54442d19 = near errno 0
// expect output: cos 400921fb54442d19 = near errno 0
// expect output: tan 400921fb54442d19 = near errno 0
// expect output: sin 4010000000000000 = near errno 0
// expect output: cos 4010000000000000 = near errno 0
// expect output: tan 4010000000000000 = near errno 0
// expect output: sin 4012d97c7f3321d2 = near errno 0
// expect output: cos 4012d97c7f3321d2 = near errno 0
// expect output: tan 4012d97c7f3321d2 = near errno 0
// expect output: sin 4014000000000000 = near errno 0
// expect output: cos 4014000000000000 = near errno 0
// expect output: tan 4014000000000000 = near errno 0
// expect output: sin 4018000000000000 = near errno 0
// expect output: cos 4018000000000000 = near errno 0
// expect output: tan 4018000000000000 = near errno 0
// expect output: sin 401921fb54442d18 = near errno 0
// expect output: cos 401921fb54442d18 = near errno 0
// expect output: tan 401921fb54442d18 = near errno 0
// expect output: sin 401c000000000000 = near errno 0
// expect output: cos 401c000000000000 = near errno 0
// expect output: tan 401c000000000000 = near errno 0
// expect output: sin 4024000000000000 = near errno 0
// expect output: cos 4024000000000000 = near errno 0
// expect output: tan 4024000000000000 = near errno 0
// expect output: sin 4036000000000000 = near errno 0
// expect output: cos 4036000000000000 = near errno 0
// expect output: tan 4036000000000000 = near errno 0
// expect output: sin 4059000000000000 = near errno 0
// expect output: cos 4059000000000000 = near errno 0
// expect output: tan 4059000000000000 = near errno 0
// expect output: sin 4076300000000000 = near errno 0
// expect output: cos 4076300000000000 = near errno 0
// expect output: tan 4076300000000000 = near errno 0
// expect output: sin 408f400000000000 = near errno 0
// expect output: cos 408f400000000000 = near errno 0
// expect output: tan 408f400000000000 = near errno 0
// expect output: sin 40f86a0000000000 = near errno 0
// expect output: cos 40f86a0000000000 = near errno 0
// expect output: tan 40f86a0000000000 = near errno 0
// expect output: sin 412e848000000000 = near errno 0
// expect output: cos 412e848000000000 = near errno 0
// expect output: tan 412e848000000000 = near errno 0
// expect output: sin 412fffffffffffff = near errno 0
// expect output: cos 412fffffffffffff = near errno 0
// expect output: tan 412fffffffffffff = near errno 0
// expect output: sin 4130000000000000 = near errno 0
// expect output: cos 4130000000000000 = near errno 0
// expect output: tan 4130000000000000 = near errno 0
// expect output: sin 4130000000000001 = near errno 0
// expect output: cos 4130000000000001 = near errno 0
// expect output: tan 4130000000000001 = near errno 0
// expect output: sin 4130000080000000 = near errno 0
// expect output: cos 4130000080000000 = near errno 0
// expect output: tan 4130000080000000 = near errno 0
// expect output: sin 416312d000000000 = near errno 0
// expect output: cos 416312d000000000 = near errno 0
// expect output: tan 416312d000000000 = near errno 0
// expect output: sin 41cdcd6500000000 = near errno 0
// expect output: cos 41cdcd6500000000 = near errno 0
// expect output: tan 41cdcd6500000000 = near errno 0
// expect output: sin 4270000000000000 = near errno 0
// expect output: cos 4270000000000000 = near errno 0
// expect output: tan 4270000000000000 = near errno 0
// expect output: sin 4340000000000000 = near errno 0
// expect output: cos 4340000000000000 = near errno 0
// expect output: tan 4340000000000000 = near errno 0
// expect output: sin 430c6bf526340000 = near errno 0
// expect output: cos 430c6bf526340000 = near errno 0
// expect output: tan 430c6bf526340000 = near errno 0
// expect output: sin 43b0000000000000 = near errno 0
// expect output: cos 43b0000000000000 = near errno 0
// expect output: tan 43b0000000000000 = near errno 0
// expect output: sin 4630000000000000 = near errno 0
// expect output: cos 4630000000000000 = near errno 0
// expect output: tan 4630000000000000 = near errno 0
// expect output: sin 4480f0cf064dd592 = near errno 0
// expect output: cos 4480f0cf064dd592 = near errno 0
// expect output: tan 4480f0cf064dd592 = near errno 0
// expect output: sin 4c70000000000000 = near errno 0
// expect output: cos 4c70000000000000 = near errno 0
// expect output: tan 4c70000000000000 = near errno 0
// expect output: sin 54b249ad2594c37d = near errno 0
// expect output: cos 54b249ad2594c37d = near errno 0
// expect output: tan 54b249ad2594c37d = near errno 0
// expect output: sin 6974e718d7d7625a = near errno 0
// expect output: cos 6974e718d7d7625a = near errno 0
// expect output: tan 6974e718d7d7625a = near errno 0
// expect output: sin 7e37e43c8800759c = near errno 0
// expect output: cos 7e37e43c8800759c = near errno 0
// expect output: tan 7e37e43c8800759c = near errno 0
// expect output: sin 7e70000000000000 = near errno 0
// expect output: cos 7e70000000000000 = near errno 0
// expect output: tan 7e70000000000000 = near errno 0
// expect output: sin 7fe0000000000000 = near errno 0
// expect output: cos 7fe0000000000000 = near errno 0
// expect output: tan 7fe0000000000000 = near errno 0
// expect output: sin 7fefffffffffffff = near errno 0
// expect output: cos 7fefffffffffffff = near errno 0
// expect output: tan 7fefffffffffffff = near errno 0
// expect output: sin 7506ac5b262ca1ff = near errno 0
// expect output: sin 41d0000000000001 = near errno 0
// expect output: cos 41d0000000000001 = near errno 0
// expect output: tan 41d0000000000001 = near errno 0
// expect output: sin 426d1a94a2000000 = near errno 0
// expect output: cos 426d1a94a2000000 = near errno 0
// expect output: tan 426d1a94a2000000 = near errno 0
// expect output: sin 40fe240c9fbe76c9 = near errno 0
// expect output: cos 40fe240c9fbe76c9 = near errno 0
// expect output: tan 40fe240c9fbe76c9 = near errno 0
// expect output: sin 41032cbd0fba43a7 = near errno 0
// expect output: cos 41032cbd0fba43a7 = near errno 0
// expect output: tan 41032cbd0fba43a7 = near errno 0
// expect output: sin 413921fb54442d18 = near errno 0
// expect output: cos 413921fb54442d18 = near errno 0
// expect output: tan 413921fb54442d18 = near errno 0
// expect output: sin bfe0000000000000 = near errno 0
// expect output: cos bfe0000000000000 = near errno 0
// expect output: tan bfe0000000000000 = near errno 0
// expect output: sin bff0000000000000 = near errno 0
// expect output: cos bff0000000000000 = near errno 0
// expect output: tan bff0000000000000 = near errno 0
// expect output: sin bff921fb54442d18 = near errno 0
// expect output: cos bff921fb54442d18 = near errno 0
// expect output: tan bff921fb54442d18 = near errno 0
// expect output: sin c008000000000000 = near errno 0
// expect output: cos c008000000000000 = near errno 0
// expect output: tan c008000000000000 = near errno 0
// expect output: sin c059000000000000 = near errno 0
// expect output: cos c059000000000000 = near errno 0
// expect output: tan c059000000000000 = near errno 0
// expect output: sin c480f0cf064dd592 = near errno 0
// expect output: cos c480f0cf064dd592 = near errno 0
// expect output: tan c480f0cf064dd592 = near errno 0
// expect output: sin f506ac5b262ca1ff = near errno 0
// expect output: sin fe37e43c8800759c = near errno 0
// expect output: cos fe37e43c8800759c = near errno 0
// expect output: tan fe37e43c8800759c = near errno 0
// expect output: sin ffefffffffffffff = near errno 0
// expect output: cos ffefffffffffffff = near errno 0
// expect output: tan ffefffffffffffff = near errno 0
// expect output: sin bfe921fb54442d18 = near errno 0
// expect output: cos bfe921fb54442d18 = near errno 0
// expect output: tan bfe921fb54442d18 = near errno 0
// expect output: sin c130000000000000 = near errno 0
// expect output: cos c130000000000000 = near errno 0
// expect output: tan c130000000000000 = near errno 0
// expect output: sin c004000000000000 = near errno 0
// expect output: cos c004000000000000 = near errno 0
// expect output: tan c004000000000000 = near errno 0
// expect output: asin 0000000000000000 = 0000000000000000 errno 0
// expect output: acos 0000000000000000 = 3ff921fb54442d18 errno 0
// expect output: asin 8000000000000000 = 8000000000000000 errno 0
// expect output: acos 8000000000000000 = 3ff921fb54442d18 errno 0
// expect output: asin 3ff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: acos 3ff0000000000000 = 0000000000000000 errno 0
// expect output: asin bff0000000000000 = bff921fb54442d18 errno 0
// expect output: acos bff0000000000000 = 400921fb54442d18 errno 0
// expect output: asin 7ff0000000000000 = nan errno 33
// expect output: acos 7ff0000000000000 = nan errno 33
// expect output: asin fff0000000000000 = nan errno 33
// expect output: acos fff0000000000000 = nan errno 33
// expect output: asin 7ff8000000000000 = nan errno 0
// expect output: acos 7ff8000000000000 = nan errno 0
// expect output: asin 4000000000000000 = nan errno 33
// expect output: acos 4000000000000000 = nan errno 33
// expect output: asin c000000000000000 = nan errno 33
// expect output: acos c000000000000000 = nan errno 33
// expect output: asin 3ff0000000000001 = nan errno 33
// expect output: acos 3ff0000000000001 = nan errno 33
// expect output: asin 0010000000000000 = near errno 0
// expect output: acos 0010000000000000 = 3ff921fb54442d18 errno 0
// expect output: acos 0000000000000001 = 3ff921fb54442d18 errno 0
// expect output: acos 8000000000000001 = 3ff921fb54442d18 errno 0
// expect output: acos 000fffffffffffff = 3ff921fb54442d18 errno 0
// expect output: asin 01a56e1fc2f8f359 = near errno 0
// expect output: acos 01a56e1fc2f8f359 = 3ff921fb54442d18 errno 0
// expect output: asin 3c30000000000000 = near errno 0
// expect output: acos 3c30000000000000 = 3ff921fb54442d18 errno 0
// expect output: asin 3e3fffffffffffff = near errno 0
// expect output: acos 3e3fffffffffffff = near errno 0
// expect output: asin 3e40000000000000 = near errno 0
// expect output: acos 3e40000000000000 = near errno 0
// expect output: asin 3e40000000000001 = near errno 0
// expect output: acos 3e40000000000001 = near errno 0
// expect output: asin 3ee4f8b588e368f1 = near errno 0
// expect output: acos 3ee4f8b588e368f1 = near errno 0
// expect output: asin 3f847ae147ae147b = near errno 0
// expect output: acos 3f847ae147ae147b = near errno 0
// expect output: asin 3fb0000000000000 = near errno 0
// expect output: acos 3fb0000000000000 = near errno 0
// expect output: asin 3fb999999999999a = near errno 0
// expect output: acos 3fb999999999999a = near errno 0
// expect output: asin 3fc0000000000000 = near errno 0
// expect output: acos 3fc0000000000000 = near errno 0
// expect output: asin 3fc999999999999a = near errno 0
// expect output: acos 3fc999999999999a = near errno 0
// expect output: asin 3fd0000000000000 = near errno 0
// expect output: acos 3fd0000000000000 = near errno 0
// expect output: asin 3fd3333333333333 = near errno 0
// expect output: acos 3fd3333333333333 = near errno 0
// expect output: asin 3fdc000000000000 = near errno 0
// expect output: acos 3fdc000000000000 = near errno 0
// expect output: asin 3fe0000000000000 = near errno 0
// expect output: acos 3fe0000000000000 = near errno 0
// expect output: asin 3fe6000000000000 = near errno 0
// expect output: acos 3fe6000000000000 = near errno 0
// expect output: asin 3fe6a09e667f3bcd = near errno 0
// expect output: acos 3fe6a09e667f3bcd = 3fe921fb54442d18 errno 0
// expect output: asin 3fe8000000000000 = near errno 0
// expect output: acos 3fe8000000000000 = near errno 0
// expect output: asin 3feccccccccccccd = near errno 0
// expect output: acos 3feccccccccccccd = near errno 0
// expect output: asin 3fefae147ae147ae = near errno 0
// expect output: acos 3fefae147ae147ae = near errno 0
// expect output: asin 3feffffde7210be9 = near errno 0
// expect output: acos 3feffffde7210be9 = near errno 0
// expect output: asin 3fefffffffffffff = near errno 0
// expect output: acos 3fefffffffffffff = near errno 0
// expect output: asin 3feffffffffffffe = near errno 0
// expect output: acos 3feffffffffffffe = near errno 0
// expect output: asin 3fefffffffffff9c = near errno 0
// expect output: acos 3fefffffffffff9c = near errno 0
// expect output: asin 3fe0000000000001 = near errno 0
// expect output: acos 3fe0000000000001 = near errno 0
// expect output: asin bfe0000000000000 = near errno 0
// expect output: acos bfe0000000000000 = near errno 0
// expect output: asin bfe6a09e667f3bcd = near errno 0
// expect output: acos bfe6a09e667f3bcd = 4002d97c7f3321d2 errno 0
// expect output: asin bfeccccccccccccd = near errno 0
// expect output: acos bfeccccccccccccd = near errno 0
// expect output: asin bfefffffffffffff = near errno 0
// expect output: acos bfefffffffffffff = near errno 0
// expect output: asin bfeffffffffffffd = near errno 0
// expect output: acos bfeffffffffffffd = near errno 0
// expect output: asin bfd0000000000000 = near errno 0
// expect output: acos bfd0000000000000 = near errno 0
// expect output: asin bfb0000000000000 = near errno 0
// expect output: acos bfb0000000000000 = near errno 0
// expect output: asin bee4f8b588e368f1 = near errno 0
// expect output: acos bee4f8b588e368f1 = near errno 0
// expect output: asin bfd3333333333333 = near errno 0
// expect output: acos bfd3333333333333 = near errno 0
// expect output: asin bfe8000000000000 = near errno 0
// expect output: acos bfe8000000000000 = near errno 0
// expect output: asin 3c90000000000000 = near errno 0
// expect output: acos 3c90000000000000 = 3ff921fb54442d18 errno 0
// expect output: asin 3ca0000000000000 = near errno 0
// expect output: acos 3ca0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan 0000000000000000 = 0000000000000000 errno 0
// expect output: atan 8000000000000000 = 8000000000000000 errno 0
// expect output: atan 7ff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan fff0000000000000 = bff921fb54442d18 errno 0
// expect output: atan 7ff8000000000000 = nan errno 0
// expect output: atan 0010000000000000 = near errno 0
// expect output: atan 8010000000000000 = near errno 0
// expect output: atan 01a56e1fc2f8f359 = near errno 0
// expect output: atan 3e3fffffffffffff = near errno 0
// expect output: atan 3e40000000000000 = near errno 0
// expect output: atan 3e40000000000001 = near errno 0
// expect output: atan 3ee4f8b588e368f1 = near errno 0
// expect output: atan 3f847ae147ae147b = near errno 0
// expect output: atan 3fafffffffffffff = near errno 0
// expect output: atan 3fb0000000000000 = near errno 0
// expect output: atan 3fb0000000000001 = near errno 0
// expect output: atan 3fb999999999999a = near errno 0
// expect output: atan 3fc8000000000000 = near errno 0
// expect output: atan 3fd0000000000000 = near errno 0
// expect output: atan 3fdc000000000000 = near errno 0
// expect output: atan 3fe0000000000000 = near errno 0
// expect output: atan 3fe6000000000000 = near errno 0
// expect output: atan 3feccccccccccccd = near errno 0
// expect output: atan 3fefffffffffffff = 3fe921fb54442d18 errno 0
// expect output: atan 3ff0000000000000 = 3fe921fb54442d18 errno 0
// expect output: atan 3ff0000000000001 = near errno 0
// expect output: atan 3ff3000000000000 = near errno 0
// expect output: atan 3ff8000000000000 = near errno 0
// expect output: atan 4000000000000000 = near errno 0
// expect output: atan 4003800000000000 = near errno 0
// expect output: atan 4008000000000000 = near errno 0
// expect output: atan 4024000000000000 = near errno 0
// expect output: atan 4059000000000000 = near errno 0
// expect output: atan 40f86a0000000000 = near errno 0
// expect output: atan 41a0000000000000 = near errno 0
// expect output: atan 4340000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan 4350000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan 43a0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan 43afffffffffffff = 3ff921fb54442d18 errno 0
// expect output: atan 43b0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan 43b0000000000001 = 3ff921fb54442d18 errno 0
// expect output: atan 4415af1d78b58c40 = 3ff921fb54442d18 errno 0
// expect output: atan 54b249ad2594c37d = 3ff921fb54442d18 errno 0
// expect output: atan 7e37e43c8800759c = 3ff921fb54442d18 errno 0
// expect output: atan 7fe0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan 7fefffffffffffff = 3ff921fb54442d18 errno 0
// expect output: atan bfe0000000000000 = near errno 0
// expect output: atan bff0000000000000 = bfe921fb54442d18 errno 0
// expect output: atan c000000000000000 = near errno 0
// expect output: atan bee4f8b588e368f1 = near errno 0
// expect output: atan fe37e43c8800759c = bff921fb54442d18 errno 0
// expect output: atan ffefffffffffffff = bff921fb54442d18 errno 0
// expect output: atan c008000000000000 = near errno 0
// expect output: atan bfd3333333333333 = near errno 0
// expect output: atan c059000000000000 = near errno 0
// expect output: atan2 0000000000000000 0000000000000000 = 0000000000000000 errno 0
// expect output: atan2 0000000000000000 8000000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 0000000000000000 3ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 0000000000000000 bff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 0000000000000000 7ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 0000000000000000 fff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 0000000000000000 7ff8000000000000 = nan errno 0
// expect output: atan2 0000000000000000 0000000000000001 = 0000000000000000 errno 0
// expect output: atan2 0000000000000000 8000000000000001 = 400921fb54442d18 errno 0
// expect output: atan2 8000000000000000 0000000000000000 = 8000000000000000 errno 0
// expect output: atan2 8000000000000000 8000000000000000 = c00921fb54442d18 errno 0
// expect output: atan2 8000000000000000 3ff0000000000000 = 8000000000000000 errno 0
// expect output: atan2 8000000000000000 bff0000000000000 = c00921fb54442d18 errno 0
// expect output: atan2 8000000000000000 7ff0000000000000 = 8000000000000000 errno 0
// expect output: atan2 8000000000000000 fff0000000000000 = c00921fb54442d18 errno 0
// expect output: atan2 8000000000000000 7ff8000000000000 = nan errno 0
// expect output: atan2 8000000000000000 0000000000000001 = 8000000000000000 errno 0
// expect output: atan2 8000000000000000 8000000000000001 = c00921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 0000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 8000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 bff0000000000000 0000000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 bff0000000000000 8000000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 0010000000000000 0000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 0010000000000000 8000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 0000000000000001 0000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 0000000000000001 8000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff 0000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff 8000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 ffefffffffffffff 0000000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 ffefffffffffffff 8000000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 7ff0000000000000 0000000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 7ff0000000000000 3ff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 7ff0000000000000 bff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 7ff0000000000000 7ff0000000000000 = 3fe921fb54442d18 errno 0
// expect output: atan2 7ff0000000000000 fff0000000000000 = 4002d97c7f3321d2 errno 0
// expect output: atan2 7ff0000000000000 7ff8000000000000 = nan errno 0
// expect output: atan2 7ff0000000000000 7fefffffffffffff = 3ff921fb54442d18 errno 0
// expect output: atan2 7ff0000000000000 0000000000000001 = 3ff921fb54442d18 errno 0
// expect output: atan2 fff0000000000000 0000000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 fff0000000000000 3ff0000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 fff0000000000000 bff0000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 fff0000000000000 7ff0000000000000 = bfe921fb54442d18 errno 0
// expect output: atan2 fff0000000000000 fff0000000000000 = c002d97c7f3321d2 errno 0
// expect output: atan2 fff0000000000000 7ff8000000000000 = nan errno 0
// expect output: atan2 fff0000000000000 7fefffffffffffff = bff921fb54442d18 errno 0
// expect output: atan2 fff0000000000000 0000000000000001 = bff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 7ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 3ff0000000000000 fff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 bff0000000000000 7ff0000000000000 = 8000000000000000 errno 0
// expect output: atan2 bff0000000000000 fff0000000000000 = c00921fb54442d18 errno 0
// expect output: atan2 4008000000000000 7ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 4008000000000000 fff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 0000000000000001 7ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 0000000000000001 fff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff 7ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 7fefffffffffffff fff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 3fe0000000000000 7ff0000000000000 = 0000000000000000 errno 0
// expect output: atan2 3fe0000000000000 fff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 7ff8000000000000 3ff0000000000000 = nan errno 0
// expect output: atan2 7ff8000000000000 0000000000000000 = nan errno 0
// expect output: atan2 7ff8000000000000 7ff8000000000000 = nan errno 0
// expect output: atan2 7ff8000000000000 7ff0000000000000 = nan errno 0
// expect output: atan2 3ff0000000000000 7ff8000000000000 = nan errno 0
// expect output: atan2 3ff0000000000000 3ff0000000000000 = 3fe921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 bff0000000000000 = 4002d97c7f3321d2 errno 0
// expect output: atan2 bff0000000000000 bff0000000000000 = c002d97c7f3321d2 errno 0
// expect output: atan2 bff0000000000000 3ff0000000000000 = bfe921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 4000000000000000 = near errno 0
// expect output: atan2 4000000000000000 3ff0000000000000 = near errno 0
// expect output: atan2 4008000000000000 4010000000000000 = near errno 0
// expect output: atan2 c008000000000000 4010000000000000 = near errno 0
// expect output: atan2 4008000000000000 c010000000000000 = near errno 0
// expect output: atan2 c008000000000000 c010000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 4008000000000000 = near errno 0
// expect output: atan2 3ee4f8b588e368f1 3ff0000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 3ee4f8b588e368f1 = near errno 0
// expect output: atan2 3ff0000000000000 bee4f8b588e368f1 = near errno 0
// expect output: atan2 bff0000000000000 bee4f8b588e368f1 = near errno 0
// expect output: atan2 3e10000000000000 3ff0000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 3e10000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 be10000000000000 = near errno 0
// expect output: atan2 3e40000000000000 3ff0000000000000 = near errno 0
// expect output: atan2 3c30000000000000 3ff0000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 3c30000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 bc30000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 3c40000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 3c20000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 bc20000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3c20000000000000 3ff0000000000000 = near errno 0
// expect output: atan2 3c20000000000000 bff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 3c40000000000000 3ff0000000000000 = near errno 0
// expect output: atan2 3c40000000000000 bff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff 3ff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff bff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 ffefffffffffffff = 400921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff 7fefffffffffffff = 3fe921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff ffefffffffffffff = 4002d97c7f3321d2 errno 0
// expect output: atan2 ffefffffffffffff 7fefffffffffffff = bfe921fb54442d18 errno 0
// expect output: atan2 0010000000000000 7fefffffffffffff = near errno 34
// expect output: atan2 0010000000000000 ffefffffffffffff = 400921fb54442d18 errno 0
// expect output: atan2 0000000000000001 7fefffffffffffff = near errno 34
// expect output: atan2 0000000000000001 ffefffffffffffff = 400921fb54442d18 errno 0
// expect output: atan2 8000000000000001 7fefffffffffffff = near errno 34
// expect output: atan2 0000000000000001 bff0000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 0000000000000001 0000000000000001 = 3fe921fb54442d18 errno 0
// expect output: atan2 0000000000000001 8000000000000001 = 4002d97c7f3321d2 errno 0
// expect output: atan2 0000000000000001 0170000000000000 = near errno 0
// expect output: atan2 0010000000000000 0010000000000000 = 3fe921fb54442d18 errno 0
// expect output: atan2 0010000000000000 0000000000000001 = near errno 0
// expect output: atan2 0000000000000001 0010000000000000 = near errno 0
// expect output: atan2 7fefffffffffffff 0000000000000001 = 3ff921fb54442d18 errno 0
// expect output: atan2 7fefffffffffffff 8000000000000001 = 3ff921fb54442d18 errno 0
// expect output: atan2 000012688b70e62b 7e37e43c8800759c = near errno 34
// expect output: atan2 000012688b70e62b fe37e43c8800759c = 400921fb54442d18 errno 0
// expect output: atan2 0010000000000000 4630000000000000 = near errno 34
// expect output: atan2 0010000000000000 c630000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 0018000000000000 0030000000000000 = near errno 0
// expect output: atan2 3fe0000000000000 3fe0000000000000 = 3fe921fb54442d18 errno 0
// expect output: atan2 3fd3333333333333 3fe6666666666666 = near errno 0
// expect output: atan2 3fe6666666666666 3fd3333333333333 = near errno 0
// expect output: atan2 bfe6666666666666 3fd3333333333333 = near errno 0
// expect output: atan2 4059000000000000 3f50624dd2f1a9fc = near errno 0
// expect output: atan2 3f50624dd2f1a9fc 4059000000000000 = near errno 0
// expect output: atan2 3f50624dd2f1a9fc c059000000000000 = near errno 0
// expect output: atan2 4630000000000000 4270000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 4630000000000000 c270000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 4270000000000000 4630000000000000 = near errno 0
// expect output: atan2 4270000000000000 c630000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 4350000000000000 3ff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 4350000000000000 bff0000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 4350000000000000 = near errno 0
// expect output: atan2 3ff0000000000000 c350000000000000 = 400921fb54442d18 errno 0
// expect output: atan2 43b0000000000000 3ff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 43c0000000000000 bff0000000000000 = 3ff921fb54442d18 errno 0
// expect output: atan2 c3c0000000000000 3ff0000000000000 = bff921fb54442d18 errno 0
// expect output: atan2 7e37e43c8800759c 01a56e1fc2f8f359 = 3ff921fb54442d18 errno 0
// expect output: atan2 01a56e1fc2f8f359 7e37e43c8800759c = near errno 34
// expect output: atan2 01a56e1fc2f8f359 fe37e43c8800759c = 400921fb54442d18 errno 0
// expect output: atan2 01a56e1fc2f8f359 01a56e1fc2f8f359 = 3fe921fb54442d18 errno 0
// expect output: atan2 3ff0000000000000 400921fb54442d18 = near errno 0
// expect output: atan2 400921fb54442d18 3ff0000000000000 = near errno 0
// expect output: atan2 4005bf0a8b145769 c00921f9f01b866e = near errno 0
// expect output: atan2 c01e000000000000 c002000000000000 = near errno 0
// expect output: sin de89ca6b374789ae = near errno 0
// expect output: sin eda3f56c80dc80da = near errno 0
// expect output: sin 57e77311899b504d = near errno 0
// expect output: sin 4005bb3a29b2e3a8 = near errno 0
// expect output: sin 68a6012b01e0967e = near errno 0
// expect output: sin c00b4a4a55203360 = near errno 0
// expect output: cos 57872dd00f7767f2 = near errno 0
// expect output: cos 3fffeb86d68dd4ce = near errno 0
// expect output: cos 69f8a061e9e5806c = near errno 0
// expect output: cos f8fd1c59a5391ca3 = near errno 0
// expect output: cos 3ff1e65ab333a2ec = near errno 0
// expect output: cos 3fffdf9bad55f1a0 = near errno 0
// expect output: tan c0374abe6d82e876 = near errno 0
// expect output: tan f0cc6eacc3b4607c = near errno 0
// expect output: tan bff4cba7a700ac24 = near errno 0
// expect output: tan c390dee5d1d6ce03 = near errno 0
// expect output: tan d3c93ee09bac17bf = near errno 0
// expect output: tan 41b15b318c61c9e8 = near errno 0
// expect output: asin bfafce5d899bc220 = near errno 0
// expect output: asin 3faf29695dbc7080 = near errno 0
// expect output: asin bfafccfc3e829600 = near errno 0
// expect output: asin bfaff3c6c9a4b560 = near errno 0
// expect output: asin 3faedae9b5844280 = near errno 0
// expect output: asin 3fae78abca1fe55e = near errno 0
// expect output: acos 3fefc244180e3bb0 = near errno 0
// expect output: acos 3fefbfb02025f862 = near errno 0
// expect output: acos 3fefbcd22b5b3c7e = near errno 0
// expect output: acos 3fefd3132e44d318 = near errno 0
// expect output: acos 3fedcc2ee1c2122c = near errno 0
// expect output: acos 3fefdd4e0240143c = near errno 0
// expect output: atan bfafd76963eadf37 = near errno 0
// expect output: atan bfaf6b84bcb7d400 = near errno 0
// expect output: atan 3fad79c149670e00 = near errno 0
// expect output: atan 3fae7fd54f0ce040 = near errno 0
// expect output: atan 3fae2c946306aa5c = near errno 0
// expect output: atan bfb0ce9712b2aa00 = near errno 0
// expect output: atan2 bfdb7a254aa62c20 401b97fb73f167a0 = near errno 0
// expect output: atan2 bfba8b622271b17e 3ffa85cb52fcabb0 = near errno 0
// expect output: atan2 3fd47a91bf26a91b 40155731fce3bc4c = near errno 0
// expect output: atan2 bfbe1e84d362649b 3ffebecb9c7e7610 = near errno 0
// expect output: atan2 3fbda66747287ee4 3ffd88b8de0ed4e8 = near errno 0
// expect output: atan2 bfd5fa1f7cde2353 401d58baf8e21b10 = near errno 0

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum
{
  Sin,
  Cos,
  Tan,
  Asin,
  Acos,
  Atan,
  Atan2
};

typedef struct Case Case;

struct Case
{
  int function;
  uint64_t x;
  uint64_t y;
  uint64_t expected;
  int isStrict;
};

static const char* const NAMES[] = {"sin", "cos", "tan", "asin", "acos", "atan", "atan2"};

static const Case CASES[] = {
  {0, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 1},
  {1, 0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 1},
  {2, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 1},
  {0, 0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 1},
  {1, 0x8000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 1},
  {2, 0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 1},
  {0, 0x7ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {1, 0x7ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {2, 0x7ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {0, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {1, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {2, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {0, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {1, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {2, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {0, 0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0},
  {1, 0x0010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0},
  {0, 0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0},
  {1, 0x8010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0},
  {1, 0x0000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {1, 0x8000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {1, 0x000fffffffffffffull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {1, 0x0000000000abcdefull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {0, 0x0028000000000000ull, 0x0000000000000000ull, 0x0028000000000000ull, 0},
  {1, 0x0028000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x0028000000000000ull, 0x0000000000000000ull, 0x0028000000000000ull, 0},
  {0, 0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0},
  {1, 0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0},
  {0, 0x3c30000000000000ull, 0x0000000000000000ull, 0x3c30000000000000ull, 0},
  {1, 0x3c30000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x3c30000000000000ull, 0x0000000000000000ull, 0x3c30000000000000ull, 0},
  {0, 0x3e10000000000000ull, 0x0000000000000000ull, 0x3e10000000000000ull, 0},
  {1, 0x3e10000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x3e10000000000000ull, 0x0000000000000000ull, 0x3e10000000000000ull, 0},
  {0, 0x3e3fffffffffffffull, 0x0000000000000000ull, 0x3e3fffffffffffffull, 0},
  {1, 0x3e3fffffffffffffull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x3e3fffffffffffffull, 0x0000000000000000ull, 0x3e3fffffffffffffull, 0},
  {0, 0x3e40000000000000ull, 0x0000000000000000ull, 0x3e40000000000000ull, 0},
  {1, 0x3e40000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x3e40000000000000ull, 0x0000000000000000ull, 0x3e40000000000000ull, 0},
  {0, 0x3e40000000000001ull, 0x0000000000000000ull, 0x3e40000000000001ull, 0},
  {1, 0x3e40000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x3e40000000000001ull, 0x0000000000000000ull, 0x3e40000000000001ull, 0},
  {0, 0xbe40000000000000ull, 0x0000000000000000ull, 0xbe40000000000000ull, 0},
  {1, 0xbe40000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0xbe40000000000000ull, 0x0000000000000000ull, 0xbe40000000000000ull, 0},
  {0, 0x3e50000000000000ull, 0x0000000000000000ull, 0x3e50000000000000ull, 0},
  {1, 0x3e50000000000000ull, 0x0000000000000000ull, 0x3fefffffffffffffull, 0},
  {2, 0x3e50000000000000ull, 0x0000000000000000ull, 0x3e50000000000000ull, 0},
  {0, 0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8b588e1e8a2ull, 0},
  {1, 0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3feffffffff920c8ull, 0},
  {2, 0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8b588e6698eull, 0},
  {0, 0x3f847ae147ae147bull, 0x0000000000000000ull, 0x3f847acae915e807ull, 0},
  {1, 0x3f847ae147ae147bull, 0x0000000000000000ull, 0x3fefff9724ad97aaull, 0},
  {2, 0x3f847ae147ae147bull, 0x0000000000000000ull, 0x3f847b0e05625f97ull, 0},
  {0, 0x3fb999999999999aull, 0x0000000000000000ull, 0x3fb98eaecb8bcb2cull, 0},
  {1, 0x3fb999999999999aull, 0x0000000000000000ull, 0x3fefd712f9a817c1ull, 0},
  {2, 0x3fb999999999999aull, 0x0000000000000000ull, 0x3fb9af8877430b80ull, 0},
  {0, 0x3fc999999999999aull, 0x0000000000000000ull, 0x3fc96dff233dd2bcull, 0},
  {1, 0x3fc999999999999aull, 0x0000000000000000ull, 0x3fef5cb49577627aull, 0},
  {2, 0x3fc999999999999aull, 0x0000000000000000ull, 0x3fc9f267068a55ecull, 0},
  {0, 0x3fcfffffffffffffull, 0x0000000000000000ull, 0x3fcfaaeed4f31576ull, 0},
  {1, 0x3fcfffffffffffffull, 0x0000000000000000ull, 0x3fef01549f7deea2ull, 0},
  {2, 0x3fcfffffffffffffull, 0x0000000000000000ull, 0x3fd05785a43c4c55ull, 0},
  {0, 0x3fd0000000000000ull, 0x0000000000000000ull, 0x3fcfaaeed4f31577ull, 0},
  {1, 0x3fd0000000000000ull, 0x0000000000000000ull, 0x3fef01549f7deea1ull, 0},
  {2, 0x3fd0000000000000ull, 0x0000000000000000ull, 0x3fd05785a43c4c56ull, 0},
  {0, 0x3fd0000000000001ull, 0x0000000000000000ull, 0x3fcfaaeed4f31579ull, 0},
  {1, 0x3fd0000000000001ull, 0x0000000000000000ull, 0x3fef01549f7deea1ull, 0},
  {2, 0x3fd0000000000001ull, 0x0000000000000000ull, 0x3fd05785a43c4c57ull, 0},
  {0, 0x3fd3333333333333ull, 0x0000000000000000ull, 0x3fd2e9cd95baba33ull, 0},
  {1, 0x3fd3333333333333ull, 0x0000000000000000ull, 0x3fee921dd42f09baull, 0},
  {2, 0x3fd3333333333333ull, 0x0000000000000000ull, 0x3fd3cc2a44e29998ull, 0},
  {0, 0x3fa8000000000000ull, 0x0000000000000000ull, 0x3fa7fdc01032fba9ull, 0},
  {1, 0x3fa8000000000000ull, 0x0000000000000000ull, 0x3feff7006bfdf99full, 0},
  {2, 0x3fa8000000000000ull, 0x0000000000000000ull, 0x3fa80481036e4452ull, 0},
  {0, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fdeaee8744b05f0ull, 0},
  {1, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fec1528065b7d50ull, 0},
  {2, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fe17b4f5bf3474aull, 0},
  {0, 0x3fe6666666666666ull, 0x0000000000000000ull, 0x3fe49d6e694619b8ull, 0},
  {1, 0x3fe6666666666666ull, 0x0000000000000000ull, 0x3fe87996529f9d93ull, 0},
  {2, 0x3fe6666666666666ull, 0x0000000000000000ull, 0x3feaf406c2fc78aeull, 0},
  {0, 0x3fe921fb54442d17ull, 0x0000000000000000ull, 0x3fe6a09e667f3bccull, 0},
  {1, 0x3fe921fb54442d17ull, 0x0000000000000000ull, 0x3fe6a09e667f3bcdull, 0},
  {2, 0x3fe921fb54442d17ull, 0x0000000000000000ull, 0x3feffffffffffffdull, 0},
  {0, 0x3fe921fb54442d18ull, 0x0000000000000000ull, 0x3fe6a09e667f3bccull, 0},
  {1, 0x3fe921fb54442d18ull, 0x0000000000000000ull, 0x3fe6a09e667f3bcdull, 0},
  {2, 0x3fe921fb54442d18ull, 0x0000000000000000ull, 0x3fefffffffffffffull, 0},
  {0, 0x3fe921fb54442d19ull, 0x0000000000000000ull, 0x3fe6a09e667f3bcdull, 0},
  {1, 0x3fe921fb54442d19ull, 0x0000000000000000ull, 0x3fe6a09e667f3bccull, 0},
  {2, 0x3fe921fb54442d19ull, 0x0000000000000000ull, 0x3ff0000000000001ull, 0},
  {0, 0x3fe921fb54cd9d77ull, 0x0000000000000000ull, 0x3fe6a09e66e06ae8ull, 0},
  {1, 0x3fe921fb54cd9d77ull, 0x0000000000000000ull, 0x3fe6a09e661e0cb1ull, 0},
  {2, 0x3fe921fb54cd9d77ull, 0x0000000000000000ull, 0x3ff000000089705full, 0},
  {0, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x3feaed548f090ceeull, 0},
  {1, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x3fe14a280fb5068cull, 0},
  {2, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff8eb245cbee3a6ull, 0},
  {0, 0x3ff8000000000000ull, 0x0000000000000000ull, 0x3fefeb7a9b2c6d8bull, 0},
  {1, 0x3ff8000000000000ull, 0x0000000000000000ull, 0x3fb21bd54fc5f9a7ull, 0},
  {2, 0x3ff8000000000000ull, 0x0000000000000000ull, 0x402c33ed50b88777ull, 0},
  {0, 0x3ff921fb54442d18ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {1, 0x3ff921fb54442d18ull, 0x0000000000000000ull, 0x3c91a62633145c07ull, 0},
  {2, 0x3ff921fb54442d18ull, 0x0000000000000000ull, 0x434d02967c31cdb5ull, 0},
  {0, 0x3ff921fb54442d19ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {1, 0x3ff921fb54442d19ull, 0x0000000000000000ull, 0xbca72cece675d1fdull, 0},
  {2, 0x3ff921fb54442d19ull, 0x0000000000000000ull, 0xc33617a15494767aull, 0},
  {0, 0x4000000000000000ull, 0x0000000000000000ull, 0x3fed18f6ead1b446ull, 0},
  {1, 0x4000000000000000ull, 0x0000000000000000ull, 0xbfdaa22657537205ull, 0},
  {2, 0x4000000000000000ull, 0x0000000000000000ull, 0xc0017af62e0950f8ull, 0},
  {0, 0x4004000000000000ull, 0x0000000000000000ull, 0x3fe326af0dcfcab1ull, 0},
  {1, 0x4004000000000000ull, 0x0000000000000000ull, 0xbfe9a2f7ef858b7dull, 0},
  {2, 0x4004000000000000ull, 0x0000000000000000ull, 0xbfe7e79b4e00bb15ull, 0},
  {0, 0x4008000000000000ull, 0x0000000000000000ull, 0x3fc210386db6d55bull, 0},
  {1, 0x4008000000000000ull, 0x0000000000000000ull, 0xbfefae04be85e5d2ull, 0},
  {2, 0x4008000000000000ull, 0x0000000000000000ull, 0xbfc23ef71254b86full, 0},
  {0, 0x400921fb54442d18ull, 0x0000000000000000ull, 0x3ca1a62633145c07ull, 0},
  {1, 0x400921fb54442d18ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0},
  {2, 0x400921fb54442d18ull, 0x0000000000000000ull, 0xbca1a62633145c07ull, 0},
  {0, 0x400921fb54442d19ull, 0x0000000000000000ull, 0xbcb72cece675d1fdull, 0},
  {1, 0x400921fb54442d19ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0},
  {2, 0x400921fb54442d19ull, 0x0000000000000000ull, 0x3cb72cece675d1fdull, 0},
  {0, 0x4010000000000000ull, 0x0000000000000000ull, 0xbfe837b9dddc1eaeull, 0},
  {1, 0x4010000000000000ull, 0x0000000000000000ull, 0xbfe4eaa606db24c1ull, 0},
  {2, 0x4010000000000000ull, 0x0000000000000000ull, 0x3ff2866f9be4de13ull, 0},
  {0, 0x4012d97c7f3321d2ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0},
  {1, 0x4012d97c7f3321d2ull, 0x0000000000000000ull, 0xbcaa79394c9e8a0aull, 0},
  {2, 0x4012d97c7f3321d2ull, 0x0000000000000000ull, 0x4333570efd768923ull, 0},
  {0, 0x4014000000000000ull, 0x0000000000000000ull, 0xbfeeaf81f5e09933ull, 0},
  {1, 0x4014000000000000ull, 0x0000000000000000ull, 0x3fd22785706b4ad9ull, 0},
  {2, 0x4014000000000000ull, 0x0000000000000000ull, 0xc00b0b4b739bbb07ull, 0},
  {0, 0x4018000000000000ull, 0x0000000000000000ull, 0xbfd1e1f18ab0a2c0ull, 0},
  {1, 0x4018000000000000ull, 0x0000000000000000ull, 0x3feeb9b7097822f5ull, 0},
  {2, 0x4018000000000000ull, 0x0000000000000000ull, 0xbfd29fd86ebb95beull, 0},
  {0, 0x401921fb54442d18ull, 0x0000000000000000ull, 0xbcb1a62633145c07ull, 0},
  {1, 0x401921fb54442d18ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x401921fb54442d18ull, 0x0000000000000000ull, 0xbcb1a62633145c07ull, 0},
  {0, 0x401c000000000000ull, 0x0000000000000000ull, 0x3fe50608c26d0a08ull, 0},
  {1, 0x401c000000000000ull, 0x0000000000000000ull, 0x3fe81ff79ed92017ull, 0},
  {2, 0x401c000000000000ull, 0x0000000000000000ull, 0x3febe2e6e13eea79ull, 0},
  {0, 0x4024000000000000ull, 0x0000000000000000ull, 0xbfe1689ef5f34f52ull, 0},
  {1, 0x4024000000000000ull, 0x0000000000000000ull, 0xbfead9ac890c6b1full, 0},
  {2, 0x4024000000000000ull, 0x0000000000000000ull, 0x3fe4bf5f34be3782ull, 0},
  {0, 0x4036000000000000ull, 0x0000000000000000ull, 0xbf8220a29f6eb9f4ull, 0},
  {1, 0x4036000000000000ull, 0x0000000000000000ull, 0xbfefffadd8d4acdaull, 0},
  {2, 0x4036000000000000ull, 0x0000000000000000ull, 0x3f8220d129b73ef8ull, 0},
  {0, 0x4059000000000000ull, 0x0000000000000000ull, 0xbfe03425b78c4db8ull, 0},
  {1, 0x4059000000000000ull, 0x0000000000000000ull, 0x3feb981dbf665fdfull, 0},
  {2, 0x4059000000000000ull, 0x0000000000000000ull, 0xbfe2ca74d62b5d38ull, 0},
  {0, 0x4076300000000000ull, 0x0000000000000000ull, 0xbeff9bd0307d1de3ull, 0},
  {1, 0x4076300000000000ull, 0x0000000000000000ull, 0xbfefffffffc18e4cull, 0},
  {2, 0x4076300000000000ull, 0x0000000000000000ull, 0x3eff9bd030bacc16ull, 0},
  {0, 0x408f400000000000ull, 0x0000000000000000ull, 0x3fea75cc150a206bull, 0},
  {1, 0x408f400000000000ull, 0x0000000000000000ull, 0x3fe1ff026793f1bbull, 0},
  {2, 0x408f400000000000ull, 0x0000000000000000ull, 0x3ff786729f34311aull, 0},
  {0, 0x40f86a0000000000ull, 0x0000000000000000ull, 0x3fa24daa9c527e96ull, 0},
  {1, 0x40f86a0000000000ull, 0x0000000000000000ull, 0xbfeffac3841b3da7ull, 0},
  {2, 0x40f86a0000000000ull, 0x0000000000000000ull, 0xbfa250a9d503313dull, 0},
  {0, 0x412e848000000000ull, 0x0000000000000000ull, 0xbfd6664b2568d867ull, 0},
  {1, 0x412e848000000000ull, 0x0000000000000000ull, 0x3fedf9df9906d32cull, 0},
  {2, 0x412e848000000000ull, 0x0000000000000000ull, 0xbfd7e9768ab734c0ull, 0},
  {0, 0x412fffffffffffffull, 0x0000000000000000ull, 0x3fd526ccb2de52a8ull, 0},
  {1, 0x412fffffffffffffull, 0x0000000000000000ull, 0x3fee33ada9352c61ull, 0},
  {2, 0x412fffffffffffffull, 0x0000000000000000ull, 0x3fd6692e575533f1ull, 0},
  {0, 0x4130000000000000ull, 0x0000000000000000ull, 0x3fd526ccb2fc8656ull, 0},
  {1, 0x4130000000000000ull, 0x0000000000000000ull, 0x3fee33ada92fe2aeull, 0},
  {2, 0x4130000000000000ull, 0x0000000000000000ull, 0x3fd6692e5779206full, 0},
  {0, 0x4130000000000001ull, 0x0000000000000000ull, 0x3fd526ccb338edb1ull, 0},
  {1, 0x4130000000000001ull, 0x0000000000000000ull, 0x3fee33ada9254f48ull, 0},
  {2, 0x4130000000000001ull, 0x0000000000000000ull, 0x3fd6692e57c0f96cull, 0},
  {0, 0x4130000080000000ull, 0x0000000000000000ull, 0x3fe7c2bb1d7c0924ull, 0},
  {1, 0x4130000080000000ull, 0x0000000000000000ull, 0x3fe56f3082d8f8a6ull, 0},
  {2, 0x4130000080000000ull, 0x0000000000000000ull, 0x3ff1bc8d2742d22aull, 0},
  {0, 0x416312d000000000ull, 0x0000000000000000ull, 0x3fdaea414a8a3352ull, 0},
  {1, 0x416312d000000000ull, 0x0000000000000000ull, 0xbfed085be7a8f4a1ull, 0},
  {2, 0x416312d000000000ull, 0x0000000000000000ull, 0xbfddaa7d34937ac4ull, 0},
  {0, 0x41cdcd6500000000ull, 0x0000000000000000ull, 0x3fe1778cae83c69bull, 0},
  {1, 0x41cdcd6500000000ull, 0x0000000000000000ull, 0x3feacff8c7364234ull, 0},
  {2, 0x41cdcd6500000000ull, 0x0000000000000000ull, 0x3fe4d8b249e3dba7ull, 0},
  {0, 0x4270000000000000ull, 0x0000000000000000ull, 0xbfd9f7122716d5d9ull, 0},
  {1, 0x4270000000000000ull, 0x0000000000000000ull, 0xbfed3f8577b3aa88ull, 0},
  {2, 0x4270000000000000ull, 0x0000000000000000ull, 0x3fdc68795c549234ull, 0},
  {0, 0x4340000000000000ull, 0x0000000000000000ull, 0xbfeb2a66c8f35586ull, 0},
  {1, 0x4340000000000000ull, 0x0000000000000000ull, 0xbfe0e9918bb35aacull, 0},
  {2, 0x4340000000000000ull, 0x0000000000000000ull, 0x3ff9b33af5ae241full, 0},
  {0, 0x430c6bf526340000ull, 0x0000000000000000ull, 0x3feb76f88136cebaull, 0},
  {1, 0x430c6bf526340000ull, 0x0000000000000000ull, 0xbfe06c154609d33full, 0},
  {2, 0x430c6bf526340000ull, 0x0000000000000000ull, 0xbffac23600a95be4ull, 0},
  {0, 0x43b0000000000000ull, 0x0000000000000000ull, 0xbfea94adab06665cull, 0},
  {1, 0x43b0000000000000ull, 0x0000000000000000ull, 0xbfe1d146047d6947ull, 0},
  {2, 0x43b0000000000000ull, 0x0000000000000000ull, 0x3ff7de90e3bee983ull, 0},
  {0, 0x4630000000000000ull, 0x0000000000000000ull, 0xbfebe8ed97ac1f59ull, 0},
  {1, 0x4630000000000000ull, 0x0000000000000000ull, 0x3fdf4eb3ff66e36dull, 0},
  {2, 0x4630000000000000ull, 0x0000000000000000ull, 0xbffc86fbfa8cecc3ull, 0},
  {0, 0x4480f0cf064dd592ull, 0x0000000000000000ull, 0xbfeb453ab76bf397ull, 0},
  {1, 0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x3fe0be2cef01c8f4ull, 0},
  {2, 0x4480f0cf064dd592ull, 0x0000000000000000ull, 0xbffa0f79c1b6b257ull, 0},
  {0, 0x4c70000000000000ull, 0x0000000000000000ull, 0xbfdea642f4f78780ull, 0},
  {1, 0x4c70000000000000ull, 0x0000000000000000ull, 0xbfec17843662ee23ull, 0},
  {2, 0x4c70000000000000ull, 0x0000000000000000ull, 0x3fe174eaa6b7b25dull, 0},
  {0, 0x54b249ad2594c37dull, 0x0000000000000000ull, 0xbfd85c5e5b929359ull, 0},
  {1, 0x54b249ad2594c37dull, 0x0000000000000000ull, 0x3fed9757496841f5ull, 0},
  {2, 0x54b249ad2594c37dull, 0x0000000000000000ull, 0xbfda5807d6f76f7dull, 0},
  {0, 0x6974e718d7d7625aull, 0x0000000000000000ull, 0xbfe49b644938c64cull, 0},
  {1, 0x6974e718d7d7625aull, 0x0000000000000000ull, 0x3fe87b4df51f679eull, 0},
  {2, 0x6974e718d7d7625aull, 0x0000000000000000ull, 0xbfeaef7845d41e88ull, 0},
  {0, 0x7e37e43c8800759cull, 0x0000000000000000ull, 0xbfea2c16b010e385ull, 0},
  {1, 0x7e37e43c8800759cull, 0x0000000000000000ull, 0xbfe2699022adc4c1ull, 0},
  {2, 0x7e37e43c8800759cull, 0x0000000000000000ull, 0x3ff6be411f37ac77ull, 0},
  {0, 0x7e70000000000000ull, 0x0000000000000000ull, 0xbfc460b8ae1c886eull, 0},
  {1, 0x7e70000000000000ull, 0x0000000000000000ull, 0x3fef9785160c8815ull, 0},
  {2, 0x7e70000000000000ull, 0x0000000000000000ull, 0xbfc4a41d560c08ccull, 0},
  {0, 0x7fe0000000000000ull, 0x0000000000000000ull, 0x3fe205248cbdb760ull, 0},
  {1, 0x7fe0000000000000ull, 0x0000000000000000ull, 0xbfea719f26c232bfull, 0},
  {2, 0x7fe0000000000000ull, 0x0000000000000000ull, 0xbfe5ce6b4c0d02a3ull, 0},
  {0, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x3f7452fc98b34e97ull, 0},
  {1, 0x7fefffffffffffffull, 0x0000000000000000ull, 0xbfefffe62ecfab75ull, 0},
  {2, 0x7fefffffffffffffull, 0x0000000000000000ull, 0xbf74530cfe729484ull, 0},
  {0, 0x7506ac5b262ca1ffull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {0, 0x41d0000000000001ull, 0x0000000000000000ull, 0xbfe3c122eebfba67ull, 0},
  {1, 0x41d0000000000001ull, 0x0000000000000000ull, 0x3fe92cb4b9968dc8ull, 0},
  {2, 0x41d0000000000001ull, 0x0000000000000000ull, 0xbfe91c3b439ec482ull, 0},
  {0, 0x426d1a94a2000000ull, 0x0000000000000000ull, 0xbfe38f4477984352ull, 0},
  {1, 0x426d1a94a2000000ull, 0x0000000000000000ull, 0x3fe9538731dff223ull, 0},
  {2, 0x426d1a94a2000000ull, 0x0000000000000000ull, 0xbfe8b6bb0174398full, 0},
  {0, 0x40fe240c9fbe76c9ull, 0x0000000000000000ull, 0xbfeff50e60ab53f9ull, 0},
  {1, 0x40fe240c9fbe76c9ull, 0x0000000000000000ull, 0x3faa74d27c41b22aull, 0},
  {2, 0x40fe240c9fbe76c9ull, 0x0000000000000000ull, 0xc03353a85fe8d6d5ull, 0},
  {0, 0x41032cbd0fba43a7ull, 0x0000000000000000ull, 0xbdb2ab89826c3c3bull, 0},
  {1, 0x41032cbd0fba43a7ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x41032cbd0fba43a7ull, 0x0000000000000000ull, 0xbdb2ab89826c3c3bull, 0},
  {0, 0x413921fb54442d18ull, 0x0000000000000000ull, 0xbdd1a62633145c07ull, 0},
  {1, 0x413921fb54442d18ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
  {2, 0x413921fb54442d18ull, 0x0000000000000000ull, 0xbdd1a62633145c07ull, 0},
  {0, 0xbfe0000000000000ull, 0x0000000000000000ull, 0xbfdeaee8744b05f0ull, 0},
  {1, 0xbfe0000000000000ull, 0x0000000000000000ull, 0x3fec1528065b7d50ull, 0},
  {2, 0xbfe0000000000000ull, 0x0000000000000000ull, 0xbfe17b4f5bf3474aull, 0},
  {0, 0xbff0000000000000ull, 0x0000000000000000ull, 0xbfeaed548f090ceeull, 0},
  {1, 0xbff0000000000000ull, 0x0000000000000000ull, 0x3fe14a280fb5068cull, 0},
  {2, 0xbff0000000000000ull, 0x0000000000000000ull, 0xbff8eb245cbee3a6ull, 0},
  {0, 0xbff921fb54442d18ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0},
  {1, 0xbff921fb54442d18ull, 0x0000000000000000ull, 0x3c91a62633145c07ull, 0},
  {2, 0xbff921fb54442d18ull, 0x0000000000000000ull, 0xc34d02967c31cdb5ull, 0},
  {0, 0xc008000000000000ull, 0x0000000000000000ull, 0xbfc210386db6d55bull, 0},
  {1, 0xc008000000000000ull, 0x0000000000000000ull, 0xbfefae04be85e5d2ull, 0},
  {2, 0xc008000000000000ull, 0x0000000000000000ull, 0x3fc23ef71254b86full, 0},
  {0, 0xc059000000000000ull, 0x0000000000000000ull, 0x3fe03425b78c4db8ull, 0},
  {1, 0xc059000000000000ull, 0x0000000000000000ull, 0x3feb981dbf665fdfull, 0},
  {2, 0xc059000000000000ull, 0x0000000000000000ull, 0x3fe2ca74d62b5d38ull, 0},
  {0, 0xc480f0cf064dd592ull, 0x0000000000000000ull, 0x3feb453ab76bf397ull, 0},
  {1, 0xc480f0cf064dd592ull, 0x0000000000000000ull, 0x3fe0be2cef01c8f4ull, 0},
  {2, 0xc480f0cf064dd592ull, 0x0000000000000000ull, 0x3ffa0f79c1b6b257ull, 0},
  {0, 0xf506ac5b262ca1ffull, 0x0000000000000000ull, 0xbff0000000000000ull, 0},
  {0, 0xfe37e43c8800759cull, 0x0000000000000000ull, 0x3fea2c16b010e385ull, 0},
  {1, 0xfe37e43c8800759cull, 0x0000000000000000ull, 0xbfe2699022adc4c1ull, 0},
  {2, 0xfe37e43c8800759cull, 0x0000000000000000ull, 0xbff6be411f37ac77ull, 0},
  {0, 0xffefffffffffffffull, 0x0000000000000000ull, 0xbf7452fc98b34e97ull, 0},
  {1, 0xffefffffffffffffull, 0x0000000000000000ull, 0xbfefffe62ecfab75ull, 0},
  {2, 0xffefffffffffffffull, 0x0000000000000000ull, 0x3f74530cfe729484ull, 0},
  {0, 0xbfe921fb54442d18ull, 0x0000000000000000ull, 0xbfe6a09e667f3bccull, 0},
  {1, 0xbfe921fb54442d18ull, 0x0000000000000000ull, 0x3fe6a09e667f3bcdull, 0},
  {2, 0xbfe921fb54442d18ull, 0x0000000000000000ull, 0xbfefffffffffffffull, 0},
  {0, 0xc130000000000000ull, 0x0000000000000000ull, 0xbfd526ccb2fc8656ull, 0},
  {1, 0xc130000000000000ull, 0x0000000000000000ull, 0x3fee33ada92fe2aeull, 0},
  {2, 0xc130000000000000ull, 0x0000000000000000ull, 0xbfd6692e5779206full, 0},
  {0, 0xc004000000000000ull, 0x0000000000000000ull, 0xbfe326af0dcfcab1ull, 0},
  {1, 0xc004000000000000ull, 0x0000000000000000ull, 0xbfe9a2f7ef858b7dull, 0},
  {2, 0xc004000000000000ull, 0x0000000000000000ull, 0x3fe7e79b4e00bb15ull, 0},
  {3, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 1},
  {4, 0x0000000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {3, 0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 1},
  {4, 0x8000000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {3, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {4, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 1},
  {3, 0xbff0000000000000ull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {4, 0xbff0000000000000ull, 0x0000000000000000ull, 0x400921fb54442d18ull, 1},
  {3, 0x7ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {4, 0x7ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {3, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {4, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {3, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {4, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {3, 0x4000000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {4, 0x4000000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {3, 0xc000000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {4, 0xc000000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {3, 0x3ff0000000000001ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {4, 0x3ff0000000000001ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {3, 0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0},
  {4, 0x0010000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {4, 0x0000000000000001ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {4, 0x8000000000000001ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {4, 0x000fffffffffffffull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {3, 0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0},
  {4, 0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {3, 0x3c30000000000000ull, 0x0000000000000000ull, 0x3c30000000000000ull, 0},
  {4, 0x3c30000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {3, 0x3e3fffffffffffffull, 0x0000000000000000ull, 0x3e3fffffffffffffull, 0},
  {4, 0x3e3fffffffffffffull, 0x0000000000000000ull, 0x3ff921fb52442d18ull, 0},
  {3, 0x3e40000000000000ull, 0x0000000000000000ull, 0x3e40000000000000ull, 0},
  {4, 0x3e40000000000000ull, 0x0000000000000000ull, 0x3ff921fb52442d18ull, 0},
  {3, 0x3e40000000000001ull, 0x0000000000000000ull, 0x3e40000000000001ull, 0},
  {4, 0x3e40000000000001ull, 0x0000000000000000ull, 0x3ff921fb52442d18ull, 0},
  {3, 0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8b588e4e940ull, 0},
  {4, 0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ff921f0d7e968a6ull, 0},
  {3, 0x3f847ae147ae147bull, 0x0000000000000000ull, 0x3f847af7a68f8eefull, 0},
  {4, 0x3f847ae147ae147bull, 0x0000000000000000ull, 0x3ff8f90564f70dfaull, 0},
  {3, 0x3fb0000000000000ull, 0x0000000000000000ull, 0x3fb002abde953619ull, 0},
  {4, 0x3fb0000000000000ull, 0x0000000000000000ull, 0x3ff821d0965ad9b7ull, 0},
  {3, 0x3fb999999999999aull, 0x0000000000000000ull, 0x3fb9a49276037884ull, 0},
  {4, 0x3fb999999999999aull, 0x0000000000000000ull, 0x3ff787b22ce3f590ull, 0},
  {3, 0x3fc0000000000000ull, 0x0000000000000000ull, 0x3fc00abe0c129e1eull, 0},
  {4, 0x3fc0000000000000ull, 0x0000000000000000ull, 0x3ff720a392c1d955ull, 0},
  {3, 0x3fc999999999999aull, 0x0000000000000000ull, 0x3fc9c618aa4ae23dull, 0},
  {4, 0x3fc999999999999aull, 0x0000000000000000ull, 0x3ff5e9383efad0d1ull, 0},
  {3, 0x3fd0000000000000ull, 0x0000000000000000ull, 0x3fd02be9ce0b87cdull, 0},
  {4, 0x3fd0000000000000ull, 0x0000000000000000ull, 0x3ff51700e0c14b25ull, 0},
  {3, 0x3fd3333333333333ull, 0x0000000000000000ull, 0x3fd380159e14f6ffull, 0},
  {4, 0x3fd3333333333333ull, 0x0000000000000000ull, 0x3ff441f5ecbeef59ull, 0},
  {3, 0x3fdc000000000000ull, 0x0000000000000000ull, 0x3fdcfaf27460fe9full, 0},
  {4, 0x3fdc000000000000ull, 0x0000000000000000ull, 0x3ff1e33eb72bed71ull, 0},
  {3, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fe0c152382d7366ull, 0},
  {4, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x3ff0c152382d7366ull, 0},
  {3, 0x3fe6000000000000ull, 0x0000000000000000ull, 0x3fe841deb5114bb4ull, 0},
  {4, 0x3fe6000000000000ull, 0x0000000000000000ull, 0x3fea0217f3770e7dull, 0},
  {3, 0x3fe6a09e667f3bcdull, 0x0000000000000000ull, 0x3fe921fb54442d19ull, 0},
  {4, 0x3fe6a09e667f3bcdull, 0x0000000000000000ull, 0x3fe921fb54442d18ull, 1},
  {3, 0x3fe8000000000000ull, 0x0000000000000000ull, 0x3feb235315c680dcull, 0},
  {4, 0x3fe8000000000000ull, 0x0000000000000000ull, 0x3fe720a392c1d955ull, 0},
  {3, 0x3feccccccccccccdull, 0x0000000000000000ull, 0x3ff1ea93705fa172ull, 0},
  {4, 0x3feccccccccccccdull, 0x0000000000000000ull, 0x3fdcdd9f8f922e98ull, 0},
  {3, 0x3fefae147ae147aeull, 0x0000000000000000ull, 0x3ff6de3c6f33d51dull, 0},
  {4, 0x3fefae147ae147aeull, 0x0000000000000000ull, 0x3fc21df72882bfd8ull, 0},
  {3, 0x3feffffde7210be9ull, 0x0000000000000000ull, 0x3ff91c306b2c13adull, 0},
  {4, 0x3feffffde7210be9ull, 0x0000000000000000ull, 0x3f572ba46065af16ull, 0},
  {3, 0x3fefffffffffffffull, 0x0000000000000000ull, 0x3ff921fb50442d18ull, 0},
  {4, 0x3fefffffffffffffull, 0x0000000000000000ull, 0x3e50000000000000ull, 0},
  {3, 0x3feffffffffffffeull, 0x0000000000000000ull, 0x3ff921fb4e9c057full, 0},
  {4, 0x3feffffffffffffeull, 0x0000000000000000ull, 0x3e56a09e667f3bcdull, 0},
  {3, 0x3fefffffffffff9cull, 0x0000000000000000ull, 0x3ff921fb2c442d18ull, 0},
  {4, 0x3fefffffffffff9cull, 0x0000000000000000ull, 0x3e84000000000005ull, 0},
  {3, 0x3fe0000000000001ull, 0x0000000000000000ull, 0x3fe0c152382d7367ull, 0},
  {4, 0x3fe0000000000001ull, 0x0000000000000000ull, 0x3ff0c152382d7365ull, 0},
  {3, 0xbfe0000000000000ull, 0x0000000000000000ull, 0xbfe0c152382d7366ull, 0},
  {4, 0xbfe0000000000000ull, 0x0000000000000000ull, 0x4000c152382d7366ull, 0},
  {3, 0xbfe6a09e667f3bcdull, 0x0000000000000000ull, 0xbfe921fb54442d19ull, 0},
  {4, 0xbfe6a09e667f3bcdull, 0x0000000000000000ull, 0x4002d97c7f3321d2ull, 1},
  {3, 0xbfeccccccccccccdull, 0x0000000000000000ull, 0xbff1ea93705fa172ull, 0},
  {4, 0xbfeccccccccccccdull, 0x0000000000000000ull, 0x400586476251e745ull, 0},
  {3, 0xbfefffffffffffffull, 0x0000000000000000ull, 0xbff921fb50442d18ull, 0},
  {4, 0xbfefffffffffffffull, 0x0000000000000000ull, 0x400921fb52442d18ull, 0},
  {3, 0xbfeffffffffffffdull, 0x0000000000000000ull, 0xbff921fb4d568e5eull, 0},
  {4, 0xbfeffffffffffffdull, 0x0000000000000000ull, 0x400921fb50cd5dbbull, 0},
  {3, 0xbfd0000000000000ull, 0x0000000000000000ull, 0xbfd02be9ce0b87cdull, 0},
  {4, 0xbfd0000000000000ull, 0x0000000000000000ull, 0x3ffd2cf5c7c70f0cull, 0},
  {3, 0xbfb0000000000000ull, 0x0000000000000000ull, 0xbfb002abde953619ull, 0},
  {4, 0xbfb0000000000000ull, 0x0000000000000000ull, 0x3ffa2226122d807aull, 0},
  {3, 0xbee4f8b588e368f1ull, 0x0000000000000000ull, 0xbee4f8b588e4e940ull, 0},
  {4, 0xbee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ff92205d09ef18bull, 0},
  {3, 0xbfd3333333333333ull, 0x0000000000000000ull, 0xbfd380159e14f6ffull, 0},
  {4, 0xbfd3333333333333ull, 0x0000000000000000ull, 0x3ffe0200bbc96ad8ull, 0},
  {3, 0xbfe8000000000000ull, 0x0000000000000000ull, 0xbfeb235315c680dcull, 0},
  {4, 0xbfe8000000000000ull, 0x0000000000000000ull, 0x400359d26f93b6c3ull, 0},
  {3, 0x3c90000000000000ull, 0x0000000000000000ull, 0x3c90000000000000ull, 0},
  {4, 0x3c90000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {3, 0x3ca0000000000000ull, 0x0000000000000000ull, 0x3ca0000000000000ull, 0},
  {4, 0x3ca0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 1},
  {5, 0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 1},
  {5, 0x7ff0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0xfff0000000000000ull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {5, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {5, 0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0},
  {5, 0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0},
  {5, 0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0},
  {5, 0x3e3fffffffffffffull, 0x0000000000000000ull, 0x3e3fffffffffffffull, 0},
  {5, 0x3e40000000000000ull, 0x0000000000000000ull, 0x3e40000000000000ull, 0},
  {5, 0x3e40000000000001ull, 0x0000000000000000ull, 0x3e40000000000001ull, 0},
  {5, 0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8b588e06854ull, 0},
  {5, 0x3f847ae147ae147bull, 0x0000000000000000ull, 0x3f847ab48b1efb5dull, 0},
  {5, 0x3fafffffffffffffull, 0x0000000000000000ull, 0x3faff55bb72cfde9ull, 0},
  {5, 0x3fb0000000000000ull, 0x0000000000000000ull, 0x3faff55bb72cfdeaull, 0},
  {5, 0x3fb0000000000001ull, 0x0000000000000000ull, 0x3faff55bb72cfdecull, 0},
  {5, 0x3fb999999999999aull, 0x0000000000000000ull, 0x3fb983e282e2cc4dull, 0},
  {5, 0x3fc8000000000000ull, 0x0000000000000000ull, 0x3fc7b97b4bce5b02ull, 0},
  {5, 0x3fd0000000000000ull, 0x0000000000000000ull, 0x3fcf5b75f92c80ddull, 0},
  {5, 0x3fdc000000000000ull, 0x0000000000000000ull, 0x3fda64eec3cc23fdull, 0},
  {5, 0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fddac670561bb4full, 0},
  {5, 0x3fe6000000000000ull, 0x0000000000000000ull, 0x3fe345f01cce37bbull, 0},
  {5, 0x3feccccccccccccdull, 0x0000000000000000ull, 0x3fe77338a80603beull, 0},
  {5, 0x3fefffffffffffffull, 0x0000000000000000ull, 0x3fe921fb54442d18ull, 1},
  {5, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x3fe921fb54442d18ull, 1},
  {5, 0x3ff0000000000001ull, 0x0000000000000000ull, 0x3fe921fb54442d19ull, 0},
  {5, 0x3ff3000000000000ull, 0x0000000000000000ull, 0x3febde70ed439fe7ull, 0},
  {5, 0x3ff8000000000000ull, 0x0000000000000000ull, 0x3fef730bd281f69bull, 0},
  {5, 0x4000000000000000ull, 0x0000000000000000ull, 0x3ff1b6e192ebbe44ull, 0},
  {5, 0x4003800000000000ull, 0x0000000000000000ull, 0x3ff2e75728833a54ull, 0},
  {5, 0x4008000000000000ull, 0x0000000000000000ull, 0x3ff3fc176b7a8560ull, 0},
  {5, 0x4024000000000000ull, 0x0000000000000000ull, 0x3ff789bd2c160054ull, 0},
  {5, 0x4059000000000000ull, 0x0000000000000000ull, 0x3ff8f905eb2def22ull, 0},
  {5, 0x40f86a0000000000ull, 0x0000000000000000ull, 0x3ff921f0d7e968a8ull, 0},
  {5, 0x41a0000000000000ull, 0x0000000000000000ull, 0x3ff921fb52442d18ull, 0},
  {5, 0x4340000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x4350000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x43a0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x43afffffffffffffull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x43b0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x43b0000000000001ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x4415af1d78b58c40ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x54b249ad2594c37dull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x7e37e43c8800759cull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x7fe0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {5, 0xbfe0000000000000ull, 0x0000000000000000ull, 0xbfddac670561bb4full, 0},
  {5, 0xbff0000000000000ull, 0x0000000000000000ull, 0xbfe921fb54442d18ull, 1},
  {5, 0xc000000000000000ull, 0x0000000000000000ull, 0xbff1b6e192ebbe44ull, 0},
  {5, 0xbee4f8b588e368f1ull, 0x0000000000000000ull, 0xbee4f8b588e06854ull, 0},
  {5, 0xfe37e43c8800759cull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {5, 0xffefffffffffffffull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {5, 0xc008000000000000ull, 0x0000000000000000ull, 0xbff3fc176b7a8560ull, 0},
  {5, 0xbfd3333333333333ull, 0x0000000000000000ull, 0xbfd2a73a661eaf06ull, 0},
  {5, 0xc059000000000000ull, 0x0000000000000000ull, 0xbff8f905eb2def22ull, 0},
  {6, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x0000000000000000ull, 0x8000000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x0000000000000000ull, 0x3ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x0000000000000000ull, 0xbff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x0000000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x0000000000000000ull, 0xfff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x0000000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x0000000000000000ull, 0x0000000000000001ull, 0x0000000000000000ull, 1},
  {6, 0x0000000000000000ull, 0x8000000000000001ull, 0x400921fb54442d18ull, 1},
  {6, 0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 1},
  {6, 0x8000000000000000ull, 0x8000000000000000ull, 0xc00921fb54442d18ull, 1},
  {6, 0x8000000000000000ull, 0x3ff0000000000000ull, 0x8000000000000000ull, 1},
  {6, 0x8000000000000000ull, 0xbff0000000000000ull, 0xc00921fb54442d18ull, 1},
  {6, 0x8000000000000000ull, 0x7ff0000000000000ull, 0x8000000000000000ull, 1},
  {6, 0x8000000000000000ull, 0xfff0000000000000ull, 0xc00921fb54442d18ull, 1},
  {6, 0x8000000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x8000000000000000ull, 0x0000000000000001ull, 0x8000000000000000ull, 1},
  {6, 0x8000000000000000ull, 0x8000000000000001ull, 0xc00921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x8000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0xbff0000000000000ull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0xbff0000000000000ull, 0x8000000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0x0010000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x0010000000000000ull, 0x8000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x0000000000000001ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x0000000000000001ull, 0x8000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0x8000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0xffefffffffffffffull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0xffefffffffffffffull, 0x8000000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0x7ff0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7ff0000000000000ull, 0x3ff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7ff0000000000000ull, 0xbff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x3fe921fb54442d18ull, 1},
  {6, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x4002d97c7f3321d2ull, 1},
  {6, 0x7ff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x7ff0000000000000ull, 0x7fefffffffffffffull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7ff0000000000000ull, 0x0000000000000001ull, 0x3ff921fb54442d18ull, 1},
  {6, 0xfff0000000000000ull, 0x0000000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0xfff0000000000000ull, 0x3ff0000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0xfff0000000000000ull, 0xbff0000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0xfff0000000000000ull, 0x7ff0000000000000ull, 0xbfe921fb54442d18ull, 1},
  {6, 0xfff0000000000000ull, 0xfff0000000000000ull, 0xc002d97c7f3321d2ull, 1},
  {6, 0xfff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0xfff0000000000000ull, 0x7fefffffffffffffull, 0xbff921fb54442d18ull, 1},
  {6, 0xfff0000000000000ull, 0x0000000000000001ull, 0xbff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x3ff0000000000000ull, 0xfff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0xbff0000000000000ull, 0x7ff0000000000000ull, 0x8000000000000000ull, 1},
  {6, 0xbff0000000000000ull, 0xfff0000000000000ull, 0xc00921fb54442d18ull, 1},
  {6, 0x4008000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x4008000000000000ull, 0xfff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x0000000000000001ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x0000000000000001ull, 0xfff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x3fe0000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 1},
  {6, 0x3fe0000000000000ull, 0xfff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x7ff8000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x7ff8000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x7ff8000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x7ff8000000000000ull, 0x7ff0000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x3ff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 1},
  {6, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x3fe921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0xbff0000000000000ull, 0x4002d97c7f3321d2ull, 1},
  {6, 0xbff0000000000000ull, 0xbff0000000000000ull, 0xc002d97c7f3321d2ull, 1},
  {6, 0xbff0000000000000ull, 0x3ff0000000000000ull, 0xbfe921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x4000000000000000ull, 0x3fddac670561bb4full, 0},
  {6, 0x4000000000000000ull, 0x3ff0000000000000ull, 0x3ff1b6e192ebbe44ull, 0},
  {6, 0x4008000000000000ull, 0x4010000000000000ull, 0x3fe4978fa3269ee1ull, 0},
  {6, 0xc008000000000000ull, 0x4010000000000000ull, 0xbfe4978fa3269ee1ull, 0},
  {6, 0x4008000000000000ull, 0xc010000000000000ull, 0x4003fc176b7a8560ull, 0},
  {6, 0xc008000000000000ull, 0xc010000000000000ull, 0xc003fc176b7a8560ull, 0},
  {6, 0x3ff0000000000000ull, 0x4008000000000000ull, 0x3fd4978fa3269ee1ull, 0},
  {6, 0x3ee4f8b588e368f1ull, 0x3ff0000000000000ull, 0x3ee4f8b588e06854ull, 0},
  {6, 0x3ff0000000000000ull, 0x3ee4f8b588e368f1ull, 0x3ff921f0d7e968a8ull, 0},
  {6, 0x3ff0000000000000ull, 0xbee4f8b588e368f1ull, 0x3ff92205d09ef188ull, 0},
  {6, 0xbff0000000000000ull, 0xbee4f8b588e368f1ull, 0xbff92205d09ef188ull, 0},
  {6, 0x3e10000000000000ull, 0x3ff0000000000000ull, 0x3e10000000000000ull, 0},
  {6, 0x3ff0000000000000ull, 0x3e10000000000000ull, 0x3ff921fb54042d18ull, 0},
  {6, 0x3ff0000000000000ull, 0xbe10000000000000ull, 0x3ff921fb54842d18ull, 0},
  {6, 0x3e40000000000000ull, 0x3ff0000000000000ull, 0x3e40000000000000ull, 0},
  {6, 0x3c30000000000000ull, 0x3ff0000000000000ull, 0x3c30000000000000ull, 0},
  {6, 0x3ff0000000000000ull, 0x3c30000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0xbc30000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x3c40000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x3c20000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0xbc20000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3c20000000000000ull, 0x3ff0000000000000ull, 0x3c20000000000000ull, 0},
  {6, 0x3c20000000000000ull, 0xbff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x3c40000000000000ull, 0x3ff0000000000000ull, 0x3c40000000000000ull, 0},
  {6, 0x3c40000000000000ull, 0xbff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0xbff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0xffefffffffffffffull, 0x400921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0x3fe921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0xffefffffffffffffull, 0x4002d97c7f3321d2ull, 1},
  {6, 0xffefffffffffffffull, 0x7fefffffffffffffull, 0xbfe921fb54442d18ull, 1},
  {6, 0x0010000000000000ull, 0x7fefffffffffffffull, 0x0000000000000000ull, 0},
  {6, 0x0010000000000000ull, 0xffefffffffffffffull, 0x400921fb54442d18ull, 1},
  {6, 0x0000000000000001ull, 0x7fefffffffffffffull, 0x0000000000000000ull, 0},
  {6, 0x0000000000000001ull, 0xffefffffffffffffull, 0x400921fb54442d18ull, 1},
  {6, 0x8000000000000001ull, 0x7fefffffffffffffull, 0x8000000000000000ull, 0},
  {6, 0x0000000000000001ull, 0xbff0000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x0000000000000001ull, 0x0000000000000001ull, 0x3fe921fb54442d18ull, 1},
  {6, 0x0000000000000001ull, 0x8000000000000001ull, 0x4002d97c7f3321d2ull, 1},
  {6, 0x0000000000000001ull, 0x0170000000000000ull, 0x3b50000000000000ull, 0},
  {6, 0x0010000000000000ull, 0x0010000000000000ull, 0x3fe921fb54442d18ull, 1},
  {6, 0x0010000000000000ull, 0x0000000000000001ull, 0x3ff921fb54442d17ull, 0},
  {6, 0x0000000000000001ull, 0x0010000000000000ull, 0x3cb0000000000000ull, 0},
  {6, 0x7fefffffffffffffull, 0x0000000000000001ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x7fefffffffffffffull, 0x8000000000000001ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x000012688b70e62bull, 0x7e37e43c8800759cull, 0x0000000000000000ull, 0},
  {6, 0x000012688b70e62bull, 0xfe37e43c8800759cull, 0x400921fb54442d18ull, 1},
  {6, 0x0010000000000000ull, 0x4630000000000000ull, 0x0000000000000000ull, 0},
  {6, 0x0010000000000000ull, 0xc630000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x0018000000000000ull, 0x0030000000000000ull, 0x3fd6f61941e4def1ull, 0},
  {6, 0x3fe0000000000000ull, 0x3fe0000000000000ull, 0x3fe921fb54442d18ull, 1},
  {6, 0x3fd3333333333333ull, 0x3fe6666666666666ull, 0x3fd9e9bf3d20dc71ull, 0},
  {6, 0x3fe6666666666666ull, 0x3fd3333333333333ull, 0x3ff2a78b84fbf5fcull, 0},
  {6, 0xbfe6666666666666ull, 0x3fd3333333333333ull, 0xbff2a78b84fbf5fcull, 0},
  {6, 0x4059000000000000ull, 0x3f50624dd2f1a9fcull, 0x3ff921f0d7e968a8ull, 0},
  {6, 0x3f50624dd2f1a9fcull, 0x4059000000000000ull, 0x3ee4f8b588e06853ull, 0},
  {6, 0x3f50624dd2f1a9fcull, 0xc059000000000000ull, 0x400921f61616cae0ull, 0},
  {6, 0x4630000000000000ull, 0x4270000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x4630000000000000ull, 0xc270000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x4270000000000000ull, 0x4630000000000000ull, 0x3c30000000000000ull, 0},
  {6, 0x4270000000000000ull, 0xc630000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x4350000000000000ull, 0x3ff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x4350000000000000ull, 0xbff0000000000000ull, 0x3ff921fb54442d19ull, 0},
  {6, 0x3ff0000000000000ull, 0x4350000000000000ull, 0x3c90000000000000ull, 0},
  {6, 0x3ff0000000000000ull, 0xc350000000000000ull, 0x400921fb54442d18ull, 1},
  {6, 0x43b0000000000000ull, 0x3ff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x43c0000000000000ull, 0xbff0000000000000ull, 0x3ff921fb54442d18ull, 1},
  {6, 0xc3c0000000000000ull, 0x3ff0000000000000ull, 0xbff921fb54442d18ull, 1},
  {6, 0x7e37e43c8800759cull, 0x01a56e1fc2f8f359ull, 0x3ff921fb54442d18ull, 1},
  {6, 0x01a56e1fc2f8f359ull, 0x7e37e43c8800759cull, 0x0000000000000000ull, 0},
  {6, 0x01a56e1fc2f8f359ull, 0xfe37e43c8800759cull, 0x400921fb54442d18ull, 1},
  {6, 0x01a56e1fc2f8f359ull, 0x01a56e1fc2f8f359ull, 0x3fe921fb54442d18ull, 1},
  {6, 0x3ff0000000000000ull, 0x400921fb54442d18ull, 0x3fd3b90ac4853d17ull, 0},
  {6, 0x400921fb54442d18ull, 0x3ff0000000000000ull, 0x3ff433b8a322ddd3ull, 0},
  {6, 0x4005bf0a8b145769ull, 0xc00921f9f01b866eull, 0x40036d2c95bc3218ull, 0},
  {6, 0xc01e000000000000ull, 0xc002000000000000ull, 0xbffdcbc9edcbd8daull, 0},
  {0, 0xde89ca6b374789aeull, 0x0000000000000000ull, 0xbfd2f84be0f4dd75ull, 0},
  {0, 0xeda3f56c80dc80daull, 0x0000000000000000ull, 0xbfdc3c49ebc588cdull, 0},
  {0, 0x57e77311899b504dull, 0x0000000000000000ull, 0xbfdde6e053fd6b61ull, 0},
  {0, 0x4005bb3a29b2e3a8ull, 0x0000000000000000ull, 0x3fda660c36040d6full, 0},
  {0, 0x68a6012b01e0967eull, 0x0000000000000000ull, 0x3fddfb26474ab9a3ull, 0},
  {0, 0xc00b4a4a55203360ull, 0x0000000000000000ull, 0x3fd10d1af423c0ffull, 0},
  {1, 0x57872dd00f7767f2ull, 0x0000000000000000ull, 0x3fd85b0b07c77897ull, 0},
  {1, 0x3fffeb86d68dd4ceull, 0x0000000000000000ull, 0xbfda57998442fa4bull, 0},
  {1, 0x69f8a061e9e5806cull, 0x0000000000000000ull, 0xbfdbe9fe5fe6b74full, 0},
  {1, 0xf8fd1c59a5391ca3ull, 0x0000000000000000ull, 0xbfda1eb9d2c24143ull, 0},
  {1, 0x3ff1e65ab333a2ecull, 0x0000000000000000ull, 0x3fdbf4d06a79fc27ull, 0},
  {1, 0x3fffdf9bad55f1a0ull, 0x0000000000000000ull, 0xbfda2c1f53263a05ull, 0},
  {2, 0xc0374abe6d82e876ull, 0x0000000000000000ull, 0xc00ce8a23e44e743ull, 0},
  {2, 0xf0cc6eacc3b4607cull, 0x0000000000000000ull, 0x400d8e022dc9d058ull, 0},
  {2, 0xbff4cba7a700ac24ull, 0x0000000000000000ull, 0xc00cc91cc247ac27ull, 0},
  {2, 0xc390dee5d1d6ce03ull, 0x0000000000000000ull, 0x400db87e468242a1ull, 0},
  {2, 0xd3c93ee09bac17bfull, 0x0000000000000000ull, 0xc00da76a6bc4680bull, 0},
  {2, 0x41b15b318c61c9e8ull, 0x0000000000000000ull, 0xc00cb8e8e4e6f748ull, 0},
  {3, 0xbfafce5d899bc220ull, 0x0000000000000000ull, 0xbfafd39c8982a62full, 0},
  {3, 0x3faf29695dbc7080ull, 0x0000000000000000ull, 0x3faf2e584c32d20aull, 0},
  {3, 0xbfafccfc3e829600ull, 0x0000000000000000ull, 0xbfafd23a8f6c264dull, 0},
  {3, 0xbfaff3c6c9a4b560ull, 0x0000000000000000ull, 0xbfaff91867f38946ull, 0},
  {3, 0x3faedae9b5844280ull, 0x0000000000000000ull, 0x3faedfb3af1375e0ull, 0},
  {3, 0x3fae78abca1fe55eull, 0x0000000000000000ull, 0x3fae7d488a12b363ull, 0},
  {4, 0x3fefc244180e3bb0ull, 0x0000000000000000ull, 0x3fbf72bb146ae421ull, 0},
  {4, 0x3fefbfb02025f862ull, 0x0000000000000000ull, 0x3fc00ca9c199f657ull, 0},
  {4, 0x3fefbcd22b5b3c7eull, 0x0000000000000000ull, 0x3fc0675e7d04daeeull, 0},
  {4, 0x3fefd3132e44d318ull, 0x0000000000000000ull, 0x3fbad29ecf4c6454ull, 0},
  {4, 0x3fedcc2ee1c2122cull, 0x0000000000000000ull, 0x3fd7e21754ab54a3ull, 0},
  {4, 0x3fefdd4e0240143cull, 0x0000000000000000ull, 0x3fb791c460090049ull, 0},
  {5, 0xbfafd76963eadf37ull, 0x0000000000000000ull, 0xbfafcced5646195cull, 0},
  {5, 0xbfaf6b84bcb7d400ull, 0x0000000000000000ull, 0xbfaf6171b3b5b07aull, 0},
  {5, 0x3fad79c149670e00ull, 0x0000000000000000ull, 0x3fad716f75701467ull, 0},
  {5, 0x3fae7fd54f0ce040ull, 0x0000000000000000ull, 0x3fae769e1885bcefull, 0},
  {5, 0x3fae2c946306aa5cull, 0x0000000000000000ull, 0x3fae23a7bc9cda46ull, 0},
  {5, 0xbfb0ce9712b2aa00ull, 0x0000000000000000ull, 0xbfb0c86ca2786569ull, 0},
  {6, 0xbfdb7a254aa62c20ull, 0x401b97fb73f167a0ull, 0xbfafd2e42b78bd6dull, 0},
  {6, 0xbfba8b622271b17eull, 0x3ffa85cb52fcabb0ull, 0xbfaffc134a1cd8b0ull, 0},
  {6, 0x3fd47a91bf26a91bull, 0x40155731fce3bc4cull, 0x3faeabc4af98cfa9ull, 0},
  {6, 0xbfbe1e84d362649bull, 0x3ffebecb9c7e7610ull, 0xbfaf4f2d4c0041acull, 0},
  {6, 0x3fbda66747287ee4ull, 0x3ffd88b8de0ed4e8ull, 0x3fb00ab232091585ull, 0},
  {6, 0xbfd5fa1f7cde2353ull, 0x401d58baf8e21b10ull, 0xbfa7f256eb7af137ull, 0},
};

static double FromBits(uint64_t _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static uint64_t ToBits(double _value)
{
  uint64_t bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

static double Call(int _function, double _x, double _y)
{
  switch (_function)
  {
  case Sin:
    return sin(_x);
  case Cos:
    return cos(_x);
  case Tan:
    return tan(_x);
  case Asin:
    return asin(_x);
  case Acos:
    return acos(_x);
  case Atan:
    return atan(_x);
  default:
    return atan2(_x, _y);
  }
}

int main(void)
{
  for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; ++index)
  {
    const Case* test = &CASES[index];
    errno = 0;
    const double result = Call(test->function, FromBits(test->x), FromBits(test->y));
    const int error = errno;
    const uint64_t bits = ToBits(result);
    printf("%s %016llx", NAMES[test->function], (unsigned long long)test->x);
    if (test->function == Atan2)
    {
      printf(" %016llx", (unsigned long long)test->y);
    }
    if (result != result)
    {
      printf(" = nan errno %d\n", error);
    }
    else if (test->isStrict)
    {
      printf(" = %016llx errno %d\n", (unsigned long long)bits, error);
    }
    else if ((bits >> 63) == (test->expected >> 63) && bits - test->expected + 1 <= 2)
    {
      printf(" = near errno %d\n", error);
    }
    else
    {
      printf(" = far %016llx errno %d\n", (unsigned long long)bits, error);
    }
  }
  return 0;
}
