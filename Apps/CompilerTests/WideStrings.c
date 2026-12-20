// Apps/CompilerTests/WideStrings.c
//
// The wide strings of <wchar.h> (C23 7.31.4, 7.31.5): the routines that are string.h's over wchar_t, and wcstol and its
// kind, with ERANGE where they clamp. A wide string is printed as its code points in hexadecimal, so nothing depends on
// how a terminal shows text; a comparison is printed as its sign. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 0 3 4
// expect output: copy     68 65 6c 6c 6f 0
// expect output: 1
// expect output: padded   61 62 63 0 0 0 23 23
// expect output: cut      77 78 79 7a 0 0 23 23
// expect output: cat      61 62 63 64 0
// expect output: ncat     61 62 63 64 65 66 0
// expect output: ncat2    61 62 63 64 65 66 78 79 0
// expect output: ncat3    61 62 63 64 65 66 78 79 0
// expect output: 0 -1 1 -1 1
// expect output: 1 -1 1
// expect output: 0 -1 -1 0 0
// expect output: chr      at 2
// expect output: chrnone  none
// expect output: chrnul   at 31
// expect output: rchr     at 17
// expect output: rchrnul  at 31
// expect output: rchrnone none
// expect output: str      at 5
// expect output: strlast  at 26
// expect output: strnone  none
// expect output: strempty at 0
// expect output: strself  at 0
// expect output: strlong  none
// expect output: pbrk     at 6
// expect output: pbrknone none
// expect output: pbrkempty none
// expect output: 6 0 4 3
// expect output: 2 2
// expect output: token    6f 6e 65 0
// expect output: token    74 77 6f 0
// expect output: token    74 68 72 65 65 0
// expect output: token    66 6f 75 72 0
// expect output: 1
// expect output: 1
// expect output: memcpy   61 0 62 0 63 64 65 66
// expect output: overlap  61 61 0 62 0 63 65 66
// expect output: overlap2 0 62 0 63 65 63 65 66
// expect output: memset   20ac 20ac 20ac 63 65 63 65 66
// expect output: 0 -1 0 1
// expect output: 0
// expect output: memchr   at 4
// expect output: memchrnul at 1
// expect output: memchrno none
// expect output: 12345 5 0 | 12345 5 0 | 12345 0 | 12345 0
// expect output: -42 5 0 | 18446744073709551574 5 0 | -42 0 | 18446744073709551574 0
// expect output: 7 2 0 | 7 2 0 | 7 0 | 7 0
// expect output: 31 4 0 | 31 4 0 | 31 0 | 31 0
// expect output: 31 4 0 | 31 4 0 | 31 0 | 31 0
// expect output: 0 1 0 | 0 1 0 | 0 0 | 0 0
// expect output: 5 5 0 | 5 5 0 | 5 0 | 5 0
// expect output: 2 4 0 | 2 4 0 | 2 0 | 2 0
// expect output: 493 4 0 | 493 4 0 | 493 0 | 493 0
// expect output: 1295 2 0 | 1295 2 0 | 1295 0 | 1295 0
// expect output: 9223372036854775807 19 0 | 9223372036854775807 19 0 | 9223372036854775807 0 | 9223372036854775807 0
// expect output: 9223372036854775807 19 1 | 9223372036854775808 19 0 | 9223372036854775807 1 | 9223372036854775808 0
// expect output: -9223372036854775808 20 0 | 9223372036854775808 20 0 | -9223372036854775808 0 | 9223372036854775808 0
// expect output: -9223372036854775808 20 1 | 9223372036854775807 20 0 | -9223372036854775808 1 | 9223372036854775807 0
// expect output: 9223372036854775807 20 1 | 18446744073709551615 20 0 | 9223372036854775807 1 | 18446744073709551615 0
// expect output: 9223372036854775807 20 1 | 18446744073709551615 20 1 | 9223372036854775807 1 | 18446744073709551615 1
// expect output: -1 2 0 | 18446744073709551615 2 0 | -1 0 | 18446744073709551615 0
// expect output: 0 0 0 | 0 0 0 | 0 0 | 0 0
// expect output: 0 0 0 | 0 0 0 | 0 0 | 0 0
// expect output: 0 0 0 | 0 0 0 | 0 0 | 0 0
// expect output: 0 0 0 | 0 0 0 | 0 0 | 0 0
// expect output: 12 2 0 | 12 2 0 | 12 0 | 12 0
// expect output: 5 7 0 | 5 7 0 | 5 0 | 5 0

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <wchar.h>

static void Show(const char* _label, const wchar_t* _text, size_t _count)
{
  printf("%-8s", _label);
  for (size_t index = 0; index < _count; ++index)
  {
    printf(" %x", (unsigned)_text[index]);
  }
  printf("\n");
}

static int Sign(int _value)
{
  return (_value > 0) - (_value < 0);
}

static void Where(const char* _label, const wchar_t* _base, const wchar_t* _found)
{
  if (_found == NULL)
  {
    printf("%-8s none\n", _label);
  }
  else
  {
    printf("%-8s at %td\n", _label, _found - _base);
  }
}

static void Number(const wchar_t* _text, int _base)
{
  wchar_t* end = NULL;
  errno = 0;
  const long signedValue = wcstol(_text, &end, _base);
  const ptrdiff_t signedEnd = end - _text;
  const int signedRange = errno == ERANGE;
  errno = 0;
  const unsigned long unsignedValue = wcstoul(_text, &end, _base);
  const ptrdiff_t unsignedEnd = end - _text;
  const int unsignedRange = errno == ERANGE;
  errno = 0;
  const long long longValue = wcstoll(_text, NULL, _base);
  const int longRange = errno == ERANGE;
  errno = 0;
  const unsigned long long unsignedLongValue = wcstoull(_text, NULL, _base);
  const int unsignedLongRange = errno == ERANGE;
  printf("%ld %td %d | %lu %td %d | %lld %d | %llu %d\n", signedValue, signedEnd, signedRange, unsignedValue, unsignedEnd, unsignedRange,
         longValue, longRange, unsignedLongValue, unsignedLongRange);
}

int main(void)
{
  // Length, with a character outside the Basic Multilingual Plane, and a character that is not ASCII.
  printf("%zu %zu %zu\n", wcslen(L""), wcslen(L"abc"), wcslen(L"a\u00e9\u20ac\U0001F600"));

  wchar_t buffer[16];
  wchar_t* result = wcscpy(buffer, L"hello");
  Show("copy", buffer, 6);
  printf("%d\n", result == buffer);

  // wcsncpy pads with null characters, and does not end what it fills.
  for (int index = 0; index < 12; ++index)
  {
    buffer[index] = L'#';
  }
  wcsncpy(buffer, L"abc", 6);
  Show("padded", buffer, 8);
  wcsncpy(buffer, L"wxyz123", 4);
  Show("cut", buffer, 8);

  // Concatenation, and wcsncat which always ends what it appends.
  wcscpy(buffer, L"ab");
  wcscat(buffer, L"cd");
  Show("cat", buffer, 5);
  wcsncat(buffer, L"efgh", 2);
  Show("ncat", buffer, 7);
  wcsncat(buffer, L"xy", 10);
  Show("ncat2", buffer, 9);
  wcsncat(buffer, L"", 3);
  Show("ncat3", buffer, 9);

  // Comparison, as the sign of the difference. A longer string with the same start is greater, and the character after
  // the first difference decides.
  printf("%d %d %d %d %d\n", Sign(wcscmp(L"abc", L"abc")), Sign(wcscmp(L"abc", L"abd")), Sign(wcscmp(L"abd", L"abc")),
         Sign(wcscmp(L"ab", L"abc")), Sign(wcscmp(L"abc", L"ab")));
  printf("%d %d %d\n", Sign(wcscmp(L"\u00e9", L"z")), Sign(wcscmp(L"z", L"\U0001F600")), Sign(wcscmp(L"\u20ac", L"\u00e9")));
  printf("%d %d %d %d %d\n", Sign(wcsncmp(L"abcx", L"abcy", 3)), Sign(wcsncmp(L"abcx", L"abcy", 4)), Sign(wcsncmp(L"ab", L"abc", 5)),
         Sign(wcsncmp(L"zzz", L"aaa", 0)), Sign(wcsncmp(L"ab\0x", L"ab\0y", 4)));

  // Searches.
  const wchar_t text[] = L"find the needle in the haystack";
  Where("chr", text, wcschr(text, L'n'));
  Where("chrnone", text, wcschr(text, L'z'));
  Where("chrnul", text, wcschr(text, L'\0'));
  Where("rchr", text, wcsrchr(text, L'n'));
  Where("rchrnul", text, wcsrchr(text, L'\0'));
  Where("rchrnone", text, wcsrchr(text, L'Z'));
  Where("str", text, wcsstr(text, L"the"));
  Where("strlast", text, wcsstr(text, L"stack"));
  Where("strnone", text, wcsstr(text, L"thee"));
  Where("strempty", text, wcsstr(text, L""));
  Where("strself", text, wcsstr(text, text));
  Where("strlong", L"ab", wcsstr(L"ab", L"abc"));
  Where("pbrk", text, wcspbrk(text, L"xyzh"));
  Where("pbrknone", text, wcspbrk(text, L"XYZ"));
  Where("pbrkempty", text, wcspbrk(text, L""));
  printf("%zu %zu %zu %zu\n", wcsspn(L"aabbccd", L"abc"), wcsspn(L"xyz", L"abc"), wcscspn(L"aabbccd", L"cd"), wcscspn(L"abc", L"xyz"));
  printf("%zu %zu\n", wcsspn(L"\u00e9\u00e9z", L"\u00e9"), wcscspn(L"ab\U0001F600c", L"\U0001F600"));

  // wcstok: a pointer of the caller's, empty fields skipped, and the end of the text.
  wchar_t tokens[] = L"  one, two;;three   four,";
  wchar_t* rest = NULL;
  wchar_t* token = wcstok(tokens, L" ,;", &rest);
  while (token != NULL)
  {
    Show("token", token, wcslen(token) + 1);
    token = wcstok(NULL, L" ,;", &rest);
  }
  printf("%d\n", rest == NULL);
  wchar_t none[] = L" ,, ";
  printf("%d\n", wcstok(none, L" ,", &rest) == NULL);

  // The memory routines: with null characters among what they work on.
  wchar_t blockA[8] = {L'a', 0, L'b', 0, L'c', L'd', L'e', L'f'};
  wchar_t blockB[8];
  wmemcpy(blockB, blockA, 8);
  Show("memcpy", blockB, 8);
  wmemmove(blockB + 1, blockB, 5);
  Show("overlap", blockB, 8);
  wmemmove(blockB, blockB + 2, 5);
  Show("overlap2", blockB, 8);
  wmemset(blockB, L'\u20ac', 3);
  Show("memset", blockB, 8);
  printf("%d %d %d %d\n", Sign(wmemcmp(blockA, blockA, 8)), Sign(wmemcmp(L"ab\0c", L"ab\0d", 4)), Sign(wmemcmp(L"ab\0c", L"ab\0d", 3)),
         Sign(wmemcmp(L"b", L"a", 1)));
  printf("%d\n", wmemcmp(L"x", L"y", 0));
  Where("memchr", blockA, wmemchr(blockA, L'c', 8));
  Where("memchrnul", blockA, wmemchr(blockA, L'\0', 8));
  Where("memchrno", blockA, wmemchr(blockA, L'c', 4));

  // Numbers: the wide forms of strtol, strtoul, strtoll and strtoull.
  Number(L"12345", 10);
  Number(L"  -42xyz", 10);
  Number(L"+7", 10);
  Number(L"0x1F", 0);
  Number(L"0x1F", 16);
  Number(L"0X", 16);
  Number(L"0b101", 0);
  Number(L"0b102", 0);
  Number(L"0755", 0);
  Number(L"zz", 36);
  Number(L"9223372036854775807", 10);
  Number(L"9223372036854775808", 10);
  Number(L"-9223372036854775808", 10);
  Number(L"-9223372036854775809", 10);
  Number(L"18446744073709551615", 10);
  Number(L"18446744073709551616", 10);
  Number(L"-1", 10);
  Number(L"none", 10);
  Number(L"", 10);
  Number(L"\u0661\u0662", 10);
  Number(L"\uFF11\uFF12", 10);
  Number(L"12\u00e9", 10);
  Number(L"\t\n\v\f\r 5", 10);
  return 0;
}
