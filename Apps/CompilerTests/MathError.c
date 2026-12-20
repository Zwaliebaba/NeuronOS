// Apps/CompilerTests/MathError.c
//
// The error function and the fused multiply-add of math.h for float (stage 3), as a compiler test (ADR-015): erff, erfcf
// and fmaf, each correctly rounded, on special values, edges and the inputs whose exact value lies nearest a midpoint
// between two floats. A line is the function, the bits of its argument or arguments, the result as a hexadecimal
// floating constant (`nan` for a number that is not a number, whose sign differs from one machine to the next) and what
// errno is afterwards, cleared before each call. The inputs are those on which the reference compiler's library, glibc
// 2.39, gives the exact value's nearest float: its erff and erfcf are within one unit and not always the nearest, and its
// erfcf gives 0 for two arguments just below the one from which the exact result rounds to 0, so those inputs are not
// here. Neither are the ones whose errno glibc leaves at 0 although the result is an infinity, zero or a subnormal that is
// not exact (glibc's erff, erfcf and fmaf set no errno at all); the known-answer tests of NccCoreTests have those. What
// it prints and the status it ends with are below.
//
// expect status: 0
// expect output: erff 00000000 0x0p+0 0
// expect output: erff 007fffff 0x1.20dd72p-126 0
// expect output: erff 00aa320c 0x1.80171p-126 0
// expect output: erff 012a320c 0x1.80171p-125 0
// expect output: erff 01aa320c 0x1.80171p-124 0
// expect output: erff 022a320c 0x1.80171p-123 0
// expect output: erff 02aa320c 0x1.80171p-122 0
// expect output: erff 032a320c 0x1.80171p-121 0
// expect output: erff 03aa320c 0x1.80171p-120 0
// expect output: erff 042a320c 0x1.80171p-119 0
// expect output: erff 04aa320c 0x1.80171p-118 0
// expect output: erff 052a320c 0x1.80171p-117 0
// expect output: erff 05aa320c 0x1.80171p-116 0
// expect output: erff 062a320c 0x1.80171p-115 0
// expect output: erff 06aa320c 0x1.80171p-114 0
// expect output: erff 072a320c 0x1.80171p-113 0
// expect output: erff 07aa320c 0x1.80171p-112 0
// expect output: erff 082a320c 0x1.80171p-111 0
// expect output: erff 2edbe6ff 0x1.f04434p-34 0
// expect output: erff 3430418f 0x1.8dc474p-23 0
// expect output: erff 3507216a 0x1.30f4fap-21 0
// expect output: erff 358e9d2d 0x1.41d864p-20 0
// expect output: erff 35a507f4 0x1.746f6cp-20 0
// expect output: erff 35e186c6 0x1.fcf56ep-20 0
// expect output: erff 3940ead6 0x1.b35e28p-13 0
// expect output: erff 39800000 0x1.20dd74p-12 0
// expect output: erff 3b53291d 0x1.dc896cp-9 0
// expect output: erff 3c3c0a74 0x1.a85816p-7 0
// expect output: erff 3c800000 0x1.20d77p-6 0
// expect output: erff 3cca0ce8 0x1.c7e2f2p-6 0
// expect output: erff 3d800000 0x1.207d48p-4 0
// expect output: erff 3d800001 0x1.207d4ap-4 0
// expect output: erff 3dcccccd 0x1.cca5eap-4 0
// expect output: erff 3dffffff 0x1.1f5e1ap-3 0
// expect output: erff 3e000000 0x1.1f5e1ap-3 0
// expect output: erff 3e400000 0x1.ac45e4p-3 0
// expect output: erff 3e800000 0x1.1af54ep-2 0
// expect output: erff 3effffff 0x1.0a7ef4p-1 0
// expect output: erff 3f000000 0x1.0a7ef6p-1 0
// expect output: erff 3f000001 0x1.0a7ef8p-1 0
// expect output: erff 3f400000 0x1.6c1c98p-1 0
// expect output: erff 3f7fffff 0x1.af767ap-1 0
// expect output: erff 3f800000 0x1.af767ap-1 0
// expect output: erff 3f800001 0x1.af767cp-1 0
// expect output: erff 3f8ccccd 0x1.c2aa3ep-1 0
// expect output: erff 3fc00000 0x1.eea556p-1 0
// expect output: erff 3fd92449 0x1.f795c6p-1 0
// expect output: erff 40000000 0x1.fd9ae2p-1 0
// expect output: erff 400ccccd 0x1.ff0bd6p-1 0
// expect output: erff 40200000 0x1.ffcaa8p-1 0
// expect output: erff 4039999a 0x1.fffa9cp-1 0
// expect output: erff 40400000 0x1.fffd1ap-1 0
// expect output: erff 40600000 0x1.ffffe8p-1 0
// expect output: erff 406f1409 0x1.fffffcp-1 0
// expect output: erff 407ad444 0x1.fffffep-1 0
// expect output: erff 407ad445 0x1p+0 0
// expect output: erff 407ad446 0x1p+0 0
// expect output: erff 407fffff 0x1p+0 0
// expect output: erff 40800000 0x1p+0 0
// expect output: erff 40800001 0x1p+0 0
// expect output: erff 40a00000 0x1p+0 0
// expect output: erff 41080000 0x1p+0 0
// expect output: erff 41200000 0x1p+0 0
// expect output: erff 41f024aa 0x1p+0 0
// expect output: erff 7f7fffff 0x1p+0 0
// expect output: erff 7f800000 0x1p+0 0
// expect output: erff 7fc00000 nan 0
// expect output: erff 80000000 -0x0p+0 0
// expect output: erff 807fffff -0x1.20dd72p-126 0
// expect output: erff b0dd976e -0x1.f4141ap-30 0
// expect output: erff b33ef556 -0x1.aef264p-25 0
// expect output: erff b3cb7d5e -0x1.cb3a24p-24 0
// expect output: erff b58e9d2d -0x1.41d864p-20 0
// expect output: erff b8885680 -0x1.33ae82p-14 0
// expect output: erff b8ba533c -0x1.a47da4p-14 0
// expect output: erff b940ead6 -0x1.b35e28p-13 0
// expect output: erff bc131a79 -0x1.4bf7cap-7 0
// expect output: erff bd800000 -0x1.207d48p-4 0
// expect output: erff be800000 -0x1.1af54ep-2 0
// expect output: erff bf000000 -0x1.0a7ef6p-1 0
// expect output: erff bf800000 -0x1.af767ap-1 0
// expect output: erff bfc603cc -0x1.f15012p-1 0
// expect output: erff c0000000 -0x1.fd9ae2p-1 0
// expect output: erff c0400000 -0x1.fffd1ap-1 0
// expect output: erff c0666666 -0x1.fffff4p-1 0
// expect output: erff c07fffff -0x1p+0 0
// expect output: erff c0800000 -0x1p+0 0
// expect output: erff c1200000 -0x1p+0 0
// expect output: erff c13a0d99 -0x1p+0 0
// expect output: erff ff800000 -0x1p+0 0
// expect output: erfcf 00000000 0x1p+0 0
// expect output: erfcf 00000001 0x1p+0 0
// expect output: erfcf 007fffff 0x1p+0 0
// expect output: erfcf 00800000 0x1p+0 0
// expect output: erfcf 2edbe6ff 0x1p+0 0
// expect output: erfcf 32e2dfc4 0x1p+0 0
// expect output: erfcf 33800000 0x1.fffffep-1 0
// expect output: erfcf 33f1a809 0x1.fffffcp-1 0
// expect output: erfcf 344683cc 0x1.fffff8p-1 0
// expect output: erfcf 357824bf 0x1.ffffdcp-1 0
// expect output: erfcf 361c0971 0x1.ffffa8p-1 0
// expect output: erfcf 36ec9f62 0x1.fffef4p-1 0
// expect output: erfcf 38258467 0x1.fffa2ap-1 0
// expect output: erfcf 39800000 0x1.ffdbe4p-1 0
// expect output: erfcf 39bb87e5 0x1.ffcb1ap-1 0
// expect output: erfcf 3a800000 0x1.ff6f92p-1 0
// expect output: erfcf 3c800000 0x1.f6f944p-1 0
// expect output: erfcf 3d800001 0x1.dbf056p-1 0
// expect output: erfcf 3dffffff 0x1.b8287ap-1 0
// expect output: erfcf 3e000000 0x1.b8287ap-1 0
// expect output: erfcf 3e05c13f 0x1.b4f6cp-1 0
// expect output: erfcf 3e37416a 0x1.99b3dp-1 0
// expect output: erfcf 3e400000 0x1.94ee88p-1 0
// expect output: erfcf 3e800000 0x1.728558p-1 0
// expect output: erfcf 3effffff 0x1.eb0216p-2 0
// expect output: erfcf 3f000000 0x1.eb0214p-2 0
// expect output: erfcf 3f2cc517 0x1.5c0622p-2 0
// expect output: erfcf 3f333333 0x1.49ee7cp-2 0
// expect output: erfcf 3f400000 0x1.27c6d2p-2 0
// expect output: erfcf 3f7fffff 0x1.42261ap-3 0
// expect output: erfcf 3f800000 0x1.422616p-3 0
// expect output: erfcf 3f800001 0x1.42261p-3 0
// expect output: erfcf 3f8ccccd 0x1.eaae14p-4 0
// expect output: erfcf 3f98c006 0x1.76aedep-4 0
// expect output: erfcf 3ffa85f1 0x1.71ba2cp-8 0
// expect output: erfcf 40000000 0x1.328f5ep-8 0
// expect output: erfcf 400df51a 0x1.bfaddap-10 0
// expect output: erfcf 40200000 0x1.aab85ap-12 0
// expect output: erfcf 40600000 0x1.8ef2aap-21 0
// expect output: erfcf 407fffff 0x1.08ddf4p-26 0
// expect output: erfcf 40800000 0x1.08ddd2p-26 0
// expect output: erfcf 40800001 0x1.08dd8ep-26 0
// expect output: erfcf 40c00000 0x1.8cf816p-56 0
// expect output: erfcf 40f00000 0x1.12fc6cp-85 0
// expect output: erfcf 41000000 0x1.c74fc4p-97 0
// expect output: erfcf 41100000 0x1.198d42p-121 0
// expect output: erfcf 4111999a 0x1.6c9c84p-124 0
// expect output: erfcf 4120ddfc 0x0p+0 34
// expect output: erfcf 4120ddfd 0x0p+0 34
// expect output: erfcf 4193a6cc 0x0p+0 34
// expect output: erfcf 7f7fffff 0x0p+0 34
// expect output: erfcf 7f800000 0x0p+0 0
// expect output: erfcf 7fc00000 nan 0
// expect output: erfcf 80000000 0x1p+0 0
// expect output: erfcf 80000001 0x1p+0 0
// expect output: erfcf 807fffff 0x1p+0 0
// expect output: erfcf 80800000 0x1p+0 0
// expect output: erfcf b0b6ff72 0x1p+0 0
// expect output: erfcf b16154be 0x1p+0 0
// expect output: erfcf b362dfc4 0x1p+0 0
// expect output: erfcf b4c683cc 0x1.000008p+0 0
// expect output: erfcf b5f824bf 0x1.000024p+0 0
// expect output: erfcf b9a58731 0x1.001758p+0 0
// expect output: erfcf b9c449a9 0x1.001bbp+0 0
// expect output: erfcf b9c5c9cc 0x1.001be6p+0 0
// expect output: erfcf b9d2fe98 0x1.001dc2p+0 0
// expect output: erfcf b9d880a2 0x1.001e8ap+0 0
// expect output: erfcf ba4fd69e 0x1.003aa2p+0 0
// expect output: erfcf bbbfcf4b 0x1.01b0dcp+0 0
// expect output: erfcf bce492e9 0x1.080edp+0 0
// expect output: erfcf bd800000 0x1.1207d4p+0 0
// expect output: erfcf bdbb8ff0 0x1.1a61a2p+0 0
// expect output: erfcf bdcccccd 0x1.1cca5ep+0 0
// expect output: erfcf be800000 0x1.46bd54p+0 0
// expect output: erfcf beffffff 0x1.853f7ap+0 0
// expect output: erfcf bf000001 0x1.853f7cp+0 0
// expect output: erfcf bf857a68 0x1.dc167p+0 0
// expect output: erfcf c0000000 0x1.fecd7p+0 0
// expect output: erfcf c0400000 0x1.fffe8ep+0 0
// expect output: erfcf c0466666 0x1.ffff3cp+0 0
// expect output: erfcf c0600000 0x1.fffff4p+0 0
// expect output: erfcf c0751eb8 0x1.fffffep+0 0
// expect output: erfcf c07547cb 0x1p+1 0
// expect output: erfcf c079999a 0x1p+1 0
// expect output: erfcf c07fffff 0x1p+1 0
// expect output: erfcf c0800000 0x1p+1 0
// expect output: erfcf c0800001 0x1p+1 0
// expect output: erfcf c0a00000 0x1p+1 0
// expect output: erfcf c1200000 0x1p+1 0
// expect output: erfcf ff800000 0x1p+1 0
// expect output: fmaf 00000000 00000000 00000000 0x0p+0 0
// expect output: fmaf 00000000 00000000 80000000 0x0p+0 0
// expect output: fmaf 00000000 3f800000 80000000 0x0p+0 0
// expect output: fmaf 00000000 7f800000 7fc00000 nan 0
// expect output: fmaf 00000001 3f800000 00000000 0x1p-149 0
// expect output: fmaf 00400000 3f000000 00000000 0x1p-128 0
// expect output: fmaf 00400000 3f000000 00000001 0x1.000008p-128 0
// expect output: fmaf 007fffff 3f800000 00000001 0x1p-126 0
// expect output: fmaf 00800000 3f000000 00000000 0x1p-127 0
// expect output: fmaf 00800000 3f000000 80000001 0x1.fffff8p-128 0
// expect output: fmaf 00800000 3f7fffff 00000000 0x1p-126 0
// expect output: fmaf 1e000000 1e000000 00000000 0x1p-134 0
// expect output: fmaf 1e000000 1e000000 80000000 0x1p-134 0
// expect output: fmaf 20000000 20000000 00000001 0x1.000002p-126 0
// expect output: fmaf 2b000000 2b000000 80000000 0x1p-82 0
// expect output: fmaf 3d2e0000 3e5e5640 9e2c0000 0x1.2e3d3ep-7 0
// expect output: fmaf 3d3f8c30 3da80000 9ae80000 0x1.f6cffep-9 0
// expect output: fmaf 3d5df900 3e468000 1ffc0000 0x1.583b26p-7 0
// expect output: fmaf 3d600000 409e6a24 9be40000 0x1.1539bep-2 0
// expect output: fmaf 3da00000 40734e94 13ec0000 0x1.30223ap-2 0
// expect output: fmaf 3dbe8000 41c4c700 99e00000 0x1.24dc2ap+1 0
// expect output: fmaf 3dc00000 4066b03e 1e1c0000 0x1.5a085ep-2 0
// expect output: fmaf 3e0eb6a0 3e1c0000 1fc80000 0x1.5bdd26p-6 0
// expect output: fmaf 3e3c7000 40fc2800 14b40000 0x1.733764p+0 0
// expect output: fmaf 3e4e0000 3ecb1740 9cf00000 0x1.46d96ap-4 0
// expect output: fmaf 3e4f0000 407f9780 16880000 0x1.9d5702p-1 0
// expect output: fmaf 3e984b80 41790000 24700000 0x1.2842ep+2 0
// expect output: fmaf 3eff0000 41db9180 23600000 0x1.b56bdep+3 0
// expect output: fmaf 3f2ad194 3da00000 1d000000 0x1.ab0bf2p-5 0
// expect output: fmaf 3f4194e2 3ec00000 96200000 0x1.225f52p-2 0
// expect output: fmaf 3f7d9000 410b3800 a5200000 0x1.13c94ep+3 0
// expect output: fmaf 3f7fffff 3f7fffff bf800000 -0x1p-23 0
// expect output: fmaf 3f800000 3f800000 33800000 0x1p+0 0
// expect output: fmaf 3f800000 3f800000 7fc00000 nan 0
// expect output: fmaf 3f800000 3f800000 bf800000 0x0p+0 0
// expect output: fmaf 3f800000 40000000 40400000 0x1.4p+2 0
// expect output: fmaf 3f800000 7fc00000 3f800000 nan 0
// expect output: fmaf 3f800001 3f7fffff bf800000 0x1.fffffcp-25 0
// expect output: fmaf 3f800001 3f800001 bf800000 0x1p-22 0
// expect output: fmaf 3f800001 3f800001 bf800001 0x1.000002p-23 0
// expect output: fmaf 3fc00000 40200000 c0700000 0x0p+0 0
// expect output: fmaf 3fca76ae 3dc00000 13b40000 0x1.2fb206p-3 0
// expect output: fmaf 3fd40000 3dadc560 9cc00000 0x1.1fcee6p-3 0
// expect output: fmaf 40000000 40400000 c0c00000 0x0p+0 0
// expect output: fmaf 40400000 3dcccccd 3f333333 0x1p+0 0
// expect output: fmaf 40400000 3de99d62 92c00000 0x1.5e6c12p-2 0
// expect output: fmaf 40400000 40a00000 c1700000 0x0p+0 0
// expect output: fmaf 406727f9 3d800000 17400000 0x1.ce4ff2p-3 0
// expect output: fmaf 4070acc0 3e9a0000 a0180000 0x1.218fd6p+0 0
// expect output: fmaf 408fed80 3eed0000 a37c0000 0x1.0a7dbep+1 0
// expect output: fmaf 40b60000 3e434940 9aa80000 0x1.15ac26p+0 0
// expect output: fmaf 40eec000 40c7a600 16940000 0x1.746422p+5 0
// expect output: fmaf 40f1e038 3db00000 9d800000 0x1.4c944cp-1 0
// expect output: fmaf 40f9ca90 3dd80000 95300000 0x1.a585d2p-1 0
// expect output: fmaf 419f4f10 40380000 9b080000 0x1.ca034ep+5 0
// expect output: fmaf 41ff7000 426d5800 24fc0000 0x1.d9a4fep+10 0
// expect output: fmaf 42031800 402e9000 1bdc0000 0x1.659036p+6 0
// expect output: fmaf 4218a000 3df55c00 a4180000 0x1.248ff2p+2 0
// expect output: fmaf 427dc000 412a5e00 27c80000 0x1.51bd5ap+9 0
// expect output: fmaf 4b000000 3f800001 cb000000 0x1p+0 0
// expect output: fmaf 4b800000 4b800000 d7000000 0x1p+47 0
// expect output: fmaf 4f000000 3f800001 cf000000 0x1p+8 0
// expect output: fmaf 7f7fffff 3f800000 3f800000 0x1.fffffep+127 0
// expect output: fmaf 7f7fffff 40000000 ff7fffff 0x1.fffffep+127 0
// expect output: fmaf 7f7fffff 7f7fffff ff800000 -inf 0
// expect output: fmaf 7f800000 00000000 7fc00000 nan 0
// expect output: fmaf 7f800000 3f800000 3f800000 inf 0
// expect output: fmaf 7f800000 3f800000 7f800000 inf 0
// expect output: fmaf 7fc00000 3f800000 3f800000 nan 0
// expect output: fmaf 80000000 00000000 00000000 0x0p+0 0
// expect output: fmaf 80000000 00000000 80000000 -0x0p+0 0
// expect output: fmaf 80000000 3f800000 00000000 0x0p+0 0
// expect output: fmaf 80000000 80000000 80000000 0x0p+0 0
// expect output: fmaf 9e000000 1e000000 00000000 -0x1p-134 0
// expect output: fmaf bd25cdc0 3eee0000 92700000 -0x1.344a92p-6 0
// expect output: fmaf bd3a3000 3f184800 1fe40000 -0x1.bb0376p-6 0
// expect output: fmaf bd7c2100 40f18000 1ea40000 -0x1.dbb242p-2 0
// expect output: fmaf bdb032c0 3fde0000 93c80000 -0x1.319806p-3 0
// expect output: fmaf bde6e000 3e48c400 1b9c0000 -0x1.6a1f86p-6 0
// expect output: fmaf be400000 404d93ce 9b900000 -0x1.345db6p-1 0
// expect output: fmaf be508000 3dce9700 10080000 -0x1.5083f6p-6 0
// expect output: fmaf be660000 3eda3840 1c0c0000 -0x1.881d12p-4 0
// expect output: fmaf be71c9d0 3d980000 14340000 -0x1.1f1fa6p-6 0
// expect output: fmaf be979f40 41ae0000 954c0000 -0x1.9c38f6p+2 0
// expect output: fmaf beb86400 414ba000 a53c0000 -0x1.255516p+2 0
// expect output: fmaf bedc9c00 41ad6000 a25c0000 -0x1.2ad04ep+3 0
// expect output: fmaf bf800000 00000000 00000000 0x0p+0 0
// expect output: fmaf bf800000 3f800000 3f800000 0x0p+0 0
// expect output: fmaf c034c000 3f75de00 9a100000 -0x1.5b30fep+1 0
// expect output: fmaf c0c1f000 427ff800 1be00000 -0x1.83d3ep+8 0
// expect output: fmaf c0e00000 3eb8913c 97180000 -0x1.42fe2ap+1 0
// expect output: fmaf c1610400 3f1d6000 22b00000 -0x1.14a7aap+3 0
// expect output: fmaf c16ce600 41124000 9a980000 -0x1.0eacccp+7 0
// expect output: fmaf c1b80000 40754cf0 a1840000 -0x1.609e9ap+6 0
// expect output: fmaf c1b94178 3ef00000 a1300000 -0x1.5b5ac2p+3 0
// expect output: fmaf c1d68000 40a85f00 26a00000 -0x1.1a2732p+7 0
// expect output: fmaf c1e60000 3dfea4c0 13880000 -0x1.c99008p+1 0
// expect output: fmaf c1f92400 3efda000 a4480000 -0x1.eda896p+3 0
// expect output: fmaf c2472b2c 3fe00000 a6640000 -0x1.5c8b8ep+6 0
// expect output: fmaf c2760000 3f244ac0 25c80000 -0x1.3bbfa8p+5 0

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

static void Show(const char* _name, const uint32_t* _inputs, int _count, float _result, int _error)
{
  printf("%s", _name);
  for (int index = 0; index < _count; ++index)
  {
    printf(" %08x", (unsigned)_inputs[index]);
  }
  if (_result != _result)
  {
    printf(" nan %d\n", _error);
  }
  else
  {
    printf(" %a %d\n", (double)_result, _error);
  }
}

static const uint32_t ERFF_INPUTS[][1] = {
  {0x00000000u}, {0x007fffffu}, {0x00aa320cu}, {0x012a320cu}, {0x01aa320cu}, {0x022a320cu}, {0x02aa320cu}, {0x032a320cu}, {0x03aa320cu},
  {0x042a320cu}, {0x04aa320cu}, {0x052a320cu}, {0x05aa320cu}, {0x062a320cu}, {0x06aa320cu}, {0x072a320cu}, {0x07aa320cu}, {0x082a320cu},
  {0x2edbe6ffu}, {0x3430418fu}, {0x3507216au}, {0x358e9d2du}, {0x35a507f4u}, {0x35e186c6u}, {0x3940ead6u}, {0x39800000u}, {0x3b53291du},
  {0x3c3c0a74u}, {0x3c800000u}, {0x3cca0ce8u}, {0x3d800000u}, {0x3d800001u}, {0x3dcccccdu}, {0x3dffffffu}, {0x3e000000u}, {0x3e400000u},
  {0x3e800000u}, {0x3effffffu}, {0x3f000000u}, {0x3f000001u}, {0x3f400000u}, {0x3f7fffffu}, {0x3f800000u}, {0x3f800001u}, {0x3f8ccccdu},
  {0x3fc00000u}, {0x3fd92449u}, {0x40000000u}, {0x400ccccdu}, {0x40200000u}, {0x4039999au}, {0x40400000u}, {0x40600000u}, {0x406f1409u},
  {0x407ad444u}, {0x407ad445u}, {0x407ad446u}, {0x407fffffu}, {0x40800000u}, {0x40800001u}, {0x40a00000u}, {0x41080000u}, {0x41200000u},
  {0x41f024aau}, {0x7f7fffffu}, {0x7f800000u}, {0x7fc00000u}, {0x80000000u}, {0x807fffffu}, {0xb0dd976eu}, {0xb33ef556u}, {0xb3cb7d5eu},
  {0xb58e9d2du}, {0xb8885680u}, {0xb8ba533cu}, {0xb940ead6u}, {0xbc131a79u}, {0xbd800000u}, {0xbe800000u}, {0xbf000000u}, {0xbf800000u},
  {0xbfc603ccu}, {0xc0000000u}, {0xc0400000u}, {0xc0666666u}, {0xc07fffffu}, {0xc0800000u}, {0xc1200000u}, {0xc13a0d99u}, {0xff800000u},
};
static const uint32_t ERFCF_INPUTS[][1] = {
  {0x00000000u}, {0x00000001u}, {0x007fffffu}, {0x00800000u}, {0x2edbe6ffu}, {0x32e2dfc4u}, {0x33800000u}, {0x33f1a809u}, {0x344683ccu},
  {0x357824bfu}, {0x361c0971u}, {0x36ec9f62u}, {0x38258467u}, {0x39800000u}, {0x39bb87e5u}, {0x3a800000u}, {0x3c800000u}, {0x3d800001u},
  {0x3dffffffu}, {0x3e000000u}, {0x3e05c13fu}, {0x3e37416au}, {0x3e400000u}, {0x3e800000u}, {0x3effffffu}, {0x3f000000u}, {0x3f2cc517u},
  {0x3f333333u}, {0x3f400000u}, {0x3f7fffffu}, {0x3f800000u}, {0x3f800001u}, {0x3f8ccccdu}, {0x3f98c006u}, {0x3ffa85f1u}, {0x40000000u},
  {0x400df51au}, {0x40200000u}, {0x40600000u}, {0x407fffffu}, {0x40800000u}, {0x40800001u}, {0x40c00000u}, {0x40f00000u}, {0x41000000u},
  {0x41100000u}, {0x4111999au}, {0x4120ddfcu}, {0x4120ddfdu}, {0x4193a6ccu}, {0x7f7fffffu}, {0x7f800000u}, {0x7fc00000u}, {0x80000000u},
  {0x80000001u}, {0x807fffffu}, {0x80800000u}, {0xb0b6ff72u}, {0xb16154beu}, {0xb362dfc4u}, {0xb4c683ccu}, {0xb5f824bfu}, {0xb9a58731u},
  {0xb9c449a9u}, {0xb9c5c9ccu}, {0xb9d2fe98u}, {0xb9d880a2u}, {0xba4fd69eu}, {0xbbbfcf4bu}, {0xbce492e9u}, {0xbd800000u}, {0xbdbb8ff0u},
  {0xbdcccccdu}, {0xbe800000u}, {0xbeffffffu}, {0xbf000001u}, {0xbf857a68u}, {0xc0000000u}, {0xc0400000u}, {0xc0466666u}, {0xc0600000u},
  {0xc0751eb8u}, {0xc07547cbu}, {0xc079999au}, {0xc07fffffu}, {0xc0800000u}, {0xc0800001u}, {0xc0a00000u}, {0xc1200000u}, {0xff800000u},
};
static const uint32_t FMAF_INPUTS[][3] = {
  {0x00000000u, 0x00000000u, 0x00000000u}, {0x00000000u, 0x00000000u, 0x80000000u}, {0x00000000u, 0x3f800000u, 0x80000000u},
  {0x00000000u, 0x7f800000u, 0x7fc00000u}, {0x00000001u, 0x3f800000u, 0x00000000u}, {0x00400000u, 0x3f000000u, 0x00000000u},
  {0x00400000u, 0x3f000000u, 0x00000001u}, {0x007fffffu, 0x3f800000u, 0x00000001u}, {0x00800000u, 0x3f000000u, 0x00000000u},
  {0x00800000u, 0x3f000000u, 0x80000001u}, {0x00800000u, 0x3f7fffffu, 0x00000000u}, {0x1e000000u, 0x1e000000u, 0x00000000u},
  {0x1e000000u, 0x1e000000u, 0x80000000u}, {0x20000000u, 0x20000000u, 0x00000001u}, {0x2b000000u, 0x2b000000u, 0x80000000u},
  {0x3d2e0000u, 0x3e5e5640u, 0x9e2c0000u}, {0x3d3f8c30u, 0x3da80000u, 0x9ae80000u}, {0x3d5df900u, 0x3e468000u, 0x1ffc0000u},
  {0x3d600000u, 0x409e6a24u, 0x9be40000u}, {0x3da00000u, 0x40734e94u, 0x13ec0000u}, {0x3dbe8000u, 0x41c4c700u, 0x99e00000u},
  {0x3dc00000u, 0x4066b03eu, 0x1e1c0000u}, {0x3e0eb6a0u, 0x3e1c0000u, 0x1fc80000u}, {0x3e3c7000u, 0x40fc2800u, 0x14b40000u},
  {0x3e4e0000u, 0x3ecb1740u, 0x9cf00000u}, {0x3e4f0000u, 0x407f9780u, 0x16880000u}, {0x3e984b80u, 0x41790000u, 0x24700000u},
  {0x3eff0000u, 0x41db9180u, 0x23600000u}, {0x3f2ad194u, 0x3da00000u, 0x1d000000u}, {0x3f4194e2u, 0x3ec00000u, 0x96200000u},
  {0x3f7d9000u, 0x410b3800u, 0xa5200000u}, {0x3f7fffffu, 0x3f7fffffu, 0xbf800000u}, {0x3f800000u, 0x3f800000u, 0x33800000u},
  {0x3f800000u, 0x3f800000u, 0x7fc00000u}, {0x3f800000u, 0x3f800000u, 0xbf800000u}, {0x3f800000u, 0x40000000u, 0x40400000u},
  {0x3f800000u, 0x7fc00000u, 0x3f800000u}, {0x3f800001u, 0x3f7fffffu, 0xbf800000u}, {0x3f800001u, 0x3f800001u, 0xbf800000u},
  {0x3f800001u, 0x3f800001u, 0xbf800001u}, {0x3fc00000u, 0x40200000u, 0xc0700000u}, {0x3fca76aeu, 0x3dc00000u, 0x13b40000u},
  {0x3fd40000u, 0x3dadc560u, 0x9cc00000u}, {0x40000000u, 0x40400000u, 0xc0c00000u}, {0x40400000u, 0x3dcccccdu, 0x3f333333u},
  {0x40400000u, 0x3de99d62u, 0x92c00000u}, {0x40400000u, 0x40a00000u, 0xc1700000u}, {0x406727f9u, 0x3d800000u, 0x17400000u},
  {0x4070acc0u, 0x3e9a0000u, 0xa0180000u}, {0x408fed80u, 0x3eed0000u, 0xa37c0000u}, {0x40b60000u, 0x3e434940u, 0x9aa80000u},
  {0x40eec000u, 0x40c7a600u, 0x16940000u}, {0x40f1e038u, 0x3db00000u, 0x9d800000u}, {0x40f9ca90u, 0x3dd80000u, 0x95300000u},
  {0x419f4f10u, 0x40380000u, 0x9b080000u}, {0x41ff7000u, 0x426d5800u, 0x24fc0000u}, {0x42031800u, 0x402e9000u, 0x1bdc0000u},
  {0x4218a000u, 0x3df55c00u, 0xa4180000u}, {0x427dc000u, 0x412a5e00u, 0x27c80000u}, {0x4b000000u, 0x3f800001u, 0xcb000000u},
  {0x4b800000u, 0x4b800000u, 0xd7000000u}, {0x4f000000u, 0x3f800001u, 0xcf000000u}, {0x7f7fffffu, 0x3f800000u, 0x3f800000u},
  {0x7f7fffffu, 0x40000000u, 0xff7fffffu}, {0x7f7fffffu, 0x7f7fffffu, 0xff800000u}, {0x7f800000u, 0x00000000u, 0x7fc00000u},
  {0x7f800000u, 0x3f800000u, 0x3f800000u}, {0x7f800000u, 0x3f800000u, 0x7f800000u}, {0x7fc00000u, 0x3f800000u, 0x3f800000u},
  {0x80000000u, 0x00000000u, 0x00000000u}, {0x80000000u, 0x00000000u, 0x80000000u}, {0x80000000u, 0x3f800000u, 0x00000000u},
  {0x80000000u, 0x80000000u, 0x80000000u}, {0x9e000000u, 0x1e000000u, 0x00000000u}, {0xbd25cdc0u, 0x3eee0000u, 0x92700000u},
  {0xbd3a3000u, 0x3f184800u, 0x1fe40000u}, {0xbd7c2100u, 0x40f18000u, 0x1ea40000u}, {0xbdb032c0u, 0x3fde0000u, 0x93c80000u},
  {0xbde6e000u, 0x3e48c400u, 0x1b9c0000u}, {0xbe400000u, 0x404d93ceu, 0x9b900000u}, {0xbe508000u, 0x3dce9700u, 0x10080000u},
  {0xbe660000u, 0x3eda3840u, 0x1c0c0000u}, {0xbe71c9d0u, 0x3d980000u, 0x14340000u}, {0xbe979f40u, 0x41ae0000u, 0x954c0000u},
  {0xbeb86400u, 0x414ba000u, 0xa53c0000u}, {0xbedc9c00u, 0x41ad6000u, 0xa25c0000u}, {0xbf800000u, 0x00000000u, 0x00000000u},
  {0xbf800000u, 0x3f800000u, 0x3f800000u}, {0xc034c000u, 0x3f75de00u, 0x9a100000u}, {0xc0c1f000u, 0x427ff800u, 0x1be00000u},
  {0xc0e00000u, 0x3eb8913cu, 0x97180000u}, {0xc1610400u, 0x3f1d6000u, 0x22b00000u}, {0xc16ce600u, 0x41124000u, 0x9a980000u},
  {0xc1b80000u, 0x40754cf0u, 0xa1840000u}, {0xc1b94178u, 0x3ef00000u, 0xa1300000u}, {0xc1d68000u, 0x40a85f00u, 0x26a00000u},
  {0xc1e60000u, 0x3dfea4c0u, 0x13880000u}, {0xc1f92400u, 0x3efda000u, 0xa4480000u}, {0xc2472b2cu, 0x3fe00000u, 0xa6640000u},
  {0xc2760000u, 0x3f244ac0u, 0x25c80000u},
};

int main(void)
{
  for (size_t index = 0; index < sizeof ERFF_INPUTS / sizeof ERFF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = erff(FromBits(ERFF_INPUTS[index][0]));
    const int error = errno;
    Show("erff", ERFF_INPUTS[index], 1, result, error);
  }
  for (size_t index = 0; index < sizeof ERFCF_INPUTS / sizeof ERFCF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = erfcf(FromBits(ERFCF_INPUTS[index][0]));
    const int error = errno;
    Show("erfcf", ERFCF_INPUTS[index], 1, result, error);
  }
  for (size_t index = 0; index < sizeof FMAF_INPUTS / sizeof FMAF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = fmaf(FromBits(FMAF_INPUTS[index][0]), FromBits(FMAF_INPUTS[index][1]), FromBits(FMAF_INPUTS[index][2]));
    const int error = errno;
    Show("fmaf", FMAF_INPUTS[index], 3, result, error);
  }
  return 0;
}
