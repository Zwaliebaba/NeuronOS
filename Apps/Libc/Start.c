// Start.c — starting a program: the operation of NcProgram, which builds argc and argv and calls main
// (Design/Components.md, "Writing an interface").
#include <stddef.h>
#include <stdint.h>

#include "Nc/NcProgram.h"
#include "NcLibc.h"

/// The most arguments main is given. Any further ones are dropped.
constexpr uint32_t NC_LIBC_ARGUMENTS_MAX = 255;

// main as the library calls it. A program may define it without parameters, which ncc allows for main alone.
int main(int _argumentCount, char** _arguments);

NcResult NcProgramRun(NcProgram* _program, const uint8_t* _arguments, uint32_t _argumentBytes, int32_t* _outStatus)
{
  (void)_program;
  // Each argument ends with a zero byte. Bytes after the last zero byte belong to no argument and are left out.
  char* arguments[NC_LIBC_ARGUMENTS_MAX + 1];
  int argumentCount = 0;
  uint32_t start = 0;
  for (uint32_t index = 0; index < _argumentBytes; ++index)
  {
    if (_arguments[index] != 0)
    {
      continue;
    }
    if (argumentCount < (int)NC_LIBC_ARGUMENTS_MAX)
    {
      arguments[argumentCount] = (char*)(_arguments + start);
      ++argumentCount;
    }
    start = index + 1;
  }
  arguments[argumentCount] = nullptr;

  const int status = main(argumentCount, arguments);
  NcLibcFlushOutput();
  *_outStatus = status;
  NcResult result = {NcOutcomeDone, NcDetailNone};
  return result;
}
