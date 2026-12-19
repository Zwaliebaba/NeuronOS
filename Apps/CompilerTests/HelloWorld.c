// Apps/CompilerTests/HelloWorld.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: hello, world
#include <stdio.h>
int main(void)
{
  puts("hello, world");
  return 0;
}
