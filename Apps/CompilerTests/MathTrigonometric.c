// Apps/CompilerTests/MathTrigonometric.c
//
// The trigonometric functions of math.h for float (stage 3), as a compiler test (ADR-015): sinf, cosf, tanf, asinf, acosf,
// atanf and atan2f, each correctly rounded, on special values, edges, huge arguments and ordinary ones. A line is the
// function, the bits of its argument or arguments, the result as a hexadecimal floating constant (`nan` for a number
// that is not a number, whose sign differs from one machine to the next) and what errno is afterwards, cleared before
// each call. The inputs are those on which the reference compiler's library, glibc 2.39, gives the exact value's
// nearest float: its sinf, tanf, acosf, atanf and atan2f are within one unit and not always the nearest, so the inputs
// where it is not (some are the arguments one float from a multiple of pi/2, or a quotient near a tie) are not here, and
// neither are the ones that underflow, because glibc does not set errno for those; the known-answer tests of
// NccCoreTests have them. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: sinf 7f800000 nan 33
// expect output: sinf ff800000 nan 33
// expect output: sinf 7fc00000 nan 0
// expect output: sinf 00000000 0x0p+0 0
// expect output: sinf 80000000 -0x0p+0 0
// expect output: sinf 00800000 0x1p-126 0
// expect output: sinf 80800000 -0x1p-126 0
// expect output: sinf 12345678 0x1.68acfp-91 0
// expect output: sinf 38000000 0x1p-15 0
// expect output: sinf 39800000 0x1p-12 0
// expect output: sinf 397fffff 0x1.fffffep-13 0
// expect output: sinf 3a000000 0x1.fffffep-12 0
// expect output: sinf 3b000000 0x1.ffffeap-10 0
// expect output: sinf 3c000000 0x1.fffeaap-8 0
// expect output: sinf 3dcccccd 0x1.98eaeep-4 0
// expect output: sinf 3e800000 0x1.faaeeep-3 0
// expect output: sinf 3f000000 0x1.eaee88p-2 0
// expect output: sinf 3f333333 0x1.49d6e6p-1 0
// expect output: sinf 3f490fdb 0x1.6a09e6p-1 0
// expect output: sinf 3f800000 0x1.aed548p-1 0
// expect output: sinf 3fa00000 0x1.e5e15p-1 0
// expect output: sinf 40000000 0x1.d18f6ep-1 0
// expect output: sinf 40490fdb -0x1.777a5cp-24 0
// expect output: sinf 40800000 -0x1.837b9ep-1 0
// expect output: sinf 40c90fdb 0x1.777a5cp-23 0
// expect output: sinf 41200000 -0x1.1689fp-1 0
// expect output: sinf 477fff00 0x1.f6709p-1 0
// expect output: sinf 47c35000 0x1.24daaap-5 0
// expect output: sinf 49742400 -0x1.6664b2p-2 0
// expect output: sinf 501502f9 -0x1.f334c8p-2 0
// expect output: sinf 4b800000 -0x1.8f22f8p-1 0
// expect output: sinf 58bc9b00 -0x1.fb4b3ap-1 0
// expect output: sinf 437ce5f1 0x1p+0 0
// expect output: sinf 50a3e87f 0x1p+0 0
// expect output: sinf 6f79be45 0x1p+0 0
// expect output: sinf bf490fdb -0x1.6a09e6p-1 0
// expect output: sinf bfa00000 -0x1.e5e15p-1 0
// expect output: sinf bfc00000 -0x1.feb7aap-1 0
// expect output: sinf c0400000 -0x1.210386p-3 0
// expect output: sinf c0490fdb 0x1.777a5cp-24 0
// expect output: sinf c0800000 0x1.837b9ep-1 0
// expect output: sinf c0b00000 0x1.693c94p-1 0
// expect output: sinf c0c90fdb -0x1.777a5cp-23 0
// expect output: sinf c2c80000 0x1.03425cp-1 0
// expect output: cosf 7f800000 nan 33
// expect output: cosf ff800000 nan 33
// expect output: cosf 7fc00000 nan 0
// expect output: cosf 00000000 0x1p+0 0
// expect output: cosf 80000000 0x1p+0 0
// expect output: cosf 00000001 0x1p+0 0
// expect output: cosf 80000001 0x1p+0 0
// expect output: cosf 007fffff 0x1p+0 0
// expect output: cosf 00800000 0x1p+0 0
// expect output: cosf 80800000 0x1p+0 0
// expect output: cosf 12345678 0x1p+0 0
// expect output: cosf 38000000 0x1p+0 0
// expect output: cosf 39800000 0x1p+0 0
// expect output: cosf 397fffff 0x1p+0 0
// expect output: cosf 3a000000 0x1.fffffcp-1 0
// expect output: cosf 3b000000 0x1.ffffcp-1 0
// expect output: cosf 3c000000 0x1.fffcp-1 0
// expect output: cosf 3dcccccd 0x1.fd713p-1 0
// expect output: cosf 3e800000 0x1.f0154ap-1 0
// expect output: cosf 3f000000 0x1.c1528p-1 0
// expect output: cosf 3fc90fdb -0x1.777a5cp-25 0
// expect output: cosf 40000000 -0x1.aa2266p-2 0
// expect output: cosf 40800000 -0x1.4eaa6p-1 0
// expect output: cosf 40b00000 0x1.6ad6c4p-1 0
// expect output: cosf 40c90fdb 0x1p+0 0
// expect output: cosf 40e00000 0x1.81ff7ap-1 0
// expect output: cosf 42c80000 0x1.b981dcp-1 0
// expect output: cosf 477fff00 0x1.89ebaap-3 0
// expect output: cosf 4b189680 -0x1.d085bep-1 0
// expect output: cosf 60ad78ec 0x1.822e46p-1 0
// expect output: cosf 7f7fffff 0x1.b4bf2cp-1 0
// expect output: cosf 4b800000 0x1.40ad68p-1 0
// expect output: cosf 5f000000 0x1.82aa38p-7 0
// expect output: cosf 7e800000 0x1.e3479p-1 0
// expect output: cosf 50a3e87f -0x1.149dbp-29 0
// expect output: cosf bdcccccd 0x1.fd713p-1 0
// expect output: cosf bf000000 0x1.c1528p-1 0
// expect output: cosf bf490fdb 0x1.6a09e6p-1 0
// expect output: cosf c0000000 -0x1.aa2266p-2 0
// expect output: cosf c0490fdb -0x1p+0 0
// expect output: cosf c0800000 -0x1.4eaa6p-1 0
// expect output: cosf c0c90fdb 0x1p+0 0
// expect output: cosf c1b00000 -0x1.fffadep-1 0
// expect output: cosf c2c80000 0x1.b981dcp-1 0
// expect output: tanf 7f800000 nan 33
// expect output: tanf ff800000 nan 33
// expect output: tanf 7fc00000 nan 0
// expect output: tanf 00000000 0x0p+0 0
// expect output: tanf 80000000 -0x0p+0 0
// expect output: tanf 00800000 0x1p-126 0
// expect output: tanf 80800000 -0x1p-126 0
// expect output: tanf 12345678 0x1.68acfp-91 0
// expect output: tanf 38000000 0x1p-15 0
// expect output: tanf 39800000 0x1p-12 0
// expect output: tanf 397fffff 0x1.fffffep-13 0
// expect output: tanf 3a000000 0x1.000002p-11 0
// expect output: tanf 3b000000 0x1.000016p-9 0
// expect output: tanf 3c000000 0x1.000156p-7 0
// expect output: tanf 3dcccccd 0x1.9af888p-4 0
// expect output: tanf 3e800000 0x1.05785ap-2 0
// expect output: tanf 3f000000 0x1.17b4f6p-1 0
// expect output: tanf 3f333333 0x1.af406cp-1 0
// expect output: tanf 3f490fdb 0x1p+0 0
// expect output: tanf 3f800000 0x1.8eb246p+0 0
// expect output: tanf 3fa00000 0x1.813994p+1 0
// expect output: tanf 3fc00000 0x1.c33ed6p+3 0
// expect output: tanf 40000000 -0x1.17af62p+1 0
// expect output: tanf 40400000 -0x1.23ef72p-3 0
// expect output: tanf 40e00000 0x1.be2e6ep-1 0
// expect output: tanf 41b00000 0x1.220d12p-7 0
// expect output: tanf 43b18000 0x1.f9bd04p-16 0
// expect output: tanf 447a0000 0x1.78672ap+0 0
// expect output: tanf 4640e6b6 -0x1.fbea92p-1 0
// expect output: tanf 477fff00 0x1.46862ep+2 0
// expect output: tanf 47800000 -0x1.eae27p-1 0
// expect output: tanf 501502f9 -0x1.1dep-1 0
// expect output: tanf 7f7fffff -0x1.393d94p-1 0
// expect output: tanf 5f000000 0x1.52f50ep+6 0
// expect output: tanf 437ce5f1 -0x1.c7ae6ep+27 0
// expect output: tanf 50a3e87f -0x1.d9d75p+28 0
// expect output: tanf 6f79be45 -0x1.274c1cp+29 0
// expect output: tanf bdcccccd -0x1.9af888p-4 0
// expect output: tanf bf000000 -0x1.17b4f6p-1 0
// expect output: tanf bf800000 -0x1.8eb246p+0 0
// expect output: tanf bfa00000 -0x1.813994p+1 0
// expect output: tanf c0490fdb -0x1.777a5cp-24 0
// expect output: tanf c0800000 -0x1.2866fap+0 0
// expect output: tanf c0e00000 -0x1.be2e6ep-1 0
// expect output: asinf 7fc00000 nan 0
// expect output: asinf 7f800000 nan 33
// expect output: asinf ff800000 nan 33
// expect output: asinf 3f800000 0x1.921fb6p+0 0
// expect output: asinf bf800000 -0x1.921fb6p+0 0
// expect output: asinf 3f800001 nan 33
// expect output: asinf bf800001 nan 33
// expect output: asinf 40000000 nan 33
// expect output: asinf 00000000 0x0p+0 0
// expect output: asinf 80000000 -0x0p+0 0
// expect output: asinf 00800000 0x1p-126 0
// expect output: asinf 38000000 0x1p-15 0
// expect output: asinf 39800000 0x1p-12 0
// expect output: asinf 3a000000 0x1p-11 0
// expect output: asinf 3c000000 0x1.0000aap-7 0
// expect output: asinf 3e800000 0x1.02be9cp-2 0
// expect output: asinf 3dcccccd 0x1.9a4928p-4 0
// expect output: asinf 3e800000 0x1.02be9cp-2 0
// expect output: asinf 3e99999a 0x1.38015ap-2 0
// expect output: asinf 3f000000 0x1.0c1524p-1 0
// expect output: asinf 3f19999a 0x1.4978fcp-1 0
// expect output: asinf 3f3504f4 0x1.921fb8p-1 0
// expect output: asinf 3f400000 0x1.b23532p-1 0
// expect output: asinf 3f666666 0x1.1ea936p+0 0
// expect output: asinf 3f7d70a4 0x1.6de3c8p+0 0
// expect output: asinf 3f7fffff 0x1.920914p+0 0
// expect output: asinf 3f7ffffe 0x1.91ffb6p+0 0
// expect output: asinf 3f7f0000 0x1.7b7d34p+0 0
// expect output: asinf bf000000 -0x1.0c1524p-1 0
// expect output: asinf be99999a -0x1.38015ap-2 0
// expect output: asinf bf400000 -0x1.b23532p-1 0
// expect output: asinf bf7fffff -0x1.920914p+0 0
// expect output: asinf 3effffff 0x1.0c1522p-1 0
// expect output: asinf 3f000001 0x1.0c1526p-1 0
// expect output: asinf b2000000 -0x1p-27 0
// expect output: asinf 33000000 0x1p-25 0
// expect output: asinf 3a800000 0x1.000002p-10 0
// expect output: asinf 33800000 0x1p-24 0
// expect output: acosf 7fc00000 nan 0
// expect output: acosf 7f800000 nan 33
// expect output: acosf ff800000 nan 33
// expect output: acosf 3f800000 0x0p+0 0
// expect output: acosf bf800000 0x1.921fb6p+1 0
// expect output: acosf 3f800001 nan 33
// expect output: acosf bf800001 nan 33
// expect output: acosf 40000000 nan 33
// expect output: acosf 00000000 0x1.921fb6p+0 0
// expect output: acosf 80000000 0x1.921fb6p+0 0
// expect output: acosf 00000001 0x1.921fb6p+0 0
// expect output: acosf 80000001 0x1.921fb6p+0 0
// expect output: acosf 007fffff 0x1.921fb6p+0 0
// expect output: acosf 00800000 0x1.921fb6p+0 0
// expect output: acosf 38000000 0x1.921db6p+0 0
// expect output: acosf 39800000 0x1.920fb6p+0 0
// expect output: acosf 3a000000 0x1.91ffb6p+0 0
// expect output: acosf 3c000000 0x1.901fb4p+0 0
// expect output: acosf 3e800000 0x1.51700ep+0 0
// expect output: acosf 3dcccccd 0x1.787b22p+0 0
// expect output: acosf 3e800000 0x1.51700ep+0 0
// expect output: acosf 3e99999a 0x1.441f5ep+0 0
// expect output: acosf 3f000000 0x1.0c1524p+0 0
// expect output: acosf 3f19999a 0x1.dac67p-1 0
// expect output: acosf 3f3504f4 0x1.921fb4p-1 0
// expect output: acosf 3f400000 0x1.720a3ap-1 0
// expect output: acosf 3f666666 0x1.cdd9fcp-2 0
// expect output: acosf 3f7d70a4 0x1.21df6ap-3 0
// expect output: acosf 3f7fffff 0x1.6a09e6p-12 0
// expect output: acosf 3f7ffffe 0x1p-11 0
// expect output: acosf 3f7f0000 0x1.6a2818p-4 0
// expect output: acosf bf000000 0x1.0c1524p+1 0
// expect output: acosf be99999a 0x1.e0200cp+0 0
// expect output: acosf bf7fffff 0x1.921464p+1 0
// expect output: acosf 3effffff 0x1.0c1524p+0 0
// expect output: acosf 3f000001 0x1.0c1522p+0 0
// expect output: acosf b2000000 0x1.921fb6p+0 0
// expect output: acosf 33000000 0x1.921fb4p+0 0
// expect output: acosf 3a800000 0x1.91dfb6p+0 0
// expect output: acosf 33800000 0x1.921fb4p+0 0
// expect output: atanf 7fc00000 nan 0
// expect output: atanf 7f800000 0x1.921fb6p+0 0
// expect output: atanf ff800000 -0x1.921fb6p+0 0
// expect output: atanf 00000000 0x0p+0 0
// expect output: atanf 80000000 -0x0p+0 0
// expect output: atanf 00800000 0x1p-126 0
// expect output: atanf 38000000 0x1p-15 0
// expect output: atanf 39800000 0x1p-12 0
// expect output: atanf 3c000000 0x1.fffd56p-8 0
// expect output: atanf 3e800000 0x1.f5b76p-3 0
// expect output: atanf 3f000000 0x1.dac67p-2 0
// expect output: atanf 3f800000 0x1.921fb6p-1 0
// expect output: atanf bf800000 -0x1.921fb6p-1 0
// expect output: atanf 3fc00000 0x1.f730bep-1 0
// expect output: atanf 40000000 0x1.1b6e1ap+0 0
// expect output: atanf 40400000 0x1.3fc176p+0 0
// expect output: atanf 41200000 0x1.789bd2p+0 0
// expect output: atanf 42c80000 0x1.8f905ep+0 0
// expect output: atanf 47c35000 0x1.921f0ep+0 0
// expect output: atanf 501502f9 0x1.921fb6p+0 0
// expect output: atanf 60ad78ec 0x1.921fb6p+0 0
// expect output: atanf 7149f2ca 0x1.921fb6p+0 0
// expect output: atanf 7f7fffff 0x1.921fb6p+0 0
// expect output: atanf ff7fffff -0x1.921fb6p+0 0
// expect output: atanf 3dcccccd 0x1.983e28p-4 0
// expect output: atanf 3e99999a 0x1.2a73a8p-2 0
// expect output: atanf 3f333333 0x1.38b112p-1 0
// expect output: atanf 3f666666 0x1.77338ap-1 0
// expect output: atanf 3f8ccccd 0x1.aa7c86p-1 0
// expect output: atanf 3f800001 0x1.921fb8p-1 0
// expect output: atanf 3f7ffffe 0x1.921fb4p-1 0
// expect output: atanf 4b000000 0x1.921fb4p+0 0
// expect output: atanf 4d000000 0x1.921fb6p+0 0
// expect output: atanf bf000000 -0x1.dac67p-2 0
// expect output: atanf c0200000 -0x1.30b6d8p+0 0
// expect output: atanf c2f6e979 -0x1.900cep+0 0
// expect output: atan2f 00000000 00000000 0x0p+0 0
// expect output: atan2f 00000000 80000000 0x1.921fb6p+1 0
// expect output: atan2f 00000000 00000001 0x0p+0 0
// expect output: atan2f 00000000 3f800000 0x0p+0 0
// expect output: atan2f 00000000 bf800000 0x1.921fb6p+1 0
// expect output: atan2f 00000000 40000000 0x0p+0 0
// expect output: atan2f 00000000 7f7fffff 0x0p+0 0
// expect output: atan2f 00000000 7f800000 0x0p+0 0
// expect output: atan2f 00000000 ff800000 0x1.921fb6p+1 0
// expect output: atan2f 00000000 7fc00000 nan 0
// expect output: atan2f 80000000 00000000 -0x0p+0 0
// expect output: atan2f 80000000 80000000 -0x1.921fb6p+1 0
// expect output: atan2f 80000000 00000001 -0x0p+0 0
// expect output: atan2f 80000000 3f800000 -0x0p+0 0
// expect output: atan2f 80000000 bf800000 -0x1.921fb6p+1 0
// expect output: atan2f 80000000 40000000 -0x0p+0 0
// expect output: atan2f 80000000 7f7fffff -0x0p+0 0
// expect output: atan2f 80000000 7f800000 -0x0p+0 0
// expect output: atan2f 80000000 ff800000 -0x1.921fb6p+1 0
// expect output: atan2f 80000000 7fc00000 nan 0
// expect output: atan2f 00000001 00000000 0x1.921fb6p+0 0
// expect output: atan2f 00000001 80000000 0x1.921fb6p+0 0
// expect output: atan2f 00000001 00000001 0x1.921fb6p-1 0
// expect output: atan2f 00000001 bf800000 0x1.921fb6p+1 0
// expect output: atan2f 00000001 40000000 0x0p+0 34
// expect output: atan2f 00000001 7f7fffff 0x0p+0 34
// expect output: atan2f 00000001 7f800000 0x0p+0 0
// expect output: atan2f 00000001 ff800000 0x1.921fb6p+1 0
// expect output: atan2f 00000001 7fc00000 nan 0
// expect output: atan2f 3f800000 00000000 0x1.921fb6p+0 0
// expect output: atan2f 3f800000 80000000 0x1.921fb6p+0 0
// expect output: atan2f 3f800000 00000001 0x1.921fb6p+0 0
// expect output: atan2f 3f800000 3f800000 0x1.921fb6p-1 0
// expect output: atan2f 3f800000 bf800000 0x1.2d97c8p+1 0
// expect output: atan2f 3f800000 40000000 0x1.dac67p-2 0
// expect output: atan2f 3f800000 7f800000 0x0p+0 0
// expect output: atan2f 3f800000 ff800000 0x1.921fb6p+1 0
// expect output: atan2f 3f800000 7fc00000 nan 0
// expect output: atan2f bf800000 00000000 -0x1.921fb6p+0 0
// expect output: atan2f bf800000 80000000 -0x1.921fb6p+0 0
// expect output: atan2f bf800000 00000001 -0x1.921fb6p+0 0
// expect output: atan2f bf800000 3f800000 -0x1.921fb6p-1 0
// expect output: atan2f bf800000 bf800000 -0x1.2d97c8p+1 0
// expect output: atan2f bf800000 40000000 -0x1.dac67p-2 0
// expect output: atan2f bf800000 7f800000 -0x0p+0 0
// expect output: atan2f bf800000 ff800000 -0x1.921fb6p+1 0
// expect output: atan2f bf800000 7fc00000 nan 0
// expect output: atan2f 40000000 00000000 0x1.921fb6p+0 0
// expect output: atan2f 40000000 80000000 0x1.921fb6p+0 0
// expect output: atan2f 40000000 00000001 0x1.921fb6p+0 0
// expect output: atan2f ff7fffff 20000000 -0x1.921fb6p+0 0
// expect output: atan2f 40400000 42c80000 0x1.eb5f64p-6 0
// expect output: atan2f 7fc00000 ff7fffff nan 0
// expect output: atan2f 00000001 5f000000 0x0p+0 34
// expect output: atan2f c0000000 80000000 -0x1.921fb6p+0 0
// expect output: atan2f 501502f9 3f333333 0x1.921fb6p+0 0
// expect output: atan2f 501502f9 00000001 0x1.921fb6p+0 0
// expect output: atan2f 80000001 00800000 -0x1p-23 0
// expect output: atan2f 3f000000 3f800000 0x1.dac67p-2 0
// expect output: atan2f 80000001 40400000 -0x0p+0 34
// expect output: atan2f 2edbe6ff 2edbe6ff 0x1.921fb6p-1 0
// expect output: atan2f 80000000 40400000 -0x0p+0 0
// expect output: atan2f d8674967 e3cbecaf -0x1.921fb4p+1 0
// expect output: atan2f c0000000 7fc00000 nan 0
// expect output: atan2f 3dcccccd 3f800000 0x1.983e28p-4 0
// expect output: atan2f 00000000 3dcccccd 0x0p+0 0
// expect output: atan2f 42c80000 40400000 0x1.8a7238p+0 0
// expect output: atan2f 3f333333 c2bcda8c 0x1.912cccp+1 0
// expect output: atan2f 42a3adff 420077f1 0x1.326322p+0 0
// expect output: atan2f 2edbe6ff ff800000 0x1.921fb6p+1 0
// expect output: atan2f 00800000 20000000 0x1p-63 0
// expect output: atan2f 80000001 7f7fffff -0x0p+0 34
// expect output: atan2f 422d4d5f 4206ec14 0x1.d18d32p-1 0
// expect output: atan2f ff800000 3f000000 -0x1.921fb6p+0 0
// expect output: atan2f 40000000 40400000 0x1.2d0eaep-1 0
// expect output: atan2f 20000000 00000000 0x1.921fb6p+0 0
// expect output: atan2f cb5b8598 445f05a3 -0x1.921ba4p+0 0
// expect output: atan2f 7fc00000 40400000 nan 0
// expect output: atan2f 7f800000 c28d5be6 0x1.921fb6p+0 0
// expect output: atan2f 7fc00000 3fc00000 nan 0
// expect output: atan2f ae4091ac b82b2d7f -0x1.921facp+1 0
// expect output: atan2f 20000000 7fc00000 nan 0
// expect output: atan2f 3dcccccd 20000000 0x1.921fb6p+0 0
// expect output: atan2f 42c80000 c2b2f842 0x1.267f3ep+1 0
// expect output: atan2f 7f7fffff 3dcccccd 0x1.921fb6p+0 0
// expect output: atan2f bf800000 3fc00000 -0x1.2d0eaep-1 0
// expect output: atan2f 00800000 00000000 0x1.921fb6p+0 0
// expect output: atan2f 3f000000 3fc00000 0x1.4978fap-2 0
// expect output: atan2f 80000000 2edbe6ff -0x0p+0 0
// expect output: atan2f 5f000000 ff800000 0x1.921fb6p+1 0
// expect output: atan2f 80000000 20000000 -0x0p+0 0
// expect output: atan2f 40400000 00000001 0x1.921fb6p+0 0
// expect output: atan2f 3dcccccd 40000000 0x1.99425ap-5 0
// expect output: atan2f 3f333333 3f000000 0x1.e6ae14p-1 0
// expect output: atan2f 3fc00000 501502f9 0x1.49da7ep-33 0
// expect output: atan2f bac2b11c 2d12a457 -0x1.921fb6p+0 0
// expect output: atan2f 501502f9 3f800000 0x1.921fb6p+0 0
// expect output: atan2f 80000000 501502f9 -0x0p+0 0
// expect output: atan2f ff7fffff 42c80000 -0x1.921fb6p+0 0
// expect output: atan2f 80000001 40000000 -0x0p+0 34
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static float FromBits(uint32_t _bits)
{
  float value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static void Show(const char* _name, uint32_t _first, uint32_t _second, int _isPair, float _result)
{
  if (_isPair)
  {
    printf("%s %08x %08x ", _name, (unsigned)_first, (unsigned)_second);
  }
  else
  {
    printf("%s %08x ", _name, (unsigned)_first);
  }
  if (_result != _result)
  {
    printf("nan %d\n", errno);
  }
  else
  {
    printf("%a %d\n", (double)_result, errno);
  }
}

static const uint32_t SINF_INPUTS[] = {
  0x7f800000u, 0xff800000u, 0x7fc00000u, 0x00000000u, 0x80000000u, 0x00800000u, 0x80800000u, 0x12345678u, 0x38000000u,
  0x39800000u, 0x397fffffu, 0x3a000000u, 0x3b000000u, 0x3c000000u, 0x3dcccccdu, 0x3e800000u, 0x3f000000u, 0x3f333333u,
  0x3f490fdbu, 0x3f800000u, 0x3fa00000u, 0x40000000u, 0x40490fdbu, 0x40800000u, 0x40c90fdbu, 0x41200000u, 0x477fff00u,
  0x47c35000u, 0x49742400u, 0x501502f9u, 0x4b800000u, 0x58bc9b00u, 0x437ce5f1u, 0x50a3e87fu, 0x6f79be45u, 0xbf490fdbu,
  0xbfa00000u, 0xbfc00000u, 0xc0400000u, 0xc0490fdbu, 0xc0800000u, 0xc0b00000u, 0xc0c90fdbu, 0xc2c80000u};
static const uint32_t COSF_INPUTS[] = {
  0x7f800000u, 0xff800000u, 0x7fc00000u, 0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007fffffu, 0x00800000u,
  0x80800000u, 0x12345678u, 0x38000000u, 0x39800000u, 0x397fffffu, 0x3a000000u, 0x3b000000u, 0x3c000000u, 0x3dcccccdu,
  0x3e800000u, 0x3f000000u, 0x3fc90fdbu, 0x40000000u, 0x40800000u, 0x40b00000u, 0x40c90fdbu, 0x40e00000u, 0x42c80000u,
  0x477fff00u, 0x4b189680u, 0x60ad78ecu, 0x7f7fffffu, 0x4b800000u, 0x5f000000u, 0x7e800000u, 0x50a3e87fu, 0xbdcccccdu,
  0xbf000000u, 0xbf490fdbu, 0xc0000000u, 0xc0490fdbu, 0xc0800000u, 0xc0c90fdbu, 0xc1b00000u, 0xc2c80000u};
static const uint32_t TANF_INPUTS[] = {
  0x7f800000u, 0xff800000u, 0x7fc00000u, 0x00000000u, 0x80000000u, 0x00800000u, 0x80800000u, 0x12345678u, 0x38000000u,
  0x39800000u, 0x397fffffu, 0x3a000000u, 0x3b000000u, 0x3c000000u, 0x3dcccccdu, 0x3e800000u, 0x3f000000u, 0x3f333333u,
  0x3f490fdbu, 0x3f800000u, 0x3fa00000u, 0x3fc00000u, 0x40000000u, 0x40400000u, 0x40e00000u, 0x41b00000u, 0x43b18000u,
  0x447a0000u, 0x4640e6b6u, 0x477fff00u, 0x47800000u, 0x501502f9u, 0x7f7fffffu, 0x5f000000u, 0x437ce5f1u, 0x50a3e87fu,
  0x6f79be45u, 0xbdcccccdu, 0xbf000000u, 0xbf800000u, 0xbfa00000u, 0xc0490fdbu, 0xc0800000u, 0xc0e00000u};
static const uint32_t ASINF_INPUTS[] = {
  0x7fc00000u, 0x7f800000u, 0xff800000u, 0x3f800000u, 0xbf800000u, 0x3f800001u, 0xbf800001u, 0x40000000u, 0x00000000u, 0x80000000u,
  0x00800000u, 0x38000000u, 0x39800000u, 0x3a000000u, 0x3c000000u, 0x3e800000u, 0x3dcccccdu, 0x3e800000u, 0x3e99999au, 0x3f000000u,
  0x3f19999au, 0x3f3504f4u, 0x3f400000u, 0x3f666666u, 0x3f7d70a4u, 0x3f7fffffu, 0x3f7ffffeu, 0x3f7f0000u, 0xbf000000u, 0xbe99999au,
  0xbf400000u, 0xbf7fffffu, 0x3effffffu, 0x3f000001u, 0xb2000000u, 0x33000000u, 0x3a800000u, 0x33800000u};
static const uint32_t ACOSF_INPUTS[] = {
  0x7fc00000u, 0x7f800000u, 0xff800000u, 0x3f800000u, 0xbf800000u, 0x3f800001u, 0xbf800001u, 0x40000000u, 0x00000000u, 0x80000000u,
  0x00000001u, 0x80000001u, 0x007fffffu, 0x00800000u, 0x38000000u, 0x39800000u, 0x3a000000u, 0x3c000000u, 0x3e800000u, 0x3dcccccdu,
  0x3e800000u, 0x3e99999au, 0x3f000000u, 0x3f19999au, 0x3f3504f4u, 0x3f400000u, 0x3f666666u, 0x3f7d70a4u, 0x3f7fffffu, 0x3f7ffffeu,
  0x3f7f0000u, 0xbf000000u, 0xbe99999au, 0xbf7fffffu, 0x3effffffu, 0x3f000001u, 0xb2000000u, 0x33000000u, 0x3a800000u, 0x33800000u};
static const uint32_t ATANF_INPUTS[] = {
  0x7fc00000u, 0x7f800000u, 0xff800000u, 0x00000000u, 0x80000000u, 0x00800000u, 0x38000000u, 0x39800000u, 0x3c000000u,
  0x3e800000u, 0x3f000000u, 0x3f800000u, 0xbf800000u, 0x3fc00000u, 0x40000000u, 0x40400000u, 0x41200000u, 0x42c80000u,
  0x47c35000u, 0x501502f9u, 0x60ad78ecu, 0x7149f2cau, 0x7f7fffffu, 0xff7fffffu, 0x3dcccccdu, 0x3e99999au, 0x3f333333u,
  0x3f666666u, 0x3f8ccccdu, 0x3f800001u, 0x3f7ffffeu, 0x4b000000u, 0x4d000000u, 0xbf000000u, 0xc0200000u, 0xc2f6e979u};
static const uint32_t ATAN2F_INPUTS[][2] = {
  {0x00000000u, 0x00000000u}, {0x00000000u, 0x80000000u}, {0x00000000u, 0x00000001u}, {0x00000000u, 0x3f800000u},
  {0x00000000u, 0xbf800000u}, {0x00000000u, 0x40000000u}, {0x00000000u, 0x7f7fffffu}, {0x00000000u, 0x7f800000u},
  {0x00000000u, 0xff800000u}, {0x00000000u, 0x7fc00000u}, {0x80000000u, 0x00000000u}, {0x80000000u, 0x80000000u},
  {0x80000000u, 0x00000001u}, {0x80000000u, 0x3f800000u}, {0x80000000u, 0xbf800000u}, {0x80000000u, 0x40000000u},
  {0x80000000u, 0x7f7fffffu}, {0x80000000u, 0x7f800000u}, {0x80000000u, 0xff800000u}, {0x80000000u, 0x7fc00000u},
  {0x00000001u, 0x00000000u}, {0x00000001u, 0x80000000u}, {0x00000001u, 0x00000001u}, {0x00000001u, 0xbf800000u},
  {0x00000001u, 0x40000000u}, {0x00000001u, 0x7f7fffffu}, {0x00000001u, 0x7f800000u}, {0x00000001u, 0xff800000u},
  {0x00000001u, 0x7fc00000u}, {0x3f800000u, 0x00000000u}, {0x3f800000u, 0x80000000u}, {0x3f800000u, 0x00000001u},
  {0x3f800000u, 0x3f800000u}, {0x3f800000u, 0xbf800000u}, {0x3f800000u, 0x40000000u}, {0x3f800000u, 0x7f800000u},
  {0x3f800000u, 0xff800000u}, {0x3f800000u, 0x7fc00000u}, {0xbf800000u, 0x00000000u}, {0xbf800000u, 0x80000000u},
  {0xbf800000u, 0x00000001u}, {0xbf800000u, 0x3f800000u}, {0xbf800000u, 0xbf800000u}, {0xbf800000u, 0x40000000u},
  {0xbf800000u, 0x7f800000u}, {0xbf800000u, 0xff800000u}, {0xbf800000u, 0x7fc00000u}, {0x40000000u, 0x00000000u},
  {0x40000000u, 0x80000000u}, {0x40000000u, 0x00000001u}, {0xff7fffffu, 0x20000000u}, {0x40400000u, 0x42c80000u},
  {0x7fc00000u, 0xff7fffffu}, {0x00000001u, 0x5f000000u}, {0xc0000000u, 0x80000000u}, {0x501502f9u, 0x3f333333u},
  {0x501502f9u, 0x00000001u}, {0x80000001u, 0x00800000u}, {0x3f000000u, 0x3f800000u}, {0x80000001u, 0x40400000u},
  {0x2edbe6ffu, 0x2edbe6ffu}, {0x80000000u, 0x40400000u}, {0xd8674967u, 0xe3cbecafu}, {0xc0000000u, 0x7fc00000u},
  {0x3dcccccdu, 0x3f800000u}, {0x00000000u, 0x3dcccccdu}, {0x42c80000u, 0x40400000u}, {0x3f333333u, 0xc2bcda8cu},
  {0x42a3adffu, 0x420077f1u}, {0x2edbe6ffu, 0xff800000u}, {0x00800000u, 0x20000000u}, {0x80000001u, 0x7f7fffffu},
  {0x422d4d5fu, 0x4206ec14u}, {0xff800000u, 0x3f000000u}, {0x40000000u, 0x40400000u}, {0x20000000u, 0x00000000u},
  {0xcb5b8598u, 0x445f05a3u}, {0x7fc00000u, 0x40400000u}, {0x7f800000u, 0xc28d5be6u}, {0x7fc00000u, 0x3fc00000u},
  {0xae4091acu, 0xb82b2d7fu}, {0x20000000u, 0x7fc00000u}, {0x3dcccccdu, 0x20000000u}, {0x42c80000u, 0xc2b2f842u},
  {0x7f7fffffu, 0x3dcccccdu}, {0xbf800000u, 0x3fc00000u}, {0x00800000u, 0x00000000u}, {0x3f000000u, 0x3fc00000u},
  {0x80000000u, 0x2edbe6ffu}, {0x5f000000u, 0xff800000u}, {0x80000000u, 0x20000000u}, {0x40400000u, 0x00000001u},
  {0x3dcccccdu, 0x40000000u}, {0x3f333333u, 0x3f000000u}, {0x3fc00000u, 0x501502f9u}, {0xbac2b11cu, 0x2d12a457u},
  {0x501502f9u, 0x3f800000u}, {0x80000000u, 0x501502f9u}, {0xff7fffffu, 0x42c80000u}, {0x80000001u, 0x40000000u}};

int main(void)
{
  for (size_t index = 0; index < sizeof SINF_INPUTS / sizeof SINF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = sinf(FromBits(SINF_INPUTS[index]));
    Show("sinf", SINF_INPUTS[index], 0, 0, result);
  }
  for (size_t index = 0; index < sizeof COSF_INPUTS / sizeof COSF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = cosf(FromBits(COSF_INPUTS[index]));
    Show("cosf", COSF_INPUTS[index], 0, 0, result);
  }
  for (size_t index = 0; index < sizeof TANF_INPUTS / sizeof TANF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = tanf(FromBits(TANF_INPUTS[index]));
    Show("tanf", TANF_INPUTS[index], 0, 0, result);
  }
  for (size_t index = 0; index < sizeof ASINF_INPUTS / sizeof ASINF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = asinf(FromBits(ASINF_INPUTS[index]));
    Show("asinf", ASINF_INPUTS[index], 0, 0, result);
  }
  for (size_t index = 0; index < sizeof ACOSF_INPUTS / sizeof ACOSF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = acosf(FromBits(ACOSF_INPUTS[index]));
    Show("acosf", ACOSF_INPUTS[index], 0, 0, result);
  }
  for (size_t index = 0; index < sizeof ATANF_INPUTS / sizeof ATANF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = atanf(FromBits(ATANF_INPUTS[index]));
    Show("atanf", ATANF_INPUTS[index], 0, 0, result);
  }
  for (size_t index = 0; index < sizeof ATAN2F_INPUTS / sizeof ATAN2F_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = atan2f(FromBits(ATAN2F_INPUTS[index][0]), FromBits(ATAN2F_INPUTS[index][1]));
    Show("atan2f", ATAN2F_INPUTS[index][0], ATAN2F_INPUTS[index][1], 1, result);
  }
  return 0;
}
