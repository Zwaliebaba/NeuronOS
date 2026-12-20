// Apps/CompilerTests/Unions.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 8
// expect output: 8
// expect output: 258
// expect output: 2
// expect output: 1
// expect output: 16
// expect output: 7
// expect output: 9
// expect output: 41
// expect output: 1
// expect output: 16
// expect output: 3
#include "Print.h"

union Word
{
  unsigned long whole;
  unsigned char bytes[8];
  unsigned short halves[4];
};

typedef union Value Value;

union Value
{
  long number;
  const char* text;
};

typedef struct Tagged Tagged;

struct Tagged
{
  int kind;
  Value value;
};

struct Point
{
  union
  {
    struct
    {
      int x;
      int y;
    };
    int coordinates[2];
  };
  long weight;
};

static long Describe(Tagged _tagged)
{
  return _tagged.kind == 0 ? _tagged.value.number : (long)strlen(_tagged.value.text);
}

int main(void)
{
  union Word word;
  PrintNumber((long)sizeof word);
  PrintNumber((long)alignof(union Word));
  word.whole = 0;
  word.bytes[0] = 2;
  word.bytes[1] = 1;
  PrintNumber(word.halves[0]);
  word.halves[0] = 2;
  PrintNumber((long)word.whole);
  PrintNumber(word.bytes[1] == 0);

  Tagged first = {0, {7}};
  Tagged second;
  second.kind = 1;
  second.value.text = "ninechars";
  PrintNumber((long)sizeof first);
  PrintNumber(Describe(first));
  PrintNumber(Describe(second));

  struct Point point = {{{40, 1}}, 5};
  PrintNumber(point.x + point.coordinates[1]);
  point.coordinates[0] = 1;
  PrintNumber(point.x);
  PrintNumber((long)sizeof point);
  union Word copy = word;
  PrintNumber((long)copy.halves[0] + copy.bytes[1] + 1);
  return 0;
}
