// Apps/CompilerTests/CheckedArithmetic.c
//
// ckd_add, ckd_sub and ckd_mul (C23 7.20): every operation on pairs of operands of mixed signedness and width, stored into
// each of the ten result types, with the edges of 64 bits (the product of the two most negative numbers, the product
// of the most negative number and -1, the sums that carry out of 64 bits). A line is the number of the pair of operands,
// the result type, and for each operation whether it overflowed and the result's bits, which are the exact result wrapped into the type and
// sign-extended to 64 bits. Each argument is evaluated once, and the result is stored when the operation overflows.
// What it prints and the status it ends with are below.
//
// expect status: 0
// expect output:  1 signed char        add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  1 short              add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  1 int                add 1 ffffffff80000000 sub 0 000000007ffffffe mul 0 000000007fffffff
// expect output:  1 long               add 0 0000000080000000 sub 0 000000007ffffffe mul 0 000000007fffffff
// expect output:  1 long long          add 0 0000000080000000 sub 0 000000007ffffffe mul 0 000000007fffffff
// expect output:  1 unsigned char      add 1 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output:  1 unsigned short     add 1 0000000000000000 sub 1 000000000000fffe mul 1 000000000000ffff
// expect output:  1 unsigned int       add 0 0000000080000000 sub 0 000000007ffffffe mul 0 000000007fffffff
// expect output:  1 unsigned long      add 0 0000000080000000 sub 0 000000007ffffffe mul 0 000000007fffffff
// expect output:  1 unsigned long long add 0 0000000080000000 sub 0 000000007ffffffe mul 0 000000007fffffff
// expect output:  2 signed char        add 1 ffffffffffffffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  2 short              add 1 ffffffffffffffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  2 int                add 1 000000007fffffff sub 0 ffffffff80000001 mul 1 ffffffff80000000
// expect output:  2 long               add 0 ffffffff7fffffff sub 0 ffffffff80000001 mul 0 0000000080000000
// expect output:  2 long long          add 0 ffffffff7fffffff sub 0 ffffffff80000001 mul 0 0000000080000000
// expect output:  2 unsigned char      add 1 00000000000000ff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  2 unsigned short     add 1 000000000000ffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  2 unsigned int       add 1 000000007fffffff sub 1 0000000080000001 mul 0 0000000080000000
// expect output:  2 unsigned long      add 1 ffffffff7fffffff sub 1 ffffffff80000001 mul 0 0000000080000000
// expect output:  2 unsigned long long add 1 ffffffff7fffffff sub 1 ffffffff80000001 mul 0 0000000080000000
// expect output:  3 signed char        add 0 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  3 short              add 0 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  3 int                add 0 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  3 long               add 0 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  3 long long          add 0 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  3 unsigned char      add 0 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output:  3 unsigned short     add 0 0000000000000000 sub 1 000000000000fffe mul 1 000000000000ffff
// expect output:  3 unsigned int       add 0 0000000000000000 sub 1 00000000fffffffe mul 1 00000000ffffffff
// expect output:  3 unsigned long      add 0 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  3 unsigned long long add 0 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  4 signed char        add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  4 short              add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  4 int                add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  4 long               add 0 0000000100000000 sub 0 00000000fffffffe mul 0 00000000ffffffff
// expect output:  4 long long          add 0 0000000100000000 sub 0 00000000fffffffe mul 0 00000000ffffffff
// expect output:  4 unsigned char      add 1 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output:  4 unsigned short     add 1 0000000000000000 sub 1 000000000000fffe mul 1 000000000000ffff
// expect output:  4 unsigned int       add 1 0000000000000000 sub 0 00000000fffffffe mul 0 00000000ffffffff
// expect output:  4 unsigned long      add 0 0000000100000000 sub 0 00000000fffffffe mul 0 00000000ffffffff
// expect output:  4 unsigned long long add 0 0000000100000000 sub 0 00000000fffffffe mul 0 00000000ffffffff
// expect output:  5 signed char        add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  5 short              add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  5 int                add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  5 long               add 1 8000000000000000 sub 0 7ffffffffffffffe mul 0 7fffffffffffffff
// expect output:  5 long long          add 1 8000000000000000 sub 0 7ffffffffffffffe mul 0 7fffffffffffffff
// expect output:  5 unsigned char      add 1 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output:  5 unsigned short     add 1 0000000000000000 sub 1 000000000000fffe mul 1 000000000000ffff
// expect output:  5 unsigned int       add 1 0000000000000000 sub 1 00000000fffffffe mul 1 00000000ffffffff
// expect output:  5 unsigned long      add 0 8000000000000000 sub 0 7ffffffffffffffe mul 0 7fffffffffffffff
// expect output:  5 unsigned long long add 0 8000000000000000 sub 0 7ffffffffffffffe mul 0 7fffffffffffffff
// expect output:  6 signed char        add 1 ffffffffffffffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  6 short              add 1 ffffffffffffffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  6 int                add 1 ffffffffffffffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  6 long               add 1 7fffffffffffffff sub 0 8000000000000001 mul 1 8000000000000000
// expect output:  6 long long          add 1 7fffffffffffffff sub 0 8000000000000001 mul 1 8000000000000000
// expect output:  6 unsigned char      add 1 00000000000000ff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  6 unsigned short     add 1 000000000000ffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  6 unsigned int       add 1 00000000ffffffff sub 1 0000000000000001 mul 1 0000000000000000
// expect output:  6 unsigned long      add 1 7fffffffffffffff sub 1 8000000000000001 mul 0 8000000000000000
// expect output:  6 unsigned long long add 1 7fffffffffffffff sub 1 8000000000000001 mul 0 8000000000000000
// expect output:  7 signed char        add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 short              add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 int                add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 long               add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 long long          add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 unsigned char      add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 unsigned short     add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 unsigned int       add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 unsigned long      add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  7 unsigned long long add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output:  8 signed char        add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  8 short              add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  8 int                add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  8 long               add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  8 long long          add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output:  8 unsigned char      add 1 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output:  8 unsigned short     add 1 0000000000000000 sub 1 000000000000fffe mul 1 000000000000ffff
// expect output:  8 unsigned int       add 1 0000000000000000 sub 1 00000000fffffffe mul 1 00000000ffffffff
// expect output:  8 unsigned long      add 1 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  8 unsigned long long add 1 0000000000000000 sub 0 fffffffffffffffe mul 0 ffffffffffffffff
// expect output:  9 signed char        add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 short              add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 int                add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 long               add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 long long          add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 unsigned char      add 1 00000000000000fe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 unsigned short     add 1 000000000000fffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 unsigned int       add 1 00000000fffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 unsigned long      add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output:  9 unsigned long long add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 10 signed char        add 1 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 short              add 1 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 int                add 1 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 long               add 1 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 long long          add 1 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 unsigned char      add 1 00000000000000fe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 unsigned short     add 1 000000000000fffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 unsigned int       add 1 00000000fffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 unsigned long      add 0 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 10 unsigned long long add 0 fffffffffffffffe sub 1 0000000000000000 mul 1 0000000000000001
// expect output: 11 signed char        add 1 000000000000007f sub 0 ffffffffffffff81 mul 1 ffffffffffffff80
// expect output: 11 short              add 0 ffffffffffffff7f sub 0 ffffffffffffff81 mul 0 0000000000000080
// expect output: 11 int                add 0 ffffffffffffff7f sub 0 ffffffffffffff81 mul 0 0000000000000080
// expect output: 11 long               add 0 ffffffffffffff7f sub 0 ffffffffffffff81 mul 0 0000000000000080
// expect output: 11 long long          add 0 ffffffffffffff7f sub 0 ffffffffffffff81 mul 0 0000000000000080
// expect output: 11 unsigned char      add 1 000000000000007f sub 1 0000000000000081 mul 0 0000000000000080
// expect output: 11 unsigned short     add 1 000000000000ff7f sub 1 000000000000ff81 mul 0 0000000000000080
// expect output: 11 unsigned int       add 1 00000000ffffff7f sub 1 00000000ffffff81 mul 0 0000000000000080
// expect output: 11 unsigned long      add 1 ffffffffffffff7f sub 1 ffffffffffffff81 mul 0 0000000000000080
// expect output: 11 unsigned long long add 1 ffffffffffffff7f sub 1 ffffffffffffff81 mul 0 0000000000000080
// expect output: 12 signed char        add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 12 short              add 0 00000000000001fe sub 0 0000000000000000 mul 1 fffffffffffffe01
// expect output: 12 int                add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 12 long               add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 12 long long          add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 12 unsigned char      add 1 00000000000000fe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 12 unsigned short     add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 12 unsigned int       add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 12 unsigned long      add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 12 unsigned long long add 0 00000000000001fe sub 0 0000000000000000 mul 0 000000000000fe01
// expect output: 13 signed char        add 1 0000000000000000 sub 1 fffffffffffffffe mul 1 ffffffffffffffff
// expect output: 13 short              add 1 ffffffffffff8000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 int                add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 long               add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 long long          add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 unsigned char      add 1 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output: 13 unsigned short     add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 unsigned int       add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 unsigned long      add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 13 unsigned long long add 0 0000000000008000 sub 0 0000000000007ffe mul 0 0000000000007fff
// expect output: 14 signed char        add 1 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 14 short              add 0 0000000000007fff sub 1 0000000000007fff mul 1 ffffffffffff8000
// expect output: 14 int                add 0 0000000000007fff sub 0 0000000000017fff mul 0 ffffffff80008000
// expect output: 14 long               add 0 0000000000007fff sub 0 0000000000017fff mul 0 ffffffff80008000
// expect output: 14 long long          add 0 0000000000007fff sub 0 0000000000017fff mul 0 ffffffff80008000
// expect output: 14 unsigned char      add 1 00000000000000ff sub 1 00000000000000ff mul 1 0000000000000000
// expect output: 14 unsigned short     add 0 0000000000007fff sub 1 0000000000007fff mul 1 0000000000008000
// expect output: 14 unsigned int       add 0 0000000000007fff sub 0 0000000000017fff mul 1 0000000080008000
// expect output: 14 unsigned long      add 0 0000000000007fff sub 0 0000000000017fff mul 1 ffffffff80008000
// expect output: 14 unsigned long long add 0 0000000000007fff sub 0 0000000000017fff mul 1 ffffffff80008000
// expect output: 15 signed char        add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 15 short              add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 15 int                add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 15 long               add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 8000000000000000
// expect output: 15 long long          add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 8000000000000000
// expect output: 15 unsigned char      add 1 00000000000000ff sub 1 00000000000000ff mul 1 0000000000000000
// expect output: 15 unsigned short     add 1 000000000000ffff sub 1 000000000000ffff mul 1 0000000000000000
// expect output: 15 unsigned int       add 1 00000000ffffffff sub 1 00000000ffffffff mul 1 0000000000000000
// expect output: 15 unsigned long      add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 8000000000000000
// expect output: 15 unsigned long long add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 8000000000000000
// expect output: 16 signed char        add 1 0000000000000001 sub 1 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 16 short              add 1 0000000000000001 sub 1 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 16 int                add 1 0000000000000001 sub 1 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 16 long               add 1 0000000000000001 sub 1 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 16 long long          add 1 0000000000000001 sub 1 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 16 unsigned char      add 1 0000000000000001 sub 1 00000000000000fd mul 1 00000000000000fe
// expect output: 16 unsigned short     add 1 0000000000000001 sub 1 000000000000fffd mul 1 000000000000fffe
// expect output: 16 unsigned int       add 1 0000000000000001 sub 1 00000000fffffffd mul 1 00000000fffffffe
// expect output: 16 unsigned long      add 1 0000000000000001 sub 0 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 16 unsigned long long add 1 0000000000000001 sub 0 fffffffffffffffd mul 1 fffffffffffffffe
// expect output: 17 signed char        add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 short              add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 int                add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 long               add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 long long          add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 unsigned char      add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 unsigned short     add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 unsigned int       add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 unsigned long      add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 17 unsigned long long add 0 0000000000000000 sub 0 0000000000000000 mul 0 0000000000000000
// expect output: 18 signed char        add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 0000000000000000
// expect output: 18 short              add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 0000000000000000
// expect output: 18 int                add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 0000000000000000
// expect output: 18 long               add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 8000000000000000
// expect output: 18 long long          add 1 ffffffffffffffff sub 0 ffffffffffffffff mul 1 8000000000000000
// expect output: 18 unsigned char      add 1 00000000000000ff sub 1 00000000000000ff mul 1 0000000000000000
// expect output: 18 unsigned short     add 1 000000000000ffff sub 1 000000000000ffff mul 1 0000000000000000
// expect output: 18 unsigned int       add 1 00000000ffffffff sub 1 00000000ffffffff mul 1 0000000000000000
// expect output: 18 unsigned long      add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 8000000000000000
// expect output: 18 unsigned long long add 0 ffffffffffffffff sub 1 ffffffffffffffff mul 1 8000000000000000
// expect output: 19 signed char        add 1 0000000000000002 sub 1 fffffffffffffffe mul 1 0000000000000000
// expect output: 19 short              add 1 0000000000000002 sub 1 fffffffffffffffe mul 1 0000000000000000
// expect output: 19 int                add 1 0000000000000002 sub 1 fffffffffffffffe mul 1 0000000000000000
// expect output: 19 long               add 0 c000000000000002 sub 0 bffffffffffffffe mul 0 8000000000000000
// expect output: 19 long long          add 0 c000000000000002 sub 0 bffffffffffffffe mul 0 8000000000000000
// expect output: 19 unsigned char      add 1 0000000000000002 sub 1 00000000000000fe mul 1 0000000000000000
// expect output: 19 unsigned short     add 1 0000000000000002 sub 1 000000000000fffe mul 1 0000000000000000
// expect output: 19 unsigned int       add 1 0000000000000002 sub 1 00000000fffffffe mul 1 0000000000000000
// expect output: 19 unsigned long      add 1 c000000000000002 sub 1 bffffffffffffffe mul 1 8000000000000000
// expect output: 19 unsigned long long add 1 c000000000000002 sub 1 bffffffffffffffe mul 1 8000000000000000
// expect output: 20 signed char        add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 short              add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 int                add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 long               add 0 0000000200000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 long long          add 0 0000000200000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 unsigned char      add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 unsigned short     add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 unsigned int       add 1 0000000000000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 unsigned long      add 0 0000000200000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 20 unsigned long long add 0 0000000200000000 sub 0 0000000000000000 mul 1 0000000000000000
// expect output: 21 signed char        add 0 0000000000000002 sub 0 fffffffffffffff8 mul 0 fffffffffffffff1
// expect output: 21 short              add 0 0000000000000002 sub 0 fffffffffffffff8 mul 0 fffffffffffffff1
// expect output: 21 int                add 0 0000000000000002 sub 0 fffffffffffffff8 mul 0 fffffffffffffff1
// expect output: 21 long               add 0 0000000000000002 sub 0 fffffffffffffff8 mul 0 fffffffffffffff1
// expect output: 21 long long          add 0 0000000000000002 sub 0 fffffffffffffff8 mul 0 fffffffffffffff1
// expect output: 21 unsigned char      add 0 0000000000000002 sub 1 00000000000000f8 mul 1 00000000000000f1
// expect output: 21 unsigned short     add 0 0000000000000002 sub 1 000000000000fff8 mul 1 000000000000fff1
// expect output: 21 unsigned int       add 0 0000000000000002 sub 1 00000000fffffff8 mul 1 00000000fffffff1
// expect output: 21 unsigned long      add 0 0000000000000002 sub 1 fffffffffffffff8 mul 1 fffffffffffffff1
// expect output: 21 unsigned long long add 0 0000000000000002 sub 1 fffffffffffffff8 mul 1 fffffffffffffff1
// expect output: 22 signed char        add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 22 short              add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 22 int                add 1 fffffffffffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 22 long               add 0 00000000fffffffe sub 0 0000000000000000 mul 0 3fffffff00000001
// expect output: 22 long long          add 0 00000000fffffffe sub 0 0000000000000000 mul 0 3fffffff00000001
// expect output: 22 unsigned char      add 1 00000000000000fe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 22 unsigned short     add 1 000000000000fffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 22 unsigned int       add 0 00000000fffffffe sub 0 0000000000000000 mul 1 0000000000000001
// expect output: 22 unsigned long      add 0 00000000fffffffe sub 0 0000000000000000 mul 0 3fffffff00000001
// expect output: 22 unsigned long long add 0 00000000fffffffe sub 0 0000000000000000 mul 0 3fffffff00000001
// expect output: 23 signed char        add 1 ffffffffffffffd0 sub 0 0000000000000000 mul 1 0000000000000040
// expect output: 23 short              add 0 00000000000007d0 sub 0 0000000000000000 mul 1 0000000000004240
// expect output: 23 int                add 0 00000000000007d0 sub 0 0000000000000000 mul 0 00000000000f4240
// expect output: 23 long               add 0 00000000000007d0 sub 0 0000000000000000 mul 0 00000000000f4240
// expect output: 23 long long          add 0 00000000000007d0 sub 0 0000000000000000 mul 0 00000000000f4240
// expect output: 23 unsigned char      add 1 00000000000000d0 sub 0 0000000000000000 mul 1 0000000000000040
// expect output: 23 unsigned short     add 0 00000000000007d0 sub 0 0000000000000000 mul 1 0000000000004240
// expect output: 23 unsigned int       add 0 00000000000007d0 sub 0 0000000000000000 mul 0 00000000000f4240
// expect output: 23 unsigned long      add 0 00000000000007d0 sub 0 0000000000000000 mul 0 00000000000f4240
// expect output: 23 unsigned long long add 0 00000000000007d0 sub 0 0000000000000000 mul 0 00000000000f4240
// expect output: 24 signed char        add 0 0000000000000064 sub 1 000000000000002c mul 1 ffffffffffffffe0
// expect output: 24 short              add 0 0000000000000064 sub 0 000000000000012c mul 0 ffffffffffffb1e0
// expect output: 24 int                add 0 0000000000000064 sub 0 000000000000012c mul 0 ffffffffffffb1e0
// expect output: 24 long               add 0 0000000000000064 sub 0 000000000000012c mul 0 ffffffffffffb1e0
// expect output: 24 long long          add 0 0000000000000064 sub 0 000000000000012c mul 0 ffffffffffffb1e0
// expect output: 24 unsigned char      add 0 0000000000000064 sub 1 000000000000002c mul 1 00000000000000e0
// expect output: 24 unsigned short     add 0 0000000000000064 sub 0 000000000000012c mul 1 000000000000b1e0
// expect output: 24 unsigned int       add 0 0000000000000064 sub 0 000000000000012c mul 1 00000000ffffb1e0
// expect output: 24 unsigned long      add 0 0000000000000064 sub 0 000000000000012c mul 1 ffffffffffffb1e0
// expect output: 24 unsigned long long add 0 0000000000000064 sub 0 000000000000012c mul 1 ffffffffffffb1e0
// expect output: 25 signed char        add 1 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 25 short              add 1 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 25 int                add 1 ffffffffffffffff sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 25 long               add 0 7fffffffffffffff sub 1 7fffffffffffffff mul 1 8000000000000000
// expect output: 25 long long          add 0 7fffffffffffffff sub 1 7fffffffffffffff mul 1 8000000000000000
// expect output: 25 unsigned char      add 1 00000000000000ff sub 1 00000000000000ff mul 1 0000000000000000
// expect output: 25 unsigned short     add 1 000000000000ffff sub 1 000000000000ffff mul 1 0000000000000000
// expect output: 25 unsigned int       add 1 00000000ffffffff sub 1 00000000ffffffff mul 1 0000000000000000
// expect output: 25 unsigned long      add 0 7fffffffffffffff sub 1 7fffffffffffffff mul 1 8000000000000000
// expect output: 25 unsigned long long add 0 7fffffffffffffff sub 1 7fffffffffffffff mul 1 8000000000000000
// expect output: 26 signed char        add 0 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 short              add 0 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 int                add 0 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 long               add 0 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 long long          add 0 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 unsigned char      add 1 00000000000000fe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 unsigned short     add 1 000000000000fffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 unsigned int       add 1 00000000fffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 unsigned long      add 1 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 26 unsigned long long add 1 fffffffffffffffe sub 0 0000000000000000 mul 0 0000000000000001
// expect output: 27 signed char        add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 short              add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 int                add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 long               add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 long long          add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 unsigned char      add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 unsigned short     add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 unsigned int       add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 unsigned long      add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 27 unsigned long long add 0 0000000000000008 sub 0 0000000000000002 mul 0 000000000000000f
// expect output: 28 signed char        add 1 0000000000000001 sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 28 short              add 1 0000000000000001 sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 28 int                add 1 0000000000000001 sub 1 ffffffffffffffff mul 1 0000000000000000
// expect output: 28 long               add 0 8000000000000001 sub 1 7fffffffffffffff mul 0 8000000000000000
// expect output: 28 long long          add 0 8000000000000001 sub 1 7fffffffffffffff mul 0 8000000000000000
// expect output: 28 unsigned char      add 1 0000000000000001 sub 1 00000000000000ff mul 1 0000000000000000
// expect output: 28 unsigned short     add 1 0000000000000001 sub 1 000000000000ffff mul 1 0000000000000000
// expect output: 28 unsigned int       add 1 0000000000000001 sub 1 00000000ffffffff mul 1 0000000000000000
// expect output: 28 unsigned long      add 1 8000000000000001 sub 1 7fffffffffffffff mul 1 8000000000000000
// expect output: 28 unsigned long long add 1 8000000000000001 sub 1 7fffffffffffffff mul 1 8000000000000000
// expect output: 29 signed char        add 1 0000000000000000 sub 1 0000000000000000 mul 0 0000000000000000
// expect output: 29 short              add 1 0000000000000000 sub 1 0000000000000000 mul 0 0000000000000000
// expect output: 29 int                add 1 0000000000000000 sub 1 0000000000000000 mul 0 0000000000000000
// expect output: 29 long               add 0 8000000000000000 sub 0 8000000000000000 mul 0 0000000000000000
// expect output: 29 long long          add 0 8000000000000000 sub 0 8000000000000000 mul 0 0000000000000000
// expect output: 29 unsigned char      add 1 0000000000000000 sub 1 0000000000000000 mul 0 0000000000000000
// expect output: 29 unsigned short     add 1 0000000000000000 sub 1 0000000000000000 mul 0 0000000000000000
// expect output: 29 unsigned int       add 1 0000000000000000 sub 1 0000000000000000 mul 0 0000000000000000
// expect output: 29 unsigned long      add 1 8000000000000000 sub 1 8000000000000000 mul 0 0000000000000000
// expect output: 29 unsigned long long add 1 8000000000000000 sub 1 8000000000000000 mul 0 0000000000000000
// expect output: 30 signed char        add 1 0000000000000068 sub 0 0000000000000000 mul 1 ffffffffffffff90
// expect output: 30 short              add 1 ffffffffffffe668 sub 0 0000000000000000 mul 1 ffffffffffffc290
// expect output: 30 int                add 1 000000006a09e668 sub 0 0000000000000000 mul 1 0000000008abc290
// expect output: 30 long               add 0 000000016a09e668 sub 0 0000000000000000 mul 1 8000000008abc290
// expect output: 30 long long          add 0 000000016a09e668 sub 0 0000000000000000 mul 1 8000000008abc290
// expect output: 30 unsigned char      add 1 0000000000000068 sub 0 0000000000000000 mul 1 0000000000000090
// expect output: 30 unsigned short     add 1 000000000000e668 sub 0 0000000000000000 mul 1 000000000000c290
// expect output: 30 unsigned int       add 1 000000006a09e668 sub 0 0000000000000000 mul 1 0000000008abc290
// expect output: 30 unsigned long      add 0 000000016a09e668 sub 0 0000000000000000 mul 0 8000000008abc290
// expect output: 30 unsigned long long add 0 000000016a09e668 sub 0 0000000000000000 mul 0 8000000008abc290
// expect output: 31 signed char        add 0 0000000000000000 sub 1 ffffffffffffff98 mul 1 0000000000000070
// expect output: 31 short              add 0 0000000000000000 sub 1 0000000000001998 mul 1 0000000000003d70
// expect output: 31 int                add 0 0000000000000000 sub 1 ffffffff95f61998 mul 1 fffffffff7543d70
// expect output: 31 long               add 0 0000000000000000 sub 0 fffffffe95f61998 mul 1 7ffffffff7543d70
// expect output: 31 long long          add 0 0000000000000000 sub 0 fffffffe95f61998 mul 1 7ffffffff7543d70
// expect output: 31 unsigned char      add 0 0000000000000000 sub 1 0000000000000098 mul 1 0000000000000070
// expect output: 31 unsigned short     add 0 0000000000000000 sub 1 0000000000001998 mul 1 0000000000003d70
// expect output: 31 unsigned int       add 0 0000000000000000 sub 1 0000000095f61998 mul 1 00000000f7543d70
// expect output: 31 unsigned long      add 0 0000000000000000 sub 1 fffffffe95f61998 mul 1 7ffffffff7543d70
// expect output: 31 unsigned long long add 0 0000000000000000 sub 1 fffffffe95f61998 mul 1 7ffffffff7543d70
// expect output: 32 signed char        add 1 0000000000000000 sub 0 fffffffffffffffe mul 1 ffffffffffffffff
// expect output: 32 short              add 1 0000000000000000 sub 0 fffffffffffffffe mul 1 ffffffffffffffff
// expect output: 32 int                add 1 0000000000000000 sub 0 fffffffffffffffe mul 1 ffffffffffffffff
// expect output: 32 long               add 0 0000000200000000 sub 0 fffffffffffffffe mul 1 ffffffffffffffff
// expect output: 32 long long          add 0 0000000200000000 sub 0 fffffffffffffffe mul 1 ffffffffffffffff
// expect output: 32 unsigned char      add 1 0000000000000000 sub 1 00000000000000fe mul 1 00000000000000ff
// expect output: 32 unsigned short     add 1 0000000000000000 sub 1 000000000000fffe mul 1 000000000000ffff
// expect output: 32 unsigned int       add 1 0000000000000000 sub 1 00000000fffffffe mul 1 00000000ffffffff
// expect output: 32 unsigned long      add 0 0000000200000000 sub 1 fffffffffffffffe mul 0 ffffffffffffffff
// expect output: 32 unsigned long long add 0 0000000200000000 sub 1 fffffffffffffffe mul 0 ffffffffffffffff
// expect output: 0 0 0 | 0 1 42 102 | 3 3
// expect output: 1 188 300 400
// expect output: 1 689956897
// expect output: overflow 1

#include <limits.h>
#include <stdbool.h>
#include <stdckdint.h>
#include <stdio.h>

#define TRY(index, resultType, left, right)                                                                                      \
  do                                                                                                                             \
  {                                                                                                                              \
    resultType sum = 7;                                                                                                          \
    resultType difference = 7;                                                                                                   \
    resultType product = 7;                                                                                                      \
    const bool sumOverflow = ckd_add(&sum, left, right);                                                                         \
    const bool differenceOverflow = ckd_sub(&difference, left, right);                                                           \
    const bool productOverflow = ckd_mul(&product, left, right);                                                                 \
    printf("%2d %-18s add %d %016llx sub %d %016llx mul %d %016llx\n", index, #resultType, sumOverflow, (unsigned long long)sum, \
           differenceOverflow, (unsigned long long)difference, productOverflow, (unsigned long long)product);                    \
  } while (0)

#define EVERY_RESULT(index, left, right)   \
  TRY(index, signed char, left, right);    \
  TRY(index, short, left, right);          \
  TRY(index, int, left, right);            \
  TRY(index, long, left, right);           \
  TRY(index, long long, left, right);      \
  TRY(index, unsigned char, left, right);  \
  TRY(index, unsigned short, left, right); \
  TRY(index, unsigned int, left, right);   \
  TRY(index, unsigned long, left, right);  \
  TRY(index, unsigned long long, left, right)

static int g_counter;
static int g_placeCount;

static int Next(void)
{
  return ++g_counter;
}

static int* Where(int* _place)
{
  ++g_placeCount;
  return _place;
}

int main(void)
{
  EVERY_RESULT(1, (int)INT_MAX, (int)1);
  EVERY_RESULT(2, (int)INT_MIN, (int)-1);
  EVERY_RESULT(3, (int)-1, 1u);
  EVERY_RESULT(4, (unsigned)UINT_MAX, (int)1);
  EVERY_RESULT(5, LLONG_MAX, 1);
  EVERY_RESULT(6, LLONG_MIN, -1LL);
  EVERY_RESULT(7, LLONG_MIN, LLONG_MIN);
  EVERY_RESULT(8, ULLONG_MAX, 1ULL);
  EVERY_RESULT(9, ULLONG_MAX, ULLONG_MAX);
  EVERY_RESULT(10, ULLONG_MAX, -1);
  EVERY_RESULT(11, (signed char)-128, (signed char)-1);
  EVERY_RESULT(12, (unsigned char)255, (unsigned char)255);
  EVERY_RESULT(13, (short)32767, (short)1);
  EVERY_RESULT(14, (unsigned short)65535, (short)-32768);
  EVERY_RESULT(15, LONG_MAX, LONG_MIN);
  EVERY_RESULT(16, ULONG_MAX, 2ul);
  EVERY_RESULT(17, 0, 0);
  EVERY_RESULT(18, LLONG_MAX, (unsigned long long)LLONG_MAX + 1);
  EVERY_RESULT(19, -4611686018427387904LL, 2LL);
  EVERY_RESULT(20, 4294967296ULL, 4294967296ULL);
  EVERY_RESULT(21, -3LL, 5ULL);
  EVERY_RESULT(22, INT_MAX, INT_MAX);
  EVERY_RESULT(23, 1000, 1000);
  EVERY_RESULT(24, (unsigned char)200, (signed char)-100);
  EVERY_RESULT(25, ULLONG_MAX, LLONG_MIN);
  EVERY_RESULT(26, -1, -1);
  EVERY_RESULT(27, (long)5, (unsigned long long)3);
  EVERY_RESULT(28, LLONG_MIN, 1);
  EVERY_RESULT(29, LLONG_MIN, 0ULL);
  EVERY_RESULT(30, 3037000500LL, 3037000500LL);
  EVERY_RESULT(31, -3037000500LL, 3037000500LL);
  EVERY_RESULT(32, 4294967295U, 4294967297ULL);

  // Each argument once, and the pointer once.
  int results[4] = {0, 0, 0, 0};
  g_counter = 0;
  const bool first = ckd_mul(Where(&results[1]), Next(), 1);
  const bool second = ckd_add(Where(&results[2]), 40, Next());
  const bool third = ckd_sub(Where(&results[3]), Next() + 100, 1);
  printf("%d %d %d | %d %d %d %d | %d %d\n", first, second, third, results[0], results[1], results[2], results[3], g_counter, g_placeCount);

  // The result is stored when it overflows, and the operands are not touched.
  unsigned char small = 0;
  unsigned left = 300;
  unsigned right = 400;
  const bool overflowed = ckd_add(&small, left, right);
  printf("%d %u %u %u\n", overflowed, (unsigned)small, left, right);

  // The result may be the same object as an operand.
  int accumulator = 1;
  bool any = false;
  for (int step = 0; step < 40; ++step)
  {
    any = ckd_mul(&accumulator, accumulator, 3) || any;
  }
  printf("%d %d\n", any, accumulator);

  // In an expression, as the condition of a statement.
  long sumLong;
  if (ckd_add(&sumLong, LONG_MAX, 1L))
  {
    printf("overflow %d\n", sumLong == LONG_MIN);
  }
  return 0;
}
