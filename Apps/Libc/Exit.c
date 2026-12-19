// Exit.c — ending a program (stdlib.h, assert.h, stage 1).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "NcLibc.h"

void exit(int _status)
{
  NcLibcFlushOutput();
  __nc_end(_status);
}

void abort(void)
{
  NcLibcFlushOutput();
  __nc_stop(NC_LIBC_ABORT_CODE);
}

static void WriteNumber(int _number, FILE* _stream)
{
  // The digits of a number that is never negative here, most significant first.
  char digits[16];
  int count = 0;
  unsigned int left = _number < 0 ? 0u : (unsigned int)_number;
  do
  {
    digits[count] = (char)('0' + (left % 10u));
    ++count;
    left /= 10u;
  } while (left != 0);
  while (count > 0)
  {
    --count;
    fputc(digits[count], _stream);
  }
}

void NcLibcAssertFailed(const char* _expression, const char* _file, int _line)
{
  fputs("Assertion failed: ", stderr);
  fputs(_expression, stderr);
  fputs(", file ", stderr);
  fputs(_file, stderr);
  fputs(", line ", stderr);
  WriteNumber(_line, stderr);
  fputc('\n', stderr);
  abort();
}
