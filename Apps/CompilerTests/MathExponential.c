// Apps/CompilerTests/MathExponential.c
//
// The exponentials, logarithms, powers and hyperbolic functions of math.h in float, as a compiler test (ADR-015): each
// result is correctly rounded, so that the reference compiler's C library and the library in this tree print the same.
// A line is a call: the function, its argument or arguments and its result in hexadecimal floating point, and errno as the
// call left it. A result that is not a number is printed as `nan`, since its sign differs from one machine to the next.
// What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: expf(0x0p+0) = 0x1p+0 errno 0
// expect output: expf(-0x0p+0) = 0x1p+0 errno 0
// expect output: expf(0x1p+0) = 0x1.5bf0a8p+1 errno 0
// expect output: expf(-0x1p+0) = 0x1.78b564p-2 errno 0
// expect output: expf(0x1p-1) = 0x1.a61298p+0 errno 0
// expect output: expf(-0x1p-1) = 0x1.368b3p-1 errno 0
// expect output: expf(0x1p+1) = 0x1.d8e64cp+2 errno 0
// expect output: expf(0x1.4p+3) = 0x1.5829dcp+14 errno 0
// expect output: expf(-0x1.4p+3) = 0x1.7cd79cp-15 errno 0
// expect output: expf(0x1.9p+6) = inf errno 34
// expect output: expf(0x1p-149) = 0x1p+0 errno 0
// expect output: expf(0x1p-126) = 0x1p+0 errno 0
// expect output: expf(0x1.fffffep+127) = inf errno 34
// expect output: expf(-0x1.fffffep+127) = 0x0p+0 errno 34
// expect output: expf(inf) = inf errno 0
// expect output: expf(-inf) = 0x0p+0 errno 0
// expect output: expf(nan) = nan errno 0
// expect output: expf(0x1.99999ap-4) = 0x1.1aec7cp+0 errno 0
// expect output: expf(0x1.333334p-2) = 0x1.59905ap+0 errno 0
// expect output: expf(0x1.8p+0) = 0x1.1ed3fep+2 errno 0
// expect output: expf(0x1.6p+6) = 0x1.f1056ep+126 errno 0
// expect output: expf(0x1.64p+6) = inf errno 34
// expect output: expf(0x1.62ccccp+6) = 0x1.f46ff8p+127 errno 0
// expect output: expf(-0x1.5cp+6) = 0x1.666d0ep-126 errno 0
// expect output: expf(-0x1.ap+6) = 0x0p+0 errno 34
// expect output: expf(-0x1.2cp+7) = 0x0p+0 errno 34
// expect output: expf(0x1.18p+4) = 0x1.2fd6c8p+25 errno 0
// expect output: expf(-0x1.18p+4) = 0x1.af62eap-26 errno 0
// expect output: expf(0x1.b7cdfep-34) = 0x1p+0 errno 0
// expect output: expf(0x1.fffffep-1) = 0x1.5bf0a8p+1 errno 0
// expect output: expf(0x1.000002p+0) = 0x1.5bf0acp+1 errno 0
// expect output: expf(0x1.e240cap+16) = inf errno 34
// expect output: expf(0x1p+24) = inf errno 34
// expect output: expf(-0x1.fff2e4p-1) = 0x1.78bf08p-2 errno 0
// expect output: expf(0x1.880158p-128) = 0x1p+0 errno 0
// expect output: expf(0x1.666666p-1) = 0x1.01c2a6p+1 errno 0
// expect output: expf(0x1.6a09e6p+0) = 0x1.073f7ep+2 errno 0
// expect output: exp2f(0x0p+0) = 0x1p+0 errno 0
// expect output: exp2f(-0x0p+0) = 0x1p+0 errno 0
// expect output: exp2f(0x1p+0) = 0x1p+1 errno 0
// expect output: exp2f(-0x1p+0) = 0x1p-1 errno 0
// expect output: exp2f(0x1p-1) = 0x1.6a09e6p+0 errno 0
// expect output: exp2f(-0x1p-1) = 0x1.6a09e6p-1 errno 0
// expect output: exp2f(0x1p+1) = 0x1p+2 errno 0
// expect output: exp2f(0x1.4p+3) = 0x1p+10 errno 0
// expect output: exp2f(-0x1.4p+3) = 0x1p-10 errno 0
// expect output: exp2f(0x1.9p+6) = 0x1p+100 errno 0
// expect output: exp2f(-0x1.9p+6) = 0x1p-100 errno 0
// expect output: exp2f(0x1p-149) = 0x1p+0 errno 0
// expect output: exp2f(0x1p-126) = 0x1p+0 errno 0
// expect output: exp2f(0x1.fffffep+127) = inf errno 34
// expect output: exp2f(-0x1.fffffep+127) = 0x0p+0 errno 34
// expect output: exp2f(inf) = inf errno 0
// expect output: exp2f(-inf) = 0x0p+0 errno 0
// expect output: exp2f(nan) = nan errno 0
// expect output: exp2f(0x1.99999ap-4) = 0x1.125fbep+0 errno 0
// expect output: exp2f(0x1.333334p-2) = 0x1.3b2c48p+0 errno 0
// expect output: exp2f(0x1.8p+0) = 0x1.6a09e6p+1 errno 0
// expect output: exp2f(0x1.6p+6) = 0x1p+88 errno 0
// expect output: exp2f(0x1.64p+6) = 0x1p+89 errno 0
// expect output: exp2f(0x1.62ccccp+6) = 0x1.9fdf52p+88 errno 0
// expect output: exp2f(-0x1.5cp+6) = 0x1p-87 errno 0
// expect output: exp2f(-0x1.9cp+6) = 0x1p-103 errno 0
// expect output: exp2f(-0x1.ap+6) = 0x1p-104 errno 0
// expect output: exp2f(-0x1.2cp+7) = 0x0p+0 errno 34
// expect output: exp2f(0x1.18p+4) = 0x1.6a09e6p+17 errno 0
// expect output: exp2f(-0x1.18p+4) = 0x1.6a09e6p-18 errno 0
// expect output: exp2f(0x1.b7cdfep-34) = 0x1p+0 errno 0
// expect output: exp2f(0x1.fffffep-1) = 0x1.fffffep+0 errno 0
// expect output: exp2f(0x1.000002p+0) = 0x1.000002p+1 errno 0
// expect output: exp2f(0x1.e240cap+16) = inf errno 34
// expect output: exp2f(0x1p+24) = inf errno 34
// expect output: exp2f(-0x1.fff2e4p-1) = 0x1.00048cp-1 errno 0
// expect output: exp2f(0x1.880158p-128) = 0x1p+0 errno 0
// expect output: exp2f(0x1.666666p-1) = 0x1.9fdf8cp+0 errno 0
// expect output: exp2f(0x1.6a09e6p+0) = 0x1.552372p+1 errno 0
// expect output: expm1f(0x0p+0) = 0x0p+0 errno 0
// expect output: expm1f(-0x0p+0) = -0x0p+0 errno 0
// expect output: expm1f(-0x1p+0) = -0x1.43a54ep-1 errno 0
// expect output: expm1f(0x1p-1) = 0x1.4c2532p-1 errno 0
// expect output: expm1f(-0x1p-1) = -0x1.92e9ap-2 errno 0
// expect output: expm1f(0x1p+1) = 0x1.98e64cp+2 errno 0
// expect output: expm1f(0x1.4p+3) = 0x1.5825dcp+14 errno 0
// expect output: expm1f(-0x1.4p+3) = -0x1.fffa0cp-1 errno 0
// expect output: expm1f(0x1.9p+6) = inf errno 34
// expect output: expm1f(-0x1.9p+6) = -0x1p+0 errno 0
// expect output: expm1f(0x1p-126) = 0x1p-126 errno 0
// expect output: expm1f(0x1.fffffep+127) = inf errno 34
// expect output: expm1f(-0x1.fffffep+127) = -0x1p+0 errno 0
// expect output: expm1f(inf) = inf errno 0
// expect output: expm1f(-inf) = -0x1p+0 errno 0
// expect output: expm1f(nan) = nan errno 0
// expect output: expm1f(0x1.99999ap-4) = 0x1.aec7b4p-4 errno 0
// expect output: expm1f(0x1.333334p-2) = 0x1.664164p-2 errno 0
// expect output: expm1f(0x1.8p+0) = 0x1.bda7fcp+1 errno 0
// expect output: expm1f(0x1.6p+6) = 0x1.f1056ep+126 errno 0
// expect output: expm1f(0x1.64p+6) = inf errno 34
// expect output: expm1f(0x1.62ccccp+6) = 0x1.f46ff8p+127 errno 0
// expect output: expm1f(-0x1.5cp+6) = -0x1p+0 errno 0
// expect output: expm1f(-0x1.9cp+6) = -0x1p+0 errno 0
// expect output: expm1f(-0x1.ap+6) = -0x1p+0 errno 0
// expect output: expm1f(-0x1.2cp+7) = -0x1p+0 errno 0
// expect output: expm1f(0x1.18p+4) = 0x1.2fd6c8p+25 errno 0
// expect output: expm1f(-0x1.18p+4) = -0x1p+0 errno 0
// expect output: expm1f(0x1.b7cdfep-34) = 0x1.b7cdfep-34 errno 0
// expect output: expm1f(0x1.e240cap+16) = inf errno 34
// expect output: expm1f(0x1p+24) = inf errno 34
// expect output: expm1f(-0x1.fff2e4p-1) = -0x1.43a07cp-1 errno 0
// expect output: expm1f(0x1.666666p-1) = 0x1.03854cp+0 errno 0
// expect output: expm1f(0x1.6a09e6p+0) = 0x1.8e7efcp+1 errno 0
// expect output: logf(0x0p+0) = -inf errno 34
// expect output: logf(-0x0p+0) = -inf errno 34
// expect output: logf(0x1p+0) = 0x0p+0 errno 0
// expect output: logf(-0x1p+0) = nan errno 33
// expect output: logf(0x1p-1) = -0x1.62e43p-1 errno 0
// expect output: logf(-0x1p-1) = nan errno 33
// expect output: logf(0x1p+1) = 0x1.62e43p-1 errno 0
// expect output: logf(0x1.4p+3) = 0x1.26bb1cp+1 errno 0
// expect output: logf(-0x1.4p+3) = nan errno 33
// expect output: logf(0x1.9p+6) = 0x1.26bb1cp+2 errno 0
// expect output: logf(-0x1.9p+6) = nan errno 33
// expect output: logf(0x1p-149) = -0x1.9d1dap+6 errno 0
// expect output: logf(0x1p-126) = -0x1.5d58ap+6 errno 0
// expect output: logf(0x1.fffffep+127) = 0x1.62e43p+6 errno 0
// expect output: logf(-0x1.fffffep+127) = nan errno 33
// expect output: logf(inf) = inf errno 0
// expect output: logf(-inf) = nan errno 33
// expect output: logf(nan) = nan errno 0
// expect output: logf(0x1.99999ap-4) = -0x1.26bb1cp+1 errno 0
// expect output: logf(0x1.333334p-2) = -0x1.34379p+0 errno 0
// expect output: logf(0x1.8p+0) = 0x1.9f323ep-2 errno 0
// expect output: logf(0x1.6p+6) = 0x1.1e8cbp+2 errno 0
// expect output: logf(0x1.64p+6) = 0x1.1f45d2p+2 errno 0
// expect output: logf(0x1.62ccccp+6) = 0x1.1f0e8p+2 errno 0
// expect output: logf(-0x1.5cp+6) = nan errno 33
// expect output: logf(-0x1.9cp+6) = nan errno 33
// expect output: logf(-0x1.ap+6) = nan errno 33
// expect output: logf(-0x1.2cp+7) = nan errno 33
// expect output: logf(0x1.18p+4) = 0x1.6e5c9ap+1 errno 0
// expect output: logf(-0x1.18p+4) = nan errno 33
// expect output: logf(0x1.b7cdfep-34) = -0x1.7069e2p+4 errno 0
// expect output: logf(0x1.fffffep-1) = -0x1p-24 errno 0
// expect output: logf(0x1.000002p+0) = 0x1.fffffep-24 errno 0
// expect output: logf(0x1.e240cap+16) = 0x1.77281cp+3 errno 0
// expect output: logf(0x1p+24) = 0x1.0a2b24p+4 errno 0
// expect output: logf(-0x1.fff2e4p-1) = nan errno 33
// expect output: logf(0x1.880158p-128) = -0x1.612fdcp+6 errno 0
// expect output: logf(0x1.666666p-1) = -0x1.6d3c34p-2 errno 0
// expect output: logf(0x1.6a09e6p+0) = 0x1.62e42ep-2 errno 0
// expect output: log2f(0x0p+0) = -inf errno 34
// expect output: log2f(-0x0p+0) = -inf errno 34
// expect output: log2f(0x1p+0) = 0x0p+0 errno 0
// expect output: log2f(-0x1p+0) = nan errno 33
// expect output: log2f(0x1p-1) = -0x1p+0 errno 0
// expect output: log2f(-0x1p-1) = nan errno 33
// expect output: log2f(0x1p+1) = 0x1p+0 errno 0
// expect output: log2f(0x1.4p+3) = 0x1.a934fp+1 errno 0
// expect output: log2f(-0x1.4p+3) = nan errno 33
// expect output: log2f(0x1.9p+6) = 0x1.a934fp+2 errno 0
// expect output: log2f(-0x1.9p+6) = nan errno 33
// expect output: log2f(0x1p-149) = -0x1.2ap+7 errno 0
// expect output: log2f(0x1p-126) = -0x1.f8p+6 errno 0
// expect output: log2f(0x1.fffffep+127) = 0x1p+7 errno 0
// expect output: log2f(-0x1.fffffep+127) = nan errno 33
// expect output: log2f(inf) = inf errno 0
// expect output: log2f(-inf) = nan errno 33
// expect output: log2f(nan) = nan errno 0
// expect output: log2f(0x1.99999ap-4) = -0x1.a934fp+1 errno 0
// expect output: log2f(0x1.333334p-2) = -0x1.bca9c6p+0 errno 0
// expect output: log2f(0x1.8p+0) = 0x1.2b8034p-1 errno 0
// expect output: log2f(0x1.6p+6) = 0x1.9d6754p+2 errno 0
// expect output: log2f(0x1.64p+6) = 0x1.9e726ap+2 errno 0
// expect output: log2f(0x1.62ccccp+6) = 0x1.9e229ap+2 errno 0
// expect output: log2f(-0x1.5cp+6) = nan errno 33
// expect output: log2f(-0x1.9cp+6) = nan errno 33
// expect output: log2f(-0x1.ap+6) = nan errno 33
// expect output: log2f(-0x1.2cp+7) = nan errno 33
// expect output: log2f(0x1.18p+4) = 0x1.08462cp+2 errno 0
// expect output: log2f(-0x1.18p+4) = nan errno 33
// expect output: log2f(0x1.b7cdfep-34) = -0x1.09c116p+5 errno 0
// expect output: log2f(0x1.000002p+0) = 0x1.715474p-23 errno 0
// expect output: log2f(0x1.e240cap+16) = 0x1.0e9e4cp+4 errno 0
// expect output: log2f(0x1p+24) = 0x1.8p+4 errno 0
// expect output: log2f(-0x1.fff2e4p-1) = nan errno 33
// expect output: log2f(0x1.880158p-128) = -0x1.fd8a84p+6 errno 0
// expect output: log2f(0x1.666666p-1) = -0x1.077624p-1 errno 0
// expect output: log2f(0x1.6a09e6p+0) = 0x1.fffffep-2 errno 0
// expect output: log10f(0x0p+0) = -inf errno 34
// expect output: log10f(-0x0p+0) = -inf errno 34
// expect output: log10f(0x1p+0) = 0x0p+0 errno 0
// expect output: log10f(-0x1p+0) = nan errno 33
// expect output: log10f(0x1p-1) = -0x1.344136p-2 errno 0
// expect output: log10f(-0x1p-1) = nan errno 33
// expect output: log10f(0x1p+1) = 0x1.344136p-2 errno 0
// expect output: log10f(0x1.4p+3) = 0x1p+0 errno 0
// expect output: log10f(-0x1.4p+3) = nan errno 33
// expect output: log10f(0x1.9p+6) = 0x1p+1 errno 0
// expect output: log10f(-0x1.9p+6) = nan errno 33
// expect output: log10f(0x1p-149) = -0x1.66d3e8p+5 errno 0
// expect output: log10f(0x1p-126) = -0x1.2f703p+5 errno 0
// expect output: log10f(0x1.fffffep+127) = 0x1.344136p+5 errno 0
// expect output: log10f(-0x1.fffffep+127) = nan errno 33
// expect output: log10f(inf) = inf errno 0
// expect output: log10f(-inf) = nan errno 33
// expect output: log10f(nan) = nan errno 0
// expect output: log10f(0x1.99999ap-4) = -0x1p+0 errno 0
// expect output: log10f(0x1.333334p-2) = -0x1.0bb6c2p-1 errno 0
// expect output: log10f(0x1.8p+0) = 0x1.68a288p-3 errno 0
// expect output: log10f(0x1.6p+6) = 0x1.f1c99ep+0 errno 0
// expect output: log10f(0x1.64p+6) = 0x1.f30b3ap+0 errno 0
// expect output: log10f(0x1.62ccccp+6) = 0x1.f2ab2p+0 errno 0
// expect output: log10f(-0x1.5cp+6) = nan errno 33
// expect output: log10f(-0x1.9cp+6) = nan errno 33
// expect output: log10f(-0x1.ap+6) = nan errno 33
// expect output: log10f(-0x1.2cp+7) = nan errno 33
// expect output: log10f(0x1.18p+4) = 0x1.3e37bep+0 errno 0
// expect output: log10f(-0x1.18p+4) = nan errno 33
// expect output: log10f(0x1.b7cdfep-34) = -0x1.4p+3 errno 0
// expect output: log10f(0x1.fffffep-1) = -0x1.bcb7b2p-26 errno 0
// expect output: log10f(0x1.000002p+0) = 0x1.bcb7bp-25 errno 0
// expect output: log10f(0x1.e240cap+16) = 0x1.45db62p+2 errno 0
// expect output: log10f(0x1p+24) = 0x1.ce61dp+2 errno 0
// expect output: log10f(-0x1.fff2e4p-1) = nan errno 33
// expect output: log10f(0x1.880158p-128) = -0x1.32c638p+5 errno 0
// expect output: log10f(0x1.6a09e6p+0) = 0x1.344134p-3 errno 0
// expect output: log1pf(0x0p+0) = 0x0p+0 errno 0
// expect output: log1pf(-0x0p+0) = -0x0p+0 errno 0
// expect output: log1pf(0x1p+0) = 0x1.62e43p-1 errno 0
// expect output: log1pf(-0x1p+0) = -inf errno 34
// expect output: log1pf(0x1p-1) = 0x1.9f323ep-2 errno 0
// expect output: log1pf(-0x1p-1) = -0x1.62e43p-1 errno 0
// expect output: log1pf(0x1p+1) = 0x1.193ea8p+0 errno 0
// expect output: log1pf(0x1.4p+3) = 0x1.32ee3cp+1 errno 0
// expect output: log1pf(-0x1.4p+3) = nan errno 33
// expect output: log1pf(0x1.9p+6) = 0x1.275e22p+2 errno 0
// expect output: log1pf(-0x1.9p+6) = nan errno 33
// expect output: log1pf(0x1p-126) = 0x1p-126 errno 0
// expect output: log1pf(0x1.fffffep+127) = 0x1.62e43p+6 errno 0
// expect output: log1pf(-0x1.fffffep+127) = nan errno 33
// expect output: log1pf(inf) = inf errno 0
// expect output: log1pf(-inf) = nan errno 33
// expect output: log1pf(nan) = nan errno 0
// expect output: log1pf(0x1.99999ap-4) = 0x1.8663f8p-4 errno 0
// expect output: log1pf(0x1.333334p-2) = 0x1.0ca938p-2 errno 0
// expect output: log1pf(0x1.8p+0) = 0x1.d5241p-1 errno 0
// expect output: log1pf(0x1.6p+6) = 0x1.1f45d2p+2 errno 0
// expect output: log1pf(0x1.64p+6) = 0x1.1ffce2p+2 errno 0
// expect output: log1pf(0x1.62ccccp+6) = 0x1.1fc62ep+2 errno 0
// expect output: log1pf(-0x1.5cp+6) = nan errno 33
// expect output: log1pf(-0x1.9cp+6) = nan errno 33
// expect output: log1pf(-0x1.ap+6) = nan errno 33
// expect output: log1pf(-0x1.2cp+7) = nan errno 33
// expect output: log1pf(0x1.18p+4) = 0x1.757982p+1 errno 0
// expect output: log1pf(-0x1.18p+4) = nan errno 33
// expect output: log1pf(0x1.b7cdfep-34) = 0x1.b7cdfep-34 errno 0
// expect output: log1pf(0x1.000002p+0) = 0x1.62e432p-1 errno 0
// expect output: log1pf(0x1.e240cap+16) = 0x1.77282ep+3 errno 0
// expect output: log1pf(0x1p+24) = 0x1.0a2b24p+4 errno 0
// expect output: log1pf(-0x1.fff2e4p-1) = -0x1.26b9cp+3 errno 0
// expect output: log1pf(0x1.666666p-1) = 0x1.0fae82p-1 errno 0
// expect output: log1pf(0x1.6a09e6p+0) = 0x1.c34366p-1 errno 0
// expect output: sinhf(0x0p+0) = 0x0p+0 errno 0
// expect output: sinhf(-0x0p+0) = -0x0p+0 errno 0
// expect output: sinhf(0x1p+0) = 0x1.2cd9fcp+0 errno 0
// expect output: sinhf(-0x1p+0) = -0x1.2cd9fcp+0 errno 0
// expect output: sinhf(0x1p-1) = 0x1.0acdp-1 errno 0
// expect output: sinhf(-0x1p-1) = -0x1.0acdp-1 errno 0
// expect output: sinhf(0x1p+1) = 0x1.d03cf6p+1 errno 0
// expect output: sinhf(0x1.4p+3) = 0x1.5829dcp+13 errno 0
// expect output: sinhf(-0x1.4p+3) = -0x1.5829dcp+13 errno 0
// expect output: sinhf(0x1.9p+6) = inf errno 34
// expect output: sinhf(-0x1.9p+6) = -inf errno 34
// expect output: sinhf(0x1p-126) = 0x1p-126 errno 0
// expect output: sinhf(0x1.fffffep+127) = inf errno 34
// expect output: sinhf(-0x1.fffffep+127) = -inf errno 34
// expect output: sinhf(inf) = inf errno 0
// expect output: sinhf(-inf) = -inf errno 0
// expect output: sinhf(nan) = nan errno 0
// expect output: sinhf(0x1.99999ap-4) = 0x1.9a4874p-4 errno 0
// expect output: sinhf(0x1.333334p-2) = 0x1.37d42cp-2 errno 0
// expect output: sinhf(0x1.8p+0) = 0x1.108c3ap+1 errno 0
// expect output: sinhf(0x1.6p+6) = 0x1.f1056ep+125 errno 0
// expect output: sinhf(0x1.64p+6) = 0x1.51c2ccp+127 errno 0
// expect output: sinhf(0x1.62ccccp+6) = 0x1.f46ff8p+126 errno 0
// expect output: sinhf(-0x1.5cp+6) = -0x1.6db012p+124 errno 0
// expect output: sinhf(-0x1.9cp+6) = -inf errno 34
// expect output: sinhf(-0x1.ap+6) = -inf errno 34
// expect output: sinhf(-0x1.2cp+7) = -inf errno 34
// expect output: sinhf(0x1.18p+4) = 0x1.2fd6c8p+24 errno 0
// expect output: sinhf(-0x1.18p+4) = -0x1.2fd6c8p+24 errno 0
// expect output: sinhf(0x1.b7cdfep-34) = 0x1.b7cdfep-34 errno 0
// expect output: sinhf(0x1.000002p+0) = 0x1.2cdap+0 errno 0
// expect output: sinhf(0x1.e240cap+16) = inf errno 34
// expect output: sinhf(0x1p+24) = inf errno 34
// expect output: sinhf(-0x1.fff2e4p-1) = -0x1.2ccfep+0 errno 0
// expect output: sinhf(0x1.666666p-1) = 0x1.846514p-1 errno 0
// expect output: coshf(0x0p+0) = 0x1p+0 errno 0
// expect output: coshf(-0x0p+0) = 0x1p+0 errno 0
// expect output: coshf(0x1p-1) = 0x1.20ac18p+0 errno 0
// expect output: coshf(-0x1p-1) = 0x1.20ac18p+0 errno 0
// expect output: coshf(0x1.9p+6) = inf errno 34
// expect output: coshf(-0x1.9p+6) = inf errno 34
// expect output: coshf(0x1p-149) = 0x1p+0 errno 0
// expect output: coshf(0x1p-126) = 0x1p+0 errno 0
// expect output: coshf(0x1.fffffep+127) = inf errno 34
// expect output: coshf(-0x1.fffffep+127) = inf errno 34
// expect output: coshf(inf) = inf errno 0
// expect output: coshf(-inf) = inf errno 0
// expect output: coshf(nan) = nan errno 0
// expect output: coshf(0x1.99999ap-4) = 0x1.0147f4p+0 errno 0
// expect output: coshf(0x1.333334p-2) = 0x1.0b9b4ep+0 errno 0
// expect output: coshf(0x1.8p+0) = 0x1.2d1bc2p+1 errno 0
// expect output: coshf(0x1.6p+6) = 0x1.f1056ep+125 errno 0
// expect output: coshf(0x1.64p+6) = 0x1.51c2ccp+127 errno 0
// expect output: coshf(0x1.62ccccp+6) = 0x1.f46ff8p+126 errno 0
// expect output: coshf(-0x1.5cp+6) = 0x1.6db012p+124 errno 0
// expect output: coshf(-0x1.9cp+6) = inf errno 34
// expect output: coshf(-0x1.ap+6) = inf errno 34
// expect output: coshf(-0x1.2cp+7) = inf errno 34
// expect output: coshf(0x1.18p+4) = 0x1.2fd6c8p+24 errno 0
// expect output: coshf(-0x1.18p+4) = 0x1.2fd6c8p+24 errno 0
// expect output: coshf(0x1.b7cdfep-34) = 0x1p+0 errno 0
// expect output: coshf(0x1.fffffep-1) = 0x1.8b0754p+0 errno 0
// expect output: coshf(0x1.000002p+0) = 0x1.8b0758p+0 errno 0
// expect output: coshf(0x1.e240cap+16) = inf errno 34
// expect output: coshf(0x1p+24) = inf errno 34
// expect output: coshf(0x1.880158p-128) = 0x1p+0 errno 0
// expect output: coshf(0x1.666666p-1) = 0x1.4152c2p+0 errno 0
// expect output: coshf(0x1.6a09e6p+0) = 0x1.16ceb8p+1 errno 0
// expect output: tanhf(0x0p+0) = 0x0p+0 errno 0
// expect output: tanhf(-0x0p+0) = -0x0p+0 errno 0
// expect output: tanhf(0x1p+0) = 0x1.85efacp-1 errno 0
// expect output: tanhf(-0x1p+0) = -0x1.85efacp-1 errno 0
// expect output: tanhf(0x1p-1) = 0x1.d9353ep-2 errno 0
// expect output: tanhf(-0x1p-1) = -0x1.d9353ep-2 errno 0
// expect output: tanhf(0x1p+1) = 0x1.ed9506p-1 errno 0
// expect output: tanhf(0x1.4p+3) = 0x1p+0 errno 0
// expect output: tanhf(-0x1.4p+3) = -0x1p+0 errno 0
// expect output: tanhf(0x1.9p+6) = 0x1p+0 errno 0
// expect output: tanhf(-0x1.9p+6) = -0x1p+0 errno 0
// expect output: tanhf(0x1p-126) = 0x1p-126 errno 0
// expect output: tanhf(0x1.fffffep+127) = 0x1p+0 errno 0
// expect output: tanhf(-0x1.fffffep+127) = -0x1p+0 errno 0
// expect output: tanhf(inf) = 0x1p+0 errno 0
// expect output: tanhf(-inf) = -0x1p+0 errno 0
// expect output: tanhf(nan) = nan errno 0
// expect output: tanhf(0x1.99999ap-4) = 0x1.983d78p-4 errno 0
// expect output: tanhf(0x1.8p+0) = 0x1.cf6f98p-1 errno 0
// expect output: tanhf(0x1.6p+6) = 0x1p+0 errno 0
// expect output: tanhf(0x1.64p+6) = 0x1p+0 errno 0
// expect output: tanhf(0x1.62ccccp+6) = 0x1p+0 errno 0
// expect output: tanhf(-0x1.5cp+6) = -0x1p+0 errno 0
// expect output: tanhf(-0x1.9cp+6) = -0x1p+0 errno 0
// expect output: tanhf(-0x1.ap+6) = -0x1p+0 errno 0
// expect output: tanhf(-0x1.2cp+7) = -0x1p+0 errno 0
// expect output: tanhf(0x1.18p+4) = 0x1p+0 errno 0
// expect output: tanhf(-0x1.18p+4) = -0x1p+0 errno 0
// expect output: tanhf(0x1.b7cdfep-34) = 0x1.b7cdfep-34 errno 0
// expect output: tanhf(0x1.fffffep-1) = 0x1.85efaap-1 errno 0
// expect output: tanhf(0x1.000002p+0) = 0x1.85efacp-1 errno 0
// expect output: tanhf(0x1.e240cap+16) = 0x1p+0 errno 0
// expect output: tanhf(0x1p+24) = 0x1p+0 errno 0
// expect output: tanhf(0x1.6a09e6p+0) = 0x1.c6da78p-1 errno 0
// expect output: asinhf(0x0p+0) = 0x0p+0 errno 0
// expect output: asinhf(-0x0p+0) = -0x0p+0 errno 0
// expect output: asinhf(0x1p+0) = 0x1.c34366p-1 errno 0
// expect output: asinhf(-0x1p+0) = -0x1.c34366p-1 errno 0
// expect output: asinhf(0x1p+1) = 0x1.719218p+0 errno 0
// expect output: asinhf(0x1.9p+6) = 0x1.53180ap+2 errno 0
// expect output: asinhf(-0x1.9p+6) = -0x1.53180ap+2 errno 0
// expect output: asinhf(0x1p-126) = 0x1p-126 errno 0
// expect output: asinhf(0x1.fffffep+127) = 0x1.65a9f8p+6 errno 0
// expect output: asinhf(-0x1.fffffep+127) = -0x1.65a9f8p+6 errno 0
// expect output: asinhf(inf) = inf errno 0
// expect output: asinhf(-inf) = -inf errno 0
// expect output: asinhf(nan) = nan errno 0
// expect output: asinhf(0x1.99999ap-4) = 0x1.98eb9ep-4 errno 0
// expect output: asinhf(0x1.333334p-2) = 0x1.2ec4ecp-2 errno 0
// expect output: asinhf(0x1.8p+0) = 0x1.31dcp+0 errno 0
// expect output: asinhf(0x1.64p+6) = 0x1.4ba2dcp+2 errno 0
// expect output: asinhf(0x1.62ccccp+6) = 0x1.4b6b8ap+2 errno 0
// expect output: asinhf(-0x1.5cp+6) = -0x1.4a2e8p+2 errno 0
// expect output: asinhf(-0x1.9cp+6) = -0x1.54fc5p+2 errno 0
// expect output: asinhf(-0x1.ap+6) = -0x1.559a9ap+2 errno 0
// expect output: asinhf(-0x1.2cp+7) = -0x1.6d0af4p+2 errno 0
// expect output: asinhf(0x1.18p+4) = 0x1.c7305cp+1 errno 0
// expect output: asinhf(-0x1.18p+4) = -0x1.c7305cp+1 errno 0
// expect output: asinhf(0x1.b7cdfep-34) = 0x1.b7cdfep-34 errno 0
// expect output: asinhf(0x1.fffffep-1) = 0x1.c34364p-1 errno 0
// expect output: asinhf(0x1.000002p+0) = 0x1.c34368p-1 errno 0
// expect output: asinhf(0x1.e240cap+16) = 0x1.8d566p+3 errno 0
// expect output: asinhf(0x1p+24) = 0x1.154246p+4 errno 0
// expect output: asinhf(-0x1.fff2e4p-1) = -0x1.c33a2p-1 errno 0
// expect output: asinhf(0x1.666666p-1) = 0x1.4e2a5p-1 errno 0
// expect output: asinhf(0x1.6a09e6p+0) = 0x1.256e66p+0 errno 0
// expect output: acoshf(0x0p+0) = nan errno 33
// expect output: acoshf(-0x0p+0) = nan errno 33
// expect output: acoshf(0x1p+0) = 0x0p+0 errno 0
// expect output: acoshf(-0x1p+0) = nan errno 33
// expect output: acoshf(0x1p-1) = nan errno 33
// expect output: acoshf(-0x1p-1) = nan errno 33
// expect output: acoshf(0x1p+1) = 0x1.512428p+0 errno 0
// expect output: acoshf(0x1.4p+3) = 0x1.7f21eep+1 errno 0
// expect output: acoshf(-0x1.4p+3) = nan errno 33
// expect output: acoshf(0x1.9p+6) = 0x1.531738p+2 errno 0
// expect output: acoshf(-0x1.9p+6) = nan errno 33
// expect output: acoshf(0x1p-149) = nan errno 33
// expect output: acoshf(0x1p-126) = nan errno 33
// expect output: acoshf(0x1.fffffep+127) = 0x1.65a9f8p+6 errno 0
// expect output: acoshf(-0x1.fffffep+127) = nan errno 33
// expect output: acoshf(inf) = inf errno 0
// expect output: acoshf(-inf) = nan errno 33
// expect output: acoshf(nan) = nan errno 0
// expect output: acoshf(0x1.99999ap-4) = nan errno 33
// expect output: acoshf(0x1.333334p-2) = nan errno 33
// expect output: acoshf(0x1.6p+6) = 0x1.4ae8aep+2 errno 0
// expect output: acoshf(0x1.64p+6) = 0x1.4ba1d4p+2 errno 0
// expect output: acoshf(0x1.62ccccp+6) = 0x1.4b6a8p+2 errno 0
// expect output: acoshf(-0x1.5cp+6) = nan errno 33
// expect output: acoshf(-0x1.9cp+6) = nan errno 33
// expect output: acoshf(-0x1.ap+6) = nan errno 33
// expect output: acoshf(-0x1.2cp+7) = nan errno 33
// expect output: acoshf(0x1.18p+4) = 0x1.c6fadcp+1 errno 0
// expect output: acoshf(-0x1.18p+4) = nan errno 33
// expect output: acoshf(0x1.b7cdfep-34) = nan errno 33
// expect output: acoshf(0x1.fffffep-1) = nan errno 33
// expect output: acoshf(0x1.e240cap+16) = 0x1.8d566p+3 errno 0
// expect output: acoshf(0x1p+24) = 0x1.154246p+4 errno 0
// expect output: acoshf(-0x1.fff2e4p-1) = nan errno 33
// expect output: acoshf(0x1.880158p-128) = nan errno 33
// expect output: acoshf(0x1.666666p-1) = nan errno 33
// expect output: atanhf(0x0p+0) = 0x0p+0 errno 0
// expect output: atanhf(-0x0p+0) = -0x0p+0 errno 0
// expect output: atanhf(0x1p+0) = inf errno 34
// expect output: atanhf(-0x1p+0) = -inf errno 34
// expect output: atanhf(0x1p-1) = 0x1.193ea8p-1 errno 0
// expect output: atanhf(-0x1p-1) = -0x1.193ea8p-1 errno 0
// expect output: atanhf(0x1p+1) = nan errno 33
// expect output: atanhf(0x1.4p+3) = nan errno 33
// expect output: atanhf(-0x1.4p+3) = nan errno 33
// expect output: atanhf(0x1.9p+6) = nan errno 33
// expect output: atanhf(-0x1.9p+6) = nan errno 33
// expect output: atanhf(0x1p-126) = 0x1p-126 errno 0
// expect output: atanhf(0x1.fffffep+127) = nan errno 33
// expect output: atanhf(-0x1.fffffep+127) = nan errno 33
// expect output: atanhf(inf) = nan errno 33
// expect output: atanhf(-inf) = nan errno 33
// expect output: atanhf(nan) = nan errno 0
// expect output: atanhf(0x1.333334p-2) = 0x1.3cf2b6p-2 errno 0
// expect output: atanhf(0x1.8p+0) = nan errno 33
// expect output: atanhf(0x1.6p+6) = nan errno 33
// expect output: atanhf(0x1.64p+6) = nan errno 33
// expect output: atanhf(0x1.62ccccp+6) = nan errno 33
// expect output: atanhf(-0x1.5cp+6) = nan errno 33
// expect output: atanhf(-0x1.9cp+6) = nan errno 33
// expect output: atanhf(-0x1.ap+6) = nan errno 33
// expect output: atanhf(-0x1.2cp+7) = nan errno 33
// expect output: atanhf(0x1.18p+4) = nan errno 33
// expect output: atanhf(-0x1.18p+4) = nan errno 33
// expect output: atanhf(0x1.b7cdfep-34) = 0x1.b7cdfep-34 errno 0
// expect output: atanhf(0x1.fffffep-1) = 0x1.154246p+3 errno 0
// expect output: atanhf(0x1.000002p+0) = nan errno 33
// expect output: atanhf(0x1.e240cap+16) = nan errno 33
// expect output: atanhf(0x1p+24) = nan errno 33
// expect output: atanhf(-0x1.fff2e4p-1) = -0x1.3ce79ap+2 errno 0
// expect output: atanhf(0x1.666666p-1) = 0x1.bc0edp-1 errno 0
// expect output: atanhf(0x1.6a09e6p+0) = nan errno 33
// expect output: cbrtf(0x0p+0) = 0x0p+0 errno 0
// expect output: cbrtf(-0x0p+0) = -0x0p+0 errno 0
// expect output: cbrtf(0x1p+0) = 0x1p+0 errno 0
// expect output: cbrtf(-0x1p+0) = -0x1p+0 errno 0
// expect output: cbrtf(0x1p-1) = 0x1.965feap-1 errno 0
// expect output: cbrtf(-0x1p-1) = -0x1.965feap-1 errno 0
// expect output: cbrtf(0x1p+1) = 0x1.428a3p+0 errno 0
// expect output: cbrtf(0x1.4p+3) = 0x1.13c484p+1 errno 0
// expect output: cbrtf(-0x1.4p+3) = -0x1.13c484p+1 errno 0
// expect output: cbrtf(0x1.9p+6) = 0x1.290fcap+2 errno 0
// expect output: cbrtf(-0x1.9p+6) = -0x1.290fcap+2 errno 0
// expect output: cbrtf(0x1p-149) = 0x1.428a3p-50 errno 0
// expect output: cbrtf(0x1p-126) = 0x1p-42 errno 0
// expect output: cbrtf(0x1.fffffep+127) = 0x1.965feap+42 errno 0
// expect output: cbrtf(-0x1.fffffep+127) = -0x1.965feap+42 errno 0
// expect output: cbrtf(inf) = inf errno 0
// expect output: cbrtf(-inf) = -inf errno 0
// expect output: cbrtf(nan) = nan errno 0
// expect output: cbrtf(0x1.99999ap-4) = 0x1.db4c78p-2 errno 0
// expect output: cbrtf(0x1.333334p-2) = 0x1.56bfeap-1 errno 0
// expect output: cbrtf(0x1.8p+0) = 0x1.250bfep+0 errno 0
// expect output: cbrtf(0x1.6p+6) = 0x1.1cab62p+2 errno 0
// expect output: cbrtf(0x1.64p+6) = 0x1.1dbe62p+2 errno 0
// expect output: cbrtf(0x1.62ccccp+6) = 0x1.1d6c1ap+2 errno 0
// expect output: cbrtf(-0x1.9cp+6) = -0x1.2c00cap+2 errno 0
// expect output: cbrtf(-0x1.ap+6) = -0x1.2cf888p+2 errno 0
// expect output: cbrtf(-0x1.2cp+7) = -0x1.540cfep+2 errno 0
// expect output: cbrtf(0x1.b7cdfep-34) = 0x1.e6b4b4p-12 errno 0
// expect output: cbrtf(0x1.fffffep-1) = 0x1p+0 errno 0
// expect output: cbrtf(0x1.000002p+0) = 0x1p+0 errno 0
// expect output: cbrtf(0x1.e240cap+16) = 0x1.8e58dap+5 errno 0
// expect output: cbrtf(0x1p+24) = 0x1p+8 errno 0
// expect output: cbrtf(0x1.880158p-128) = 0x1.73c392p-43 errno 0
// expect output: cbrtf(0x1.666666p-1) = 0x1.c69b5ap-1 errno 0
// expect output: cbrtf(0x1.6a09e6p+0) = 0x1.1f59acp+0 errno 0
// expect output: hypotf(0x1.8p+1, 0x1p+2) = 0x1.4p+2 errno 0
// expect output: hypotf(-0x1.8p+1, 0x1p+2) = 0x1.4p+2 errno 0
// expect output: hypotf(0x0p+0, 0x0p+0) = 0x0p+0 errno 0
// expect output: hypotf(0x0p+0, -0x1.4p+2) = 0x1.4p+2 errno 0
// expect output: hypotf(0x1p-149, 0x0p+0) = 0x1p-149 errno 0
// expect output: hypotf(0x1.93e594p+99, 0x1.93e594p+99) = 0x1.1d992p+100 errno 0
// expect output: hypotf(0x1.c363ccp+127, 0x1.c363ccp+127) = inf errno 34
// expect output: hypotf(inf, nan) = inf errno 0
// expect output: hypotf(nan, -inf) = inf errno 0
// expect output: hypotf(nan, 0x1p+0) = nan errno 0
// expect output: hypotf(0x1p+0, nan) = nan errno 0
// expect output: hypotf(-inf, 0x1p+1) = inf errno 0
// expect output: hypotf(0x1.8p+0, 0x1.4p+1) = 0x1.752e5p+1 errno 0
// expect output: hypotf(0x1.99999ap-4, 0x1.99999ap-3) = 0x1.c9f25cp-3 errno 0
// expect output: hypotf(0x1.81cd6cp+13, 0x1.426fe8p-10) = 0x1.81cd6cp+13 errno 0
// expect output: hypotf(0x1.79ca1p-67, 0x1.79ca1p-67) = 0x1.0b232cp-66 errno 0
// expect output: hypotf(0x1p+0, 0x1.5798eep-27) = 0x1p+0 errno 0
// expect output: hypotf(0x1.0624dep-10, 0x1.0624dep-10) = 0x1.72ba46p-10 errno 0
// expect output: powf(0x0p+0, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x0p+0, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x0p+0, 0x1p+0) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -0x1p+0) = inf errno 34
// expect output: powf(0x0p+0, 0x1p+1) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -0x1p+1) = inf errno 34
// expect output: powf(0x0p+0, 0x1p-1) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, 0x1.8p+0) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -0x1.8p+0) = inf errno 34
// expect output: powf(0x0p+0, 0x1.555554p-2) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, 0x1.4p+3) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -0x1.4p+3) = inf errno 34
// expect output: powf(0x0p+0, 0x1.9p+6) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -0x1.2cp+7) = inf errno 34
// expect output: powf(0x0p+0, inf) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -inf) = inf errno 0
// expect output: powf(0x0p+0, nan) = nan errno 0
// expect output: powf(0x0p+0, 0x1p+24) = 0x0p+0 errno 0
// expect output: powf(0x0p+0, -0x1.8p+1) = inf errno 34
// expect output: powf(-0x0p+0, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x0p+0, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x0p+0, 0x1p+0) = -0x0p+0 errno 0
// expect output: powf(-0x0p+0, -0x1p+0) = -inf errno 34
// expect output: powf(-0x0p+0, 0x1p+1) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, -0x1p+1) = inf errno 34
// expect output: powf(-0x0p+0, 0x1p-1) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, 0x1.8p+0) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, -0x1.8p+0) = inf errno 34
// expect output: powf(-0x0p+0, 0x1.555554p-2) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, 0x1.4p+3) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, -0x1.4p+3) = inf errno 34
// expect output: powf(-0x0p+0, 0x1.9p+6) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, -0x1.2cp+7) = inf errno 34
// expect output: powf(-0x0p+0, inf) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, -inf) = inf errno 0
// expect output: powf(-0x0p+0, nan) = nan errno 0
// expect output: powf(-0x0p+0, 0x1p+24) = 0x0p+0 errno 0
// expect output: powf(-0x0p+0, -0x1.8p+1) = -inf errno 34
// expect output: powf(0x1p+0, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x1p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1p+1) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x1p+1) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1p-1) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1.8p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x1.8p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1.555554p-2) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1.4p+3) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x1.4p+3) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1.9p+6) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x1.2cp+7) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, inf) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -inf) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, nan) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, 0x1p+24) = 0x1p+0 errno 0
// expect output: powf(0x1p+0, -0x1.8p+1) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, 0x1p+0) = -0x1p+0 errno 0
// expect output: powf(-0x1p+0, -0x1p+0) = -0x1p+0 errno 0
// expect output: powf(-0x1p+0, 0x1p+1) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, -0x1p+1) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, 0x1p-1) = nan errno 33
// expect output: powf(-0x1p+0, 0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p+0, -0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p+0, 0x1.555554p-2) = nan errno 33
// expect output: powf(-0x1p+0, 0x1.4p+3) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, -0x1.4p+3) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, 0x1.9p+6) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, -0x1.2cp+7) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, inf) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, -inf) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, nan) = nan errno 0
// expect output: powf(-0x1p+0, 0x1p+24) = 0x1p+0 errno 0
// expect output: powf(-0x1p+0, -0x1.8p+1) = -0x1p+0 errno 0
// expect output: powf(0x1p-1, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p-1, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p-1, 0x1p+0) = 0x1p-1 errno 0
// expect output: powf(0x1p-1, -0x1p+0) = 0x1p+1 errno 0
// expect output: powf(0x1p-1, 0x1p+1) = 0x1p-2 errno 0
// expect output: powf(0x1p-1, -0x1p+1) = 0x1p+2 errno 0
// expect output: powf(0x1p-1, 0x1p-1) = 0x1.6a09e6p-1 errno 0
// expect output: powf(0x1p-1, 0x1.8p+0) = 0x1.6a09e6p-2 errno 0
// expect output: powf(0x1p-1, -0x1.8p+0) = 0x1.6a09e6p+1 errno 0
// expect output: powf(0x1p-1, 0x1.555554p-2) = 0x1.965feap-1 errno 0
// expect output: powf(0x1p-1, 0x1.4p+3) = 0x1p-10 errno 0
// expect output: powf(0x1p-1, -0x1.4p+3) = 0x1p+10 errno 0
// expect output: powf(0x1p-1, 0x1.9p+6) = 0x1p-100 errno 0
// expect output: powf(0x1p-1, -0x1.2cp+7) = inf errno 34
// expect output: powf(0x1p-1, inf) = 0x0p+0 errno 0
// expect output: powf(0x1p-1, -inf) = inf errno 0
// expect output: powf(0x1p-1, nan) = nan errno 0
// expect output: powf(0x1p-1, 0x1p+24) = 0x0p+0 errno 34
// expect output: powf(0x1p-1, -0x1.8p+1) = 0x1p+3 errno 0
// expect output: powf(0x1p+1, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+1, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p+1, 0x1p+0) = 0x1p+1 errno 0
// expect output: powf(0x1p+1, -0x1p+0) = 0x1p-1 errno 0
// expect output: powf(0x1p+1, 0x1p+1) = 0x1p+2 errno 0
// expect output: powf(0x1p+1, -0x1p+1) = 0x1p-2 errno 0
// expect output: powf(0x1p+1, 0x1p-1) = 0x1.6a09e6p+0 errno 0
// expect output: powf(0x1p+1, 0x1.8p+0) = 0x1.6a09e6p+1 errno 0
// expect output: powf(0x1p+1, -0x1.8p+0) = 0x1.6a09e6p-2 errno 0
// expect output: powf(0x1p+1, 0x1.555554p-2) = 0x1.428a3p+0 errno 0
// expect output: powf(0x1p+1, 0x1.4p+3) = 0x1p+10 errno 0
// expect output: powf(0x1p+1, -0x1.4p+3) = 0x1p-10 errno 0
// expect output: powf(0x1p+1, 0x1.9p+6) = 0x1p+100 errno 0
// expect output: powf(0x1p+1, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1p+1, inf) = inf errno 0
// expect output: powf(0x1p+1, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1p+1, nan) = nan errno 0
// expect output: powf(0x1p+1, 0x1p+24) = inf errno 34
// expect output: powf(0x1p+1, -0x1.8p+1) = 0x1p-3 errno 0
// expect output: powf(-0x1p+1, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p+1, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p+1, 0x1p+0) = -0x1p+1 errno 0
// expect output: powf(-0x1p+1, -0x1p+0) = -0x1p-1 errno 0
// expect output: powf(-0x1p+1, 0x1p+1) = 0x1p+2 errno 0
// expect output: powf(-0x1p+1, -0x1p+1) = 0x1p-2 errno 0
// expect output: powf(-0x1p+1, 0x1p-1) = nan errno 33
// expect output: powf(-0x1p+1, 0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p+1, -0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p+1, 0x1.555554p-2) = nan errno 33
// expect output: powf(-0x1p+1, 0x1.4p+3) = 0x1p+10 errno 0
// expect output: powf(-0x1p+1, -0x1.4p+3) = 0x1p-10 errno 0
// expect output: powf(-0x1p+1, 0x1.9p+6) = 0x1p+100 errno 0
// expect output: powf(-0x1p+1, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(-0x1p+1, inf) = inf errno 0
// expect output: powf(-0x1p+1, -inf) = 0x0p+0 errno 0
// expect output: powf(-0x1p+1, nan) = nan errno 0
// expect output: powf(-0x1p+1, 0x1p+24) = inf errno 34
// expect output: powf(-0x1p+1, -0x1.8p+1) = -0x1p-3 errno 0
// expect output: powf(0x1.8p+1, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.8p+1, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.8p+1, 0x1p+0) = 0x1.8p+1 errno 0
// expect output: powf(0x1.8p+1, -0x1p+0) = 0x1.555556p-2 errno 0
// expect output: powf(0x1.8p+1, 0x1p+1) = 0x1.2p+3 errno 0
// expect output: powf(0x1.8p+1, -0x1p+1) = 0x1.c71c72p-4 errno 0
// expect output: powf(0x1.8p+1, 0x1p-1) = 0x1.bb67aep+0 errno 0
// expect output: powf(0x1.8p+1, 0x1.8p+0) = 0x1.4c8dc2p+2 errno 0
// expect output: powf(0x1.8p+1, -0x1.8p+0) = 0x1.8a2346p-3 errno 0
// expect output: powf(0x1.8p+1, 0x1.555554p-2) = 0x1.713744p+0 errno 0
// expect output: powf(0x1.8p+1, 0x1.4p+3) = 0x1.cd52p+15 errno 0
// expect output: powf(0x1.8p+1, -0x1.4p+3) = 0x1.1c1fa6p-16 errno 0
// expect output: powf(0x1.8p+1, 0x1.9p+6) = inf errno 34
// expect output: powf(0x1.8p+1, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1.8p+1, inf) = inf errno 0
// expect output: powf(0x1.8p+1, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.8p+1, nan) = nan errno 0
// expect output: powf(0x1.8p+1, 0x1p+24) = inf errno 34
// expect output: powf(0x1.8p+1, -0x1.8p+1) = 0x1.2f684cp-5 errno 0
// expect output: powf(0x1.4p+3, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.4p+3, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.4p+3, 0x1p+0) = 0x1.4p+3 errno 0
// expect output: powf(0x1.4p+3, -0x1p+0) = 0x1.99999ap-4 errno 0
// expect output: powf(0x1.4p+3, 0x1p+1) = 0x1.9p+6 errno 0
// expect output: powf(0x1.4p+3, -0x1p+1) = 0x1.47ae14p-7 errno 0
// expect output: powf(0x1.4p+3, 0x1p-1) = 0x1.94c584p+1 errno 0
// expect output: powf(0x1.4p+3, 0x1.8p+0) = 0x1.f9f6e4p+4 errno 0
// expect output: powf(0x1.4p+3, -0x1.8p+0) = 0x1.030dc4p-5 errno 0
// expect output: powf(0x1.4p+3, 0x1.555554p-2) = 0x1.13c484p+1 errno 0
// expect output: powf(0x1.4p+3, 0x1.4p+3) = 0x1.2a05f2p+33 errno 0
// expect output: powf(0x1.4p+3, -0x1.4p+3) = 0x1.b7cdfep-34 errno 0
// expect output: powf(0x1.4p+3, 0x1.9p+6) = inf errno 34
// expect output: powf(0x1.4p+3, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1.4p+3, inf) = inf errno 0
// expect output: powf(0x1.4p+3, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.4p+3, nan) = nan errno 0
// expect output: powf(0x1.4p+3, 0x1p+24) = inf errno 34
// expect output: powf(0x1.4p+3, -0x1.8p+1) = 0x1.0624dep-10 errno 0
// expect output: powf(-0x1p+3, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p+3, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p+3, 0x1p+0) = -0x1p+3 errno 0
// expect output: powf(-0x1p+3, -0x1p+0) = -0x1p-3 errno 0
// expect output: powf(-0x1p+3, 0x1p+1) = 0x1p+6 errno 0
// expect output: powf(-0x1p+3, -0x1p+1) = 0x1p-6 errno 0
// expect output: powf(-0x1p+3, 0x1p-1) = nan errno 33
// expect output: powf(-0x1p+3, 0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p+3, -0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p+3, 0x1.555554p-2) = nan errno 33
// expect output: powf(-0x1p+3, 0x1.4p+3) = 0x1p+30 errno 0
// expect output: powf(-0x1p+3, -0x1.4p+3) = 0x1p-30 errno 0
// expect output: powf(-0x1p+3, 0x1.9p+6) = inf errno 34
// expect output: powf(-0x1p+3, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(-0x1p+3, inf) = inf errno 0
// expect output: powf(-0x1p+3, -inf) = 0x0p+0 errno 0
// expect output: powf(-0x1p+3, nan) = nan errno 0
// expect output: powf(-0x1p+3, 0x1p+24) = inf errno 34
// expect output: powf(-0x1p+3, -0x1.8p+1) = -0x1p-9 errno 0
// expect output: powf(0x1.99999ap-4, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.99999ap-4, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.99999ap-4, 0x1p+0) = 0x1.99999ap-4 errno 0
// expect output: powf(0x1.99999ap-4, -0x1p+0) = 0x1.4p+3 errno 0
// expect output: powf(0x1.99999ap-4, 0x1p+1) = 0x1.47ae16p-7 errno 0
// expect output: powf(0x1.99999ap-4, -0x1p+1) = 0x1.9p+6 errno 0
// expect output: powf(0x1.99999ap-4, 0x1p-1) = 0x1.43d136p-2 errno 0
// expect output: powf(0x1.99999ap-4, 0x1.8p+0) = 0x1.030dc6p-5 errno 0
// expect output: powf(0x1.99999ap-4, -0x1.8p+0) = 0x1.f9f6e4p+4 errno 0
// expect output: powf(0x1.99999ap-4, 0x1.555554p-2) = 0x1.db4c78p-2 errno 0
// expect output: powf(0x1.99999ap-4, 0x1.4p+3) = 0x1.b7ce02p-34 errno 0
// expect output: powf(0x1.99999ap-4, -0x1.4p+3) = 0x1.2a05fp+33 errno 0
// expect output: powf(0x1.99999ap-4, 0x1.9p+6) = 0x0p+0 errno 34
// expect output: powf(0x1.99999ap-4, -0x1.2cp+7) = inf errno 34
// expect output: powf(0x1.99999ap-4, inf) = 0x0p+0 errno 0
// expect output: powf(0x1.99999ap-4, -inf) = inf errno 0
// expect output: powf(0x1.99999ap-4, nan) = nan errno 0
// expect output: powf(0x1.99999ap-4, 0x1p+24) = 0x0p+0 errno 34
// expect output: powf(0x1.99999ap-4, -0x1.8p+1) = 0x1.f3fffep+9 errno 0
// expect output: powf(0x1.001p+12, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.001p+12, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.001p+12, 0x1p+0) = 0x1.001p+12 errno 0
// expect output: powf(0x1.001p+12, -0x1p+0) = 0x1.ffe002p-13 errno 0
// expect output: powf(0x1.001p+12, -0x1p+1) = 0x1.ffc006p-25 errno 0
// expect output: powf(0x1.001p+12, 0x1p-1) = 0x1.0008p+6 errno 0
// expect output: powf(0x1.001p+12, 0x1.8p+0) = 0x1.0018p+18 errno 0
// expect output: powf(0x1.001p+12, -0x1.8p+0) = 0x1.ffd004p-19 errno 0
// expect output: powf(0x1.001p+12, 0x1.555554p-2) = 0x1.000552p+4 errno 0
// expect output: powf(0x1.001p+12, 0x1.4p+3) = 0x1.00a02ep+120 errno 0
// expect output: powf(0x1.001p+12, -0x1.4p+3) = 0x1.fec06ep-121 errno 0
// expect output: powf(0x1.001p+12, 0x1.9p+6) = inf errno 34
// expect output: powf(0x1.001p+12, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1.001p+12, inf) = inf errno 0
// expect output: powf(0x1.001p+12, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.001p+12, nan) = nan errno 0
// expect output: powf(0x1.001p+12, 0x1p+24) = inf errno 34
// expect output: powf(0x1.001p+12, -0x1.8p+1) = 0x1.ffa00cp-37 errno 0
// expect output: powf(0x1.5d39p+16, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.5d39p+16, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.5d39p+16, 0x1p+0) = 0x1.5d39p+16 errno 0
// expect output: powf(0x1.5d39p+16, -0x1p+0) = 0x1.775334p-17 errno 0
// expect output: powf(0x1.5d39p+16, 0x1p+1) = 0x1.dc6476p+32 errno 0
// expect output: powf(0x1.5d39p+16, -0x1p+1) = 0x1.13227p-33 errno 0
// expect output: powf(0x1.5d39p+16, 0x1p-1) = 0x1.2bp+8 errno 0
// expect output: powf(0x1.5d39p+16, -0x1.8p+0) = 0x1.415938p-25 errno 0
// expect output: powf(0x1.5d39p+16, 0x1.555554p-2) = 0x1.65b714p+5 errno 0
// expect output: powf(0x1.5d39p+16, 0x1.4p+3) = inf errno 34
// expect output: powf(0x1.5d39p+16, -0x1.4p+3) = 0x0p+0 errno 34
// expect output: powf(0x1.5d39p+16, 0x1.9p+6) = inf errno 34
// expect output: powf(0x1.5d39p+16, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1.5d39p+16, inf) = inf errno 0
// expect output: powf(0x1.5d39p+16, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.5d39p+16, nan) = nan errno 0
// expect output: powf(0x1.5d39p+16, 0x1p+24) = inf errno 34
// expect output: powf(0x1.5d39p+16, -0x1.8p+1) = 0x1.9360dep-50 errno 0
// expect output: powf(0x1p-149, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p-149, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1p-149, 0x1p+0) = 0x1p-149 errno 0
// expect output: powf(0x1p-149, -0x1p+0) = inf errno 34
// expect output: powf(0x1p-149, 0x1p+1) = 0x0p+0 errno 34
// expect output: powf(0x1p-149, -0x1p+1) = inf errno 34
// expect output: powf(0x1p-149, 0x1p-1) = 0x1.6a09e6p-75 errno 0
// expect output: powf(0x1p-149, 0x1.8p+0) = 0x0p+0 errno 34
// expect output: powf(0x1p-149, -0x1.8p+0) = inf errno 34
// expect output: powf(0x1p-149, 0x1.555554p-2) = 0x1.428a5ap-50 errno 0
// expect output: powf(0x1p-149, 0x1.4p+3) = 0x0p+0 errno 34
// expect output: powf(0x1p-149, -0x1.4p+3) = inf errno 34
// expect output: powf(0x1p-149, 0x1.9p+6) = 0x0p+0 errno 34
// expect output: powf(0x1p-149, -0x1.2cp+7) = inf errno 34
// expect output: powf(0x1p-149, inf) = 0x0p+0 errno 0
// expect output: powf(0x1p-149, -inf) = inf errno 0
// expect output: powf(0x1p-149, nan) = nan errno 0
// expect output: powf(0x1p-149, 0x1p+24) = 0x0p+0 errno 34
// expect output: powf(0x1p-149, -0x1.8p+1) = inf errno 34
// expect output: powf(0x1.ff933cp+127, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.ff933cp+127, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.ff933cp+127, 0x1p+0) = 0x1.ff933cp+127 errno 0
// expect output: powf(0x1.ff933cp+127, 0x1p+1) = inf errno 34
// expect output: powf(0x1.ff933cp+127, -0x1p+1) = 0x0p+0 errno 34
// expect output: powf(0x1.ff933cp+127, 0x1p-1) = 0x1.ffc99cp+63 errno 0
// expect output: powf(0x1.ff933cp+127, 0x1.8p+0) = inf errno 34
// expect output: powf(0x1.ff933cp+127, -0x1.8p+0) = 0x0p+0 errno 34
// expect output: powf(0x1.ff933cp+127, 0x1.555554p-2) = 0x1.9642f2p+42 errno 0
// expect output: powf(0x1.ff933cp+127, 0x1.4p+3) = inf errno 34
// expect output: powf(0x1.ff933cp+127, -0x1.4p+3) = 0x0p+0 errno 34
// expect output: powf(0x1.ff933cp+127, 0x1.9p+6) = inf errno 34
// expect output: powf(0x1.ff933cp+127, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1.ff933cp+127, inf) = inf errno 0
// expect output: powf(0x1.ff933cp+127, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.ff933cp+127, nan) = nan errno 0
// expect output: powf(0x1.ff933cp+127, 0x1p+24) = inf errno 34
// expect output: powf(0x1.ff933cp+127, -0x1.8p+1) = 0x0p+0 errno 34
// expect output: powf(inf, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(inf, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(inf, 0x1p+0) = inf errno 0
// expect output: powf(inf, -0x1p+0) = 0x0p+0 errno 0
// expect output: powf(inf, 0x1p+1) = inf errno 0
// expect output: powf(inf, -0x1p+1) = 0x0p+0 errno 0
// expect output: powf(inf, 0x1p-1) = inf errno 0
// expect output: powf(inf, 0x1.8p+0) = inf errno 0
// expect output: powf(inf, -0x1.8p+0) = 0x0p+0 errno 0
// expect output: powf(inf, 0x1.555554p-2) = inf errno 0
// expect output: powf(inf, 0x1.4p+3) = inf errno 0
// expect output: powf(inf, -0x1.4p+3) = 0x0p+0 errno 0
// expect output: powf(inf, 0x1.9p+6) = inf errno 0
// expect output: powf(inf, -0x1.2cp+7) = 0x0p+0 errno 0
// expect output: powf(inf, inf) = inf errno 0
// expect output: powf(inf, -inf) = 0x0p+0 errno 0
// expect output: powf(inf, nan) = nan errno 0
// expect output: powf(inf, 0x1p+24) = inf errno 0
// expect output: powf(inf, -0x1.8p+1) = 0x0p+0 errno 0
// expect output: powf(-inf, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-inf, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-inf, 0x1p+0) = -inf errno 0
// expect output: powf(-inf, -0x1p+0) = -0x0p+0 errno 0
// expect output: powf(-inf, 0x1p+1) = inf errno 0
// expect output: powf(-inf, -0x1p+1) = 0x0p+0 errno 0
// expect output: powf(-inf, 0x1p-1) = inf errno 0
// expect output: powf(-inf, 0x1.8p+0) = inf errno 0
// expect output: powf(-inf, -0x1.8p+0) = 0x0p+0 errno 0
// expect output: powf(-inf, 0x1.555554p-2) = inf errno 0
// expect output: powf(-inf, 0x1.4p+3) = inf errno 0
// expect output: powf(-inf, -0x1.4p+3) = 0x0p+0 errno 0
// expect output: powf(-inf, 0x1.9p+6) = inf errno 0
// expect output: powf(-inf, -0x1.2cp+7) = 0x0p+0 errno 0
// expect output: powf(-inf, inf) = inf errno 0
// expect output: powf(-inf, -inf) = 0x0p+0 errno 0
// expect output: powf(-inf, nan) = nan errno 0
// expect output: powf(-inf, 0x1p+24) = inf errno 0
// expect output: powf(-inf, -0x1.8p+1) = -0x0p+0 errno 0
// expect output: powf(nan, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(nan, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(nan, 0x1p+0) = nan errno 0
// expect output: powf(nan, -0x1p+0) = nan errno 0
// expect output: powf(nan, 0x1p+1) = nan errno 0
// expect output: powf(nan, -0x1p+1) = nan errno 0
// expect output: powf(nan, 0x1p-1) = nan errno 0
// expect output: powf(nan, 0x1.8p+0) = nan errno 0
// expect output: powf(nan, -0x1.8p+0) = nan errno 0
// expect output: powf(nan, 0x1.555554p-2) = nan errno 0
// expect output: powf(nan, 0x1.4p+3) = nan errno 0
// expect output: powf(nan, -0x1.4p+3) = nan errno 0
// expect output: powf(nan, 0x1.9p+6) = nan errno 0
// expect output: powf(nan, -0x1.2cp+7) = nan errno 0
// expect output: powf(nan, inf) = nan errno 0
// expect output: powf(nan, -inf) = nan errno 0
// expect output: powf(nan, nan) = nan errno 0
// expect output: powf(nan, 0x1p+24) = nan errno 0
// expect output: powf(nan, -0x1.8p+1) = nan errno 0
// expect output: powf(0x1.000002p+0, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.000002p+0, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.000002p+0, 0x1p+0) = 0x1.000002p+0 errno 0
// expect output: powf(0x1.000002p+0, -0x1p+0) = 0x1.fffffcp-1 errno 0
// expect output: powf(0x1.000002p+0, 0x1p+1) = 0x1.000004p+0 errno 0
// expect output: powf(0x1.000002p+0, -0x1p+1) = 0x1.fffff8p-1 errno 0
// expect output: powf(0x1.000002p+0, 0x1p-1) = 0x1p+0 errno 0
// expect output: powf(0x1.000002p+0, 0x1.8p+0) = 0x1.000004p+0 errno 0
// expect output: powf(0x1.000002p+0, -0x1.8p+0) = 0x1.fffffap-1 errno 0
// expect output: powf(0x1.000002p+0, 0x1.555554p-2) = 0x1p+0 errno 0
// expect output: powf(0x1.000002p+0, 0x1.4p+3) = 0x1.000014p+0 errno 0
// expect output: powf(0x1.000002p+0, -0x1.4p+3) = 0x1.ffffd8p-1 errno 0
// expect output: powf(0x1.000002p+0, 0x1.9p+6) = 0x1.0000c8p+0 errno 0
// expect output: powf(0x1.000002p+0, -0x1.2cp+7) = 0x1.fffda8p-1 errno 0
// expect output: powf(0x1.000002p+0, inf) = inf errno 0
// expect output: powf(0x1.000002p+0, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.000002p+0, nan) = nan errno 0
// expect output: powf(0x1.000002p+0, 0x1p+24) = 0x1.d8e648p+2 errno 0
// expect output: powf(0x1.000002p+0, -0x1.8p+1) = 0x1.fffff4p-1 errno 0
// expect output: powf(0x1.9p+6, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.9p+6, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(0x1.9p+6, 0x1p+0) = 0x1.9p+6 errno 0
// expect output: powf(0x1.9p+6, -0x1p+0) = 0x1.47ae14p-7 errno 0
// expect output: powf(0x1.9p+6, 0x1p+1) = 0x1.388p+13 errno 0
// expect output: powf(0x1.9p+6, -0x1p+1) = 0x1.a36e2ep-14 errno 0
// expect output: powf(0x1.9p+6, 0x1p-1) = 0x1.4p+3 errno 0
// expect output: powf(0x1.9p+6, 0x1.8p+0) = 0x1.f4p+9 errno 0
// expect output: powf(0x1.9p+6, -0x1.8p+0) = 0x1.0624dep-10 errno 0
// expect output: powf(0x1.9p+6, 0x1.555554p-2) = 0x1.290fc8p+2 errno 0
// expect output: powf(0x1.9p+6, 0x1.4p+3) = 0x1.5af1d8p+66 errno 0
// expect output: powf(0x1.9p+6, -0x1.4p+3) = 0x1.79ca1p-67 errno 0
// expect output: powf(0x1.9p+6, 0x1.9p+6) = inf errno 34
// expect output: powf(0x1.9p+6, -0x1.2cp+7) = 0x0p+0 errno 34
// expect output: powf(0x1.9p+6, inf) = inf errno 0
// expect output: powf(0x1.9p+6, -inf) = 0x0p+0 errno 0
// expect output: powf(0x1.9p+6, nan) = nan errno 0
// expect output: powf(0x1.9p+6, 0x1p+24) = inf errno 34
// expect output: powf(0x1.9p+6, -0x1.8p+1) = 0x1.0c6f7ap-20 errno 0
// expect output: powf(-0x1p-1, 0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p-1, -0x0p+0) = 0x1p+0 errno 0
// expect output: powf(-0x1p-1, 0x1p+0) = -0x1p-1 errno 0
// expect output: powf(-0x1p-1, -0x1p+0) = -0x1p+1 errno 0
// expect output: powf(-0x1p-1, 0x1p+1) = 0x1p-2 errno 0
// expect output: powf(-0x1p-1, -0x1p+1) = 0x1p+2 errno 0
// expect output: powf(-0x1p-1, 0x1p-1) = nan errno 33
// expect output: powf(-0x1p-1, 0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p-1, -0x1.8p+0) = nan errno 33
// expect output: powf(-0x1p-1, 0x1.555554p-2) = nan errno 33
// expect output: powf(-0x1p-1, 0x1.4p+3) = 0x1p-10 errno 0
// expect output: powf(-0x1p-1, -0x1.4p+3) = 0x1p+10 errno 0
// expect output: powf(-0x1p-1, 0x1.9p+6) = 0x1p-100 errno 0
// expect output: powf(-0x1p-1, -0x1.2cp+7) = inf errno 34
// expect output: powf(-0x1p-1, inf) = 0x0p+0 errno 0
// expect output: powf(-0x1p-1, -inf) = inf errno 0
// expect output: powf(-0x1p-1, nan) = nan errno 0
// expect output: powf(-0x1p-1, 0x1p+24) = 0x0p+0 errno 34
// expect output: powf(-0x1p-1, -0x1.8p+1) = -0x1p+3 errno 0
#include <errno.h>
#include <math.h>
#include <stdio.h>

typedef float (*Function1)(float);
typedef float (*Function2)(float, float);

static void PutFloat(float _value)
{
  if (isnan(_value))
  {
    printf("nan");
    return;
  }
  printf("%a", (double)_value);
}

static void Call1(const char* _name, Function1 _function, float _argument)
{
  errno = 0;
  const float result = _function(_argument);
  const int error = errno;
  printf("%s(", _name);
  PutFloat(_argument);
  printf(") = ");
  PutFloat(result);
  printf(" errno %d\n", error);
}

static void Call2(const char* _name, Function2 _function, float _left, float _right)
{
  errno = 0;
  const float result = _function(_left, _right);
  const int error = errno;
  printf("%s(", _name);
  PutFloat(_left);
  printf(", ");
  PutFloat(_right);
  printf(") = ");
  PutFloat(result);
  printf(" errno %d\n", error);
}

int main(void)
{
  Call1("expf", expf, 0.0f);
  Call1("expf", expf, -0.0f);
  Call1("expf", expf, 0x1p+0f);
  Call1("expf", expf, -0x1p+0f);
  Call1("expf", expf, 0x1p-1f);
  Call1("expf", expf, -0x1p-1f);
  Call1("expf", expf, 0x1p+1f);
  Call1("expf", expf, 0x1.4p+3f);
  Call1("expf", expf, -0x1.4p+3f);
  Call1("expf", expf, 0x1.9p+6f);
  Call1("expf", expf, 0x1p-149f);
  Call1("expf", expf, 0x1p-126f);
  Call1("expf", expf, 0x1.fffffep+127f);
  Call1("expf", expf, -0x1.fffffep+127f);
  Call1("expf", expf, INFINITY);
  Call1("expf", expf, -INFINITY);
  Call1("expf", expf, NAN);
  Call1("expf", expf, 0x1.99999ap-4f);
  Call1("expf", expf, 0x1.333334p-2f);
  Call1("expf", expf, 0x1.8p+0f);
  Call1("expf", expf, 0x1.6p+6f);
  Call1("expf", expf, 0x1.64p+6f);
  Call1("expf", expf, 0x1.62ccccp+6f);
  Call1("expf", expf, -0x1.5cp+6f);
  Call1("expf", expf, -0x1.ap+6f);
  Call1("expf", expf, -0x1.2cp+7f);
  Call1("expf", expf, 0x1.18p+4f);
  Call1("expf", expf, -0x1.18p+4f);
  Call1("expf", expf, 0x1.b7cdfep-34f);
  Call1("expf", expf, 0x1.fffffep-1f);
  Call1("expf", expf, 0x1.000002p+0f);
  Call1("expf", expf, 0x1.e240cap+16f);
  Call1("expf", expf, 0x1p+24f);
  Call1("expf", expf, -0x1.fff2e4p-1f);
  Call1("expf", expf, 0x1.880158p-128f);
  Call1("expf", expf, 0x1.666666p-1f);
  Call1("expf", expf, 0x1.6a09e6p+0f);
  Call1("exp2f", exp2f, 0.0f);
  Call1("exp2f", exp2f, -0.0f);
  Call1("exp2f", exp2f, 0x1p+0f);
  Call1("exp2f", exp2f, -0x1p+0f);
  Call1("exp2f", exp2f, 0x1p-1f);
  Call1("exp2f", exp2f, -0x1p-1f);
  Call1("exp2f", exp2f, 0x1p+1f);
  Call1("exp2f", exp2f, 0x1.4p+3f);
  Call1("exp2f", exp2f, -0x1.4p+3f);
  Call1("exp2f", exp2f, 0x1.9p+6f);
  Call1("exp2f", exp2f, -0x1.9p+6f);
  Call1("exp2f", exp2f, 0x1p-149f);
  Call1("exp2f", exp2f, 0x1p-126f);
  Call1("exp2f", exp2f, 0x1.fffffep+127f);
  Call1("exp2f", exp2f, -0x1.fffffep+127f);
  Call1("exp2f", exp2f, INFINITY);
  Call1("exp2f", exp2f, -INFINITY);
  Call1("exp2f", exp2f, NAN);
  Call1("exp2f", exp2f, 0x1.99999ap-4f);
  Call1("exp2f", exp2f, 0x1.333334p-2f);
  Call1("exp2f", exp2f, 0x1.8p+0f);
  Call1("exp2f", exp2f, 0x1.6p+6f);
  Call1("exp2f", exp2f, 0x1.64p+6f);
  Call1("exp2f", exp2f, 0x1.62ccccp+6f);
  Call1("exp2f", exp2f, -0x1.5cp+6f);
  Call1("exp2f", exp2f, -0x1.9cp+6f);
  Call1("exp2f", exp2f, -0x1.ap+6f);
  Call1("exp2f", exp2f, -0x1.2cp+7f);
  Call1("exp2f", exp2f, 0x1.18p+4f);
  Call1("exp2f", exp2f, -0x1.18p+4f);
  Call1("exp2f", exp2f, 0x1.b7cdfep-34f);
  Call1("exp2f", exp2f, 0x1.fffffep-1f);
  Call1("exp2f", exp2f, 0x1.000002p+0f);
  Call1("exp2f", exp2f, 0x1.e240cap+16f);
  Call1("exp2f", exp2f, 0x1p+24f);
  Call1("exp2f", exp2f, -0x1.fff2e4p-1f);
  Call1("exp2f", exp2f, 0x1.880158p-128f);
  Call1("exp2f", exp2f, 0x1.666666p-1f);
  Call1("exp2f", exp2f, 0x1.6a09e6p+0f);
  Call1("expm1f", expm1f, 0.0f);
  Call1("expm1f", expm1f, -0.0f);
  Call1("expm1f", expm1f, -0x1p+0f);
  Call1("expm1f", expm1f, 0x1p-1f);
  Call1("expm1f", expm1f, -0x1p-1f);
  Call1("expm1f", expm1f, 0x1p+1f);
  Call1("expm1f", expm1f, 0x1.4p+3f);
  Call1("expm1f", expm1f, -0x1.4p+3f);
  Call1("expm1f", expm1f, 0x1.9p+6f);
  Call1("expm1f", expm1f, -0x1.9p+6f);
  Call1("expm1f", expm1f, 0x1p-126f);
  Call1("expm1f", expm1f, 0x1.fffffep+127f);
  Call1("expm1f", expm1f, -0x1.fffffep+127f);
  Call1("expm1f", expm1f, INFINITY);
  Call1("expm1f", expm1f, -INFINITY);
  Call1("expm1f", expm1f, NAN);
  Call1("expm1f", expm1f, 0x1.99999ap-4f);
  Call1("expm1f", expm1f, 0x1.333334p-2f);
  Call1("expm1f", expm1f, 0x1.8p+0f);
  Call1("expm1f", expm1f, 0x1.6p+6f);
  Call1("expm1f", expm1f, 0x1.64p+6f);
  Call1("expm1f", expm1f, 0x1.62ccccp+6f);
  Call1("expm1f", expm1f, -0x1.5cp+6f);
  Call1("expm1f", expm1f, -0x1.9cp+6f);
  Call1("expm1f", expm1f, -0x1.ap+6f);
  Call1("expm1f", expm1f, -0x1.2cp+7f);
  Call1("expm1f", expm1f, 0x1.18p+4f);
  Call1("expm1f", expm1f, -0x1.18p+4f);
  Call1("expm1f", expm1f, 0x1.b7cdfep-34f);
  Call1("expm1f", expm1f, 0x1.e240cap+16f);
  Call1("expm1f", expm1f, 0x1p+24f);
  Call1("expm1f", expm1f, -0x1.fff2e4p-1f);
  Call1("expm1f", expm1f, 0x1.666666p-1f);
  Call1("expm1f", expm1f, 0x1.6a09e6p+0f);
  Call1("logf", logf, 0.0f);
  Call1("logf", logf, -0.0f);
  Call1("logf", logf, 0x1p+0f);
  Call1("logf", logf, -0x1p+0f);
  Call1("logf", logf, 0x1p-1f);
  Call1("logf", logf, -0x1p-1f);
  Call1("logf", logf, 0x1p+1f);
  Call1("logf", logf, 0x1.4p+3f);
  Call1("logf", logf, -0x1.4p+3f);
  Call1("logf", logf, 0x1.9p+6f);
  Call1("logf", logf, -0x1.9p+6f);
  Call1("logf", logf, 0x1p-149f);
  Call1("logf", logf, 0x1p-126f);
  Call1("logf", logf, 0x1.fffffep+127f);
  Call1("logf", logf, -0x1.fffffep+127f);
  Call1("logf", logf, INFINITY);
  Call1("logf", logf, -INFINITY);
  Call1("logf", logf, NAN);
  Call1("logf", logf, 0x1.99999ap-4f);
  Call1("logf", logf, 0x1.333334p-2f);
  Call1("logf", logf, 0x1.8p+0f);
  Call1("logf", logf, 0x1.6p+6f);
  Call1("logf", logf, 0x1.64p+6f);
  Call1("logf", logf, 0x1.62ccccp+6f);
  Call1("logf", logf, -0x1.5cp+6f);
  Call1("logf", logf, -0x1.9cp+6f);
  Call1("logf", logf, -0x1.ap+6f);
  Call1("logf", logf, -0x1.2cp+7f);
  Call1("logf", logf, 0x1.18p+4f);
  Call1("logf", logf, -0x1.18p+4f);
  Call1("logf", logf, 0x1.b7cdfep-34f);
  Call1("logf", logf, 0x1.fffffep-1f);
  Call1("logf", logf, 0x1.000002p+0f);
  Call1("logf", logf, 0x1.e240cap+16f);
  Call1("logf", logf, 0x1p+24f);
  Call1("logf", logf, -0x1.fff2e4p-1f);
  Call1("logf", logf, 0x1.880158p-128f);
  Call1("logf", logf, 0x1.666666p-1f);
  Call1("logf", logf, 0x1.6a09e6p+0f);
  Call1("log2f", log2f, 0.0f);
  Call1("log2f", log2f, -0.0f);
  Call1("log2f", log2f, 0x1p+0f);
  Call1("log2f", log2f, -0x1p+0f);
  Call1("log2f", log2f, 0x1p-1f);
  Call1("log2f", log2f, -0x1p-1f);
  Call1("log2f", log2f, 0x1p+1f);
  Call1("log2f", log2f, 0x1.4p+3f);
  Call1("log2f", log2f, -0x1.4p+3f);
  Call1("log2f", log2f, 0x1.9p+6f);
  Call1("log2f", log2f, -0x1.9p+6f);
  Call1("log2f", log2f, 0x1p-149f);
  Call1("log2f", log2f, 0x1p-126f);
  Call1("log2f", log2f, 0x1.fffffep+127f);
  Call1("log2f", log2f, -0x1.fffffep+127f);
  Call1("log2f", log2f, INFINITY);
  Call1("log2f", log2f, -INFINITY);
  Call1("log2f", log2f, NAN);
  Call1("log2f", log2f, 0x1.99999ap-4f);
  Call1("log2f", log2f, 0x1.333334p-2f);
  Call1("log2f", log2f, 0x1.8p+0f);
  Call1("log2f", log2f, 0x1.6p+6f);
  Call1("log2f", log2f, 0x1.64p+6f);
  Call1("log2f", log2f, 0x1.62ccccp+6f);
  Call1("log2f", log2f, -0x1.5cp+6f);
  Call1("log2f", log2f, -0x1.9cp+6f);
  Call1("log2f", log2f, -0x1.ap+6f);
  Call1("log2f", log2f, -0x1.2cp+7f);
  Call1("log2f", log2f, 0x1.18p+4f);
  Call1("log2f", log2f, -0x1.18p+4f);
  Call1("log2f", log2f, 0x1.b7cdfep-34f);
  Call1("log2f", log2f, 0x1.000002p+0f);
  Call1("log2f", log2f, 0x1.e240cap+16f);
  Call1("log2f", log2f, 0x1p+24f);
  Call1("log2f", log2f, -0x1.fff2e4p-1f);
  Call1("log2f", log2f, 0x1.880158p-128f);
  Call1("log2f", log2f, 0x1.666666p-1f);
  Call1("log2f", log2f, 0x1.6a09e6p+0f);
  Call1("log10f", log10f, 0.0f);
  Call1("log10f", log10f, -0.0f);
  Call1("log10f", log10f, 0x1p+0f);
  Call1("log10f", log10f, -0x1p+0f);
  Call1("log10f", log10f, 0x1p-1f);
  Call1("log10f", log10f, -0x1p-1f);
  Call1("log10f", log10f, 0x1p+1f);
  Call1("log10f", log10f, 0x1.4p+3f);
  Call1("log10f", log10f, -0x1.4p+3f);
  Call1("log10f", log10f, 0x1.9p+6f);
  Call1("log10f", log10f, -0x1.9p+6f);
  Call1("log10f", log10f, 0x1p-149f);
  Call1("log10f", log10f, 0x1p-126f);
  Call1("log10f", log10f, 0x1.fffffep+127f);
  Call1("log10f", log10f, -0x1.fffffep+127f);
  Call1("log10f", log10f, INFINITY);
  Call1("log10f", log10f, -INFINITY);
  Call1("log10f", log10f, NAN);
  Call1("log10f", log10f, 0x1.99999ap-4f);
  Call1("log10f", log10f, 0x1.333334p-2f);
  Call1("log10f", log10f, 0x1.8p+0f);
  Call1("log10f", log10f, 0x1.6p+6f);
  Call1("log10f", log10f, 0x1.64p+6f);
  Call1("log10f", log10f, 0x1.62ccccp+6f);
  Call1("log10f", log10f, -0x1.5cp+6f);
  Call1("log10f", log10f, -0x1.9cp+6f);
  Call1("log10f", log10f, -0x1.ap+6f);
  Call1("log10f", log10f, -0x1.2cp+7f);
  Call1("log10f", log10f, 0x1.18p+4f);
  Call1("log10f", log10f, -0x1.18p+4f);
  Call1("log10f", log10f, 0x1.b7cdfep-34f);
  Call1("log10f", log10f, 0x1.fffffep-1f);
  Call1("log10f", log10f, 0x1.000002p+0f);
  Call1("log10f", log10f, 0x1.e240cap+16f);
  Call1("log10f", log10f, 0x1p+24f);
  Call1("log10f", log10f, -0x1.fff2e4p-1f);
  Call1("log10f", log10f, 0x1.880158p-128f);
  Call1("log10f", log10f, 0x1.6a09e6p+0f);
  Call1("log1pf", log1pf, 0.0f);
  Call1("log1pf", log1pf, -0.0f);
  Call1("log1pf", log1pf, 0x1p+0f);
  Call1("log1pf", log1pf, -0x1p+0f);
  Call1("log1pf", log1pf, 0x1p-1f);
  Call1("log1pf", log1pf, -0x1p-1f);
  Call1("log1pf", log1pf, 0x1p+1f);
  Call1("log1pf", log1pf, 0x1.4p+3f);
  Call1("log1pf", log1pf, -0x1.4p+3f);
  Call1("log1pf", log1pf, 0x1.9p+6f);
  Call1("log1pf", log1pf, -0x1.9p+6f);
  Call1("log1pf", log1pf, 0x1p-126f);
  Call1("log1pf", log1pf, 0x1.fffffep+127f);
  Call1("log1pf", log1pf, -0x1.fffffep+127f);
  Call1("log1pf", log1pf, INFINITY);
  Call1("log1pf", log1pf, -INFINITY);
  Call1("log1pf", log1pf, NAN);
  Call1("log1pf", log1pf, 0x1.99999ap-4f);
  Call1("log1pf", log1pf, 0x1.333334p-2f);
  Call1("log1pf", log1pf, 0x1.8p+0f);
  Call1("log1pf", log1pf, 0x1.6p+6f);
  Call1("log1pf", log1pf, 0x1.64p+6f);
  Call1("log1pf", log1pf, 0x1.62ccccp+6f);
  Call1("log1pf", log1pf, -0x1.5cp+6f);
  Call1("log1pf", log1pf, -0x1.9cp+6f);
  Call1("log1pf", log1pf, -0x1.ap+6f);
  Call1("log1pf", log1pf, -0x1.2cp+7f);
  Call1("log1pf", log1pf, 0x1.18p+4f);
  Call1("log1pf", log1pf, -0x1.18p+4f);
  Call1("log1pf", log1pf, 0x1.b7cdfep-34f);
  Call1("log1pf", log1pf, 0x1.000002p+0f);
  Call1("log1pf", log1pf, 0x1.e240cap+16f);
  Call1("log1pf", log1pf, 0x1p+24f);
  Call1("log1pf", log1pf, -0x1.fff2e4p-1f);
  Call1("log1pf", log1pf, 0x1.666666p-1f);
  Call1("log1pf", log1pf, 0x1.6a09e6p+0f);
  Call1("sinhf", sinhf, 0.0f);
  Call1("sinhf", sinhf, -0.0f);
  Call1("sinhf", sinhf, 0x1p+0f);
  Call1("sinhf", sinhf, -0x1p+0f);
  Call1("sinhf", sinhf, 0x1p-1f);
  Call1("sinhf", sinhf, -0x1p-1f);
  Call1("sinhf", sinhf, 0x1p+1f);
  Call1("sinhf", sinhf, 0x1.4p+3f);
  Call1("sinhf", sinhf, -0x1.4p+3f);
  Call1("sinhf", sinhf, 0x1.9p+6f);
  Call1("sinhf", sinhf, -0x1.9p+6f);
  Call1("sinhf", sinhf, 0x1p-126f);
  Call1("sinhf", sinhf, 0x1.fffffep+127f);
  Call1("sinhf", sinhf, -0x1.fffffep+127f);
  Call1("sinhf", sinhf, INFINITY);
  Call1("sinhf", sinhf, -INFINITY);
  Call1("sinhf", sinhf, NAN);
  Call1("sinhf", sinhf, 0x1.99999ap-4f);
  Call1("sinhf", sinhf, 0x1.333334p-2f);
  Call1("sinhf", sinhf, 0x1.8p+0f);
  Call1("sinhf", sinhf, 0x1.6p+6f);
  Call1("sinhf", sinhf, 0x1.64p+6f);
  Call1("sinhf", sinhf, 0x1.62ccccp+6f);
  Call1("sinhf", sinhf, -0x1.5cp+6f);
  Call1("sinhf", sinhf, -0x1.9cp+6f);
  Call1("sinhf", sinhf, -0x1.ap+6f);
  Call1("sinhf", sinhf, -0x1.2cp+7f);
  Call1("sinhf", sinhf, 0x1.18p+4f);
  Call1("sinhf", sinhf, -0x1.18p+4f);
  Call1("sinhf", sinhf, 0x1.b7cdfep-34f);
  Call1("sinhf", sinhf, 0x1.000002p+0f);
  Call1("sinhf", sinhf, 0x1.e240cap+16f);
  Call1("sinhf", sinhf, 0x1p+24f);
  Call1("sinhf", sinhf, -0x1.fff2e4p-1f);
  Call1("sinhf", sinhf, 0x1.666666p-1f);
  Call1("coshf", coshf, 0.0f);
  Call1("coshf", coshf, -0.0f);
  Call1("coshf", coshf, 0x1p-1f);
  Call1("coshf", coshf, -0x1p-1f);
  Call1("coshf", coshf, 0x1.9p+6f);
  Call1("coshf", coshf, -0x1.9p+6f);
  Call1("coshf", coshf, 0x1p-149f);
  Call1("coshf", coshf, 0x1p-126f);
  Call1("coshf", coshf, 0x1.fffffep+127f);
  Call1("coshf", coshf, -0x1.fffffep+127f);
  Call1("coshf", coshf, INFINITY);
  Call1("coshf", coshf, -INFINITY);
  Call1("coshf", coshf, NAN);
  Call1("coshf", coshf, 0x1.99999ap-4f);
  Call1("coshf", coshf, 0x1.333334p-2f);
  Call1("coshf", coshf, 0x1.8p+0f);
  Call1("coshf", coshf, 0x1.6p+6f);
  Call1("coshf", coshf, 0x1.64p+6f);
  Call1("coshf", coshf, 0x1.62ccccp+6f);
  Call1("coshf", coshf, -0x1.5cp+6f);
  Call1("coshf", coshf, -0x1.9cp+6f);
  Call1("coshf", coshf, -0x1.ap+6f);
  Call1("coshf", coshf, -0x1.2cp+7f);
  Call1("coshf", coshf, 0x1.18p+4f);
  Call1("coshf", coshf, -0x1.18p+4f);
  Call1("coshf", coshf, 0x1.b7cdfep-34f);
  Call1("coshf", coshf, 0x1.fffffep-1f);
  Call1("coshf", coshf, 0x1.000002p+0f);
  Call1("coshf", coshf, 0x1.e240cap+16f);
  Call1("coshf", coshf, 0x1p+24f);
  Call1("coshf", coshf, 0x1.880158p-128f);
  Call1("coshf", coshf, 0x1.666666p-1f);
  Call1("coshf", coshf, 0x1.6a09e6p+0f);
  Call1("tanhf", tanhf, 0.0f);
  Call1("tanhf", tanhf, -0.0f);
  Call1("tanhf", tanhf, 0x1p+0f);
  Call1("tanhf", tanhf, -0x1p+0f);
  Call1("tanhf", tanhf, 0x1p-1f);
  Call1("tanhf", tanhf, -0x1p-1f);
  Call1("tanhf", tanhf, 0x1p+1f);
  Call1("tanhf", tanhf, 0x1.4p+3f);
  Call1("tanhf", tanhf, -0x1.4p+3f);
  Call1("tanhf", tanhf, 0x1.9p+6f);
  Call1("tanhf", tanhf, -0x1.9p+6f);
  Call1("tanhf", tanhf, 0x1p-126f);
  Call1("tanhf", tanhf, 0x1.fffffep+127f);
  Call1("tanhf", tanhf, -0x1.fffffep+127f);
  Call1("tanhf", tanhf, INFINITY);
  Call1("tanhf", tanhf, -INFINITY);
  Call1("tanhf", tanhf, NAN);
  Call1("tanhf", tanhf, 0x1.99999ap-4f);
  Call1("tanhf", tanhf, 0x1.8p+0f);
  Call1("tanhf", tanhf, 0x1.6p+6f);
  Call1("tanhf", tanhf, 0x1.64p+6f);
  Call1("tanhf", tanhf, 0x1.62ccccp+6f);
  Call1("tanhf", tanhf, -0x1.5cp+6f);
  Call1("tanhf", tanhf, -0x1.9cp+6f);
  Call1("tanhf", tanhf, -0x1.ap+6f);
  Call1("tanhf", tanhf, -0x1.2cp+7f);
  Call1("tanhf", tanhf, 0x1.18p+4f);
  Call1("tanhf", tanhf, -0x1.18p+4f);
  Call1("tanhf", tanhf, 0x1.b7cdfep-34f);
  Call1("tanhf", tanhf, 0x1.fffffep-1f);
  Call1("tanhf", tanhf, 0x1.000002p+0f);
  Call1("tanhf", tanhf, 0x1.e240cap+16f);
  Call1("tanhf", tanhf, 0x1p+24f);
  Call1("tanhf", tanhf, 0x1.6a09e6p+0f);
  Call1("asinhf", asinhf, 0.0f);
  Call1("asinhf", asinhf, -0.0f);
  Call1("asinhf", asinhf, 0x1p+0f);
  Call1("asinhf", asinhf, -0x1p+0f);
  Call1("asinhf", asinhf, 0x1p+1f);
  Call1("asinhf", asinhf, 0x1.9p+6f);
  Call1("asinhf", asinhf, -0x1.9p+6f);
  Call1("asinhf", asinhf, 0x1p-126f);
  Call1("asinhf", asinhf, 0x1.fffffep+127f);
  Call1("asinhf", asinhf, -0x1.fffffep+127f);
  Call1("asinhf", asinhf, INFINITY);
  Call1("asinhf", asinhf, -INFINITY);
  Call1("asinhf", asinhf, NAN);
  Call1("asinhf", asinhf, 0x1.99999ap-4f);
  Call1("asinhf", asinhf, 0x1.333334p-2f);
  Call1("asinhf", asinhf, 0x1.8p+0f);
  Call1("asinhf", asinhf, 0x1.64p+6f);
  Call1("asinhf", asinhf, 0x1.62ccccp+6f);
  Call1("asinhf", asinhf, -0x1.5cp+6f);
  Call1("asinhf", asinhf, -0x1.9cp+6f);
  Call1("asinhf", asinhf, -0x1.ap+6f);
  Call1("asinhf", asinhf, -0x1.2cp+7f);
  Call1("asinhf", asinhf, 0x1.18p+4f);
  Call1("asinhf", asinhf, -0x1.18p+4f);
  Call1("asinhf", asinhf, 0x1.b7cdfep-34f);
  Call1("asinhf", asinhf, 0x1.fffffep-1f);
  Call1("asinhf", asinhf, 0x1.000002p+0f);
  Call1("asinhf", asinhf, 0x1.e240cap+16f);
  Call1("asinhf", asinhf, 0x1p+24f);
  Call1("asinhf", asinhf, -0x1.fff2e4p-1f);
  Call1("asinhf", asinhf, 0x1.666666p-1f);
  Call1("asinhf", asinhf, 0x1.6a09e6p+0f);
  Call1("acoshf", acoshf, 0.0f);
  Call1("acoshf", acoshf, -0.0f);
  Call1("acoshf", acoshf, 0x1p+0f);
  Call1("acoshf", acoshf, -0x1p+0f);
  Call1("acoshf", acoshf, 0x1p-1f);
  Call1("acoshf", acoshf, -0x1p-1f);
  Call1("acoshf", acoshf, 0x1p+1f);
  Call1("acoshf", acoshf, 0x1.4p+3f);
  Call1("acoshf", acoshf, -0x1.4p+3f);
  Call1("acoshf", acoshf, 0x1.9p+6f);
  Call1("acoshf", acoshf, -0x1.9p+6f);
  Call1("acoshf", acoshf, 0x1p-149f);
  Call1("acoshf", acoshf, 0x1p-126f);
  Call1("acoshf", acoshf, 0x1.fffffep+127f);
  Call1("acoshf", acoshf, -0x1.fffffep+127f);
  Call1("acoshf", acoshf, INFINITY);
  Call1("acoshf", acoshf, -INFINITY);
  Call1("acoshf", acoshf, NAN);
  Call1("acoshf", acoshf, 0x1.99999ap-4f);
  Call1("acoshf", acoshf, 0x1.333334p-2f);
  Call1("acoshf", acoshf, 0x1.6p+6f);
  Call1("acoshf", acoshf, 0x1.64p+6f);
  Call1("acoshf", acoshf, 0x1.62ccccp+6f);
  Call1("acoshf", acoshf, -0x1.5cp+6f);
  Call1("acoshf", acoshf, -0x1.9cp+6f);
  Call1("acoshf", acoshf, -0x1.ap+6f);
  Call1("acoshf", acoshf, -0x1.2cp+7f);
  Call1("acoshf", acoshf, 0x1.18p+4f);
  Call1("acoshf", acoshf, -0x1.18p+4f);
  Call1("acoshf", acoshf, 0x1.b7cdfep-34f);
  Call1("acoshf", acoshf, 0x1.fffffep-1f);
  Call1("acoshf", acoshf, 0x1.e240cap+16f);
  Call1("acoshf", acoshf, 0x1p+24f);
  Call1("acoshf", acoshf, -0x1.fff2e4p-1f);
  Call1("acoshf", acoshf, 0x1.880158p-128f);
  Call1("acoshf", acoshf, 0x1.666666p-1f);
  Call1("atanhf", atanhf, 0.0f);
  Call1("atanhf", atanhf, -0.0f);
  Call1("atanhf", atanhf, 0x1p+0f);
  Call1("atanhf", atanhf, -0x1p+0f);
  Call1("atanhf", atanhf, 0x1p-1f);
  Call1("atanhf", atanhf, -0x1p-1f);
  Call1("atanhf", atanhf, 0x1p+1f);
  Call1("atanhf", atanhf, 0x1.4p+3f);
  Call1("atanhf", atanhf, -0x1.4p+3f);
  Call1("atanhf", atanhf, 0x1.9p+6f);
  Call1("atanhf", atanhf, -0x1.9p+6f);
  Call1("atanhf", atanhf, 0x1p-126f);
  Call1("atanhf", atanhf, 0x1.fffffep+127f);
  Call1("atanhf", atanhf, -0x1.fffffep+127f);
  Call1("atanhf", atanhf, INFINITY);
  Call1("atanhf", atanhf, -INFINITY);
  Call1("atanhf", atanhf, NAN);
  Call1("atanhf", atanhf, 0x1.333334p-2f);
  Call1("atanhf", atanhf, 0x1.8p+0f);
  Call1("atanhf", atanhf, 0x1.6p+6f);
  Call1("atanhf", atanhf, 0x1.64p+6f);
  Call1("atanhf", atanhf, 0x1.62ccccp+6f);
  Call1("atanhf", atanhf, -0x1.5cp+6f);
  Call1("atanhf", atanhf, -0x1.9cp+6f);
  Call1("atanhf", atanhf, -0x1.ap+6f);
  Call1("atanhf", atanhf, -0x1.2cp+7f);
  Call1("atanhf", atanhf, 0x1.18p+4f);
  Call1("atanhf", atanhf, -0x1.18p+4f);
  Call1("atanhf", atanhf, 0x1.b7cdfep-34f);
  Call1("atanhf", atanhf, 0x1.fffffep-1f);
  Call1("atanhf", atanhf, 0x1.000002p+0f);
  Call1("atanhf", atanhf, 0x1.e240cap+16f);
  Call1("atanhf", atanhf, 0x1p+24f);
  Call1("atanhf", atanhf, -0x1.fff2e4p-1f);
  Call1("atanhf", atanhf, 0x1.666666p-1f);
  Call1("atanhf", atanhf, 0x1.6a09e6p+0f);
  Call1("cbrtf", cbrtf, 0.0f);
  Call1("cbrtf", cbrtf, -0.0f);
  Call1("cbrtf", cbrtf, 0x1p+0f);
  Call1("cbrtf", cbrtf, -0x1p+0f);
  Call1("cbrtf", cbrtf, 0x1p-1f);
  Call1("cbrtf", cbrtf, -0x1p-1f);
  Call1("cbrtf", cbrtf, 0x1p+1f);
  Call1("cbrtf", cbrtf, 0x1.4p+3f);
  Call1("cbrtf", cbrtf, -0x1.4p+3f);
  Call1("cbrtf", cbrtf, 0x1.9p+6f);
  Call1("cbrtf", cbrtf, -0x1.9p+6f);
  Call1("cbrtf", cbrtf, 0x1p-149f);
  Call1("cbrtf", cbrtf, 0x1p-126f);
  Call1("cbrtf", cbrtf, 0x1.fffffep+127f);
  Call1("cbrtf", cbrtf, -0x1.fffffep+127f);
  Call1("cbrtf", cbrtf, INFINITY);
  Call1("cbrtf", cbrtf, -INFINITY);
  Call1("cbrtf", cbrtf, NAN);
  Call1("cbrtf", cbrtf, 0x1.99999ap-4f);
  Call1("cbrtf", cbrtf, 0x1.333334p-2f);
  Call1("cbrtf", cbrtf, 0x1.8p+0f);
  Call1("cbrtf", cbrtf, 0x1.6p+6f);
  Call1("cbrtf", cbrtf, 0x1.64p+6f);
  Call1("cbrtf", cbrtf, 0x1.62ccccp+6f);
  Call1("cbrtf", cbrtf, -0x1.9cp+6f);
  Call1("cbrtf", cbrtf, -0x1.ap+6f);
  Call1("cbrtf", cbrtf, -0x1.2cp+7f);
  Call1("cbrtf", cbrtf, 0x1.b7cdfep-34f);
  Call1("cbrtf", cbrtf, 0x1.fffffep-1f);
  Call1("cbrtf", cbrtf, 0x1.000002p+0f);
  Call1("cbrtf", cbrtf, 0x1.e240cap+16f);
  Call1("cbrtf", cbrtf, 0x1p+24f);
  Call1("cbrtf", cbrtf, 0x1.880158p-128f);
  Call1("cbrtf", cbrtf, 0x1.666666p-1f);
  Call1("cbrtf", cbrtf, 0x1.6a09e6p+0f);
  Call2("hypotf", hypotf, 0x1.8p+1f, 0x1p+2f);
  Call2("hypotf", hypotf, -0x1.8p+1f, 0x1p+2f);
  Call2("hypotf", hypotf, 0.0f, 0.0f);
  Call2("hypotf", hypotf, 0.0f, -0x1.4p+2f);
  Call2("hypotf", hypotf, 0x1p-149f, 0.0f);
  Call2("hypotf", hypotf, 0x1.93e594p+99f, 0x1.93e594p+99f);
  Call2("hypotf", hypotf, 0x1.c363ccp+127f, 0x1.c363ccp+127f);
  Call2("hypotf", hypotf, INFINITY, NAN);
  Call2("hypotf", hypotf, NAN, -INFINITY);
  Call2("hypotf", hypotf, NAN, 0x1p+0f);
  Call2("hypotf", hypotf, 0x1p+0f, NAN);
  Call2("hypotf", hypotf, -INFINITY, 0x1p+1f);
  Call2("hypotf", hypotf, 0x1.8p+0f, 0x1.4p+1f);
  Call2("hypotf", hypotf, 0x1.99999ap-4f, 0x1.99999ap-3f);
  Call2("hypotf", hypotf, 0x1.81cd6cp+13f, 0x1.426fe8p-10f);
  Call2("hypotf", hypotf, 0x1.79ca1p-67f, 0x1.79ca1p-67f);
  Call2("hypotf", hypotf, 0x1p+0f, 0x1.5798eep-27f);
  Call2("hypotf", hypotf, 0x1.0624dep-10f, 0x1.0624dep-10f);
  Call2("powf", powf, 0.0f, 0.0f);
  Call2("powf", powf, 0.0f, -0.0f);
  Call2("powf", powf, 0.0f, 0x1p+0f);
  Call2("powf", powf, 0.0f, -0x1p+0f);
  Call2("powf", powf, 0.0f, 0x1p+1f);
  Call2("powf", powf, 0.0f, -0x1p+1f);
  Call2("powf", powf, 0.0f, 0x1p-1f);
  Call2("powf", powf, 0.0f, 0x1.8p+0f);
  Call2("powf", powf, 0.0f, -0x1.8p+0f);
  Call2("powf", powf, 0.0f, 0x1.555554p-2f);
  Call2("powf", powf, 0.0f, 0x1.4p+3f);
  Call2("powf", powf, 0.0f, -0x1.4p+3f);
  Call2("powf", powf, 0.0f, 0x1.9p+6f);
  Call2("powf", powf, 0.0f, -0x1.2cp+7f);
  Call2("powf", powf, 0.0f, INFINITY);
  Call2("powf", powf, 0.0f, -INFINITY);
  Call2("powf", powf, 0.0f, NAN);
  Call2("powf", powf, 0.0f, 0x1p+24f);
  Call2("powf", powf, 0.0f, -0x1.8p+1f);
  Call2("powf", powf, -0.0f, 0.0f);
  Call2("powf", powf, -0.0f, -0.0f);
  Call2("powf", powf, -0.0f, 0x1p+0f);
  Call2("powf", powf, -0.0f, -0x1p+0f);
  Call2("powf", powf, -0.0f, 0x1p+1f);
  Call2("powf", powf, -0.0f, -0x1p+1f);
  Call2("powf", powf, -0.0f, 0x1p-1f);
  Call2("powf", powf, -0.0f, 0x1.8p+0f);
  Call2("powf", powf, -0.0f, -0x1.8p+0f);
  Call2("powf", powf, -0.0f, 0x1.555554p-2f);
  Call2("powf", powf, -0.0f, 0x1.4p+3f);
  Call2("powf", powf, -0.0f, -0x1.4p+3f);
  Call2("powf", powf, -0.0f, 0x1.9p+6f);
  Call2("powf", powf, -0.0f, -0x1.2cp+7f);
  Call2("powf", powf, -0.0f, INFINITY);
  Call2("powf", powf, -0.0f, -INFINITY);
  Call2("powf", powf, -0.0f, NAN);
  Call2("powf", powf, -0.0f, 0x1p+24f);
  Call2("powf", powf, -0.0f, -0x1.8p+1f);
  Call2("powf", powf, 0x1p+0f, 0.0f);
  Call2("powf", powf, 0x1p+0f, -0.0f);
  Call2("powf", powf, 0x1p+0f, 0x1p+0f);
  Call2("powf", powf, 0x1p+0f, -0x1p+0f);
  Call2("powf", powf, 0x1p+0f, 0x1p+1f);
  Call2("powf", powf, 0x1p+0f, -0x1p+1f);
  Call2("powf", powf, 0x1p+0f, 0x1p-1f);
  Call2("powf", powf, 0x1p+0f, 0x1.8p+0f);
  Call2("powf", powf, 0x1p+0f, -0x1.8p+0f);
  Call2("powf", powf, 0x1p+0f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1p+0f, 0x1.4p+3f);
  Call2("powf", powf, 0x1p+0f, -0x1.4p+3f);
  Call2("powf", powf, 0x1p+0f, 0x1.9p+6f);
  Call2("powf", powf, 0x1p+0f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1p+0f, INFINITY);
  Call2("powf", powf, 0x1p+0f, -INFINITY);
  Call2("powf", powf, 0x1p+0f, NAN);
  Call2("powf", powf, 0x1p+0f, 0x1p+24f);
  Call2("powf", powf, 0x1p+0f, -0x1.8p+1f);
  Call2("powf", powf, -0x1p+0f, 0.0f);
  Call2("powf", powf, -0x1p+0f, -0.0f);
  Call2("powf", powf, -0x1p+0f, 0x1p+0f);
  Call2("powf", powf, -0x1p+0f, -0x1p+0f);
  Call2("powf", powf, -0x1p+0f, 0x1p+1f);
  Call2("powf", powf, -0x1p+0f, -0x1p+1f);
  Call2("powf", powf, -0x1p+0f, 0x1p-1f);
  Call2("powf", powf, -0x1p+0f, 0x1.8p+0f);
  Call2("powf", powf, -0x1p+0f, -0x1.8p+0f);
  Call2("powf", powf, -0x1p+0f, 0x1.555554p-2f);
  Call2("powf", powf, -0x1p+0f, 0x1.4p+3f);
  Call2("powf", powf, -0x1p+0f, -0x1.4p+3f);
  Call2("powf", powf, -0x1p+0f, 0x1.9p+6f);
  Call2("powf", powf, -0x1p+0f, -0x1.2cp+7f);
  Call2("powf", powf, -0x1p+0f, INFINITY);
  Call2("powf", powf, -0x1p+0f, -INFINITY);
  Call2("powf", powf, -0x1p+0f, NAN);
  Call2("powf", powf, -0x1p+0f, 0x1p+24f);
  Call2("powf", powf, -0x1p+0f, -0x1.8p+1f);
  Call2("powf", powf, 0x1p-1f, 0.0f);
  Call2("powf", powf, 0x1p-1f, -0.0f);
  Call2("powf", powf, 0x1p-1f, 0x1p+0f);
  Call2("powf", powf, 0x1p-1f, -0x1p+0f);
  Call2("powf", powf, 0x1p-1f, 0x1p+1f);
  Call2("powf", powf, 0x1p-1f, -0x1p+1f);
  Call2("powf", powf, 0x1p-1f, 0x1p-1f);
  Call2("powf", powf, 0x1p-1f, 0x1.8p+0f);
  Call2("powf", powf, 0x1p-1f, -0x1.8p+0f);
  Call2("powf", powf, 0x1p-1f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1p-1f, 0x1.4p+3f);
  Call2("powf", powf, 0x1p-1f, -0x1.4p+3f);
  Call2("powf", powf, 0x1p-1f, 0x1.9p+6f);
  Call2("powf", powf, 0x1p-1f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1p-1f, INFINITY);
  Call2("powf", powf, 0x1p-1f, -INFINITY);
  Call2("powf", powf, 0x1p-1f, NAN);
  Call2("powf", powf, 0x1p-1f, 0x1p+24f);
  Call2("powf", powf, 0x1p-1f, -0x1.8p+1f);
  Call2("powf", powf, 0x1p+1f, 0.0f);
  Call2("powf", powf, 0x1p+1f, -0.0f);
  Call2("powf", powf, 0x1p+1f, 0x1p+0f);
  Call2("powf", powf, 0x1p+1f, -0x1p+0f);
  Call2("powf", powf, 0x1p+1f, 0x1p+1f);
  Call2("powf", powf, 0x1p+1f, -0x1p+1f);
  Call2("powf", powf, 0x1p+1f, 0x1p-1f);
  Call2("powf", powf, 0x1p+1f, 0x1.8p+0f);
  Call2("powf", powf, 0x1p+1f, -0x1.8p+0f);
  Call2("powf", powf, 0x1p+1f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1p+1f, 0x1.4p+3f);
  Call2("powf", powf, 0x1p+1f, -0x1.4p+3f);
  Call2("powf", powf, 0x1p+1f, 0x1.9p+6f);
  Call2("powf", powf, 0x1p+1f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1p+1f, INFINITY);
  Call2("powf", powf, 0x1p+1f, -INFINITY);
  Call2("powf", powf, 0x1p+1f, NAN);
  Call2("powf", powf, 0x1p+1f, 0x1p+24f);
  Call2("powf", powf, 0x1p+1f, -0x1.8p+1f);
  Call2("powf", powf, -0x1p+1f, 0.0f);
  Call2("powf", powf, -0x1p+1f, -0.0f);
  Call2("powf", powf, -0x1p+1f, 0x1p+0f);
  Call2("powf", powf, -0x1p+1f, -0x1p+0f);
  Call2("powf", powf, -0x1p+1f, 0x1p+1f);
  Call2("powf", powf, -0x1p+1f, -0x1p+1f);
  Call2("powf", powf, -0x1p+1f, 0x1p-1f);
  Call2("powf", powf, -0x1p+1f, 0x1.8p+0f);
  Call2("powf", powf, -0x1p+1f, -0x1.8p+0f);
  Call2("powf", powf, -0x1p+1f, 0x1.555554p-2f);
  Call2("powf", powf, -0x1p+1f, 0x1.4p+3f);
  Call2("powf", powf, -0x1p+1f, -0x1.4p+3f);
  Call2("powf", powf, -0x1p+1f, 0x1.9p+6f);
  Call2("powf", powf, -0x1p+1f, -0x1.2cp+7f);
  Call2("powf", powf, -0x1p+1f, INFINITY);
  Call2("powf", powf, -0x1p+1f, -INFINITY);
  Call2("powf", powf, -0x1p+1f, NAN);
  Call2("powf", powf, -0x1p+1f, 0x1p+24f);
  Call2("powf", powf, -0x1p+1f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.8p+1f, 0.0f);
  Call2("powf", powf, 0x1.8p+1f, -0.0f);
  Call2("powf", powf, 0x1.8p+1f, 0x1p+0f);
  Call2("powf", powf, 0x1.8p+1f, -0x1p+0f);
  Call2("powf", powf, 0x1.8p+1f, 0x1p+1f);
  Call2("powf", powf, 0x1.8p+1f, -0x1p+1f);
  Call2("powf", powf, 0x1.8p+1f, 0x1p-1f);
  Call2("powf", powf, 0x1.8p+1f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.8p+1f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.8p+1f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.8p+1f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.8p+1f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.8p+1f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.8p+1f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.8p+1f, INFINITY);
  Call2("powf", powf, 0x1.8p+1f, -INFINITY);
  Call2("powf", powf, 0x1.8p+1f, NAN);
  Call2("powf", powf, 0x1.8p+1f, 0x1p+24f);
  Call2("powf", powf, 0x1.8p+1f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.4p+3f, 0.0f);
  Call2("powf", powf, 0x1.4p+3f, -0.0f);
  Call2("powf", powf, 0x1.4p+3f, 0x1p+0f);
  Call2("powf", powf, 0x1.4p+3f, -0x1p+0f);
  Call2("powf", powf, 0x1.4p+3f, 0x1p+1f);
  Call2("powf", powf, 0x1.4p+3f, -0x1p+1f);
  Call2("powf", powf, 0x1.4p+3f, 0x1p-1f);
  Call2("powf", powf, 0x1.4p+3f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.4p+3f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.4p+3f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.4p+3f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.4p+3f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.4p+3f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.4p+3f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.4p+3f, INFINITY);
  Call2("powf", powf, 0x1.4p+3f, -INFINITY);
  Call2("powf", powf, 0x1.4p+3f, NAN);
  Call2("powf", powf, 0x1.4p+3f, 0x1p+24f);
  Call2("powf", powf, 0x1.4p+3f, -0x1.8p+1f);
  Call2("powf", powf, -0x1p+3f, 0.0f);
  Call2("powf", powf, -0x1p+3f, -0.0f);
  Call2("powf", powf, -0x1p+3f, 0x1p+0f);
  Call2("powf", powf, -0x1p+3f, -0x1p+0f);
  Call2("powf", powf, -0x1p+3f, 0x1p+1f);
  Call2("powf", powf, -0x1p+3f, -0x1p+1f);
  Call2("powf", powf, -0x1p+3f, 0x1p-1f);
  Call2("powf", powf, -0x1p+3f, 0x1.8p+0f);
  Call2("powf", powf, -0x1p+3f, -0x1.8p+0f);
  Call2("powf", powf, -0x1p+3f, 0x1.555554p-2f);
  Call2("powf", powf, -0x1p+3f, 0x1.4p+3f);
  Call2("powf", powf, -0x1p+3f, -0x1.4p+3f);
  Call2("powf", powf, -0x1p+3f, 0x1.9p+6f);
  Call2("powf", powf, -0x1p+3f, -0x1.2cp+7f);
  Call2("powf", powf, -0x1p+3f, INFINITY);
  Call2("powf", powf, -0x1p+3f, -INFINITY);
  Call2("powf", powf, -0x1p+3f, NAN);
  Call2("powf", powf, -0x1p+3f, 0x1p+24f);
  Call2("powf", powf, -0x1p+3f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.99999ap-4f, 0.0f);
  Call2("powf", powf, 0x1.99999ap-4f, -0.0f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1p+0f);
  Call2("powf", powf, 0x1.99999ap-4f, -0x1p+0f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1p+1f);
  Call2("powf", powf, 0x1.99999ap-4f, -0x1p+1f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1p-1f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.99999ap-4f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.99999ap-4f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.99999ap-4f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.99999ap-4f, INFINITY);
  Call2("powf", powf, 0x1.99999ap-4f, -INFINITY);
  Call2("powf", powf, 0x1.99999ap-4f, NAN);
  Call2("powf", powf, 0x1.99999ap-4f, 0x1p+24f);
  Call2("powf", powf, 0x1.99999ap-4f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.001p+12f, 0.0f);
  Call2("powf", powf, 0x1.001p+12f, -0.0f);
  Call2("powf", powf, 0x1.001p+12f, 0x1p+0f);
  Call2("powf", powf, 0x1.001p+12f, -0x1p+0f);
  Call2("powf", powf, 0x1.001p+12f, -0x1p+1f);
  Call2("powf", powf, 0x1.001p+12f, 0x1p-1f);
  Call2("powf", powf, 0x1.001p+12f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.001p+12f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.001p+12f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.001p+12f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.001p+12f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.001p+12f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.001p+12f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.001p+12f, INFINITY);
  Call2("powf", powf, 0x1.001p+12f, -INFINITY);
  Call2("powf", powf, 0x1.001p+12f, NAN);
  Call2("powf", powf, 0x1.001p+12f, 0x1p+24f);
  Call2("powf", powf, 0x1.001p+12f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.5d39p+16f, 0.0f);
  Call2("powf", powf, 0x1.5d39p+16f, -0.0f);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1p+0f);
  Call2("powf", powf, 0x1.5d39p+16f, -0x1p+0f);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1p+1f);
  Call2("powf", powf, 0x1.5d39p+16f, -0x1p+1f);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1p-1f);
  Call2("powf", powf, 0x1.5d39p+16f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.5d39p+16f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.5d39p+16f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.5d39p+16f, INFINITY);
  Call2("powf", powf, 0x1.5d39p+16f, -INFINITY);
  Call2("powf", powf, 0x1.5d39p+16f, NAN);
  Call2("powf", powf, 0x1.5d39p+16f, 0x1p+24f);
  Call2("powf", powf, 0x1.5d39p+16f, -0x1.8p+1f);
  Call2("powf", powf, 0x1p-149f, 0.0f);
  Call2("powf", powf, 0x1p-149f, -0.0f);
  Call2("powf", powf, 0x1p-149f, 0x1p+0f);
  Call2("powf", powf, 0x1p-149f, -0x1p+0f);
  Call2("powf", powf, 0x1p-149f, 0x1p+1f);
  Call2("powf", powf, 0x1p-149f, -0x1p+1f);
  Call2("powf", powf, 0x1p-149f, 0x1p-1f);
  Call2("powf", powf, 0x1p-149f, 0x1.8p+0f);
  Call2("powf", powf, 0x1p-149f, -0x1.8p+0f);
  Call2("powf", powf, 0x1p-149f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1p-149f, 0x1.4p+3f);
  Call2("powf", powf, 0x1p-149f, -0x1.4p+3f);
  Call2("powf", powf, 0x1p-149f, 0x1.9p+6f);
  Call2("powf", powf, 0x1p-149f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1p-149f, INFINITY);
  Call2("powf", powf, 0x1p-149f, -INFINITY);
  Call2("powf", powf, 0x1p-149f, NAN);
  Call2("powf", powf, 0x1p-149f, 0x1p+24f);
  Call2("powf", powf, 0x1p-149f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0.0f);
  Call2("powf", powf, 0x1.ff933cp+127f, -0.0f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1p+0f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1p+1f);
  Call2("powf", powf, 0x1.ff933cp+127f, -0x1p+1f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1p-1f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.ff933cp+127f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.ff933cp+127f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.ff933cp+127f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.ff933cp+127f, INFINITY);
  Call2("powf", powf, 0x1.ff933cp+127f, -INFINITY);
  Call2("powf", powf, 0x1.ff933cp+127f, NAN);
  Call2("powf", powf, 0x1.ff933cp+127f, 0x1p+24f);
  Call2("powf", powf, 0x1.ff933cp+127f, -0x1.8p+1f);
  Call2("powf", powf, INFINITY, 0.0f);
  Call2("powf", powf, INFINITY, -0.0f);
  Call2("powf", powf, INFINITY, 0x1p+0f);
  Call2("powf", powf, INFINITY, -0x1p+0f);
  Call2("powf", powf, INFINITY, 0x1p+1f);
  Call2("powf", powf, INFINITY, -0x1p+1f);
  Call2("powf", powf, INFINITY, 0x1p-1f);
  Call2("powf", powf, INFINITY, 0x1.8p+0f);
  Call2("powf", powf, INFINITY, -0x1.8p+0f);
  Call2("powf", powf, INFINITY, 0x1.555554p-2f);
  Call2("powf", powf, INFINITY, 0x1.4p+3f);
  Call2("powf", powf, INFINITY, -0x1.4p+3f);
  Call2("powf", powf, INFINITY, 0x1.9p+6f);
  Call2("powf", powf, INFINITY, -0x1.2cp+7f);
  Call2("powf", powf, INFINITY, INFINITY);
  Call2("powf", powf, INFINITY, -INFINITY);
  Call2("powf", powf, INFINITY, NAN);
  Call2("powf", powf, INFINITY, 0x1p+24f);
  Call2("powf", powf, INFINITY, -0x1.8p+1f);
  Call2("powf", powf, -INFINITY, 0.0f);
  Call2("powf", powf, -INFINITY, -0.0f);
  Call2("powf", powf, -INFINITY, 0x1p+0f);
  Call2("powf", powf, -INFINITY, -0x1p+0f);
  Call2("powf", powf, -INFINITY, 0x1p+1f);
  Call2("powf", powf, -INFINITY, -0x1p+1f);
  Call2("powf", powf, -INFINITY, 0x1p-1f);
  Call2("powf", powf, -INFINITY, 0x1.8p+0f);
  Call2("powf", powf, -INFINITY, -0x1.8p+0f);
  Call2("powf", powf, -INFINITY, 0x1.555554p-2f);
  Call2("powf", powf, -INFINITY, 0x1.4p+3f);
  Call2("powf", powf, -INFINITY, -0x1.4p+3f);
  Call2("powf", powf, -INFINITY, 0x1.9p+6f);
  Call2("powf", powf, -INFINITY, -0x1.2cp+7f);
  Call2("powf", powf, -INFINITY, INFINITY);
  Call2("powf", powf, -INFINITY, -INFINITY);
  Call2("powf", powf, -INFINITY, NAN);
  Call2("powf", powf, -INFINITY, 0x1p+24f);
  Call2("powf", powf, -INFINITY, -0x1.8p+1f);
  Call2("powf", powf, NAN, 0.0f);
  Call2("powf", powf, NAN, -0.0f);
  Call2("powf", powf, NAN, 0x1p+0f);
  Call2("powf", powf, NAN, -0x1p+0f);
  Call2("powf", powf, NAN, 0x1p+1f);
  Call2("powf", powf, NAN, -0x1p+1f);
  Call2("powf", powf, NAN, 0x1p-1f);
  Call2("powf", powf, NAN, 0x1.8p+0f);
  Call2("powf", powf, NAN, -0x1.8p+0f);
  Call2("powf", powf, NAN, 0x1.555554p-2f);
  Call2("powf", powf, NAN, 0x1.4p+3f);
  Call2("powf", powf, NAN, -0x1.4p+3f);
  Call2("powf", powf, NAN, 0x1.9p+6f);
  Call2("powf", powf, NAN, -0x1.2cp+7f);
  Call2("powf", powf, NAN, INFINITY);
  Call2("powf", powf, NAN, -INFINITY);
  Call2("powf", powf, NAN, NAN);
  Call2("powf", powf, NAN, 0x1p+24f);
  Call2("powf", powf, NAN, -0x1.8p+1f);
  Call2("powf", powf, 0x1.000002p+0f, 0.0f);
  Call2("powf", powf, 0x1.000002p+0f, -0.0f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1p+0f);
  Call2("powf", powf, 0x1.000002p+0f, -0x1p+0f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1p+1f);
  Call2("powf", powf, 0x1.000002p+0f, -0x1p+1f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1p-1f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.000002p+0f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.000002p+0f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.000002p+0f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.000002p+0f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.000002p+0f, INFINITY);
  Call2("powf", powf, 0x1.000002p+0f, -INFINITY);
  Call2("powf", powf, 0x1.000002p+0f, NAN);
  Call2("powf", powf, 0x1.000002p+0f, 0x1p+24f);
  Call2("powf", powf, 0x1.000002p+0f, -0x1.8p+1f);
  Call2("powf", powf, 0x1.9p+6f, 0.0f);
  Call2("powf", powf, 0x1.9p+6f, -0.0f);
  Call2("powf", powf, 0x1.9p+6f, 0x1p+0f);
  Call2("powf", powf, 0x1.9p+6f, -0x1p+0f);
  Call2("powf", powf, 0x1.9p+6f, 0x1p+1f);
  Call2("powf", powf, 0x1.9p+6f, -0x1p+1f);
  Call2("powf", powf, 0x1.9p+6f, 0x1p-1f);
  Call2("powf", powf, 0x1.9p+6f, 0x1.8p+0f);
  Call2("powf", powf, 0x1.9p+6f, -0x1.8p+0f);
  Call2("powf", powf, 0x1.9p+6f, 0x1.555554p-2f);
  Call2("powf", powf, 0x1.9p+6f, 0x1.4p+3f);
  Call2("powf", powf, 0x1.9p+6f, -0x1.4p+3f);
  Call2("powf", powf, 0x1.9p+6f, 0x1.9p+6f);
  Call2("powf", powf, 0x1.9p+6f, -0x1.2cp+7f);
  Call2("powf", powf, 0x1.9p+6f, INFINITY);
  Call2("powf", powf, 0x1.9p+6f, -INFINITY);
  Call2("powf", powf, 0x1.9p+6f, NAN);
  Call2("powf", powf, 0x1.9p+6f, 0x1p+24f);
  Call2("powf", powf, 0x1.9p+6f, -0x1.8p+1f);
  Call2("powf", powf, -0x1p-1f, 0.0f);
  Call2("powf", powf, -0x1p-1f, -0.0f);
  Call2("powf", powf, -0x1p-1f, 0x1p+0f);
  Call2("powf", powf, -0x1p-1f, -0x1p+0f);
  Call2("powf", powf, -0x1p-1f, 0x1p+1f);
  Call2("powf", powf, -0x1p-1f, -0x1p+1f);
  Call2("powf", powf, -0x1p-1f, 0x1p-1f);
  Call2("powf", powf, -0x1p-1f, 0x1.8p+0f);
  Call2("powf", powf, -0x1p-1f, -0x1.8p+0f);
  Call2("powf", powf, -0x1p-1f, 0x1.555554p-2f);
  Call2("powf", powf, -0x1p-1f, 0x1.4p+3f);
  Call2("powf", powf, -0x1p-1f, -0x1.4p+3f);
  Call2("powf", powf, -0x1p-1f, 0x1.9p+6f);
  Call2("powf", powf, -0x1p-1f, -0x1.2cp+7f);
  Call2("powf", powf, -0x1p-1f, INFINITY);
  Call2("powf", powf, -0x1p-1f, -INFINITY);
  Call2("powf", powf, -0x1p-1f, NAN);
  Call2("powf", powf, -0x1p-1f, 0x1p+24f);
  Call2("powf", powf, -0x1p-1f, -0x1.8p+1f);
  return 0;
}
