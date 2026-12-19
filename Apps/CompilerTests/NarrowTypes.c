// Apps/CompilerTests/NarrowTypes.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: -56
// expect output: 44
// expect output: 4464
// expect output: 65535
// expect output: -128
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
#include "Print.h"

int main(void)
{
  char c = (char)200;
  PrintNumber(c);
  unsigned char uc = (unsigned char)300;
  PrintNumber(uc);
  short s = (short)70000;
  PrintNumber(s);
  unsigned short us = (unsigned short)-1;
  PrintNumber(us);
  c = 127;
  ++c;
  PrintNumber(c);
  uc = 255;
  uc++;
  PrintNumber(uc);
  bool flag = 5;
  PrintNumber(flag);
  flag--;
  PrintNumber(flag);
  flag--;
  PrintNumber(flag);
  return 0;
}
