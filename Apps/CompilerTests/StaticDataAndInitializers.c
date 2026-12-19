// Apps/CompilerTests/StaticDataAndInitializers.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 7
// expect output: 0
// expect output: three
// expect output: 3
// expect output: 0
// expect output: 3
#include "Print.h"

static int g_counter = 3;
static int g_zero;
static int* g_pointer = &g_counter;
static const char* const g_words[] = {"one", "two", "three"};
static struct
{
  int a;
  int b[3];
} g_table = {1, {2, 3}};

static int Next(void)
{
  static int calls = 0;
  return ++calls;
}

int main(void)
{
  *g_pointer += 4;
  PrintNumber(g_counter);
  PrintNumber(g_zero);
  puts(g_words[2]);
  PrintNumber(g_table.b[1]);
  PrintNumber(g_table.b[2]);
  Next();
  Next();
  PrintNumber(Next());
  return 0;
}
