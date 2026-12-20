// Apps/Hello/Hello.c
//
// The first app (ADR-027): what the solution builds with ncc, so that an app is a build product and not only a test.
// NccCoreTests runs it and holds it to what it prints and the status it ends with, below.
//
// expect status: 0
// expect output: Hello from NeuronCore.
#include <stdio.h>

int main(void)
{
  puts("Hello from NeuronCore.");
  return 0;
}
