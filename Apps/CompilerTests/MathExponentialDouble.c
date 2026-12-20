// Apps/CompilerTests/MathExponentialDouble.c
//
// The double exponentials, logarithms, powers and hyperbolic functions of math.h (stage 3), as a compiler test (ADR-015): each
// within one unit in the last place, on special values, edges of the range and ordinary arguments. A line is the function, the
// bits of its argument or arguments, then the answer and what errno is afterwards, cleared before each call. Where the
// correctly rounded result is the exact value or a special value of C's Annex F the answer is its bits in hexadecimal (`nan`
// for a number that is not a number, whose sign differs from one machine to the next), and the reference compiler's library
// must give exactly that. Elsewhere the answer is `near` when the result is within one unit in the last place of the value
// that MPFR rounds the exact one to (hard-coded below), and the two libraries may differ by a unit, so that is all the line says.
// The inputs are those on which the reference compiler's library, glibc 2.39, agrees with MPFR in that sense and in errno;
// the others are in the known-answer tests of NccCoreTests (MathExponentialDoubleTests.cpp) and not here. Where glibc differs:
// its cbrt is not the cube root of a perfect cube (cbrt(27) is not 3 exactly, among others) and is a unit or more off in a few
// other inputs; exp, exp2, expm1, log1p, sinh, tanh, asinh, atanh, hypot and pow leave errno alone where a subnormal result is
// not exact, which C asks ERANGE for (and pow(DBL_MAX, -1), whose result is subnormal, among them); and log10 of 0x1.a9ff7fe77be1ep+0
// is more than a unit off. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: exp 0000000000000000 3ff0000000000000 0
// expect output: exp 8000000000000000 3ff0000000000000 0
// expect output: exp 7ff0000000000000 7ff0000000000000 0
// expect output: exp fff0000000000000 0000000000000000 0
// expect output: exp 7ff8000000000000 nan 0
// expect output: exp 7fefffffffffffff 7ff0000000000000 34
// expect output: exp ffefffffffffffff 0000000000000000 34
// expect output: exp 0010000000000000 3ff0000000000000 0
// expect output: exp 8010000000000000 3ff0000000000000 0
// expect output: exp 0000000000000001 3ff0000000000000 0
// expect output: exp 8000000000000001 3ff0000000000000 0
// expect output: exp 0000000000000003 3ff0000000000000 0
// expect output: exp 01a56e1fc2f8f359 3ff0000000000000 0
// expect output: exp 81a56e1fc2f8f359 3ff0000000000000 0
// expect output: exp 4202a05f20000000 7ff0000000000000 34
// expect output: exp c202a05f20000000 0000000000000000 34
// expect output: exp 40f86a0000000000 7ff0000000000000 34
// expect output: exp 4480f0cf064dd592 7ff0000000000000 34
// expect output: exp 40862e42fefa39f0 7ff0000000000000 34
// expect output: exp 40862e42fefa39f1 7ff0000000000000 34
// expect output: exp 3ff0000000000000 near 0
// expect output: exp bddb7cdfd9d7bdbb near 0
// expect output: exp 3fe8000000000000 near 0
// expect output: exp c086232bdd7abcd2 near 0
// expect output: exp 40692eaddd88d578 near 0
// expect output: exp c0841b71141a1375 near 0
// expect output: exp 405786e4593b0488 near 0
// expect output: exp bfe858c3eddf8a02 near 0
// expect output: exp c06b623d25969be8 near 0
// expect output: exp 3fe58fa1a00378c6 near 0
// expect output: exp2 0000000000000000 3ff0000000000000 0
// expect output: exp2 8000000000000000 3ff0000000000000 0
// expect output: exp2 fff0000000000000 0000000000000000 0
// expect output: exp2 7ff8000000000000 nan 0
// expect output: exp2 bff0000000000000 3fe0000000000000 0
// expect output: exp2 c000000000000000 3fd0000000000000 0
// expect output: exp2 7fefffffffffffff 7ff0000000000000 34
// expect output: exp2 0010000000000000 3ff0000000000000 0
// expect output: exp2 0000000000000001 3ff0000000000000 0
// expect output: exp2 8000000000000001 3ff0000000000000 0
// expect output: exp2 01a56e1fc2f8f359 3ff0000000000000 0
// expect output: exp2 4202a05f20000000 7ff0000000000000 34
// expect output: exp2 c202a05f20000000 0000000000000000 34
// expect output: exp2 4024000000000000 4090000000000000 0
// expect output: exp2 40f86a0000000000 7ff0000000000000 34
// expect output: exp2 4480f0cf064dd592 7ff0000000000000 34
// expect output: exp2 4090000000000000 7ff0000000000000 34
// expect output: exp2 c08ff00000000000 0010000000000000 0
// expect output: exp2 c08ff80000000000 0008000000000000 0
// expect output: exp2 c024000000000000 3f50000000000000 0
// expect output: exp2 3fe0000000000000 near 0
// expect output: exp2 3ee4f8b588e368f1 near 0
// expect output: exp2 3fd3333333333333 near 0
// expect output: exp2 406238eb778bd4f8 near 0
// expect output: exp2 4076128d7db4295c near 0
// expect output: exp2 40828338628c5494 near 0
// expect output: exp2 407c81b0cb3234b4 near 0
// expect output: exp2 c079f071bf8c8c38 near 0
// expect output: exp2 4082df19a52db012 near 0
// expect output: exp2 3fed1d5556ec7d90 near 0
// expect output: expm1 0000000000000000 0000000000000000 0
// expect output: expm1 8000000000000000 8000000000000000 0
// expect output: expm1 7ff0000000000000 7ff0000000000000 0
// expect output: expm1 fff0000000000000 bff0000000000000 0
// expect output: expm1 7ff8000000000000 nan 0
// expect output: expm1 7fefffffffffffff 7ff0000000000000 34
// expect output: expm1 ffefffffffffffff bff0000000000000 0
// expect output: expm1 0010000000000000 0010000000000000 0
// expect output: expm1 8010000000000000 8010000000000000 0
// expect output: expm1 01a56e1fc2f8f359 01a56e1fc2f8f359 0
// expect output: expm1 81a56e1fc2f8f359 81a56e1fc2f8f359 0
// expect output: expm1 4202a05f20000000 7ff0000000000000 34
// expect output: expm1 c202a05f20000000 bff0000000000000 0
// expect output: expm1 40f86a0000000000 7ff0000000000000 34
// expect output: expm1 4480f0cf064dd592 7ff0000000000000 34
// expect output: expm1 40862e42fefa39f0 7ff0000000000000 34
// expect output: expm1 40862e42fefa39f1 7ff0000000000000 34
// expect output: expm1 3ff0000000000000 near 0
// expect output: expm1 3ddb7cdfd9d7bdbb near 0
// expect output: expm1 bfb999999999999a near 0
// expect output: expm1 4042b708872320e2 near 0
// expect output: expm1 3fd6666666666666 near 0
// expect output: expm1 3c670ef54646d497 near 0
// expect output: expm1 4041db6765e34a0e near 0
// expect output: expm1 4047c61db19d5d88 near 0
// expect output: expm1 4045ff966c55c0ea near 0
// expect output: expm1 404da7a0c641fabe near 0
// expect output: expm1 bfd1f4c0916c6ae4 near 0
// expect output: expm1 3fd5d0ac12eb77d0 near 0
// expect output: expm1 bfd009d3d9d22a98 near 0
// expect output: log 0000000000000000 fff0000000000000 34
// expect output: log 8000000000000000 fff0000000000000 34
// expect output: log 7ff0000000000000 7ff0000000000000 0
// expect output: log fff0000000000000 nan 33
// expect output: log 7ff8000000000000 nan 0
// expect output: log 3ff0000000000000 0000000000000000 0
// expect output: log bff0000000000000 nan 33
// expect output: log c000000000000000 nan 33
// expect output: log bfe0000000000000 nan 33
// expect output: log ffefffffffffffff nan 33
// expect output: log 8010000000000000 nan 33
// expect output: log 8000000000000001 nan 33
// expect output: log 81a56e1fc2f8f359 nan 33
// expect output: log bddb7cdfd9d7bdbb nan 33
// expect output: log c202a05f20000000 nan 33
// expect output: log bfb999999999999a nan 33
// expect output: log 4000000000000000 near 0
// expect output: log 0000000000000003 near 0
// expect output: log 4059000000000000 near 0
// expect output: log 3fe8000000000000 near 0
// expect output: log 3ff028f5c28f5c29 near 0
// expect output: log 3fe6a09e667f3bcd near 0
// expect output: log 00009f2c85c8d285 near 0
// expect output: log 0dc2b81c6263a5e2 near 0
// expect output: log 37aed2ee4f65534c near 0
// expect output: log 333d617531a3a270 near 0
// expect output: log 6589c84cf5e5f770 near 0
// expect output: log 40ac9d7000961788 near 0
// expect output: log 0521e5f1f1294d2b near 0
// expect output: log 400b728a05d499fe near 0
// expect output: log2 0000000000000000 fff0000000000000 34
// expect output: log2 8000000000000000 fff0000000000000 34
// expect output: log2 7ff0000000000000 7ff0000000000000 0
// expect output: log2 fff0000000000000 nan 33
// expect output: log2 3ff0000000000000 0000000000000000 0
// expect output: log2 bff0000000000000 nan 33
// expect output: log2 4000000000000000 3ff0000000000000 0
// expect output: log2 c000000000000000 nan 33
// expect output: log2 bfe0000000000000 nan 33
// expect output: log2 ffefffffffffffff nan 33
// expect output: log2 0010000000000000 c08ff00000000000 0
// expect output: log2 8010000000000000 nan 33
// expect output: log2 8000000000000001 nan 33
// expect output: log2 81a56e1fc2f8f359 nan 33
// expect output: log2 bddb7cdfd9d7bdbb nan 33
// expect output: log2 c202a05f20000000 nan 33
// expect output: log2 4010000000000000 4000000000000000 0
// expect output: log2 4020000000000000 4008000000000000 0
// expect output: log2 4090000000000000 4024000000000000 0
// expect output: log2 7fe0000000000000 408ff80000000000 0
// expect output: log2 7fefffffffffffff near 0
// expect output: log2 4024000000000000 near 0
// expect output: log2 3fe8000000000000 near 0
// expect output: log2 1b63c6f7a7585db2 near 0
// expect output: log2 2d3409ff5129e5fb near 0
// expect output: log2 03e2ad0056dc244f near 0
// expect output: log2 0a615ae60ccf5671 near 0
// expect output: log2 507dd1c501dda1a5 near 0
// expect output: log2 290be4772ccd7526 near 0
// expect output: log2 3fb30f8a05b852c0 near 0
// expect output: log10 0000000000000000 fff0000000000000 34
// expect output: log10 8000000000000000 fff0000000000000 34
// expect output: log10 7ff0000000000000 7ff0000000000000 0
// expect output: log10 fff0000000000000 nan 33
// expect output: log10 7ff8000000000000 nan 0
// expect output: log10 3ff0000000000000 0000000000000000 0
// expect output: log10 bff0000000000000 nan 33
// expect output: log10 bfe0000000000000 nan 33
// expect output: log10 ffefffffffffffff nan 33
// expect output: log10 8010000000000000 nan 33
// expect output: log10 8000000000000001 nan 33
// expect output: log10 81a56e1fc2f8f359 nan 33
// expect output: log10 bddb7cdfd9d7bdbb nan 33
// expect output: log10 4202a05f20000000 4024000000000000 0
// expect output: log10 4024000000000000 3ff0000000000000 0
// expect output: log10 4059000000000000 4000000000000000 0
// expect output: log10 bfb999999999999a nan 33
// expect output: log10 40f86a0000000000 4014000000000000 0
// expect output: log10 4480f0cf064dd592 4036000000000000 0
// expect output: log10 408f400000000000 4008000000000000 0
// expect output: log10 4000000000000000 near 0
// expect output: log10 01a56e1fc2f8f359 near 0
// expect output: log10 7e37e43c8800759c near 0
// expect output: log10 05a2bd1caf51571a near 0
// expect output: log10 0a1b4c8fa8c3b3c7 near 0
// expect output: log10 2a56409233fd6671 near 0
// expect output: log10 081126655193f3f9 near 0
// expect output: log10 41f4c70c88beac6e near 0
// expect output: log10 3fd9f76581c1d690 near 0
// expect output: log10 3fc341e849fba8ec near 0
// expect output: log1p 0000000000000000 0000000000000000 0
// expect output: log1p 8000000000000000 8000000000000000 0
// expect output: log1p 7ff0000000000000 7ff0000000000000 0
// expect output: log1p fff0000000000000 nan 33
// expect output: log1p 7ff8000000000000 nan 0
// expect output: log1p bff0000000000000 fff0000000000000 34
// expect output: log1p c000000000000000 nan 33
// expect output: log1p ffefffffffffffff nan 33
// expect output: log1p 0010000000000000 0010000000000000 0
// expect output: log1p 8010000000000000 8010000000000000 0
// expect output: log1p 01a56e1fc2f8f359 01a56e1fc2f8f359 0
// expect output: log1p 81a56e1fc2f8f359 81a56e1fc2f8f359 0
// expect output: log1p c202a05f20000000 nan 33
// expect output: log1p 3ff0000000000000 near 0
// expect output: log1p 7fefffffffffffff near 0
// expect output: log1p 4024000000000000 near 0
// expect output: log1p 3ee4f8b588e368f1 near 0
// expect output: log1p bfefffffffffffff near 0
// expect output: log1p 3c20000000000000 near 0
// expect output: log1p 7e37e43c8800759c near 0
// expect output: log1p bfc8ade5e6b17814 near 0
// expect output: log1p 3ffb742bd9243694 near 0
// expect output: log1p 400a8872c4747e56 near 0
// expect output: log1p 4006e0a4e91d2cba near 0
// expect output: log1p 400875e00af126aa near 0
// expect output: log1p 4008bbbab600e040 near 0
// expect output: log1p 5bd979a7db05a0b2 near 0
// expect output: log1p 3c9fffffffffffff near 0
// expect output: log1p 42c5e8d00debcc99 near 0
// expect output: log1p 4060ba750eef4757 near 0
// expect output: cbrt 0000000000000000 0000000000000000 0
// expect output: cbrt 8000000000000000 8000000000000000 0
// expect output: cbrt 7ff0000000000000 7ff0000000000000 0
// expect output: cbrt fff0000000000000 fff0000000000000 0
// expect output: cbrt 7ff8000000000000 nan 0
// expect output: cbrt 3ff0000000000000 3ff0000000000000 0
// expect output: cbrt bff0000000000000 bff0000000000000 0
// expect output: cbrt 4020000000000000 4000000000000000 0
// expect output: cbrt 4050000000000000 4010000000000000 0
// expect output: cbrt 405f400000000000 4014000000000000 0
// expect output: cbrt 408f400000000000 4024000000000000 0
// expect output: cbrt 52b0000000000000 4630000000000000 0
// expect output: cbrt c020000000000000 c000000000000000 0
// expect output: cbrt 4075700000000000 401c000000000000 0
// expect output: cbrt 41cdcd6500000000 408f400000000000 0
// expect output: cbrt 7fe0000000000000 5540000000000000 0
// expect output: cbrt 412f713a00000000 4059400000000000 0
// expect output: cbrt 4000000000000000 near 0
// expect output: cbrt ffefffffffffffff near 0
// expect output: cbrt 81a56e1fc2f8f359 near 0
// expect output: cbrt 3fb999999999999a near 0
// expect output: cbrt 3fe8000000000000 near 0
// expect output: cbrt 172c6a433adc5c96 near 0
// expect output: cbrt 879409c89e918312 near 0
// expect output: cbrt ea15590271088266 near 0
// expect output: cbrt b9900fba41e91151 near 0
// expect output: cbrt d1bd56162ca08844 near 0
// expect output: cbrt 164f52f1a599d8f2 near 0
// expect output: cbrt 6b7e71e5faa0d080 near 0
// expect output: cbrt 4077aa1b9ceb4d48 near 0
// expect output: hypot 0000000000000000 0000000000000000 0000000000000000 0
// expect output: hypot 0000000000000000 5ff0000000000000 5ff0000000000000 0
// expect output: hypot 0000000000000000 7ff8000000000000 nan 0
// expect output: hypot 8000000000000000 4010000000000000 4010000000000000 0
// expect output: hypot 8000000000000000 fff0000000000000 7ff0000000000000 0
// expect output: hypot 3ff0000000000000 0000000000000001 3ff0000000000000 0
// expect output: hypot c008000000000000 0000000000000000 4008000000000000 0
// expect output: hypot c008000000000000 7fefffffffffffff 7fefffffffffffff 0
// expect output: hypot 4010000000000000 8000000000000000 4010000000000000 0
// expect output: hypot 4010000000000000 7ff0000000000000 7ff0000000000000 0
// expect output: hypot 5ff0000000000000 3ff0000000000000 5ff0000000000000 0
// expect output: hypot 5ff0000000000000 7ff0000000000000 7ff0000000000000 0
// expect output: hypot 0000000000000001 3ff0000000000000 3ff0000000000000 0
// expect output: hypot 0000000000000001 7ff0000000000000 7ff0000000000000 0
// expect output: hypot 7fefffffffffffff 3ff0000000000000 7fefffffffffffff 0
// expect output: hypot 7fefffffffffffff 7fefffffffffffff 7ff0000000000000 34
// expect output: hypot 7ff0000000000000 8000000000000000 7ff0000000000000 0
// expect output: hypot 7ff0000000000000 0000000000000001 7ff0000000000000 0
// expect output: hypot fff0000000000000 0000000000000000 7ff0000000000000 0
// expect output: hypot fff0000000000000 5ff0000000000000 7ff0000000000000 0
// expect output: hypot fff0000000000000 7ff8000000000000 7ff0000000000000 0
// expect output: hypot 7ff8000000000000 4010000000000000 nan 0
// expect output: hypot 7ff8000000000000 fff0000000000000 7ff0000000000000 0
// expect output: hypot 0000000000002f70 0000000000003f40 0000000000004f10 0
// expect output: hypot ebb44885ddd26976 dc65575e17b6dc4f 6bb44885ddd26976 0
// expect output: hypot bc7a53e0a13fc050 5786d23e7216d557 5786d23e7216d557 0
// expect output: hypot 3ff0000000000000 3ff0000000000000 near 0
// expect output: hypot 5ff0000000000000 5ff0000000000000 near 0
// expect output: hypot 411d4981a1bf2aa5 bd5a29e3fbab33c2 near 0
// expect output: hypot c02c3a11e40a4ed0 c2baa946dc93f946 near 0
// expect output: hypot 41617b26628d09ec 3fff88283b1b5a17 near 0
// expect output: hypot c1c848588bb7e613 3f2bae570868d5b3 near 0
// expect output: hypot 3cd0ffaa6f5b23e3 bc7aeb681ea3b5cc near 0
// expect output: hypot 43226217c9168c0e c0d85366b6e56356 near 0
// expect output: hypot 411b7ee49c739518 4375aafbd05c8b1b near 0
// expect output: hypot 436552dc2e37798b 3e04298435829036 near 0
// expect output: hypot bd4e9a3dd272ef96 3c83167096cc7cfe near 0
// expect output: hypot dfefffffffffffff 5f30000000000000 near 0
// expect output: hypot c010000000000001 4007ffffffffffff near 0
// expect output: hypot 5fefffffffffffff 5f2fffffffffffff near 0
// expect output: sinh 0000000000000000 0000000000000000 0
// expect output: sinh 8000000000000000 8000000000000000 0
// expect output: sinh 7ff0000000000000 7ff0000000000000 0
// expect output: sinh fff0000000000000 fff0000000000000 0
// expect output: sinh 7ff8000000000000 nan 0
// expect output: sinh 7fefffffffffffff 7ff0000000000000 34
// expect output: sinh ffefffffffffffff fff0000000000000 34
// expect output: sinh 0010000000000000 0010000000000000 0
// expect output: sinh 8010000000000000 8010000000000000 0
// expect output: sinh 01a56e1fc2f8f359 01a56e1fc2f8f359 0
// expect output: sinh 81a56e1fc2f8f359 81a56e1fc2f8f359 0
// expect output: sinh 4202a05f20000000 7ff0000000000000 34
// expect output: sinh c202a05f20000000 fff0000000000000 34
// expect output: sinh 40f86a0000000000 7ff0000000000000 34
// expect output: sinh 4480f0cf064dd592 7ff0000000000000 34
// expect output: sinh 408633ce8fb9f87e 7ff0000000000000 34
// expect output: sinh 408633ce8fb9f87f 7ff0000000000000 34
// expect output: sinh 4086380000000000 7ff0000000000000 34
// expect output: sinh 3ff0000000000000 near 0
// expect output: sinh 3ddb7cdfd9d7bdbb near 0
// expect output: sinh 3ee4f8b588e368f1 near 0
// expect output: sinh 4036000000000000 near 0
// expect output: sinh 4085e00000000000 near 0
// expect output: sinh c0360b2fa2f989ac near 0
// expect output: sinh bfea9c25016bb160 near 0
// expect output: sinh c0358ebcb260ee9f near 0
// expect output: sinh c036cc2a36f36db0 near 0
// expect output: sinh bfd58058645d9c54 near 0
// expect output: sinh bfd479e55325afa4 near 0
// expect output: sinh bfd49e807f696b6c near 0
// expect output: cosh 0000000000000000 3ff0000000000000 0
// expect output: cosh 8000000000000000 3ff0000000000000 0
// expect output: cosh 7ff0000000000000 7ff0000000000000 0
// expect output: cosh fff0000000000000 7ff0000000000000 0
// expect output: cosh 7ff8000000000000 nan 0
// expect output: cosh 7fefffffffffffff 7ff0000000000000 34
// expect output: cosh ffefffffffffffff 7ff0000000000000 34
// expect output: cosh 0010000000000000 3ff0000000000000 0
// expect output: cosh 8010000000000000 3ff0000000000000 0
// expect output: cosh 0000000000000001 3ff0000000000000 0
// expect output: cosh 8000000000000001 3ff0000000000000 0
// expect output: cosh 0000000000000003 3ff0000000000000 0
// expect output: cosh 01a56e1fc2f8f359 3ff0000000000000 0
// expect output: cosh 81a56e1fc2f8f359 3ff0000000000000 0
// expect output: cosh 4202a05f20000000 7ff0000000000000 34
// expect output: cosh c202a05f20000000 7ff0000000000000 34
// expect output: cosh 40f86a0000000000 7ff0000000000000 34
// expect output: cosh 4480f0cf064dd592 7ff0000000000000 34
// expect output: cosh 408633ce8fb9f87e 7ff0000000000000 34
// expect output: cosh 408633ce8fb9f87f 7ff0000000000000 34
// expect output: cosh 3ff0000000000000 near 0
// expect output: cosh bddb7cdfd9d7bdbb near 0
// expect output: cosh 3fe8000000000000 near 0
// expect output: cosh 3e50000000000000 near 0
// expect output: cosh c0293854dd33aa44 near 0
// expect output: cosh c03b1a9a1ee52cf6 near 0
// expect output: cosh c0329beb2bb37cc8 near 0
// expect output: cosh c05ed77c13070f10 near 0
// expect output: cosh c081ee36bafb3090 near 0
// expect output: cosh 407829c63fb0e9e0 near 0
// expect output: tanh 0000000000000000 0000000000000000 0
// expect output: tanh 8000000000000000 8000000000000000 0
// expect output: tanh 7ff0000000000000 3ff0000000000000 0
// expect output: tanh fff0000000000000 bff0000000000000 0
// expect output: tanh 7ff8000000000000 nan 0
// expect output: tanh 7fefffffffffffff 3ff0000000000000 0
// expect output: tanh ffefffffffffffff bff0000000000000 0
// expect output: tanh 0010000000000000 0010000000000000 0
// expect output: tanh 8010000000000000 8010000000000000 0
// expect output: tanh 01a56e1fc2f8f359 01a56e1fc2f8f359 0
// expect output: tanh 81a56e1fc2f8f359 81a56e1fc2f8f359 0
// expect output: tanh 4202a05f20000000 3ff0000000000000 0
// expect output: tanh c202a05f20000000 bff0000000000000 0
// expect output: tanh 4059000000000000 3ff0000000000000 0
// expect output: tanh 40f86a0000000000 3ff0000000000000 0
// expect output: tanh 4480f0cf064dd592 3ff0000000000000 0
// expect output: tanh 3ff0000000000000 near 0
// expect output: tanh bfe0000000000000 near 0
// expect output: tanh 3fb999999999999a near 0
// expect output: tanh 40330fc1931f09c8 near 0
// expect output: tanh 3e50000000000000 near 0
// expect output: tanh 4011a0c2c4c550d8 near 0
// expect output: tanh bfdf73073ece8f60 near 0
// expect output: tanh c00dd0aa064ad8e6 near 0
// expect output: tanh 40130d45d9439b58 near 0
// expect output: tanh bff0e6b2219aeb18 near 0
// expect output: tanh 3fc5840617368fe8 near 0
// expect output: tanh 3fc3e1043b574e88 near 0
// expect output: tanh bfc42e788d1834d8 near 0
// expect output: tanh 3fc66465dffa9128 near 0
// expect output: asinh 0000000000000000 0000000000000000 0
// expect output: asinh 8000000000000000 8000000000000000 0
// expect output: asinh 7ff0000000000000 7ff0000000000000 0
// expect output: asinh fff0000000000000 fff0000000000000 0
// expect output: asinh 7ff8000000000000 nan 0
// expect output: asinh 0010000000000000 0010000000000000 0
// expect output: asinh 8010000000000000 8010000000000000 0
// expect output: asinh 01a56e1fc2f8f359 01a56e1fc2f8f359 0
// expect output: asinh 81a56e1fc2f8f359 81a56e1fc2f8f359 0
// expect output: asinh 3ff0000000000000 near 0
// expect output: asinh c000000000000000 near 0
// expect output: asinh ffefffffffffffff near 0
// expect output: asinh c202a05f20000000 near 0
// expect output: asinh 3fb999999999999a near 0
// expect output: asinh 4480f0cf064dd592 near 0
// expect output: asinh 41b0000000000000 near 0
// expect output: asinh 5f30000000000000 near 0
// expect output: asinh 3e7ad7f29abcaf48 near 0
// expect output: asinh bfee4404b486d328 near 0
// expect output: asinh bf30f8aaa913e665 near 0
// expect output: asinh 3fb4d48a0a58450a near 0
// expect output: asinh be765848a4e52a2c near 0
// expect output: asinh 3e9e02225d982702 near 0
// expect output: asinh 42215914ff250014 near 0
// expect output: asinh 41b67e5930249340 near 0
// expect output: asinh 41c84b03af51d77a near 0
// expect output: asinh c0177eeb7a00d72a near 0
// expect output: asinh 485e7fc430a8c83a near 0
// expect output: asinh c004940627cbd480 near 0
// expect output: asinh 572f972e7c64107f near 0
// expect output: acosh 3ff0000000000000 0000000000000000 0
// expect output: acosh 7ff0000000000000 7ff0000000000000 0
// expect output: acosh 7ff8000000000000 nan 0
// expect output: acosh 3fe0000000000000 nan 33
// expect output: acosh 0000000000000000 nan 33
// expect output: acosh 8000000000000000 nan 33
// expect output: acosh bff0000000000000 nan 33
// expect output: acosh fff0000000000000 nan 33
// expect output: acosh 3fefffffffffffff nan 33
// expect output: acosh 3ff0000000000001 near 0
// expect output: acosh 4008000000000000 near 0
// expect output: acosh 5f30000000000000 near 0
// expect output: acosh 4024000000000000 near 0
// expect output: acosh 3ff0000000400000 near 0
// expect output: acosh 3ff10a6f2c5e4d84 near 0
// expect output: acosh 40d51ba16d885300 near 0
// expect output: acosh 3ff00435d28d9464 near 0
// expect output: acosh 412f5f9d3da5aa84 near 0
// expect output: acosh 40650a7b8370408b near 0
// expect output: acosh 3ff00000008f8378 near 0
// expect output: acosh 3ff00000000004fb near 0
// expect output: acosh 401058923a40d0f6 near 0
// expect output: acosh 41b27f30a80316e2 near 0
// expect output: acosh 66ab3e7430d93c38 near 0
// expect output: acosh 3ff00365ed842467 near 0
// expect output: acosh 6e167a69a5f72053 near 0
// expect output: acosh 54918ee83e4495a1 near 0
// expect output: acosh 42e82762814bc5c7 near 0
// expect output: acosh 400812d94243b641 near 0
// expect output: acosh 3ff0022471c99a40 near 0
// expect output: atanh 0000000000000000 0000000000000000 0
// expect output: atanh 8000000000000000 8000000000000000 0
// expect output: atanh 7ff0000000000000 nan 33
// expect output: atanh fff0000000000000 nan 33
// expect output: atanh 7ff8000000000000 nan 0
// expect output: atanh bff0000000000000 fff0000000000000 34
// expect output: atanh 4000000000000000 nan 33
// expect output: atanh c000000000000000 nan 33
// expect output: atanh 7fefffffffffffff nan 33
// expect output: atanh ffefffffffffffff nan 33
// expect output: atanh 8010000000000000 8010000000000000 0
// expect output: atanh 01a56e1fc2f8f359 01a56e1fc2f8f359 0
// expect output: atanh 81a56e1fc2f8f359 81a56e1fc2f8f359 0
// expect output: atanh 4202a05f20000000 nan 33
// expect output: atanh c202a05f20000000 nan 33
// expect output: atanh 4024000000000000 nan 33
// expect output: atanh 4059000000000000 nan 33
// expect output: atanh 40f86a0000000000 nan 33
// expect output: atanh 4480f0cf064dd592 nan 33
// expect output: atanh 4004000000000000 nan 33
// expect output: atanh 3fe0000000000000 near 0
// expect output: atanh 3ee4f8b588e368f1 near 0
// expect output: atanh 3fefae147ae147ae near 0
// expect output: atanh bfd967c0000eda18 near 0
// expect output: atanh bfe0f98f3b9fbd4c near 0
// expect output: atanh 3fd654cfea5acd34 near 0
// expect output: atanh bfd4bab9e481b610 near 0
// expect output: atanh 3fdfca8f59bd7450 near 0
// expect output: atanh 3fe74b2c7ad3f836 near 0
// expect output: atanh beb80df7dd306099 near 0
// expect output: pow 0000000000000000 0000000000000000 3ff0000000000000 0
// expect output: pow 0000000000000000 3fe0000000000000 0000000000000000 0
// expect output: pow 0000000000000000 4340000000000000 0000000000000000 0
// expect output: pow 8000000000000000 4000000000000000 0000000000000000 0
// expect output: pow 8000000000000000 7ff8000000000000 nan 0
// expect output: pow 3ff0000000000000 3ff0000000000000 3ff0000000000000 0
// expect output: pow 3ff0000000000000 3ff8000000000000 3ff0000000000000 0
// expect output: pow 3ff0000000000000 c090c80000000000 3ff0000000000000 0
// expect output: pow bff0000000000000 3fe0000000000000 nan 33
// expect output: pow bff0000000000000 4340000000000000 3ff0000000000000 0
// expect output: pow 4000000000000000 4000000000000000 4010000000000000 0
// expect output: pow 4000000000000000 7e37e43c8800759c 7ff0000000000000 34
// expect output: pow c000000000000000 4000000000000000 4010000000000000 0
// expect output: pow c000000000000000 7ff8000000000000 nan 0
// expect output: pow 3fe0000000000000 3ff0000000000000 3fe0000000000000 0
// expect output: pow 3fe0000000000000 4340000000000000 0000000000000000 34
// expect output: pow 7ff0000000000000 4000000000000000 7ff0000000000000 0
// expect output: pow 7ff0000000000000 fff0000000000000 0000000000000000 0
// expect output: pow fff0000000000000 8000000000000000 3ff0000000000000 0
// expect output: pow fff0000000000000 3ff8000000000000 7ff0000000000000 0
// expect output: pow fff0000000000000 c090c80000000000 0000000000000000 0
// expect output: pow 7ff8000000000000 3fe0000000000000 nan 0
// expect output: pow 7ff8000000000000 4340000000000000 nan 0
// expect output: pow 4008000000000000 4000000000000000 4022000000000000 0
// expect output: pow c008000000000000 0000000000000000 3ff0000000000000 0
// expect output: pow c008000000000000 7ff0000000000000 7ff0000000000000 0
// expect output: pow 7fefffffffffffff 8000000000000000 3ff0000000000000 0
// expect output: pow 7fefffffffffffff 4090cc0000000000 7ff0000000000000 34
// expect output: pow 0000000000000001 3ff0000000000000 0000000000000001 0
// expect output: pow 0000000000000001 7ff8000000000000 nan 0
// expect output: pow 4024000000000000 4036000000000000 4480f0cf064dd592 0
// expect output: pow c020000000000000 3fd5555555555555 nan 33
// expect output: pow 4005bf0a8b145769 3ff0000000000000 4005bf0a8b145769 0
// expect output: pow 4000000000000000 3fe0000000000000 near 0
// expect output: pow 4008000000000000 3fe0000000000000 near 0
// expect output: pow 0000000000000001 4000000000000000 near 34
// expect output: pow 4202a05f20000000 c03e000000000000 near 0
// expect output: pow 3f327dab928a5c75 4042cb5a73008798 near 0
// expect output: pow 3ed0d67259709bca c04198370a145889 near 0
// expect output: pow 3f90aa04a7f1ad1f 40423878cd6d0560 near 0
// expect output: pow 40b63524ca2b3dcc 4035555c560c37c8 near 0
// expect output: pow 4044860125230943 4041bae1a753a006 near 0
// expect output: pow 400728b04e454a40 4040ef56bc77c6d0 near 0
// expect output: pow 400aad8453aff8cc 402cdfb3a6bce578 near 0
// expect output: pow 4004e2b87084b802 c028f17bea734ca0 near 0
// expect output: pow bff8da499ee1fddc c030000000000000 near 0
// expect output: pow 677c22f6c4e33b19 3fee9ba477ed4f44 near 0
// expect output: pow 544a71a92881d469 bfcf8c20a23f3730 near 0
// expect output: pow 401a42f6e346c61c c01c000000000000 near 0
// expect output: pow 3f154cdc6e9b5de1 c008000000000000 near 0
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct Case
{
  unsigned long long left;
  unsigned long long right;
  unsigned long long want;
  int error;
  int isExact;
} Case;

static double FromBits(unsigned long long _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static unsigned long long ToBits(double _value)
{
  unsigned long long bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

static int IsNear(unsigned long long _got, unsigned long long _want)
{
  if (((_got ^ _want) >> 63) != 0)
  {
    return 0;
  }
  const unsigned long long got = _got & 0x7fffffffffffffffull;
  const unsigned long long want = _want & 0x7fffffffffffffffull;
  return got > want ? got - want <= 1 : want - got <= 1;
}

static void Print(unsigned long long _bits)
{
  printf("%08x%08x", (unsigned)(_bits >> 32), (unsigned)_bits);
}

/// One case of a function of one argument, or two, printed as the line above says; a wrong answer is printed as its bits.
static void Show(const char* _name, int _arguments, const Case* _case, double _result, int _error)
{
  printf("%s ", _name);
  Print(_case->left);
  if (_arguments == 2)
  {
    printf(" ");
    Print(_case->right);
  }
  printf(" ");
  const unsigned long long bits = ToBits(_result);
  if (_result != _result)
  {
    printf("%s", _case->want == 0x7ff8000000000000ull ? "nan" : "WRONG");
  }
  else if (_case->isExact != 0)
  {
    Print(bits);
  }
  else if (IsNear(bits, _case->want))
  {
    printf("near");
  }
  else
  {
    printf("WRONG ");
    Print(bits);
  }
  printf(" %d\n", _error);
}

static const Case EXP_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x0000000000000000ull, 34, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000003ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 34, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x40862e42fefa39f0ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x40862e42fefa39f1ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x4005bf0a8b145769ull, 0, 0},
  {0xbddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x3feffffffff24190ull, 0, 0},
  {0x3fe8000000000000ull, 0x0000000000000000ull, 0x4000ef9db467dcf8ull, 0, 0},
  {0xc086232bdd7abcd2ull, 0x0000000000000000ull, 0x001000000000007cull, 0, 0},
  {0x40692eaddd88d578ull, 0x0000000000000000ull, 0x5218fe6d8d424e25ull, 0, 0},
  {0xc0841b71141a1375ull, 0x0000000000000000ull, 0x05ea78f3d1d7492cull, 0, 0},
  {0x405786e4593b0488ull, 0x0000000000000000ull, 0x486b4276b97db722ull, 0, 0},
  {0xbfe858c3eddf8a02ull, 0x0000000000000000ull, 0x3fdde7d8c3a37579ull, 0, 0},
  {0xc06b623d25969be8ull, 0x0000000000000000ull, 0x2c2ee2a3d6fc9155ull, 0, 0},
  {0x3fe58fa1a00378c6ull, 0x0000000000000000ull, 0x3fff62e548d5da99ull, 0, 0},
};
static const Case EXP2_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0x3fe0000000000000ull, 0, 1},
  {0xc000000000000000ull, 0x0000000000000000ull, 0x3fd0000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 34, 1},
  {0x4024000000000000ull, 0x0000000000000000ull, 0x4090000000000000ull, 0, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4090000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xc08ff00000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0, 1},
  {0xc08ff80000000000ull, 0x0000000000000000ull, 0x0008000000000000ull, 0, 1},
  {0xc024000000000000ull, 0x0000000000000000ull, 0x3f50000000000000ull, 0, 1},
  {0x3fe0000000000000ull, 0x0000000000000000ull, 0x3ff6a09e667f3bcdull, 0, 0},
  {0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ff0000744a8c42dull, 0, 0},
  {0x3fd3333333333333ull, 0x0000000000000000ull, 0x3ff3b2c47bff8329ull, 0, 0},
  {0x406238eb778bd4f8ull, 0x0000000000000000ull, 0x490b733ec6a3c8bdull, 0, 0},
  {0x4076128d7db4295cull, 0x0000000000000000ull, 0x5601def5ffb8768eull, 0, 0},
  {0x40828338628c5494ull, 0x0000000000000000ull, 0x64f526327a9e27acull, 0, 0},
  {0x407c81b0cb3234b4ull, 0x0000000000000000ull, 0x5c71373f9e78acd9ull, 0, 0},
  {0xc079f071bf8c8c38ull, 0x0000000000000000ull, 0x25ff63d1c75372fbull, 0, 0},
  {0x4082df19a52db012ull, 0x0000000000000000ull, 0x65ad999550b80139ull, 0, 0},
  {0x3fed1d5556ec7d90ull, 0x0000000000000000ull, 0x3ffe0faada62df81ull, 0, 0},
};
static const Case EXPM1_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x81a56e1fc2f8f359ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x40862e42fefa39f0ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x40862e42fefa39f1ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ffb7e151628aed3ull, 0, 0},
  {0x3ddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x3ddb7cdfd9dda4e3ull, 0, 0},
  {0xbfb999999999999aull, 0x0000000000000000ull, 0xbfb85c933156a62cull, 0, 0},
  {0x4042b708872320e2ull, 0x0000000000000000ull, 0x4350000000000005ull, 0, 0},
  {0x3fd6666666666666ull, 0x0000000000000000ull, 0x3fdad200b20177b2ull, 0, 0},
  {0x3c670ef54646d497ull, 0x0000000000000000ull, 0x3c670ef54646d497ull, 0, 0},
  {0x4041db6765e34a0eull, 0x0000000000000000ull, 0x432704033937e8e1ull, 0, 0},
  {0x4047c61db19d5d88ull, 0x0000000000000000ull, 0x4438334176e4f955ull, 0, 0},
  {0x4045ff966c55c0eaull, 0x0000000000000000ull, 0x43e638e5e61a7bdbull, 0, 0},
  {0x404da7a0c641fabeull, 0x0000000000000000ull, 0x4547ae54e703a010ull, 0, 0},
  {0xbfd1f4c0916c6ae4ull, 0x0000000000000000ull, 0xbfcf506df70d05c9ull, 0, 0},
  {0x3fd5d0ac12eb77d0ull, 0x0000000000000000ull, 0x3fd9fe7f28be2685ull, 0, 0},
  {0xbfd009d3d9d22a98ull, 0x0000000000000000ull, 0xbfcc5f8f09f79877ull, 0, 0},
};
static const Case LOG_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xc000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbfe0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8000000000000001ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbfb999999999999aull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4000000000000000ull, 0x0000000000000000ull, 0x3fe62e42fefa39efull, 0, 0},
  {0x0000000000000003ull, 0x0000000000000000ull, 0xc0873abb4f301b42ull, 0, 0},
  {0x4059000000000000ull, 0x0000000000000000ull, 0x40126bb1bbb55516ull, 0, 0},
  {0x3fe8000000000000ull, 0x0000000000000000ull, 0xbfd269621134db92ull, 0, 0},
  {0x3ff028f5c28f5c29ull, 0x0000000000000000ull, 0x3f8460d6ccca367cull, 0, 0},
  {0x3fe6a09e667f3bcdull, 0x0000000000000000ull, 0xbfd62e42fefa39eeull, 0, 0},
  {0x00009f2c85c8d285ull, 0x0000000000000000ull, 0xc0863d274ba93b6cull, 0, 0},
  {0x0dc2b81c6263a5e2ull, 0x0000000000000000ull, 0xc081638595254a7bull, 0, 0},
  {0x37aed2ee4f65534cull, 0x0000000000000000ull, 0xc056e21a9247606bull, 0, 0},
  {0x333d617531a3a270ull, 0x0000000000000000ull, 0xc061996ab4f9296dull, 0, 0},
  {0x6589c84cf5e5f770ull, 0x0000000000000000ull, 0x407a10efdc6db054ull, 0, 0},
  {0x40ac9d7000961788ull, 0x0000000000000000ull, 0x40206973b7b05886ull, 0, 0},
  {0x0521e5f1f1294d2bull, 0x0000000000000000ull, 0xc084611d7576064aull, 0, 0},
  {0x400b728a05d499feull, 0x0000000000000000ull, 0x3ff3b9ac8f010120ull, 0, 0},
};
static const Case LOG2_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xc000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbfe0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0xc08ff00000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8000000000000001ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4010000000000000ull, 0x0000000000000000ull, 0x4000000000000000ull, 0, 1},
  {0x4020000000000000ull, 0x0000000000000000ull, 0x4008000000000000ull, 0, 1},
  {0x4090000000000000ull, 0x0000000000000000ull, 0x4024000000000000ull, 0, 1},
  {0x7fe0000000000000ull, 0x0000000000000000ull, 0x408ff80000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x4090000000000000ull, 0, 0},
  {0x4024000000000000ull, 0x0000000000000000ull, 0x400a934f0979a371ull, 0, 0},
  {0x3fe8000000000000ull, 0x0000000000000000ull, 0xbfda8ff971810a5eull, 0, 0},
  {0x1b63c6f7a7585db2ull, 0x0000000000000000ull, 0xc082458dc9c7b42aull, 0, 0},
  {0x2d3409ff5129e5fbull, 0x0000000000000000ull, 0xc072bacddaf4725aull, 0, 0},
  {0x03e2ad0056dc244full, 0x0000000000000000ull, 0xc08e063718df6b0aull, 0, 0},
  {0x0a615ae60ccf5671ull, 0x0000000000000000ull, 0xc08ac70fcc9d3f25ull, 0, 0},
  {0x507dd1c501dda1a5ull, 0x0000000000000000ull, 0x40708e5ef1e8be66ull, 0, 0},
  {0x290be4772ccd7526ull, 0x0000000000000000ull, 0xc076e32bd139ea48ull, 0, 0},
  {0x3fb30f8a05b852c0ull, 0x0000000000000000ull, 0xc00dfad1fad0afa7ull, 0, 0},
};
static const Case LOG10_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbfe0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8000000000000001ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x4024000000000000ull, 0, 1},
  {0x4024000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x4059000000000000ull, 0x0000000000000000ull, 0x4000000000000000ull, 0, 1},
  {0xbfb999999999999aull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x4014000000000000ull, 0, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x4036000000000000ull, 0, 1},
  {0x408f400000000000ull, 0x0000000000000000ull, 0x4008000000000000ull, 0, 1},
  {0x4000000000000000ull, 0x0000000000000000ull, 0x3fd34413509f79ffull, 0, 0},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0xc072c00000000000ull, 0, 0},
  {0x7e37e43c8800759cull, 0x0000000000000000ull, 0x4072c00000000000ull, 0, 0},
  {0x05a2bd1caf51571aull, 0x0000000000000000ull, 0xc0718cad88032f97ull, 0, 0},
  {0x0a1b4c8fa8c3b3c7ull, 0x0000000000000000ull, 0xc0703417df8fd391ull, 0, 0},
  {0x2a56409233fd6671ull, 0x0000000000000000ull, 0xc05a00d709ece8ebull, 0, 0},
  {0x081126655193f3f9ull, 0x0000000000000000ull, 0xc070d17364e6f652ull, 0, 0},
  {0x41f4c70c88beac6eull, 0x0000000000000000ull, 0x40237e2c9595365aull, 0, 0},
  {0x3fd9f76581c1d690ull, 0x0000000000000000ull, 0xbfd912bb93854578ull, 0, 0},
  {0x3fc341e849fba8ecull, 0x0000000000000000ull, 0xbfea52d4abb8346eull, 0, 0},
};
static const Case LOG1P_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0xc000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x81a56e1fc2f8f359ull, 0, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3fe62e42fefa39efull, 0, 0},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x40862e42fefa39efull, 0, 0},
  {0x4024000000000000ull, 0x0000000000000000ull, 0x40032ee3b77f374cull, 0, 0},
  {0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8aea9ae7317ull, 0, 0},
  {0xbfefffffffffffffull, 0x0000000000000000ull, 0xc0425e4f7b2737faull, 0, 0},
  {0x3c20000000000000ull, 0x0000000000000000ull, 0x3c20000000000000ull, 0, 0},
  {0x7e37e43c8800759cull, 0x0000000000000000ull, 0x4085963447f87fb5ull, 0, 0},
  {0xbfc8ade5e6b17814ull, 0x0000000000000000ull, 0xbfcb6aa83873665dull, 0, 0},
  {0x3ffb742bd9243694ull, 0x0000000000000000ull, 0x3feff8b45f7bd4c2ull, 0, 0},
  {0x400a8872c4747e56ull, 0x0000000000000000ull, 0x3ff7664b03678686ull, 0, 0},
  {0x4006e0a4e91d2cbaull, 0x0000000000000000ull, 0x3ff59c00da4b7054ull, 0, 0},
  {0x400875e00af126aaull, 0x0000000000000000ull, 0x3ff668c77f1130b3ull, 0, 0},
  {0x4008bbbab600e040ull, 0x0000000000000000ull, 0x3ff68b11280519e5ull, 0, 0},
  {0x5bd979a7db05a0b2ull, 0x0000000000000000ull, 0x407359bd7b0c1fe5ull, 0, 0},
  {0x3c9fffffffffffffull, 0x0000000000000000ull, 0x3c9fffffffffffffull, 0, 0},
  {0x42c5e8d00debcc99ull, 0x0000000000000000ull, 0x403f81860631799full, 0, 0},
  {0x4060ba750eef4757ull, 0x0000000000000000ull, 0x40139dafcb38e3cbull, 0, 0},
};
static const Case CBRT_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x4020000000000000ull, 0x0000000000000000ull, 0x4000000000000000ull, 0, 1},
  {0x4050000000000000ull, 0x0000000000000000ull, 0x4010000000000000ull, 0, 1},
  {0x405f400000000000ull, 0x0000000000000000ull, 0x4014000000000000ull, 0, 1},
  {0x408f400000000000ull, 0x0000000000000000ull, 0x4024000000000000ull, 0, 1},
  {0x52b0000000000000ull, 0x0000000000000000ull, 0x4630000000000000ull, 0, 1},
  {0xc020000000000000ull, 0x0000000000000000ull, 0xc000000000000000ull, 0, 1},
  {0x4075700000000000ull, 0x0000000000000000ull, 0x401c000000000000ull, 0, 1},
  {0x41cdcd6500000000ull, 0x0000000000000000ull, 0x408f400000000000ull, 0, 1},
  {0x7fe0000000000000ull, 0x0000000000000000ull, 0x5540000000000000ull, 0, 1},
  {0x412f713a00000000ull, 0x0000000000000000ull, 0x4059400000000000ull, 0, 1},
  {0x4000000000000000ull, 0x0000000000000000ull, 0x3ff428a2f98d728bull, 0, 0},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0xd54428a2f98d728bull, 0, 0},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0xab2bff2ee48e0530ull, 0, 0},
  {0x3fb999999999999aull, 0x0000000000000000ull, 0x3fddb4c7760bcff3ull, 0, 0},
  {0x3fe8000000000000ull, 0x0000000000000000ull, 0x3fed12ed0af1a27full, 0, 0},
  {0x172c6a433adc5c96ull, 0x0000000000000000ull, 0x32586983bee886c6ull, 0, 0},
  {0x879409c89e918312ull, 0x0000000000000000ull, 0xad25baaa7bfd3a08ull, 0, 0},
  {0xea15590271088266ull, 0x0000000000000000ull, 0xcdfbf5f9fe52f779ull, 0, 0},
  {0xb9900fba41e91151ull, 0x0000000000000000ull, 0xbdd0053c5f293d26ull, 0, 0},
  {0xd1bd56162ca08844ull, 0x0000000000000000ull, 0xc5df16145f633ebcull, 0, 0},
  {0x164f52f1a599d8f2ull, 0x0000000000000000ull, 0x320fc5e752d6682eull, 0, 0},
  {0x6b7e71e5faa0d080ull, 0x0000000000000000ull, 0x4e73d3a608a11dedull, 0, 0},
  {0x4077aa1b9ceb4d48ull, 0x0000000000000000ull, 0x401cf01454d34e29ull, 0, 0},
};
static const Case HYPOT_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x0000000000000000ull, 0x5ff0000000000000ull, 0x5ff0000000000000ull, 0, 1},
  {0x0000000000000000ull, 0x7ff8000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x4010000000000000ull, 0x4010000000000000ull, 0, 1},
  {0x8000000000000000ull, 0xfff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x0000000000000001ull, 0x3ff0000000000000ull, 0, 1},
  {0xc008000000000000ull, 0x0000000000000000ull, 0x4008000000000000ull, 0, 1},
  {0xc008000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0, 1},
  {0x4010000000000000ull, 0x8000000000000000ull, 0x4010000000000000ull, 0, 1},
  {0x4010000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x5ff0000000000000ull, 0x3ff0000000000000ull, 0x5ff0000000000000ull, 0, 1},
  {0x5ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x0000000000000001ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000001ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x7fefffffffffffffull, 0, 1},
  {0x7fefffffffffffffull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 34, 1},
  {0x7ff0000000000000ull, 0x8000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000001ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x5ff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x7ff8000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x4010000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0xfff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x0000000000002f70ull, 0x0000000000003f40ull, 0x0000000000004f10ull, 0, 1},
  {0xebb44885ddd26976ull, 0xdc65575e17b6dc4full, 0x6bb44885ddd26976ull, 0, 1},
  {0xbc7a53e0a13fc050ull, 0x5786d23e7216d557ull, 0x5786d23e7216d557ull, 0, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x3ff6a09e667f3bcdull, 0, 0},
  {0x5ff0000000000000ull, 0x5ff0000000000000ull, 0x5ff6a09e667f3bcdull, 0, 0},
  {0x411d4981a1bf2aa5ull, 0xbd5a29e3fbab33c2ull, 0x411d4981a1bf2aa5ull, 0, 0},
  {0xc02c3a11e40a4ed0ull, 0xc2baa946dc93f946ull, 0x42baa946dc93f946ull, 0, 0},
  {0x41617b26628d09ecull, 0x3fff88283b1b5a17ull, 0x41617b26628d0a5eull, 0, 0},
  {0xc1c848588bb7e613ull, 0x3f2bae570868d5b3ull, 0x41c848588bb7e613ull, 0, 0},
  {0x3cd0ffaa6f5b23e3ull, 0xbc7aeb681ea3b5ccull, 0x3cd100ff6d3a6a1eull, 0, 0},
  {0x43226217c9168c0eull, 0xc0d85366b6e56356ull, 0x43226217c9168c0eull, 0, 0},
  {0x411b7ee49c739518ull, 0x4375aafbd05c8b1bull, 0x4375aafbd05c8b1bull, 0, 0},
  {0x436552dc2e37798bull, 0x3e04298435829036ull, 0x436552dc2e37798bull, 0, 0},
  {0xbd4e9a3dd272ef96ull, 0x3c83167096cc7cfeull, 0x3d4e9a3dd866d780ull, 0, 0},
  {0xdfefffffffffffffull, 0x5f30000000000000ull, 0x5ff0000007fffffeull, 0, 0},
  {0xc010000000000001ull, 0x4007ffffffffffffull, 0x4014000000000001ull, 0, 0},
  {0x5fefffffffffffffull, 0x5f2fffffffffffffull, 0x5ff0000007fffffeull, 0, 0},
};
static const Case SINH_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x81a56e1fc2f8f359ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x408633ce8fb9f87eull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x408633ce8fb9f87full, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4086380000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff2cd9fc44eb982ull, 0, 0},
  {0x3ddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x3ddb7cdfd9d7bdbbull, 0, 0},
  {0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8b588e4e940ull, 0, 0},
  {0x4036000000000000ull, 0x0000000000000000ull, 0x41dab5adb9c43600ull, 0, 0},
  {0x4085e00000000000ull, 0x0000000000000000ull, 0x7efd945df4f8ec8eull, 0, 0},
  {0xc0360b2fa2f989acull, 0x0000000000000000ull, 0xc1dbe7143a1b071full, 0, 0},
  {0xbfea9c25016bb160ull, 0x0000000000000000ull, 0xbfedc8d4f2c525bdull, 0, 0},
  {0xc0358ebcb260ee9full, 0x0000000000000000ull, 0xc1d129030c2ff823ull, 0, 0},
  {0xc036cc2a36f36db0ull, 0x0000000000000000ull, 0xc1eda5e9f8bdee9bull, 0, 0},
  {0xbfd58058645d9c54ull, 0x0000000000000000ull, 0xbfd5e879b5299f68ull, 0, 0},
  {0xbfd479e55325afa4ull, 0x0000000000000000ull, 0xbfd4d3c860642a9cull, 0, 0},
  {0xbfd49e807f696b6cull, 0x0000000000000000ull, 0xbfd4fa4ab19248e4ull, 0, 0},
};
static const Case COSH_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x8000000000000001ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000003ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x408633ce8fb9f87eull, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x408633ce8fb9f87full, 0x0000000000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff8b07551d9f550ull, 0, 0},
  {0xbddb7cdfd9d7bdbbull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 0},
  {0x3fe8000000000000ull, 0x0000000000000000ull, 0x3ff4b705d1e5d6a8ull, 0, 0},
  {0x3e50000000000000ull, 0x0000000000000000ull, 0x3ff0000000000001ull, 0, 0},
  {0xc0293854dd33aa44ull, 0x0000000000000000ull, 0x4102486706c0d97aull, 0, 0},
  {0xc03b1a9a1ee52cf6ull, 0x0000000000000000ull, 0x42512e279304694aull, 0, 0},
  {0xc0329beb2bb37cc8ull, 0x0000000000000000ull, 0x418cc8b351e10f8cull, 0, 0},
  {0xc05ed77c13070f10ull, 0x0000000000000000ull, 0x4aff942b83024385ull, 0, 0},
  {0xc081ee36bafb3090ull, 0x0000000000000000ull, 0x739b90f96bda9d85ull, 0, 0},
  {0x407829c63fb0e9e0ull, 0x0000000000000000ull, 0x62bb205fdbf20c35ull, 0, 0},
};
static const Case TANH_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x81a56e1fc2f8f359ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0xbff0000000000000ull, 0, 1},
  {0x4059000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3fe85efab514f394ull, 0, 0},
  {0xbfe0000000000000ull, 0x0000000000000000ull, 0xbfdd9353d7568af3ull, 0, 0},
  {0x3fb999999999999aull, 0x0000000000000000ull, 0x3fb983d7795f413aull, 0, 0},
  {0x40330fc1931f09c8ull, 0x0000000000000000ull, 0x3fefffffffffffffull, 0, 0},
  {0x3e50000000000000ull, 0x0000000000000000ull, 0x3e4fffffffffffffull, 0, 0},
  {0x4011a0c2c4c550d8ull, 0x0000000000000000ull, 0x3feffd90a729bea3ull, 0, 0},
  {0xbfdf73073ece8f60ull, 0x0000000000000000ull, 0xbfdd2405538448c5ull, 0, 0},
  {0xc00dd0aa064ad8e6ull, 0x0000000000000000ull, 0xbfeff683d95f43cfull, 0, 0},
  {0x40130d45d9439b58ull, 0x0000000000000000ull, 0x3feffece1ae934c2ull, 0, 0},
  {0xbff0e6b2219aeb18ull, 0x0000000000000000ull, 0xbfe918980858531aull, 0, 0},
  {0x3fc5840617368fe8ull, 0x0000000000000000ull, 0x3fc550ba3c408ac0ull, 0, 0},
  {0x3fc3e1043b574e88ull, 0x0000000000000000ull, 0x3fc3b87e1e3d75d9ull, 0, 0},
  {0xbfc42e788d1834d8ull, 0x0000000000000000ull, 0xbfc40414b12d1162ull, 0, 0},
  {0x3fc66465dffa9128ull, 0x0000000000000000ull, 0x3fc62aa0ae8013a8ull, 0, 0},
};
static const Case ASINH_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x0010000000000000ull, 0x0000000000000000ull, 0x0010000000000000ull, 0, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x81a56e1fc2f8f359ull, 0, 1},
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3fec34366179d427ull, 0, 0},
  {0xc000000000000000ull, 0x0000000000000000ull, 0xbff719218313d087ull, 0, 0},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0xc08633ce8fb9f87eull, 0, 0},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0xc037b810429a7c2aull, 0, 0},
  {0x3fb999999999999aull, 0x0000000000000000ull, 0x3fb98eb9e7e5fc3eull, 0, 0},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x4049accd6e153de5ull, 0, 0},
  {0x41b0000000000000ull, 0x0000000000000000ull, 0x403419ecb712c481ull, 0, 0},
  {0x5f30000000000000ull, 0x0000000000000000ull, 0x4075b4448e7fd9b1ull, 0, 0},
  {0x3e7ad7f29abcaf48ull, 0x0000000000000000ull, 0x3e7ad7f29abcaf3bull, 0, 0},
  {0xbfee4404b486d328ull, 0x0000000000000000ull, 0xbfeaf5fa8ee405dbull, 0, 0},
  {0xbf30f8aaa913e665ull, 0x0000000000000000ull, 0xbf30f8aaa5e532f4ull, 0, 0},
  {0x3fb4d48a0a58450aull, 0x0000000000000000ull, 0x3fb4ceac2499eb14ull, 0, 0},
  {0xbe765848a4e52a2cull, 0x0000000000000000ull, 0xbe765848a4e52a25ull, 0, 0},
  {0x3e9e02225d982702ull, 0x0000000000000000ull, 0x3e9e02225d9825e9ull, 0, 0},
  {0x42215914ff250014ull, 0x0000000000000000ull, 0x403908c06426aaeeull, 0, 0},
  {0x41b67e5930249340ull, 0x0000000000000000ull, 0x40347120e2b68164ull, 0, 0},
  {0x41c84b03af51d77aull, 0x0000000000000000ull, 0x40353646ada6dac5ull, 0, 0},
  {0xc0177eeb7a00d72aull, 0x0000000000000000ull, 0xc003c448bdac34e7ull, 0, 0},
  {0x485e7fc430a8c83aull, 0x0000000000000000ull, 0x40578e141c261785ull, 0, 0},
  {0xc004940627cbd480ull, 0x0000000000000000ull, 0xbffac7a8a4072f81ull, 0, 0},
  {0x572f972e7c64107full, 0x0000000000000000ull, 0x4070287f0f6c6ea1ull, 0, 0},
};
static const Case ACOSH_CASES[] = {
  {0x3ff0000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x3fe0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x0000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x3fefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x3ff0000000000001ull, 0x0000000000000000ull, 0x3e56a09e667f3bccull, 0, 0},
  {0x4008000000000000ull, 0x0000000000000000ull, 0x3ffc34366179d427ull, 0, 0},
  {0x5f30000000000000ull, 0x0000000000000000ull, 0x4075b4448e7fd9b1ull, 0, 0},
  {0x4024000000000000ull, 0x0000000000000000ull, 0x4007f21ed1ce05d4ull, 0, 0},
  {0x3ff0000000400000ull, 0x0000000000000000ull, 0x3f06a09e6677b0edull, 0, 0},
  {0x3ff10a6f2c5e4d84ull, 0x0000000000000000ull, 0x3fd6f5eaba81dab3ull, 0, 0},
  {0x40d51ba16d885300ull, 0x0000000000000000ull, 0x40255939a3a0a294ull, 0, 0},
  {0x3ff00435d28d9464ull, 0x0000000000000000ull, 0x3fa73664ae244810ull, 0, 0},
  {0x412f5f9d3da5aa84ull, 0x0000000000000000ull, 0x402d12984e6bf2c8ull, 0, 0},
  {0x40650a7b8370408bull, 0x0000000000000000ull, 0x401746b51f660022ull, 0, 0},
  {0x3ff00000008f8378ull, 0x0000000000000000ull, 0x3f10f11ea9f53788ull, 0, 0},
  {0x3ff00000000004fbull, 0x0000000000000000ull, 0x3ea93faee39c22f1ull, 0, 0},
  {0x401058923a40d0f6ull, 0x0000000000000000ull, 0x4000af23482f6443ull, 0, 0},
  {0x41b27f30a80316e2ull, 0x0000000000000000ull, 0x40343f0c2793f008ull, 0, 0},
  {0x66ab3e7430d93c38ull, 0x0000000000000000ull, 0x407ae4893224a961ull, 0, 0},
  {0x3ff00365ed842467ull, 0x0000000000000000ull, 0x3fa4dab67438f318ull, 0, 0},
  {0x6e167a69a5f72053ull, 0x0000000000000000ull, 0x4080049b146a0668ull, 0, 0},
  {0x54918ee83e4495a1ull, 0x0000000000000000ull, 0x406cb0c9f0af435bull, 0, 0},
  {0x42e82762814bc5c7ull, 0x0000000000000000ull, 0x4040d769e8d324d9ull, 0, 0},
  {0x400812d94243b641ull, 0x0000000000000000ull, 0x3ffc41847afc604eull, 0, 0},
  {0x3ff0022471c99a40ull, 0x0000000000000000ull, 0x3fa08f16630a840cull, 0, 0},
};
static const Case ATANH_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xfff0000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x7ff8000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x0000000000000000ull, 0xfff0000000000000ull, 34, 1},
  {0x4000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xc000000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x7fefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xffefffffffffffffull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x8010000000000000ull, 0x0000000000000000ull, 0x8010000000000000ull, 0, 1},
  {0x01a56e1fc2f8f359ull, 0x0000000000000000ull, 0x01a56e1fc2f8f359ull, 0, 1},
  {0x81a56e1fc2f8f359ull, 0x0000000000000000ull, 0x81a56e1fc2f8f359ull, 0, 1},
  {0x4202a05f20000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xc202a05f20000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4024000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4059000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x40f86a0000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4480f0cf064dd592ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x4004000000000000ull, 0x0000000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fe193ea7aad030bull, 0, 0},
  {0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0x3ee4f8b588e6698eull, 0, 0},
  {0x3fefae147ae147aeull, 0x0000000000000000ull, 0x40052c581997cd85ull, 0, 0},
  {0xbfd967c0000eda18ull, 0x0000000000000000ull, 0xbfdae1cdef787ca0ull, 0, 0},
  {0xbfe0f98f3b9fbd4cull, 0x0000000000000000ull, 0xbfe2e7c130baf76eull, 0, 0},
  {0x3fd654cfea5acd34ull, 0x0000000000000000ull, 0x3fd74f655b73a3b4ull, 0, 0},
  {0xbfd4bab9e481b610ull, 0x0000000000000000ull, 0xbfd580ef7b09a499ull, 0, 0},
  {0x3fdfca8f59bd7450ull, 0x0000000000000000ull, 0x3fe1705dc73d6cc2ull, 0, 0},
  {0x3fe74b2c7ad3f836ull, 0x0000000000000000ull, 0x3fed93e2eea42ff4ull, 0, 0},
  {0xbeb80df7dd306099ull, 0x0000000000000000ull, 0xbeb80df7dd3072b8ull, 0, 0},
};
static const Case POW_CASES[] = {
  {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x0000000000000000ull, 0x3fe0000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x0000000000000000ull, 0x4340000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x4000000000000000ull, 0x0000000000000000ull, 0, 1},
  {0x8000000000000000ull, 0x7ff8000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0x3ff8000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x3ff0000000000000ull, 0xc090c80000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xbff0000000000000ull, 0x3fe0000000000000ull, 0x7ff8000000000000ull, 33, 1},
  {0xbff0000000000000ull, 0x4340000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x4000000000000000ull, 0x4000000000000000ull, 0x4010000000000000ull, 0, 1},
  {0x4000000000000000ull, 0x7e37e43c8800759cull, 0x7ff0000000000000ull, 34, 1},
  {0xc000000000000000ull, 0x4000000000000000ull, 0x4010000000000000ull, 0, 1},
  {0xc000000000000000ull, 0x7ff8000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x3fe0000000000000ull, 0x3ff0000000000000ull, 0x3fe0000000000000ull, 0, 1},
  {0x3fe0000000000000ull, 0x4340000000000000ull, 0x0000000000000000ull, 34, 1},
  {0x7ff0000000000000ull, 0x4000000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7ff0000000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x8000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0x3ff8000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0xfff0000000000000ull, 0xc090c80000000000ull, 0x0000000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x3fe0000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x7ff8000000000000ull, 0x4340000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x4008000000000000ull, 0x4000000000000000ull, 0x4022000000000000ull, 0, 1},
  {0xc008000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0xc008000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x8000000000000000ull, 0x3ff0000000000000ull, 0, 1},
  {0x7fefffffffffffffull, 0x4090cc0000000000ull, 0x7ff0000000000000ull, 34, 1},
  {0x0000000000000001ull, 0x3ff0000000000000ull, 0x0000000000000001ull, 0, 1},
  {0x0000000000000001ull, 0x7ff8000000000000ull, 0x7ff8000000000000ull, 0, 1},
  {0x4024000000000000ull, 0x4036000000000000ull, 0x4480f0cf064dd592ull, 0, 1},
  {0xc020000000000000ull, 0x3fd5555555555555ull, 0x7ff8000000000000ull, 33, 1},
  {0x4005bf0a8b145769ull, 0x3ff0000000000000ull, 0x4005bf0a8b145769ull, 0, 1},
  {0x4000000000000000ull, 0x3fe0000000000000ull, 0x3ff6a09e667f3bcdull, 0, 0},
  {0x4008000000000000ull, 0x3fe0000000000000ull, 0x3ffbb67ae8584caaull, 0, 0},
  {0x0000000000000001ull, 0x4000000000000000ull, 0x0000000000000000ull, 34, 0},
  {0x4202a05f20000000ull, 0xc03e000000000000ull, 0x01a56e1fc2f8f359ull, 0, 0},
  {0x3f327dab928a5c75ull, 0x4042cb5a73008798ull, 0x243b833bb6d9d084ull, 0, 0},
  {0x3ed0d67259709bcaull, 0xc04198370a145889ull, 0x675c23d40e6d2387ull, 0, 0},
  {0x3f90aa04a7f1ad1full, 0x40423878cd6d0560ull, 0x32667cc6806e6763ull, 0, 0},
  {0x40b63524ca2b3dccull, 0x4035555c560c37c8ull, 0x50910c7ca0af4107ull, 0, 0},
  {0x4044860125230943ull, 0x4041bae1a753a006ull, 0x4bd06b6ff7394656ull, 0, 0},
  {0x400728b04e454a40ull, 0x4040ef56bc77c6d0ull, 0x432eae7bd58428f8ull, 0, 0},
  {0x400aad8453aff8ccull, 0x402cdfb3a6bce578ull, 0x4180f8f2b2a87cd4ull, 0, 0},
  {0x4004e2b87084b802ull, 0xc028f17bea734ca0ull, 0x3eda9b8ee722eda0ull, 0, 0},
  {0xbff8da499ee1fddcull, 0xc030000000000000ull, 0x3f4c8945664c41b3ull, 0, 0},
  {0x677c22f6c4e33b19ull, 0x3fee9ba477ed4f44ull, 0x65c383dfafdfdf43ull, 0, 0},
  {0x544a71a92881d469ull, 0xbfcf8c20a23f3730ull, 0x3aea5da39bd6c031ull, 0, 0},
  {0x401a42f6e346c61cull, 0xc01c000000000000ull, 0x3ebfe8575dda2e5dull, 0, 0},
  {0x3f154cdc6e9b5de1ull, 0xc008000000000000ull, 0x427b2044a9e2b4e9ull, 0, 0},
};

static void RunExp(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = exp(FromBits(_cases[index].left));
    Show("exp", 1, &_cases[index], result, errno);
  }
}

static void RunExp2(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = exp2(FromBits(_cases[index].left));
    Show("exp2", 1, &_cases[index], result, errno);
  }
}

static void RunExpm1(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = expm1(FromBits(_cases[index].left));
    Show("expm1", 1, &_cases[index], result, errno);
  }
}

static void RunLog(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = log(FromBits(_cases[index].left));
    Show("log", 1, &_cases[index], result, errno);
  }
}

static void RunLog2(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = log2(FromBits(_cases[index].left));
    Show("log2", 1, &_cases[index], result, errno);
  }
}

static void RunLog10(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = log10(FromBits(_cases[index].left));
    Show("log10", 1, &_cases[index], result, errno);
  }
}

static void RunLog1p(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = log1p(FromBits(_cases[index].left));
    Show("log1p", 1, &_cases[index], result, errno);
  }
}

static void RunCbrt(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = cbrt(FromBits(_cases[index].left));
    Show("cbrt", 1, &_cases[index], result, errno);
  }
}

static void RunHypot(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = hypot(FromBits(_cases[index].left), FromBits(_cases[index].right));
    Show("hypot", 2, &_cases[index], result, errno);
  }
}

static void RunSinh(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = sinh(FromBits(_cases[index].left));
    Show("sinh", 1, &_cases[index], result, errno);
  }
}

static void RunCosh(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = cosh(FromBits(_cases[index].left));
    Show("cosh", 1, &_cases[index], result, errno);
  }
}

static void RunTanh(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = tanh(FromBits(_cases[index].left));
    Show("tanh", 1, &_cases[index], result, errno);
  }
}

static void RunAsinh(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = asinh(FromBits(_cases[index].left));
    Show("asinh", 1, &_cases[index], result, errno);
  }
}

static void RunAcosh(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = acosh(FromBits(_cases[index].left));
    Show("acosh", 1, &_cases[index], result, errno);
  }
}

static void RunAtanh(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = atanh(FromBits(_cases[index].left));
    Show("atanh", 1, &_cases[index], result, errno);
  }
}

static void RunPow(const Case* _cases, unsigned int _count)
{
  for (unsigned int index = 0; index < _count; ++index)
  {
    errno = 0;
    const double result = pow(FromBits(_cases[index].left), FromBits(_cases[index].right));
    Show("pow", 2, &_cases[index], result, errno);
  }
}

int main(void)
{
  RunExp(EXP_CASES, sizeof EXP_CASES / sizeof EXP_CASES[0]);
  RunExp2(EXP2_CASES, sizeof EXP2_CASES / sizeof EXP2_CASES[0]);
  RunExpm1(EXPM1_CASES, sizeof EXPM1_CASES / sizeof EXPM1_CASES[0]);
  RunLog(LOG_CASES, sizeof LOG_CASES / sizeof LOG_CASES[0]);
  RunLog2(LOG2_CASES, sizeof LOG2_CASES / sizeof LOG2_CASES[0]);
  RunLog10(LOG10_CASES, sizeof LOG10_CASES / sizeof LOG10_CASES[0]);
  RunLog1p(LOG1P_CASES, sizeof LOG1P_CASES / sizeof LOG1P_CASES[0]);
  RunCbrt(CBRT_CASES, sizeof CBRT_CASES / sizeof CBRT_CASES[0]);
  RunHypot(HYPOT_CASES, sizeof HYPOT_CASES / sizeof HYPOT_CASES[0]);
  RunSinh(SINH_CASES, sizeof SINH_CASES / sizeof SINH_CASES[0]);
  RunCosh(COSH_CASES, sizeof COSH_CASES / sizeof COSH_CASES[0]);
  RunTanh(TANH_CASES, sizeof TANH_CASES / sizeof TANH_CASES[0]);
  RunAsinh(ASINH_CASES, sizeof ASINH_CASES / sizeof ASINH_CASES[0]);
  RunAcosh(ACOSH_CASES, sizeof ACOSH_CASES / sizeof ACOSH_CASES[0]);
  RunAtanh(ATANH_CASES, sizeof ATANH_CASES / sizeof ATANH_CASES[0]);
  RunPow(POW_CASES, sizeof POW_CASES / sizeof POW_CASES[0]);
  return 0;
}
