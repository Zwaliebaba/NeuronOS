// Apps/CompilerTests/Embed.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below. It embeds the first bytes of the
// header beside it with `#embed` and its parameters, and asks `__has_embed` about what it may find (ADR-023).
//
// expect status: 0
// expect output: // Apps/CompilerTests/Print.h
// expect output: 29
// expect output: 47
// expect output: 65
// expect output: 170
// expect output: 47
// expect output: 47
// expect output: 187
// expect output: 1
// expect output: 47
// expect output: 47
// expect output: 32
// expect output: 2
// expect output: 7
// expect output: 8
// expect output: 9
// expect output: found
// expect output: empty
// expect output: missing
// expect output: unknown parameter
#include "Print.h"

static const unsigned char g_head[] = {
#embed "Print.h" limit(29)
};

static const unsigned char g_pair[] = {
#embed "Print.h" limit(2) prefix(0xAA, ) suffix(, 0xBB)
};

static const unsigned char g_spelledOut[] = {
#embed "Print.h" __limit__(1 + 2) __prefix__(1, ) __suffix__(, 2) __if_empty__(9)
};

static const unsigned char g_none[] = {
#embed "Print.h" limit(0) prefix(1, ) suffix(, 2) if_empty(7, 8, 9)
};

static void PrintBytes(const unsigned char* _bytes, int _count)
{
  for (int i = 0; i < _count; ++i)
  {
    PrintNumber(_bytes[i]);
  }
}

int main(void)
{
  for (unsigned i = 0; i < sizeof g_head; ++i)
  {
    putchar(g_head[i]);
  }
  putchar('\n');
  PrintNumber((long)sizeof g_head);
  PrintNumber(g_head[0]);
  PrintNumber(g_head[3]);
  PrintBytes(g_pair, (int)sizeof g_pair);
  PrintBytes(g_spelledOut, (int)sizeof g_spelledOut);
  PrintBytes(g_none, (int)sizeof g_none);

#if __has_embed("Print.h") == __STDC_EMBED_FOUND__
  puts("found");
#else
  puts("not found");
#endif
#if __has_embed("Print.h" limit(0)) == __STDC_EMBED_EMPTY__
  puts("empty");
#else
  puts("not empty");
#endif
#if __has_embed("NoSuchFile.bin") == __STDC_EMBED_NOT_FOUND__
  puts("missing");
#else
  puts("present");
#endif
#if __has_embed("Print.h" vendor::unknown(1)) == __STDC_EMBED_NOT_FOUND__
  puts("unknown parameter");
#else
  puts("known parameter");
#endif
  return 0;
}
