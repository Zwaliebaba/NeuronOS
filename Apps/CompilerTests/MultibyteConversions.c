// Apps/CompilerTests/MultibyteConversions.c
//
// The conversions between multibyte characters, which are UTF-8 in the "C.UTF-8" locale, and wide characters and UTF-16
// and UTF-32 code units (C23 7.24.7, 7.30.1, 7.31.6): a character of every length, each kind of encoding error with errno,
// input that stops part way through a character and goes on in a later call, and a surrogate pair split into two units
// and joined from them. A result is printed as a signed number, so that (size_t)-1, -2 and -3 read as themselves. What it
// prints and the status it ends with are below.
//
// expect status: 0
// expect output: C.UTF-8 C.UTF-8
// expect output: ascii      mbrtowc 1 41 init 1 | c32 1 41 | c16 1 41 | len 1
// expect output: ascii+     mbrtowc 1 41 init 1 | c32 1 41 | c16 1 41 | len 1
// expect output: nul        mbrtowc 0 0 init 1 | c32 0 0 | c16 0 0 | len 0
// expect output: two        mbrtowc 2 e9 init 1 | c32 2 e9 | c16 2 e9 | len 2
// expect output: two+       mbrtowc 2 e9 init 1 | c32 2 e9 | c16 2 e9 | len 2
// expect output: two min    mbrtowc 2 80 init 1 | c32 2 80 | c16 2 80 | len 2
// expect output: two max    mbrtowc 2 7ff init 1 | c32 2 7ff | c16 2 7ff | len 2
// expect output: three      mbrtowc 3 20ac init 1 | c32 3 20ac | c16 3 20ac | len 3
// expect output: three min  mbrtowc 3 800 init 1 | c32 3 800 | c16 3 800 | len 3
// expect output: three max  mbrtowc 3 ffff init 1 | c32 3 ffff | c16 3 ffff | len 3
// expect output: before sur mbrtowc 3 d7ff init 1 | c32 3 d7ff | c16 3 d7ff | len 3
// expect output: after sur  mbrtowc 3 e000 init 1 | c32 3 e000 | c16 3 e000 | len 3
// expect output: four       mbrtowc 4 1f600 init 1 | c32 4 1f600 | c16 4 d83d | len 4
// expect output: four+      mbrtowc 4 1f600 init 1 | c32 4 1f600 | c16 4 d83d | len 4
// expect output: four min   mbrtowc 4 10000 init 1 | c32 4 10000 | c16 4 d800 | len 4
// expect output: four max   mbrtowc 4 10ffff init 1 | c32 4 10ffff | c16 4 dbff | len 4
// expect output: ascii 7f   mbrtowc 1 7f init 1 | c32 1 7f | c16 1 7f | len 1
// expect output: cont       mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: cont bf    mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: c0 80      mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: c1 bf      mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: e0 80 80   mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: e0 9f bf   mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: f0 80 80 80 mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: f0 8f bf bf mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: sur d800   mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: sur dfff   mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: fe         mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: ff         mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: cut 2      mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: cut 3      mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: cut 3b     mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: cut 4      mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: cut nul    mbrtowc -1 errno 1 | c32 -1 | c16 -1 | len -1
// expect output: part 1/2   mbrtowc -2 init 0 | c32 -2 | c16 -2 | len -2
// expect output: part 1/3   mbrtowc -2 init 0 | c32 -2 | c16 -2 | len -2
// expect output: part 2/3   mbrtowc -2 init 0 | c32 -2 | c16 -2 | len -2
// expect output: part 1/4   mbrtowc -2 init 0 | c32 -2 | c16 -2 | len -2
// expect output: part 2/4   mbrtowc -2 init 0 | c32 -2 | c16 -2 | len -2
// expect output: part 3/4   mbrtowc -2 init 0 | c32 -2 | c16 -2 | len -2
// expect output: no bytes   mbrtowc -2 init 1 | c32 -2 | c16 -2 | len -2
// expect output: nul        wcrtomb 1 00 | c32rtomb 1 00
// expect output: 7f         wcrtomb 1 7f | c32rtomb 1 7f
// expect output: 80         wcrtomb 2 c2 80 | c32rtomb 2 c2 80
// expect output: 7ff        wcrtomb 2 df bf | c32rtomb 2 df bf
// expect output: 800        wcrtomb 3 e0 a0 80 | c32rtomb 3 e0 a0 80
// expect output: d7ff       wcrtomb 3 ed 9f bf | c32rtomb 3 ed 9f bf
// expect output: e000       wcrtomb 3 ee 80 80 | c32rtomb 3 ee 80 80
// expect output: ffff       wcrtomb 3 ef bf bf | c32rtomb 3 ef bf bf
// expect output: 10000      wcrtomb 4 f0 90 80 80 | c32rtomb 4 f0 90 80 80
// expect output: 10ffff     wcrtomb 4 f4 8f bf bf | c32rtomb 4 f4 8f bf bf
// expect output: d800       wcrtomb -1 errno 1 | c32rtomb -1 errno 1
// expect output: dbff       wcrtomb -1 errno 1 | c32rtomb -1 errno 1
// expect output: dc00       wcrtomb -1 errno 1 | c32rtomb -1 errno 1
// expect output: dfff       wcrtomb -1 errno 1 | c32rtomb -1 errno 1
// expect output: 1 1
// expect output: step 0: -2 0 0
// expect output: step 1: -2 0 0
// expect output: step 2: -2 0 0
// expect output: step 3: 1 1f600 1
// expect output: step 4: 1 5a 1
// expect output: -2 2 1f600
// expect output: -2 0 -1 0 1 1 71
// expect output: 3 1
// expect output: 1
// expect output: c16 1 61 init 1
// expect output: c16 4 d83d init 0
// expect output: c16 -3 de00 init 1
// expect output: c16 1 7a init 1
// expect output: c16 3 20ac init 1
// expect output: split -2 2 d83d -3 de00 1 6b
// expect output: 4 -3
// expect output: de00
// expect output: 0 0 4 1 f0 9f 98 80
// expect output: 3  e2 82 ac 1 41 1
// expect output: lone low -1 1
// expect output: high then ascii 0 -1 1
// expect output: high then high 0 -1 1
// expect output: 0 4  f4 8f bf bf
// expect output: 0 1
// expect output: 1
// expect output: 41 0 ffffffff ffffffff ffffffff
// expect output: 65 0 -1 -1 -1
// expect output: count 5 1
// expect output: all 5 1
// expect output: wide: 61 e9 20ac 1f600 7a 0
// expect output: limit 0: 0 at 0
// expect output: limit 1: 1 at 1
// expect output: limit 2: 2 at 3
// expect output: limit 3: 3 at 6
// expect output: limit 4: 4 at 10
// expect output: limit 5: 5 at 11
// expect output: limit 6: 5 at -1
// expect output: 2 3
// expect output: joined: 61 e9 20ac 1f600 7a 0
// expect output: bad -1 at 4 1
// expect output: bad count -1 at 0 1
// expect output: cut -1 at 2 1
// expect output: empty 0 1
// expect output: bytes 11 1
// expect output: written 11 1 61 c3 a9 e2 82 ac f0 9f 98 80 7a 00
// expect output: limit 0: 0 at 0 next 55
// expect output: limit 1: 1 at 1 next 55
// expect output: limit 2: 1 at 1 next 55
// expect output: limit 3: 3 at 2 next 55
// expect output: limit 4: 3 at 2 next 55
// expect output: limit 5: 3 at 2 next 55
// expect output: limit 6: 6 at 3 next 55
// expect output: limit 7: 6 at 3 next 55
// expect output: limit 8: 6 at 3 next 55
// expect output: limit 9: 6 at 3 next 55
// expect output: limit 10: 10 at 4 next 55
// expect output: limit 11: 11 at 5 next 55
// expect output: limit 12: 11 at -1 next 00
// expect output: invalid -1 at 2 1
// expect output: invalid count -1 at 0
// expect output: 0 0 0
// expect output: 1 2 3 4
// expect output: 0 -1
// expect output: -1 1
// expect output: 3 20ac
// expect output: 4 1f600
// expect output: -1 -1
// expect output: 3 e2 82 ac 4 f4 8f bf bf -1 1
// expect output: 5 mbstowcs: 68 e9 6c 6c 6f 0
// expect output: 5 3
// expect output: -1
// expect output: 6  68 c3 a9 6c 6c 6f 00
// expect output: 6 1
// expect output: -1
// expect output: C.UTF-8 C.UTF-8
// expect output: 1
// expect output: 1 1 1
// expect output: 0 1 2 3 4 5 6
// expect output: [.] [] [] [] [] []
// expect output: [] [] [] [] 1 1 1 1
// expect output: 1 1 1 1 1 1 1 1
// expect output: 1 1 1

#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>
#include <wchar.h>

static long Signed(size_t _result)
{
  return (long)_result;
}

static void Bytes(const unsigned char* _bytes, size_t _count)
{
  for (size_t index = 0; index < _count; ++index)
  {
    printf(" %02x", (unsigned)_bytes[index]);
  }
}

/// One mbrtowc, mbrtoc32 and mbrtoc16 on the same bytes from the initial state.
static void Read(const char* _label, const unsigned char* _bytes, size_t _count)
{
  mbstate_t state;
  memset(&state, 0, sizeof state);
  wchar_t wide = 0x7777;
  errno = 0;
  const size_t result = mbrtowc(&wide, (const char*)_bytes, _count, &state);
  const int isError = errno == EILSEQ;
  printf("%-10s mbrtowc %ld", _label, Signed(result));
  if (result <= 4)
  {
    printf(" %x init %d", (unsigned)wide, mbsinit(&state) != 0);
  }
  else if (result == (size_t)-1)
  {
    printf(" errno %d", isError);
  }
  else
  {
    printf(" init %d", mbsinit(&state) != 0);
  }

  memset(&state, 0, sizeof state);
  char32_t unit32 = 0x7777;
  errno = 0;
  const size_t result32 = mbrtoc32(&unit32, (const char*)_bytes, _count, &state);
  printf(" | c32 %ld", Signed(result32));
  if (result32 <= 4)
  {
    printf(" %x", (unsigned)unit32);
  }

  memset(&state, 0, sizeof state);
  char16_t unit16 = 0x7777;
  errno = 0;
  const size_t result16 = mbrtoc16(&unit16, (const char*)_bytes, _count, &state);
  printf(" | c16 %ld", Signed(result16));
  if (result16 <= 4)
  {
    printf(" %x", (unsigned)unit16);
  }

  memset(&state, 0, sizeof state);
  errno = 0;
  const size_t length = mbrlen((const char*)_bytes, _count, &state);
  printf(" | len %ld\n", Signed(length));
}

static void Write(const char* _label, unsigned long _codePoint)
{
  char buffer[8];
  memset(buffer, 0x55, sizeof buffer);
  mbstate_t state;
  memset(&state, 0, sizeof state);
  errno = 0;
  const size_t result = wcrtomb(buffer, (wchar_t)_codePoint, &state);
  printf("%-10s wcrtomb %ld", _label, Signed(result));
  if (result <= 4)
  {
    Bytes((const unsigned char*)buffer, result);
  }
  else
  {
    printf(" errno %d", errno == EILSEQ);
  }
  memset(buffer, 0x55, sizeof buffer);
  errno = 0;
  const size_t result32 = c32rtomb(buffer, (char32_t)_codePoint, &state);
  printf(" | c32rtomb %ld", Signed(result32));
  if (result32 <= 4)
  {
    Bytes((const unsigned char*)buffer, result32);
  }
  else
  {
    printf(" errno %d", errno == EILSEQ);
  }
  printf("\n");
}

static void ShowWide(const char* _label, const wchar_t* _text, size_t _count)
{
  printf("%s:", _label);
  for (size_t index = 0; index < _count; ++index)
  {
    printf(" %x", (unsigned)_text[index]);
  }
  printf("\n");
}

int main(void)
{
  const char* name = setlocale(LC_ALL, "C.UTF-8");
  printf("%s %s\n", name, setlocale(LC_ALL, NULL));

  // A character of each length, with bytes after it that are not read, and the null character.
  Read("ascii", (const unsigned char*)"A", 1);
  Read("ascii+", (const unsigned char*)"Abc", 3);
  Read("nul", (const unsigned char*)"\0xyz", 4);
  Read("two", (const unsigned char*)"\xc3\xa9", 2);
  Read("two+", (const unsigned char*)"\xc3\xa9zz", 4);
  Read("two min", (const unsigned char*)"\xc2\x80", 2);
  Read("two max", (const unsigned char*)"\xdf\xbf", 2);
  Read("three", (const unsigned char*)"\xe2\x82\xac", 3);
  Read("three min", (const unsigned char*)"\xe0\xa0\x80", 3);
  Read("three max", (const unsigned char*)"\xef\xbf\xbf", 3);
  Read("before sur", (const unsigned char*)"\xed\x9f\xbf", 3);
  Read("after sur", (const unsigned char*)"\xee\x80\x80", 3);
  Read("four", (const unsigned char*)"\xf0\x9f\x98\x80", 4);
  Read("four+", (const unsigned char*)"\xf0\x9f\x98\x80\xf0", 5);
  Read("four min", (const unsigned char*)"\xf0\x90\x80\x80", 4);
  Read("four max", (const unsigned char*)"\xf4\x8f\xbf\xbf", 4);
  Read("ascii 7f", (const unsigned char*)"\x7f", 1);

  // Characters that are not valid: a lone continuation byte, a lead byte no character begins with, an overlong form of
  // each length, a surrogate, a value above U+10FFFF, and a character cut off by a byte that does not continue it.
  Read("cont", (const unsigned char*)"\x80", 1);
  Read("cont bf", (const unsigned char*)"\xbf\x80", 2);
  Read("c0 80", (const unsigned char*)"\xc0\x80", 2);
  Read("c1 bf", (const unsigned char*)"\xc1\xbf", 2);
  Read("e0 80 80", (const unsigned char*)"\xe0\x80\x80", 3);
  Read("e0 9f bf", (const unsigned char*)"\xe0\x9f\xbf", 3);
  Read("f0 80 80 80", (const unsigned char*)"\xf0\x80\x80\x80", 4);
  Read("f0 8f bf bf", (const unsigned char*)"\xf0\x8f\xbf\xbf", 4);
  Read("sur d800", (const unsigned char*)"\xed\xa0\x80", 3);
  Read("sur dfff", (const unsigned char*)"\xed\xbf\xbf", 3);
  Read("fe", (const unsigned char*)"\xfe", 1);
  Read("ff", (const unsigned char*)"\xff", 1);
  Read("cut 2", (const unsigned char*)"\xc3\x41", 2);
  Read("cut 3", (const unsigned char*)"\xe2\x82\x41", 3);
  Read("cut 3b", (const unsigned char*)"\xe2\x41\xac", 3);
  Read("cut 4", (const unsigned char*)"\xf0\x9f\x98\x41", 4);
  Read("cut nul", (const unsigned char*)"\xe2\x82\x00", 3);

  // Input that ends inside a character: the count and the state say so, and the next call goes on.
  Read("part 1/2", (const unsigned char*)"\xc3", 1);
  Read("part 1/3", (const unsigned char*)"\xe2", 1);
  Read("part 2/3", (const unsigned char*)"\xe2\x82", 2);
  Read("part 1/4", (const unsigned char*)"\xf0", 1);
  Read("part 2/4", (const unsigned char*)"\xf0\x9f", 2);
  Read("part 3/4", (const unsigned char*)"\xf0\x9f\x98", 3);
  Read("no bytes", (const unsigned char*)"a", 0);

  // Characters written, from the edges of each length, and values that are no character.
  Write("nul", 0);
  Write("7f", 0x7F);
  Write("80", 0x80);
  Write("7ff", 0x7FF);
  Write("800", 0x800);
  Write("d7ff", 0xD7FF);
  Write("e000", 0xE000);
  Write("ffff", 0xFFFF);
  Write("10000", 0x10000);
  Write("10ffff", 0x10FFFF);
  Write("d800", 0xD800);
  Write("dbff", 0xDBFF);
  Write("dc00", 0xDC00);
  Write("dfff", 0xDFFF);
  {
    mbstate_t state;
    memset(&state, 0, sizeof state);
    printf("%ld %ld\n", Signed(wcrtomb(NULL, L'x', &state)), Signed(c32rtomb(NULL, U'x', &state)));
  }

  // A character that comes in pieces: one byte at a time, then the lengths of what was left.
  {
    const unsigned char bytes[] = {0xf0, 0x9f, 0x98, 0x80, 'Z'};
    mbstate_t state;
    memset(&state, 0, sizeof state);
    wchar_t wide = 0;
    for (size_t index = 0; index < sizeof bytes; ++index)
    {
      const size_t result = mbrtowc(&wide, (const char*)bytes + index, 1, &state);
      printf("step %zu: %ld %x %d\n", index, Signed(result), result <= 4 ? (unsigned)wide : 0u, mbsinit(&state) != 0);
    }
    // And in two calls, the second with more than the character needs.
    memset(&state, 0, sizeof state);
    printf("%ld ", Signed(mbrtowc(&wide, (const char*)bytes, 2, &state)));
    printf("%ld %x\n", Signed(mbrtowc(&wide, (const char*)bytes + 2, 3, &state)), (unsigned)wide);
    // A null pointer for the character, and a null pointer for the bytes, which ends a character in progress.
    memset(&state, 0, sizeof state);
    printf("%ld ", Signed(mbrtowc(&wide, (const char*)bytes, 2, &state)));
    printf("%d ", mbsinit(&state) != 0);
    printf("%ld ", Signed(mbrtowc(NULL, NULL, 0, &state)));
    memset(&state, 0, sizeof state);
    printf("%ld ", Signed(mbrtowc(NULL, NULL, 0, &state)));
    printf("%d ", mbsinit(&state) != 0);
    printf("%ld %x\n", Signed(mbrtowc(&wide, "q", 1, &state)), (unsigned)wide);
    memset(&state, 0, sizeof state);
    printf("%ld %d\n", Signed(mbrtowc(NULL, "\xe2\x82\xac", 3, &state)), mbsinit(&state) != 0);
    printf("%d\n", mbsinit(NULL) != 0);
  }

  // UTF-16: a character outside the plane is two units, the second given by a call that uses no input.
  {
    const char text[] = "a\xf0\x9f\x98\x80z\xe2\x82\xac";
    mbstate_t state;
    memset(&state, 0, sizeof state);
    size_t at = 0;
    const size_t total = sizeof text - 1;
    int calls = 0;
    while (at < total && calls < 12)
    {
      char16_t unit = 0;
      const size_t result = mbrtoc16(&unit, text + at, total - at, &state);
      printf("c16 %ld %x init %d\n", Signed(result), (unsigned)unit, mbsinit(&state) != 0);
      if (result <= 4)
      {
        at += result;
      }
      ++calls;
    }
    // A pair split between two calls at the input as well.
    memset(&state, 0, sizeof state);
    char16_t unit = 0;
    printf("split %ld ", Signed(mbrtoc16(&unit, "\xf0\x9f", 2, &state)));
    printf("%ld %x ", Signed(mbrtoc16(&unit, "\x98\x80", 2, &state)), (unsigned)unit);
    printf("%ld %x ", Signed(mbrtoc16(&unit, "", 1, &state)), (unsigned)unit);
    printf("%ld %x\n", Signed(mbrtoc16(&unit, "k", 1, &state)), (unsigned)unit);
    // The null character, and a null pointer for the unit.
    memset(&state, 0, sizeof state);
    printf("%ld %ld\n", Signed(mbrtoc16(NULL, "\xf0\x9f\x98\x80", 4, &state)), Signed(mbrtoc16(&unit, "", 1, &state)));
    printf("%x\n", (unsigned)unit);
  }

  // UTF-16 to bytes: a pair joined, and everything that is wrong with one.
  {
    char buffer[8];
    mbstate_t state;
    memset(&state, 0, sizeof state);
    memset(buffer, 0x55, sizeof buffer);
    printf("%ld %d ", Signed(c16rtomb(buffer, 0xD83D, &state)), mbsinit(&state) != 0);
    const size_t joined = c16rtomb(buffer, 0xDE00, &state);
    printf("%ld %d", Signed(joined), mbsinit(&state) != 0);
    Bytes((const unsigned char*)buffer, joined);
    printf("\n");
    memset(&state, 0, sizeof state);
    printf("%ld ", Signed(c16rtomb(buffer, 0x20AC, &state)));
    Bytes((const unsigned char*)buffer, 3);
    printf(" %ld", Signed(c16rtomb(buffer, 0x41, &state)));
    Bytes((const unsigned char*)buffer, 1);
    printf(" %ld\n", Signed(c16rtomb(buffer, 0, &state)));
    memset(&state, 0, sizeof state);
    errno = 0;
    printf("lone low %ld %d\n", Signed(c16rtomb(buffer, 0xDC00, &state)), errno == EILSEQ);
    memset(&state, 0, sizeof state);
    errno = 0;
    printf("high then ascii %ld ", Signed(c16rtomb(buffer, 0xD800, &state)));
    printf("%ld %d\n", Signed(c16rtomb(buffer, 0x41, &state)), errno == EILSEQ);
    memset(&state, 0, sizeof state);
    errno = 0;
    printf("high then high %ld ", Signed(c16rtomb(buffer, 0xDBFF, &state)));
    printf("%ld %d\n", Signed(c16rtomb(buffer, 0xD800, &state)), errno == EILSEQ);
    memset(&state, 0, sizeof state);
    printf("%ld ", Signed(c16rtomb(buffer, 0xDBFF, &state)));
    printf("%ld ", Signed(c16rtomb(buffer, 0xDFFF, &state)));
    Bytes((const unsigned char*)buffer, 4);
    printf("\n");
    memset(&state, 0, sizeof state);
    printf("%ld %ld\n", Signed(c16rtomb(buffer, 0xD800, &state)), Signed(c16rtomb(NULL, 0, &state)));
    printf("%d\n", mbsinit(&state) != 0);
  }

  // btowc and wctob: only ASCII is a character on its own.
  printf("%x %x %x %x %x\n", (unsigned)btowc('A'), (unsigned)btowc(0), (unsigned)btowc(0x80), (unsigned)btowc(0xE9), (unsigned)btowc(EOF));
  printf("%d %d %d %d %d\n", wctob(L'A'), wctob(0), wctob(0x80), wctob(0xE9), wctob(WEOF));

  // Strings: mbsrtowcs and wcsrtombs, with a limit, a null target, and an error part way.
  {
    const char text[] = "a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80z";
    wchar_t wide[16];
    mbstate_t state;
    const char* source = text;
    memset(&state, 0, sizeof state);
    printf("count %ld %d\n", Signed(mbsrtowcs(NULL, &source, 0, &state)), source == text);
    memset(&state, 0, sizeof state);
    source = text;
    memset(wide, 0x55, sizeof wide);
    const size_t all = mbsrtowcs(wide, &source, 16, &state);
    printf("all %ld %d\n", Signed(all), source == NULL);
    ShowWide("wide", wide, all + 1);
    for (size_t limit = 0; limit <= 6; ++limit)
    {
      memset(&state, 0, sizeof state);
      source = text;
      wide[0] = 0x7777;
      const size_t some = mbsrtowcs(wide, &source, limit, &state);
      printf("limit %zu: %ld at %td\n", limit, Signed(some), source == NULL ? (ptrdiff_t)-1 : source - text);
    }
    // The rest after a limit goes on from where it stopped.
    memset(&state, 0, sizeof state);
    source = text;
    const size_t first = mbsrtowcs(wide, &source, 2, &state);
    const size_t second = mbsrtowcs(wide + 2, &source, 10, &state);
    printf("%ld %ld\n", Signed(first), Signed(second));
    ShowWide("joined", wide, first + second + 1);
    // An error leaves the source at the bad character.
    const char bad[] = "ab\xc3\xa9\xff"
                       "cd";
    memset(&state, 0, sizeof state);
    source = bad;
    errno = 0;
    printf("bad %ld at %td %d\n", Signed(mbsrtowcs(wide, &source, 16, &state)), source - bad, errno == EILSEQ);
    memset(&state, 0, sizeof state);
    source = bad;
    errno = 0;
    printf("bad count %ld at %td %d\n", Signed(mbsrtowcs(NULL, &source, 0, &state)), source - bad, errno == EILSEQ);
    // A character cut short by the end of the text is an error, since nothing follows.
    const char cut[] = "ab\xe2\x82";
    memset(&state, 0, sizeof state);
    source = cut;
    errno = 0;
    printf("cut %ld at %td %d\n", Signed(mbsrtowcs(wide, &source, 16, &state)), source - cut, errno == EILSEQ);
    // Empty.
    memset(&state, 0, sizeof state);
    source = "";
    printf("empty %ld %d\n", Signed(mbsrtowcs(wide, &source, 16, &state)), source == NULL);

    const wchar_t* from = L"a\u00e9\u20ac\U0001F600z";
    char narrow[32];
    memset(&state, 0, sizeof state);
    const wchar_t* sourceWide = from;
    printf("bytes %ld %d\n", Signed(wcsrtombs(NULL, &sourceWide, 0, &state)), sourceWide == from);
    memset(narrow, 0x55, sizeof narrow);
    memset(&state, 0, sizeof state);
    const size_t written = wcsrtombs(narrow, &sourceWide, 32, &state);
    printf("written %ld %d", Signed(written), sourceWide == NULL);
    Bytes((const unsigned char*)narrow, written + 1);
    printf("\n");
    for (size_t limit = 0; limit <= 12; ++limit)
    {
      memset(narrow, 0x55, sizeof narrow);
      memset(&state, 0, sizeof state);
      sourceWide = from;
      const size_t some = wcsrtombs(narrow, &sourceWide, limit, &state);
      printf("limit %zu: %ld at %td next %02x\n", limit, Signed(some), sourceWide == NULL ? (ptrdiff_t)-1 : sourceWide - from,
             (unsigned)(unsigned char)narrow[some]);
    }
    const wchar_t invalid[] = {L'a', L'b', 0xD800, L'c', 0};
    memset(&state, 0, sizeof state);
    sourceWide = invalid;
    errno = 0;
    printf("invalid %ld at %td %d\n", Signed(wcsrtombs(narrow, &sourceWide, 32, &state)), sourceWide - invalid, errno == EILSEQ);
    memset(&state, 0, sizeof state);
    sourceWide = invalid;
    printf("invalid count %ld at %td\n", Signed(wcsrtombs(NULL, &sourceWide, 0, &state)), sourceWide - invalid);
  }

  // The functions of <stdlib.h> that are the same conversions, without a state.
  {
    wchar_t wide = 0;
    char bytes[8];
    printf("%d %d %d\n", mblen(NULL, 0), mbtowc(NULL, NULL, 0), wctomb(NULL, 0));
    printf("%d %d %d %d\n", mblen("A", 1), mblen("\xc3\xa9", 2), mblen("\xe2\x82\xac", 3), mblen("\xf0\x9f\x98\x80", 4));
    printf("%d %d\n", mblen("", 1), mblen("\xe2\x82\xac", 2));
    errno = 0;
    printf("%d %d\n", mblen("\xff", 1), errno == EILSEQ);
    printf("%d %x\n", mbtowc(&wide, "\xe2\x82\xac", 3), (unsigned)wide);
    printf("%d %x\n", mbtowc(&wide, "\xf0\x9f\x98\x80z", 5), (unsigned)wide);
    printf("%d %d\n", mbtowc(&wide, "\xe2", 1), mbtowc(&wide, "x", 0));
    memset(bytes, 0x55, sizeof bytes);
    printf("%d", wctomb(bytes, L'\u20ac'));
    Bytes((const unsigned char*)bytes, 3);
    printf(" %d", wctomb(bytes, 0x10FFFF));
    Bytes((const unsigned char*)bytes, 4);
    errno = 0;
    printf(" %d %d\n", wctomb(bytes, 0xD800), errno == EILSEQ);

    wchar_t target[8];
    memset(target, 0, sizeof target);
    printf("%ld ", Signed(mbstowcs(target, "h\xc3\xa9llo", 8)));
    ShowWide("mbstowcs", target, 6);
    printf("%ld %ld\n", Signed(mbstowcs(NULL, "h\xc3\xa9llo", 0)), Signed(mbstowcs(target, "h\xc3\xa9llo", 3)));
    printf("%ld\n", Signed(mbstowcs(NULL, "a\xffz", 0)));
    char narrow[16];
    memset(narrow, 0x55, sizeof narrow);
    printf("%ld ", Signed(wcstombs(narrow, L"h\u00e9llo", 16)));
    Bytes((const unsigned char*)narrow, 7);
    printf("\n%ld %ld\n", Signed(wcstombs(NULL, L"h\u00e9llo", 0)), Signed(wcstombs(narrow, L"h\u00e9llo", 2)));
    printf("%ld\n", Signed(wcstombs(NULL, L"a\xD800", 0)));
  }

  // The locale: what it is called, what it will take, and what it has.
  {
    printf("%s %s\n", setlocale(LC_CTYPE, "C.UTF-8"), setlocale(LC_NUMERIC, "C.UTF-8"));
    printf("%d\n", setlocale(LC_ALL, "xx_XX.UTF-8") == NULL);
    printf("%d %d %d\n", setlocale(100, "C.UTF-8") == NULL, setlocale(-1, NULL) == NULL, setlocale(LC_ALL, "C.UTF-8") != NULL);
    printf("%d %d %d %d %d %d %d\n", LC_CTYPE, LC_NUMERIC, LC_TIME, LC_COLLATE, LC_MONETARY, LC_MESSAGES, LC_ALL);
    const struct lconv* conventions = localeconv();
    printf("[%s] [%s] [%s] [%s] [%s] [%s]\n", conventions->decimal_point, conventions->thousands_sep, conventions->grouping,
           conventions->int_curr_symbol, conventions->currency_symbol, conventions->mon_decimal_point);
    printf("[%s] [%s] [%s] [%s] %d %d %d %d\n", conventions->mon_thousands_sep, conventions->mon_grouping, conventions->positive_sign,
           conventions->negative_sign, conventions->int_frac_digits == CHAR_MAX, conventions->frac_digits == CHAR_MAX,
           conventions->p_cs_precedes == CHAR_MAX, conventions->n_cs_precedes == CHAR_MAX);
    printf("%d %d %d %d %d %d %d %d\n", conventions->p_sep_by_space == CHAR_MAX, conventions->n_sep_by_space == CHAR_MAX,
           conventions->p_sign_posn == CHAR_MAX, conventions->n_sign_posn == CHAR_MAX, conventions->int_p_cs_precedes == CHAR_MAX,
           conventions->int_n_cs_precedes == CHAR_MAX, conventions->int_p_sep_by_space == CHAR_MAX,
           conventions->int_n_sep_by_space == CHAR_MAX);
    printf("%d %d %d\n", conventions->int_p_sign_posn == CHAR_MAX, conventions->int_n_sign_posn == CHAR_MAX, localeconv() == conventions);
  }
  return 0;
}
