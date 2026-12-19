// Apps/CompilerTests/Alignment.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 1
// expect output: 1
// expect output: 1
// expect output: 1
// expect output: 32
// expect output: 16
// expect output: 16
// expect output: 48
// expect output: 16
// expect output: 8
// expect output: 1
// expect output: 1
#include <stddef.h>
#include "Print.h"

struct Padded
{
  char tag;
  alignas(16) int value;
};

struct Holder
{
  struct Padded padded;
  char after;
};

static alignas(64) char g_page[100];
static char g_byte;
_Alignas(long) static char g_word[8];
static alignas(4096) int g_frame;

static int IsAligned(const void* _pointer, uintptr_t _alignBytes)
{
  return ((uintptr_t)_pointer & (_alignBytes - 1)) == 0;
}

int main(void)
{
  alignas(16) char local = 'x';
  alignas(8) short pair[2] = {1, 2};
  struct Padded padded = {'a', 7};

  PrintNumber(IsAligned(g_page, 64));
  PrintNumber(IsAligned(g_word, alignof(long)));
  PrintNumber(IsAligned(&g_frame, 4096));
  PrintNumber(IsAligned(&local, 16) && IsAligned(pair, 8) && IsAligned(&padded.value, 16));
  PrintNumber((long)sizeof(struct Padded));
  PrintNumber((long)alignof(struct Padded));
  PrintNumber((long)offsetof(struct Padded, value));
  PrintNumber((long)sizeof(struct Holder));
  PrintNumber((long)offsetof(struct Holder, after) - (long)offsetof(struct Padded, value));
  PrintNumber((long)alignof(long));
  PrintNumber(g_byte == 0 && g_page[99] == 0 && local == 'x');
  PrintNumber(pair[0] + pair[1] + padded.value - padded.tag + 'a' - 9);
  return 0;
}
