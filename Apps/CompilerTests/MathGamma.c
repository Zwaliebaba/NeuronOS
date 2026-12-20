// Apps/CompilerTests/MathGamma.c
//
// lgammaf and tgammaf of math.h (stage 3), as a compiler test (ADR-015): each correctly rounded, on special values,
// poles, edges and ordinary arguments of both signs. A line is the function, the bits of its argument, the result as
// a hexadecimal floating constant (`nan`, `inf` and `-inf` as written, since the sign of a number that is not a
// number differs from one machine to the next) and what errno is afterwards, cleared before each call. The inputs are
// those on which the reference compiler's library, glibc 2.39, gives the same result and the same errno as MPFR does,
// which is the exact value's nearest float and the errno C asks for: 180 of the 509 inputs tried are not here. In 170
// of those glibc's result is not the nearest float (it is within three units of the last place on all but one, where
// its lgammaf of the least argument that overflows is the largest float), and in 10 the result is right and errno is
// not: glibc leaves errno alone where tgammaf underflows to a subnormal number or to zero, though C says ERANGE. The
// known-answer tests of NccCoreTests (MathGammaTests.cpp) have them all. What it prints and the status it ends with
// are below.
//
// expect status: 0
// expect output: lgammaf 7f800000 inf 0
// expect output: lgammaf ff800000 inf 0
// expect output: lgammaf 7fc00000 nan 0
// expect output: lgammaf ffc00000 nan 0
// expect output: lgammaf 00000000 inf 34
// expect output: lgammaf 80000000 inf 34
// expect output: lgammaf 00000001 0x1.9d1dap+6 0
// expect output: lgammaf 80000001 0x1.9d1dap+6 0
// expect output: lgammaf 007fffff 0x1.5d58ap+6 0
// expect output: lgammaf 807fffff 0x1.5d58ap+6 0
// expect output: lgammaf 00800000 0x1.5d58ap+6 0
// expect output: lgammaf 80800000 0x1.5d58ap+6 0
// expect output: lgammaf 7f7fffff inf 34
// expect output: lgammaf ff7fffff inf 34
// expect output: lgammaf cb000000 inf 34
// expect output: lgammaf 4b7fffff 0x1.f45644p+27 0
// expect output: lgammaf cb7fffff inf 34
// expect output: lgammaf cb800000 inf 34
// expect output: lgammaf 3f800000 0x0p+0 0
// expect output: lgammaf 40000000 0x0p+0 0
// expect output: lgammaf 40400000 0x1.62e43p-1 0
// expect output: lgammaf 40800000 0x1.cab0cp+0 0
// expect output: lgammaf 40a00000 0x1.96ca78p+1 0
// expect output: lgammaf 40c00000 0x1.326644p+2 0
// expect output: lgammaf bf800000 inf 34
// expect output: lgammaf c0000000 inf 34
// expect output: lgammaf c0400000 inf 34
// expect output: lgammaf c0800000 inf 34
// expect output: lgammaf c0a00000 inf 34
// expect output: lgammaf c0c00000 inf 34
// expect output: lgammaf c0e00000 inf 34
// expect output: lgammaf c1000000 inf 34
// expect output: lgammaf c1100000 inf 34
// expect output: lgammaf c1200000 inf 34
// expect output: lgammaf c1300000 inf 34
// expect output: lgammaf 3f000000 0x1.250d04p-1 0
// expect output: lgammaf 40200000 0x1.2383e8p-2 0
// expect output: lgammaf 41200000 0x1.99a892p+3 0
// expect output: lgammaf 3dcccccd 0x1.2058e4p+1 0
// expect output: lgammaf 3e800000 0x1.49bbd8p+0 0
// expect output: lgammaf 3f333333 0x1.0b20cap-2 0
// expect output: lgammaf 3f8ccccd -0x1.988e1cp-5 0
// expect output: lgammaf 3f800001 -0x1.2788ccp-24 0
// expect output: lgammaf 3f7ffffe 0x1.2788d4p-24 0
// expect output: lgammaf 3fbb16c3 -0x1.f19b9cp-4 0
// expect output: lgammaf 3fffffff -0x1.b0ee5ep-25 0
// expect output: lgammaf 40000001 0x1.b0ee66p-24 0
// expect output: lgammaf 40490fdb 0x1.a7c798p-1 0
// expect output: lgammaf 40e80000 0x1.c35702p+2 0
// expect output: lgammaf 41480000 0x1.2bbfe4p+4 0
// expect output: lgammaf 417e6666 0x1.ba0204p+4 0
// expect output: lgammaf 41800000 0x1.be636ap+4 0
// expect output: lgammaf 418a6666 0x1.f83ffcp+4 0
// expect output: lgammaf 41cc0000 0x1.c31d04p+5 0
// expect output: lgammaf 41f00000 0x1.1d0736p+6 0
// expect output: lgammaf 42c80000 0x1.67225cp+8 0
// expect output: lgammaf 47800000 0x1.42e39cp+19 0
// expect output: lgammaf 4f32d05e 0x1.d167bep+35 0
// expect output: lgammaf 60ad78ec 0x1.e87398p+71 0
// expect output: lgammaf 7149f2ca 0x1.ada138p+105 0
// expect output: lgammaf 7f167699 inf 34
// expect output: lgammaf 7f7fc99e inf 34
// expect output: lgammaf bf000000 0x1.43f89ap+0 0
// expect output: lgammaf bfc00000 0x1.b85816p-1 0
// expect output: lgammaf c0600000 -0x1.4f1b1p+0 0
// expect output: lgammaf bdcccccd 0x1.2f3a2p+1 0
// expect output: lgammaf be800000 0x1.96ee68p+0 0
// expect output: lgammaf bfffffff 0x1.e7f9c2p+3 0
// expect output: lgammaf c0000001 0x1.d1cb7ep+3 0
// expect output: lgammaf c0900000 -0x1.681324p+1 0
// expect output: lgammaf c0c80000 -0x1.63e57ep+2 0
// expect output: lgammaf c0f00000 -0x1.0cf1f8p+3 0
// expect output: lgammaf c14c0000 -0x1.46996ep+4 0
// expect output: lgammaf c1a40000 -0x1.55a856p+5 0
// expect output: lgammaf c47a1000 -0x1.7185d2p+12 0
// expect output: lgammaf c7800040 -0x1.42e58cp+19 0
// expect output: lgammaf c9742408 -0x1.871948p+23 0
// expect output: lgammaf caffffff -0x1.de2804p+26 0
// expect output: lgammaf 3f7fffff 0x1.2788d2p-25 0
// expect output: lgammaf 3f800002 -0x1.2788cap-23 0
// expect output: lgammaf 3ffffffe -0x1.b0ee5cp-24 0
// expect output: lgammaf c02fda07 -0x1.42717cp-21 0
// expect output: lgammaf c02fda08 -0x1.35a0b8p-23 0
// expect output: lgammaf c02fda09 0x1.4f428cp-22 0
// expect output: lgammaf c01d3fe5 -0x1.e4cf24p-24 0
// expect output: lgammaf c01d3fe6 -0x1.fd324p-22 0
// expect output: lgammaf c07d238b 0x1.dd4b54p-20 0
// expect output: lgammaf c049306d 0x1.bd69b6p-20 0
// expect output: lgammaf c09fbabb -0x1.810b2ep-15 0
// expect output: lgammaf c09fbabd 0x1.11a03ep-14 0
// expect output: lgammaf c0814275 -0x1.098f26p-16 0
// expect output: lgammaf c0bff497 -0x1.e2bdc2p-13 0
// expect output: lgammaf c0bff499 0x1.daf47ap-12 0
// expect output: lgammaf c0a04352 0x1.712c78p-15 0
// expect output: lgammaf c0a04353 -0x1.f120cep-17 0
// expect output: lgammaf c0dffe61 0x1.8fbfbap-9 0
// expect output: lgammaf c0c00b5a -0x1.2b35eep-12 0
// expect output: lgammaf c0ffffcb -0x1.3332e2p-6 0
// expect output: lgammaf c0ffffcc 0x1.37b06p-12 0
// expect output: lgammaf c0ffffcd 0x1.42ffd4p-6 0
// expect output: lgammaf c0e001a0 -0x1.465068p-13 0
// expect output: lgammaf c0e001a1 -0x1.4f382ap-9 0
// expect output: lgammaf c1100004 -0x1.4cfdc6p-2 0
// expect output: lgammaf 7c44af8c 0x1.fffffap+127 0
// expect output: lgammaf 7c44af8d 0x1.fffffcp+127 0
// expect output: lgammaf 7c44af8f inf 34
// expect output: lgammaf 58635fa9 0x1.dc9d5cp+54 0
// expect output: lgammaf 7cf0bdc2 inf 34
// expect output: lgammaf 7c4097ce 0x1.f5382ap+127 0
// expect output: lgammaf 7c1071db 0x1.769db2p+127 0
// expect output: lgammaf 33800000 0x1.0a2b24p+4 0
// expect output: lgammaf b3800000 0x1.0a2b24p+4 0
// expect output: lgammaf 21800000 0x1.4cb5ecp+5 0
// expect output: lgammaf a1800000 0x1.4cb5ecp+5 0
// expect output: lgammaf 0da24260 0x1.144f6ap+6 0
// expect output: lgammaf 8da24260 0x1.144f6ap+6 0
// expect output: lgammaf 3eaaaaab 0x1.f8890ep-1 0
// expect output: lgammaf 3727c5ac 0x1.7069d6p+3 0
// expect output: lgammaf b727c5ac 0x1.7069eep+3 0
// expect output: lgammaf c1080000 -0x1.516d64p+3 0
// expect output: lgammaf c1180000 -0x1.9977fap+3 0
// expect output: lgammaf c1480000 -0x1.41d876p+4 0
// expect output: lgammaf c1580000 -0x1.6b7d14p+4 0
// expect output: lgammaf c1680000 -0x1.964664p+4 0
// expect output: lgammaf 40600000 0x1.337302p+0 0
// expect output: lgammaf 40d00000 0x1.6a676ap+2 0
// expect output: lgammaf 40f00000 0x1.e23306p+2 0
// expect output: lgammaf 41080000 0x1.319398p+3 0
// expect output: lgammaf 41180000 0x1.760f04p+3 0
// expect output: lgammaf 41580000 0x1.542946p+4 0
// expect output: lgammaf 418c0000 0x1.00a62p+5 0
// expect output: lgammaf 111c87f8 0x1.010bbep+6 0
// expect output: lgammaf 2d999249 0x1.8c56aep+4 0
// expect output: lgammaf 64fc26d2 0x1.91a326p+80 0
// expect output: lgammaf 3a0d3e58 0x1.e1a792p+2 0
// expect output: lgammaf 0825e048 0x1.32b874p+6 0
// expect output: lgammaf 47f67c44 0x1.4b142ep+20 0
// expect output: lgammaf 48087305 0x1.720796p+20 0
// expect output: lgammaf 428ccbf2 0x1.c7c324p+7 0
// expect output: lgammaf 17cfc9e5 0x1.b7bcfep+5 0
// expect output: lgammaf 6f64e64e 0x1.d407a8p+101 0
// expect output: lgammaf 911c87f8 0x1.010bbep+6 0
// expect output: lgammaf be665db5 0x1.ab2ed8p+0 0
// expect output: lgammaf c298aeec -0x1.006e04p+8 0
// expect output: lgammaf afc380a4 0x1.5c1d5cp+4 0
// expect output: lgammaf 8825e048 0x1.32b874p+6 0
// expect output: lgammaf a9fd22f8 0x1.dd10b4p+4 0
// expect output: lgammaf b0be712c 0x1.465a82p+4 0
// expect output: lgammaf ad3d2642 0x1.941854p+4 0
// expect output: lgammaf a9bd4f07 0x1.e1b6ccp+4 0
// expect output: lgammaf 97cfc9e5 0x1.b7bcfep+5 0
// expect output: lgammaf 8a81559b 0x1.25da58p+6 0
// expect output: lgammaf a3385df4 0x1.3927eap+5 0
// expect output: tgammaf 7f800000 inf 0
// expect output: tgammaf ff800000 nan 33
// expect output: tgammaf 7fc00000 nan 0
// expect output: tgammaf ffc00000 nan 0
// expect output: tgammaf 00000000 inf 34
// expect output: tgammaf 80000000 -inf 34
// expect output: tgammaf 00000001 inf 34
// expect output: tgammaf 80000001 -inf 34
// expect output: tgammaf 007fffff 0x1.000002p+126 0
// expect output: tgammaf 807fffff -0x1.000002p+126 0
// expect output: tgammaf 00800000 0x1p+126 0
// expect output: tgammaf 80800000 -0x1p+126 0
// expect output: tgammaf 7f7fffff inf 34
// expect output: tgammaf ff7fffff nan 33
// expect output: tgammaf 4b000000 inf 34
// expect output: tgammaf cb000000 nan 33
// expect output: tgammaf 4b7fffff inf 34
// expect output: tgammaf cb7fffff nan 33
// expect output: tgammaf 4b800000 inf 34
// expect output: tgammaf cb800000 nan 33
// expect output: tgammaf 3f800000 0x1p+0 0
// expect output: tgammaf 40000000 0x1p+0 0
// expect output: tgammaf 40a00000 0x1.8p+4 0
// expect output: tgammaf 40e00000 0x1.68p+9 0
// expect output: tgammaf 41000000 0x1.3bp+12 0
// expect output: tgammaf 41100000 0x1.3bp+15 0
// expect output: tgammaf 41300000 0x1.baf8p+21 0
// expect output: tgammaf 41700000 0x1.44c3b2p+36 0
// expect output: tgammaf 41800000 0x1.307778p+40 0
// expect output: tgammaf 41980000 0x1.6beeccp+52 0
// expect output: tgammaf 41c80000 0x1.06c526p+79 0
// expect output: tgammaf 41d00000 0x1.9a940cp+83 0
// expect output: tgammaf 41e00000 0x1.19787ep+93 0
// expect output: tgammaf 41e80000 0x1.ec92dep+97 0
// expect output: tgammaf 42000000 0x1.956adp+112 0
// expect output: tgammaf 420c0000 0x1.bc378ap+127 0
// expect output: tgammaf 42100000 inf 34
// expect output: tgammaf 42140000 inf 34
// expect output: tgammaf 3fc00000 0x1.c5bf8ap-1 0
// expect output: tgammaf 40b00000 0x1.a2be02p+5 0
// expect output: tgammaf 3e800000 0x1.d013fcp+1 0
// expect output: tgammaf 3eaaaaaa 0x1.56e776p+1 0
// expect output: tgammaf 3f333333 0x1.4c4d5cp+0 0
// expect output: tgammaf 3f8ccccd 0x1.e71772p-1 0
// expect output: tgammaf 3f800001 0x1.fffffep-1 0
// expect output: tgammaf 3f7ffffe 0x1.000002p+0 0
// expect output: tgammaf 3fbb16c3 0x1.c56dc8p-1 0
// expect output: tgammaf 40000001 0x1.000002p+0 0
// expect output: tgammaf 40490fdb 0x1.24de6ep+1 0
// expect output: tgammaf 40e80000 0x1.20d862p+10 0
// expect output: tgammaf 41480000 0x1.05020cp+27 0
// expect output: tgammaf 417e6666 0x1.cf1802p+39 0
// expect output: tgammaf 418a6666 0x1.61f514p+45 0
// expect output: tgammaf 41cc0000 0x1.46d316p+81 0
// expect output: tgammaf 42c80000 inf 34
// expect output: tgammaf 447a2000 inf 34
// expect output: tgammaf 47800000 inf 34
// expect output: tgammaf 49742400 inf 34
// expect output: tgammaf 4f32d05e inf 34
// expect output: tgammaf 60ad78ec inf 34
// expect output: tgammaf 7149f2ca inf 34
// expect output: tgammaf 7f167699 inf 34
// expect output: tgammaf 7f7fc99e inf 34
// expect output: tgammaf bf800000 nan 33
// expect output: tgammaf bfc00000 0x1.2e7fbp+1 0
// expect output: tgammaf c0000000 nan 33
// expect output: tgammaf c0400000 nan 33
// expect output: tgammaf bfffffff 0x1.000002p+22 0
// expect output: tgammaf c1200000 nan 33
// expect output: tgammaf c2c90000 -0x0p+0 34
// expect output: tgammaf c47a1000 -0x0p+0 34
// expect output: tgammaf c7800040 -0x0p+0 34
// expect output: tgammaf c9742408 -0x0p+0 34
// expect output: tgammaf caffffff 0x0p+0 34
// expect output: tgammaf 41180000 0x1.d1fc76p+16 0
// expect output: tgammaf 41580000 0x1.97d334p+30 0
// expect output: tgammaf 41780000 0x1.37d7bep+38 0
// expect output: tgammaf 41940000 0x1.54beb4p+50 0
// expect output: tgammaf 419c0000 0x1.89fc8p+54 0
// expect output: tgammaf 41a40000 0x1.e02bbcp+58 0
// expect output: tgammaf 41c40000 0x1.aadf74p+76 0
// expect output: tgammaf 41dc0000 0x1.af59d8p+90 0
// expect output: tgammaf 41e40000 0x1.72b136p+95 0
// expect output: tgammaf 41f40000 0x1.305aep+105 0
// expect output: tgammaf 41fc0000 0x1.22169cp+110 0
// expect output: tgammaf 42020000 0x1.1d8e42p+115 0
// expect output: tgammaf 42060000 0x1.22047cp+120 0
// expect output: tgammaf c0b00000 0x1.6595fcp-7 0
// expect output: tgammaf c1380000 0x1.8a6882p-26 0
// expect output: tgammaf c1580000 0x1.2b2a7cp-33 0
// expect output: tgammaf c1940000 -0x1.05499ap-53 0
// expect output: tgammaf c19c0000 0x1.acc78ep-58 0
// expect output: tgammaf c1bc0000 0x1.e250c6p-76 0
// expect output: tgammaf c1dc0000 0x1.15b4eap-94 0
// expect output: tgammaf c1e40000 -0x1.37cf9ep-99 0
// expect output: tgammaf c1f40000 -0x1.62dec6p-109 0
// expect output: tgammaf c1fc0000 0x1.6880cap-114 0
// expect output: tgammaf c2020000 -0x1.62f4f6p-119 0
// expect output: tgammaf c2060000 0x1.531034p-124 0
// expect output: tgammaf c21e0000 0x0p+0 34
// expect output: tgammaf c2220000 -0x0p+0 34
// expect output: tgammaf c2260000 0x0p+0 34
// expect output: tgammaf c22a0000 -0x0p+0 34
// expect output: tgammaf c22e0000 0x0p+0 34
// expect output: tgammaf c2320000 -0x0p+0 34
// expect output: tgammaf c2360000 0x0p+0 34
// expect output: tgammaf c23a0000 -0x0p+0 34
// expect output: tgammaf c23e0000 0x0p+0 34
// expect output: tgammaf 420c290f 0x1.ffff02p+127 0
// expect output: tgammaf 420c2910 inf 34
// expect output: tgammaf 420c2911 inf 34
// expect output: tgammaf 001ffffe inf 34
// expect output: tgammaf 001fffff inf 34
// expect output: tgammaf 00200000 inf 34
// expect output: tgammaf 00200001 0x1.fffffp+127 0
// expect output: tgammaf 00200002 0x1.ffffep+127 0
// expect output: tgammaf 003fffff 0x1.000004p+127 0
// expect output: tgammaf 00400000 0x1p+127 0
// expect output: tgammaf bf800001 0x1.fffffep+22 0
// expect output: tgammaf c03fffff -0x1.55555cp+19 0
// expect output: tgammaf c11fffff 0x1.27e526p-2 0
// expect output: tgammaf c1200001 -0x1.27e4dp-2 0
// expect output: tgammaf c19fffff 0x1.e54372p-43 0
// expect output: tgammaf c233ffff -0x0p+0 34
// expect output: tgammaf c2340001 0x0p+0 34
// expect output: tgammaf c237ffff 0x0p+0 34
// expect output: tgammaf c2380001 -0x0p+0 34
// expect output: tgammaf c23bffff -0x0p+0 34
// expect output: tgammaf c23c0001 0x0p+0 34
// expect output: tgammaf c2280001 -0x0p+0 34
// expect output: tgammaf c2420000 -0x0p+0 34
// expect output: tgammaf 3eaaaaab 0x1.56e774p+1 0
// expect output: tgammaf beaaaaab -0x1.03fd9ap+2 0
// expect output: tgammaf b3800000 -0x1p+24 0
// expect output: tgammaf 21800000 0x1p+60 0
// expect output: tgammaf a1800000 -0x1p+60 0
// expect output: tgammaf 0da24260 0x1.93e594p+99 0
// expect output: tgammaf 8da24260 -0x1.93e594p+99 0
// expect output: tgammaf 420bffff 0x1.bc36p+127 0
// expect output: tgammaf 27dc23dd 0x1.29b38cp+47 0
// expect output: tgammaf 27d25d25 0x1.378954p+47 0
// expect output: tgammaf 41e886d1 0x1.33136ap+98 0
// expect output: tgammaf 27ab8be1 0x1.7e07ep+47 0
// expect output: tgammaf 277fffff 0x1.000002p+48 0
// expect output: tgammaf 27702a3b 0x1.10e10ep+48 0
// expect output: tgammaf 276e4bc5 0x1.1304f4p+48 0
// expect output: tgammaf 27625473 0x1.218f46p+48 0
// expect output: tgammaf 2761368b 0x1.22fedep+48 0
// expect output: tgammaf 27543d43 0x1.34c896p+48 0
// expect output: tgammaf 26fe01ff 0x1.020202p+49 0
// expect output: tgammaf 27869913 0x1.e6e6e6p+47 0
// expect output: tgammaf 26f00ff1 0x1.10fefp+49 0
// expect output: tgammaf 272d1367 0x1.7aa7aap+48 0
// expect output: tgammaf 26d0dd0d 0x1.39c63cp+49 0
// expect output: tgammaf 2726449f 0x1.8a28a2p+48 0
// expect output: tgammaf b50b4c06 -0x1.d67a1cp+20 0
// expect output: tgammaf adefa283 -0x1.117b98p+35 0
// expect output: tgammaf 80ffffff -0x1.000002p+125 0
// expect output: tgammaf 847fffff -0x1.000002p+118 0
// expect output: tgammaf 87ffffff -0x1.000002p+111 0
// expect output: tgammaf 8b7fffff -0x1.000002p+104 0
// expect output: tgammaf 8effffff -0x1.000002p+97 0
// expect output: tgammaf 927fffff -0x1.000002p+90 0
// expect output: tgammaf 95ffffff -0x1.000002p+83 0
// expect output: tgammaf 997fffff -0x1.000002p+76 0
// expect output: tgammaf 9cffffff -0x1.000002p+69 0
// expect output: tgammaf a07fffff -0x1.000002p+62 0
// expect output: tgammaf a3ffffff -0x1.000002p+55 0
// expect output: tgammaf 83fe01ff -0x1.020202p+119 0
// expect output: tgammaf 877e01ff -0x1.020202p+112 0
// expect output: tgammaf 8afe01ff -0x1.020202p+105 0
// expect output: tgammaf 8e7e01ff -0x1.020202p+98 0
// expect output: tgammaf 91fe01ff -0x1.020202p+91 0
// expect output: tgammaf 957e01ff -0x1.020202p+84 0
// expect output: tgammaf 98fe01ff -0x1.020202p+77 0
// expect output: tgammaf 9c7e01ff -0x1.020202p+70 0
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

static void Show(const char* _name, uint32_t _bits, float _result)
{
  printf("%s %08x ", _name, (unsigned)_bits);
  if (_result != _result)
  {
    printf("nan %d\n", errno);
  }
  else if (_result == HUGE_VALF)
  {
    printf("inf %d\n", errno);
  }
  else if (_result == -HUGE_VALF)
  {
    printf("-inf %d\n", errno);
  }
  else
  {
    printf("%a %d\n", (double)_result, errno);
  }
}

static const uint32_t LGAMMAF_INPUTS[] = {
  0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc00000u, 0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007fffffu, 0x807fffffu,
  0x00800000u, 0x80800000u, 0x7f7fffffu, 0xff7fffffu, 0xcb000000u, 0x4b7fffffu, 0xcb7fffffu, 0xcb800000u, 0x3f800000u, 0x40000000u,
  0x40400000u, 0x40800000u, 0x40a00000u, 0x40c00000u, 0xbf800000u, 0xc0000000u, 0xc0400000u, 0xc0800000u, 0xc0a00000u, 0xc0c00000u,
  0xc0e00000u, 0xc1000000u, 0xc1100000u, 0xc1200000u, 0xc1300000u, 0x3f000000u, 0x40200000u, 0x41200000u, 0x3dcccccdu, 0x3e800000u,
  0x3f333333u, 0x3f8ccccdu, 0x3f800001u, 0x3f7ffffeu, 0x3fbb16c3u, 0x3fffffffu, 0x40000001u, 0x40490fdbu, 0x40e80000u, 0x41480000u,
  0x417e6666u, 0x41800000u, 0x418a6666u, 0x41cc0000u, 0x41f00000u, 0x42c80000u, 0x47800000u, 0x4f32d05eu, 0x60ad78ecu, 0x7149f2cau,
  0x7f167699u, 0x7f7fc99eu, 0xbf000000u, 0xbfc00000u, 0xc0600000u, 0xbdcccccdu, 0xbe800000u, 0xbfffffffu, 0xc0000001u, 0xc0900000u,
  0xc0c80000u, 0xc0f00000u, 0xc14c0000u, 0xc1a40000u, 0xc47a1000u, 0xc7800040u, 0xc9742408u, 0xcaffffffu, 0x3f7fffffu, 0x3f800002u,
  0x3ffffffeu, 0xc02fda07u, 0xc02fda08u, 0xc02fda09u, 0xc01d3fe5u, 0xc01d3fe6u, 0xc07d238bu, 0xc049306du, 0xc09fbabbu, 0xc09fbabdu,
  0xc0814275u, 0xc0bff497u, 0xc0bff499u, 0xc0a04352u, 0xc0a04353u, 0xc0dffe61u, 0xc0c00b5au, 0xc0ffffcbu, 0xc0ffffccu, 0xc0ffffcdu,
  0xc0e001a0u, 0xc0e001a1u, 0xc1100004u, 0x7c44af8cu, 0x7c44af8du, 0x7c44af8fu, 0x58635fa9u, 0x7cf0bdc2u, 0x7c4097ceu, 0x7c1071dbu,
  0x33800000u, 0xb3800000u, 0x21800000u, 0xa1800000u, 0x0da24260u, 0x8da24260u, 0x3eaaaaabu, 0x3727c5acu, 0xb727c5acu, 0xc1080000u,
  0xc1180000u, 0xc1480000u, 0xc1580000u, 0xc1680000u, 0x40600000u, 0x40d00000u, 0x40f00000u, 0x41080000u, 0x41180000u, 0x41580000u,
  0x418c0000u, 0x111c87f8u, 0x2d999249u, 0x64fc26d2u, 0x3a0d3e58u, 0x0825e048u, 0x47f67c44u, 0x48087305u, 0x428ccbf2u, 0x17cfc9e5u,
  0x6f64e64eu, 0x911c87f8u, 0xbe665db5u, 0xc298aeecu, 0xafc380a4u, 0x8825e048u, 0xa9fd22f8u, 0xb0be712cu, 0xad3d2642u, 0xa9bd4f07u,
  0x97cfc9e5u, 0x8a81559bu, 0xa3385df4u};
static const uint32_t TGAMMAF_INPUTS[] = {
  0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc00000u, 0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007fffffu, 0x807fffffu,
  0x00800000u, 0x80800000u, 0x7f7fffffu, 0xff7fffffu, 0x4b000000u, 0xcb000000u, 0x4b7fffffu, 0xcb7fffffu, 0x4b800000u, 0xcb800000u,
  0x3f800000u, 0x40000000u, 0x40a00000u, 0x40e00000u, 0x41000000u, 0x41100000u, 0x41300000u, 0x41700000u, 0x41800000u, 0x41980000u,
  0x41c80000u, 0x41d00000u, 0x41e00000u, 0x41e80000u, 0x42000000u, 0x420c0000u, 0x42100000u, 0x42140000u, 0x3fc00000u, 0x40b00000u,
  0x3e800000u, 0x3eaaaaaau, 0x3f333333u, 0x3f8ccccdu, 0x3f800001u, 0x3f7ffffeu, 0x3fbb16c3u, 0x40000001u, 0x40490fdbu, 0x40e80000u,
  0x41480000u, 0x417e6666u, 0x418a6666u, 0x41cc0000u, 0x42c80000u, 0x447a2000u, 0x47800000u, 0x49742400u, 0x4f32d05eu, 0x60ad78ecu,
  0x7149f2cau, 0x7f167699u, 0x7f7fc99eu, 0xbf800000u, 0xbfc00000u, 0xc0000000u, 0xc0400000u, 0xbfffffffu, 0xc1200000u, 0xc2c90000u,
  0xc47a1000u, 0xc7800040u, 0xc9742408u, 0xcaffffffu, 0x41180000u, 0x41580000u, 0x41780000u, 0x41940000u, 0x419c0000u, 0x41a40000u,
  0x41c40000u, 0x41dc0000u, 0x41e40000u, 0x41f40000u, 0x41fc0000u, 0x42020000u, 0x42060000u, 0xc0b00000u, 0xc1380000u, 0xc1580000u,
  0xc1940000u, 0xc19c0000u, 0xc1bc0000u, 0xc1dc0000u, 0xc1e40000u, 0xc1f40000u, 0xc1fc0000u, 0xc2020000u, 0xc2060000u, 0xc21e0000u,
  0xc2220000u, 0xc2260000u, 0xc22a0000u, 0xc22e0000u, 0xc2320000u, 0xc2360000u, 0xc23a0000u, 0xc23e0000u, 0x420c290fu, 0x420c2910u,
  0x420c2911u, 0x001ffffeu, 0x001fffffu, 0x00200000u, 0x00200001u, 0x00200002u, 0x003fffffu, 0x00400000u, 0xbf800001u, 0xc03fffffu,
  0xc11fffffu, 0xc1200001u, 0xc19fffffu, 0xc233ffffu, 0xc2340001u, 0xc237ffffu, 0xc2380001u, 0xc23bffffu, 0xc23c0001u, 0xc2280001u,
  0xc2420000u, 0x3eaaaaabu, 0xbeaaaaabu, 0xb3800000u, 0x21800000u, 0xa1800000u, 0x0da24260u, 0x8da24260u, 0x420bffffu, 0x27dc23ddu,
  0x27d25d25u, 0x41e886d1u, 0x27ab8be1u, 0x277fffffu, 0x27702a3bu, 0x276e4bc5u, 0x27625473u, 0x2761368bu, 0x27543d43u, 0x26fe01ffu,
  0x27869913u, 0x26f00ff1u, 0x272d1367u, 0x26d0dd0du, 0x2726449fu, 0xb50b4c06u, 0xadefa283u, 0x80ffffffu, 0x847fffffu, 0x87ffffffu,
  0x8b7fffffu, 0x8effffffu, 0x927fffffu, 0x95ffffffu, 0x997fffffu, 0x9cffffffu, 0xa07fffffu, 0xa3ffffffu, 0x83fe01ffu, 0x877e01ffu,
  0x8afe01ffu, 0x8e7e01ffu, 0x91fe01ffu, 0x957e01ffu, 0x98fe01ffu, 0x9c7e01ffu};

int main(void)
{
  for (size_t index = 0; index < sizeof LGAMMAF_INPUTS / sizeof LGAMMAF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = lgammaf(FromBits(LGAMMAF_INPUTS[index]));
    Show("lgammaf", LGAMMAF_INPUTS[index], result);
  }
  for (size_t index = 0; index < sizeof TGAMMAF_INPUTS / sizeof TGAMMAF_INPUTS[0]; ++index)
  {
    errno = 0;
    const float result = tgammaf(FromBits(TGAMMAF_INPUTS[index]));
    Show("tgammaf", TGAMMAF_INPUTS[index], result);
  }
  return 0;
}
