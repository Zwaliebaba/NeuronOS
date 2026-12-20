// Apps/CompilerTests/BitFields.c
//
// Bit-fields as a compiler test (ADR-015): their layout, shown as the bytes of the objects that hold them, and reading
// and writing them. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 8 4 8 4 8 8 16 8 4 4 4 1
// expect output: 65 2 0 0 255 255 255 63
// expect output: 5 0 0 0 2 0 0 0
// expect output: 1 12 0 0 0 0 0 0 1 0 0 0 0 0 0 16
// expect output: -3 7 -8 3 1
// expect output: 1 -7 2 0
// expect output: 4 2 31 1 0
// expect output: 15 -16 -4 3
// expect output: 7 3 5 6 1
// expect output: 1 2 3 6
#include "Print.h"

struct Mixed
{
  char tag;
  int small : 4;
  int large : 30;
};

struct Padded
{
  unsigned first : 3, : 0, second : 2;
};

struct Wide
{
  char before;
  long middle : 40;
  char after;
};

struct Spread
{
  unsigned char a : 3;
  unsigned char b : 6;
  unsigned long c : 60;
  bool flag : 1;
};

struct Flags
{
  unsigned ready : 1;
  unsigned count : 5;
  int delta : 4;
  unsigned : 6;
  bool done : 1;
};

union Overlay
{
  unsigned bits : 12;
  unsigned char low;
};

struct Holder
{
  struct Flags flags;
  int tail;
};

static struct Mixed g_mixed = {'A', 2, -1};
static struct Padded g_padded = {5, 2};
static struct Spread g_spread = {1, 12, 1, true};
static struct Holder g_holder = {{1, 3, -2, true}, 6};

static void PrintDigits(long _value)
{
  char digits[24];
  int count = 0;
  unsigned long left = _value < 0 ? 0ul - (unsigned long)_value : (unsigned long)_value;
  if (_value < 0)
  {
    putchar('-');
  }
  do
  {
    digits[count] = (char)('0' + left % 10ul);
    ++count;
    left /= 10ul;
  } while (left != 0);
  while (count > 0)
  {
    --count;
    putchar(digits[count]);
  }
}

static void PrintList(const long* _values, int _count)
{
  for (int index = 0; index < _count; ++index)
  {
    if (index != 0)
    {
      putchar(' ');
    }
    PrintDigits(_values[index]);
  }
  putchar('\n');
}

static void PrintBytes(const void* _object, int _count)
{
  const unsigned char* bytes = (const unsigned char*)_object;
  long values[16];
  for (int index = 0; index < _count; ++index)
  {
    values[index] = bytes[index];
  }
  PrintList(values, _count);
}

static int Total(struct Flags _flags)
{
  return (int)_flags.ready + (int)_flags.count + _flags.delta + _flags.done;
}

int main(void)
{
  const long sizes[] = {(long)sizeof(struct Mixed), (long)alignof(struct Mixed), (long)sizeof(struct Padded), (long)alignof(struct Padded),
                        (long)sizeof(struct Wide),  (long)alignof(struct Wide),  (long)sizeof(struct Spread), (long)alignof(struct Spread),
                        (long)sizeof(struct Flags), (long)alignof(struct Flags), (long)sizeof(union Overlay), (long)alignof(unsigned char)};
  PrintList(sizes, 12);
  PrintBytes(&g_mixed, 8);
  PrintBytes(&g_padded, 8);

  struct Spread spread = {.a = 1, .b = 12, .c = 1, .flag = true};
  int nine = 9;
  spread.a = (unsigned char)nine; // keeps 1, its low three bits
  PrintBytes(&spread, 16);

  struct Flags flags = {0};
  flags.delta = 5;
  flags.delta = flags.delta - 8; // -3 fits four bits
  flags.count = 7;
  long first[5];
  first[0] = flags.delta;
  first[1] = flags.count;
  first[2] = (flags.delta = -8); // the least four signed bits hold
  unsigned thirtyFive = 35;
  first[3] = (long)(flags.count = thirtyFive); // 35 in five bits is 3
  first[4] = flags.ready - 1 < 0;              // an unsigned bit-field narrower than int reads as an int
  PrintList(first, 5);

  long second[4];
  flags.ready = 1;
  second[0] = flags.ready;
  flags.delta = 0;
  flags.delta -= 7;
  second[1] = flags.delta;
  flags.count = 31;
  flags.count += 3; // 34 wraps to 2
  second[2] = flags.count;
  flags.done = 5; // a bool is 1 for anything not zero
  flags.done = !flags.done;
  second[3] = flags.done;
  PrintList(second, 4);

  long third[5];
  flags.count = 3;
  third[0] = ++flags.count;
  third[1] = flags.count++ - 2;
  flags.count = 0;
  --flags.count;
  third[2] = flags.count;
  third[3] = flags.ready;
  third[4] = flags.delta == -7 ? 0 : 1;
  PrintList(third, 5);

  struct Wide wide = {1, -1, 2};
  long fourth[4];
  fourth[0] = (wide.middle = 15);
  wide.middle = -16;
  fourth[1] = wide.middle;
  fourth[2] = wide.middle / 4;
  fourth[3] = wide.after + wide.before;
  PrintList(fourth, 4);

  union Overlay overlay = {.bits = 0x1F6};
  long fifth[5];
  fifth[0] = overlay.bits >> 6;
  fifth[1] = g_holder.flags.count;
  fifth[2] = g_holder.flags.delta + 7;
  fifth[3] = Total(g_holder.flags) + 3;
  fifth[4] = g_holder.flags.done;
  PrintList(fifth, 5);

  long sixth[4];
  sixth[0] = g_spread.a;
  sixth[1] = g_mixed.small;
  sixth[2] = g_padded.second + 1;
  sixth[3] = g_holder.tail + (int)g_spread.c - 1;
  PrintList(sixth, 4);
  return 0;
}
