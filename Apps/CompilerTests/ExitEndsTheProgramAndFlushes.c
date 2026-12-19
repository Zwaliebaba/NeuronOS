// Apps/CompilerTests/ExitEndsTheProgramAndFlushes.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 3
// expect output: before
#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  puts("before");
  exit(3);
  puts("after");
  return 0;
}
