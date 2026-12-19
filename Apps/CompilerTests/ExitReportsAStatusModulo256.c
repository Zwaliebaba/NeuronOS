// Apps/CompilerTests/ExitReportsAStatusModulo256.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 44
#include <stdlib.h>
int main(void)
{
  int code = 300;
  exit(code);
}
