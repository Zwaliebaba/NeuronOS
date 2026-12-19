// Apps/CompilerTests/Print.h
//
// Prints a number and a new line, with the library stage 1 has, for the compiler tests (ADR-015).
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static inline void PrintNumber(long _value)
{
  char digits[24];
  int count = 0;
  unsigned long left = _value < 0 ? 0ul - (unsigned long)_value : (unsigned long)_value;
  if (_value < 0)
  {
    putchar('-');
  }
  do
  {
    digits[count] = (char)('0' + (left % 10ul));
    ++count;
    left /= 10ul;
  } while (left != 0);
  while (count > 0)
  {
    --count;
    putchar(digits[count]);
  }
  putchar('\n');
}
