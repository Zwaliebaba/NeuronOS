// Apps/CompilerTests/Arguments.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect arguments: alpha beta
// expect status: 0
// expect output: 3
// expect output: program
// expect output: alpha
// expect output: beta
#include <stdio.h>
int main(int _count, char** _arguments)
{
  putchar('0' + _count);
  putchar('\n');
  for (int index = 0; index < _count; ++index)
  {
    puts(_arguments[index]);
  }
  return _arguments[_count] == nullptr ? 0 : 1;
}
