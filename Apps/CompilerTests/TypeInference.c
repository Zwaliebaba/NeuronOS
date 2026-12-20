// Apps/CompilerTests/TypeInference.c
//
// typeof, typeof_unqual, `auto` that infers a type, and _Generic as a compiler test (ADR-015, ADR-023). A generic selection
// prints the name of the type it was given, so what each construct inferred is checked against the reference compiler's.
// What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: char int int long
// expect output: unsigned long long float unsigned long int
// expect output: long float 40000000000 0.25
// expect output: 0 5
// expect output: int* const int* int int (*)(int) char*
// expect output: 4 6 4 42
// expect output: 16 8 9 21
// expect output: const int* int*
// expect output: 3 40 30 10 unsigned int
// expect output: 5.0 double

#include <stdio.h>

#define TYPE_NAME(x)                          \
  _Generic((x),                               \
    bool: "bool",                             \
    char: "char",                             \
    signed char: "signed char",               \
    unsigned char: "unsigned char",           \
    short: "short",                           \
    unsigned short: "unsigned short",         \
    int: "int",                               \
    unsigned int: "unsigned int",             \
    long: "long",                             \
    unsigned long: "unsigned long",           \
    long long: "long long",                   \
    unsigned long long: "unsigned long long", \
    float: "float",                           \
    double: "double",                         \
    char*: "char*",                           \
    const char*: "const char*",               \
    int*: "int*",                             \
    const int*: "const int*",                 \
    int (*)(int): "int (*)(int)",             \
    default: "other")

struct Point
{
  int x;
  int y;
};

static int Twice(int _value)
{
  return 2 * _value;
}

static int g_counter = 0;

int Count(void)
{
  return ++g_counter;
}

auto g_inferred = 40000000000;
static auto g_ratio = 0.25f;

int main(void)
{
  // What a usual arithmetic conversion, a promotion and a literal's suffix give.
  char c = 'a';
  unsigned short us = 7;
  printf("%s %s %s %s\n", TYPE_NAME(c), TYPE_NAME(+c), TYPE_NAME(us + us), TYPE_NAME(1u + 1L));
  printf("%s %s %s %s\n", TYPE_NAME(1ull), TYPE_NAME(1.0f * 2), TYPE_NAME(sizeof(int)), TYPE_NAME('x' == 'x'));
  printf("%s %s %lld %.2f\n", TYPE_NAME(g_inferred), TYPE_NAME(g_ratio), (long long)g_inferred, (double)g_ratio);

  // A generic selection's controlling expression is not evaluated, and the selected one is an lvalue when it is one.
  int n = 0;
  (void)_Generic(Count(), int: 1);
  _Generic(n, int: n, default: g_counter) = 5;
  printf("%d %d\n", g_counter, n);

  // An array and a function become pointers; qualifiers go.
  const int limit = 3;
  int values[4] = {1, 2, 3, 4};
  const int fixed[2] = {5, 6};
  auto pointer = values;
  auto readOnly = fixed;
  auto copy = limit;
  auto twice = Twice;
  copy = copy + 1;
  printf("%s %s %s %s %s\n", TYPE_NAME(pointer), TYPE_NAME(readOnly), TYPE_NAME(copy), TYPE_NAME(twice), TYPE_NAME("text"));
  printf("%d %d %d %d\n", pointer[3], readOnly[1], copy, twice(21));

  // typeof keeps what auto drops; typeof_unqual drops it again.
  typeof(values) more = {9, 8, 7, 6};
  typeof(limit) other = 10;
  typeof_unqual(limit) changeable = 11;
  changeable += other;
  printf("%zu %zu %d %d\n", sizeof(more), sizeof(typeof(fixed)), more[0], changeable);
  printf("%s %s\n", TYPE_NAME(&other), TYPE_NAME(&changeable));

  // A structure, and a loop counter.
  struct Point p = {3, 4};
  auto q = p;
  q.x = 30;
  typeof(p.y)* py = &p.y;
  *py = 40;
  int sum = 0;
  for (auto i = 0u; i < 4; ++i)
  {
    sum += values[i];
  }
  printf("%d %d %d %d %s\n", p.x, p.y, q.x, sum, TYPE_NAME(sum + 0u));

  // Several declarators infer the same type.
  auto low = 2.5, high = 7.5;
  printf("%.1f %s\n", high - low, TYPE_NAME(low));
  return 0;
}
