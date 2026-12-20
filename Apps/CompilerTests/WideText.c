// Apps/CompilerTests/WideText.c
//
// Wide and UTF-8 characters and strings as a compiler test (ADR-015, ADR-023): what each prefix's units are, how
// literals join, and arrays they initialize. Each unit is printed as a number, so nothing depends on how a terminal
// shows text. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 65 65 8364 128512 -1
// expect output: 4 1 2 4 4
// expect output: -1 65
// expect output: wide: 77 69 64 65 20 e9 1f600 0
// expect output: utf16: 20ac d83d de00 21 0
// expect output: utf8: 63 61 66 c3 a9 0
// expect output: plain: c3 a9 ff 0
// expect output: joined: 61 62 63 0
// expect output: escapes: ffff 41 0 7a 0
// expect output: local: 68 69 0 0 0 0 0 0
// expect output: label: e9 74 e9 0 0 0
// expect output: exact: 61 62 0
// expect output: 7 1 1 1 1

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <uchar.h>

static void PrintUnits(const char* _name, const void* _units, size_t _unitBytes, size_t _count)
{
  printf("%s:", _name);
  for (size_t index = 0; index < _count; ++index)
  {
    unsigned long value = 0;
    if (_unitBytes == 1)
    {
      value = ((const unsigned char*)_units)[index];
    }
    else if (_unitBytes == 2)
    {
      value = ((const char16_t*)_units)[index];
    }
    else
    {
      value = ((const char32_t*)_units)[index];
    }
    printf(" %lx", value);
  }
  printf("\n");
}

static const wchar_t g_wide[] = L"wide \u00e9\U0001F600";
static const char16_t g_utf16[] = u"\u20AC\U0001F600!";
static char g_utf8[] = u8"caf\u00e9";

struct Label
{
  char32_t text[6];
  int width;
};

int main(void)
{
  // A character's value, and its type's size.
  printf("%d %u %u %u %d\n", 'A', (unsigned)u8'A', (unsigned)u'\u20AC', (unsigned)U'\U0001F600', (int)L'\xffffffff');
  printf("%zu %zu %zu %zu %zu\n", sizeof('A'), sizeof(u8'A'), sizeof(u'A'), sizeof(U'A'), sizeof(L'A'));
  printf("%d %d\n", '\xff', '\u0041');

  // Each encoding's units, with the zero that ends them.
  PrintUnits("wide", g_wide, sizeof(wchar_t), sizeof(g_wide) / sizeof(wchar_t));
  PrintUnits("utf16", g_utf16, sizeof(char16_t), sizeof(g_utf16) / sizeof(char16_t));
  PrintUnits("utf8", g_utf8, 1, sizeof(g_utf8));
  PrintUnits("plain", "\u00e9\xff", 1, sizeof("\u00e9\xff"));
  PrintUnits("joined",
             U"a"
             "b"
             U"c",
             sizeof(char32_t), 4);
  PrintUnits("escapes", u"\xFFFF\101\0z", sizeof(char16_t), 5);

  // Arrays in a block, in a structure, and one the literal fills exactly.
  char16_t local[8] = u"hi";
  struct Label label = {U"\u00e9t\u00e9", 3};
  wchar_t exact[3] = L"ab";
  PrintUnits("local", local, sizeof(char16_t), 8);
  PrintUnits("label", label.text, sizeof(char32_t), 6);
  PrintUnits("exact", exact, sizeof(wchar_t), 3);

  // A wide string read through a pointer, and the limits of wchar_t.
  const wchar_t* cursor = g_wide;
  size_t length = 0;
  while (*cursor++ != L'\0')
  {
    ++length;
  }
  printf("%zu %d %d %d %d\n", length, WCHAR_MIN == INT32_MIN, WCHAR_MAX == INT32_MAX, __STDC_UTF_16__, __STDC_UTF_32__);
  return 0;
}
