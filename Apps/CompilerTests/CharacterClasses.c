// Apps/CompilerTests/CharacterClasses.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 62
// expect output: 5449
// expect output: 52
// expect output: 4914
// expect output: 2
// expect output: 43
// expect output: 33
// expect output: 656
// expect output: 10
// expect output: 535
// expect output: 94
// expect output: 7567
// expect output: 26
// expect output: 2873
// expect output: 95
// expect output: 7600
// expect output: 32
// expect output: 2118
// expect output: 6
// expect output: 93
// expect output: 26
// expect output: 2041
// expect output: 22
// expect output: 1549
// expect output: 26
// expect output: 26
// expect output: 8960
// expect output: 7296
// expect output: 113
// expect output: 81
// expect output: 53
// expect output: 91
// expect output: 0
// expect output: 0
// expect output: -1
// expect output: -1
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 1
// expect output: 1
// expect output: 1
#include "Print.h"

#include <ctype.h>

static long Count(int (*_class)(int))
{
  long count = 0;
  for (int character = 0; character < 128; ++character)
  {
    if (_class(character) != 0)
    {
      ++count;
    }
  }
  return count;
}

// A checksum of which characters are in the class: the sum of 1 + character over the members, which tells two classes
// of equal count apart.
static long Sum(int (*_class)(int))
{
  long sum = 0;
  for (int character = 0; character < 128; ++character)
  {
    if (_class(character) != 0)
    {
      sum += 1 + character;
    }
  }
  return sum;
}

static void Report(int (*_class)(int))
{
  PrintNumber(Count(_class));
  PrintNumber(Sum(_class));
}

int main(void)
{
  Report(isalnum);
  Report(isalpha);
  Report(isblank);
  Report(iscntrl);
  Report(isdigit);
  Report(isgraph);
  Report(islower);
  Report(isprint);
  Report(ispunct);
  Report(isspace);
  Report(isupper);
  Report(isxdigit);

  // The case mappings over all of ASCII: how many change, and what the results add up to.
  long lowerChanged = 0;
  long upperChanged = 0;
  long lowerSum = 0;
  long upperSum = 0;
  for (int character = 0; character < 128; ++character)
  {
    lowerChanged += tolower(character) != character;
    upperChanged += toupper(character) != character;
    lowerSum += tolower(character);
    upperSum += toupper(character);
  }
  PrintNumber(lowerChanged);
  PrintNumber(upperChanged);
  PrintNumber(lowerSum);
  PrintNumber(upperSum);
  PrintNumber(tolower('Q'));
  PrintNumber(toupper('q'));
  PrintNumber(tolower('5'));
  PrintNumber(toupper('['));

  // EOF is in no class and its own case.
  PrintNumber(isalnum(EOF) + isalpha(EOF) + isblank(EOF) + iscntrl(EOF) + isdigit(EOF) + isgraph(EOF));
  PrintNumber(islower(EOF) + isprint(EOF) + ispunct(EOF) + isspace(EOF) + isupper(EOF) + isxdigit(EOF));
  PrintNumber(tolower(EOF));
  PrintNumber(toupper(EOF));

  // Spot checks of the edges.
  PrintNumber(isspace('\n') && isspace('\v') && isspace('\f') && isspace('\r') && isspace('\t') && isspace(' '));
  PrintNumber(isblank('\n'));
  PrintNumber(isprint(' ') && !isgraph(' '));
  PrintNumber(iscntrl(127) && iscntrl(0) && !iscntrl(32));
  PrintNumber(isxdigit('f') && isxdigit('F') && !isxdigit('g') && !isxdigit('G'));
  PrintNumber(ispunct('/') && ispunct(':') && ispunct('@') && ispunct('[') && ispunct('`') && ispunct('{') && ispunct('~'));
  return 0;
}
