// Apps/CompilerTests/StringRoutines.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 0
// expect output: 2
// expect output: -1
// expect output: -1
// expect output: -1
// expect output: 0
// expect output: 0
// expect output: 3
// expect output: abc....
// expect output: -1
// expect output: xyz....
// expect output: -1
// expect output: xyz....
// expect output: hello
// expect output: 0
// expect output: 97
// expect output: 98
// expect output: 0
// expect output: 0
// expect output: 120
// expect output: 99
// expect output: 120
// expect output: 97
// expect output: abcd
// expect output: abcd
// expect output: abcdef
// expect output: abcdefij
// expect output: abcdefij
// expect output: xy
// expect output: 0
// expect output: -1
// expect output: 1
// expect output: 0
// expect output: -1
// expect output: 1
// expect output: -1
// expect output: 1
// expect output: 1
// expect output: 0
// expect output: -1
// expect output: 0
// expect output: -1
// expect output: 0
// expect output: -1
// expect output: 1
// expect output: 0
// expect output: 0
// expect output: 2
// expect output: 10
// expect output: -1
// expect output: 11
// expect output: 0
// expect output: 0
// expect output: 9
// expect output: 10
// expect output: -1
// expect output: 11
// expect output: 0
// expect output: 0
// expect output: 6
// expect output: 4
// expect output: -1
// expect output: -1
// expect output: 0
// expect output: -1
// expect output: 1
// expect output: 4
// expect output: 0
// expect output: 0
// expect output: 3
// expect output: 0
// expect output: 4
// expect output: 6
// expect output: 0
// expect output: 0
// expect output: 3
// expect output: 4
// expect output: 0
// expect output: 10
// expect output: -1
// expect output: -1
// expect output: 6
// expect output: abcdef
// expect output: 6
// expect output: 0
// expect output: 0
// expect output: duplicate
// expect output: 1
// expect output: 0
// expect output: abc
// expect output: 3
// expect output: ab
// expect output: 0
// expect output: [a][b][c][d]
// expect output: 1
// expect output: 1
// expect output: word
// expect output: 1
// expect output: x
// expect output: y
// expect output: 1
#include "Print.h"

#include <stdlib.h>

static int Sign(int _value)
{
  return _value < 0 ? -1 : (_value > 0 ? 1 : 0);
}

static long Offset(const char* _base, const char* _found)
{
  return _found == NULL ? -1 : (long)(_found - _base);
}

int main(void)
{
  // memchr
  const char block[] = "abcabc";
  PrintNumber(Offset(block, (const char*)memchr(block, 'a', 6)));
  PrintNumber(Offset(block, (const char*)memchr(block, 'c', 6)));
  PrintNumber(Offset(block, (const char*)memchr(block, 'c', 2)));
  PrintNumber(Offset(block, (const char*)memchr(block, 'z', 6)));
  PrintNumber(Offset(block, (const char*)memchr(block, 'a', 0)));
  PrintNumber(Offset(block, (const char*)memchr(block, 'a' + 256, 6)));
  const char high[] = {(char)0xE9, 1, 2};
  PrintNumber(Offset(high, (const char*)memchr(high, 0xE9, 3)));

  // memccpy
  char copy[8];
  memset(copy, '.', 7);
  copy[7] = 0;
  PrintNumber(Offset(copy, (const char*)memccpy(copy, "abcdef", 'c', 6)));
  puts(copy);
  PrintNumber(Offset(copy, (const char*)memccpy(copy, "xyz", 'q', 3)));
  puts(copy);
  PrintNumber(Offset(copy, (const char*)memccpy(copy, "mno", 'm', 0)));
  puts(copy);

  // strcpy, strncpy
  char target[16];
  strcpy(target, "hello");
  puts(target);
  strcpy(target, "");
  PrintNumber((long)strlen(target));
  memset(target, 'x', 8);
  target[8] = 0;
  strncpy(target, "ab", 5);
  PrintNumber(target[0]);
  PrintNumber(target[1]);
  PrintNumber(target[2]);
  PrintNumber(target[4]);
  PrintNumber(target[5]);
  memset(target, 'x', 8);
  strncpy(target, "abcdef", 3);
  PrintNumber(target[2]);
  PrintNumber(target[3]);
  strncpy(target, "zzz", 0);
  PrintNumber(target[0]);

  // strcat, strncat
  char joined[16] = "ab";
  strcat(joined, "cd");
  puts(joined);
  strcat(joined, "");
  puts(joined);
  strncat(joined, "efgh", 2);
  puts(joined);
  strncat(joined, "ij", 10);
  puts(joined);
  strncat(joined, "kl", 0);
  puts(joined);
  char empty[4] = "";
  strcat(empty, "xy");
  puts(empty);

  // strcmp, strncmp, strcoll, by sign
  PrintNumber(Sign(strcmp("", "")));
  PrintNumber(Sign(strcmp("", "a")));
  PrintNumber(Sign(strcmp("a", "")));
  PrintNumber(Sign(strcmp("abc", "abc")));
  PrintNumber(Sign(strcmp("abc", "abd")));
  PrintNumber(Sign(strcmp("abd", "abc")));
  PrintNumber(Sign(strcmp("ab", "abc")));
  PrintNumber(Sign(strcmp("abc", "ab")));
  PrintNumber(Sign(strcmp("\xE9", "a")));
  PrintNumber(Sign(strncmp("abc", "abd", 2)));
  PrintNumber(Sign(strncmp("abc", "abd", 3)));
  PrintNumber(Sign(strncmp("abc", "xyz", 0)));
  PrintNumber(Sign(strncmp("ab", "abc", 5)));
  PrintNumber(Sign(strncmp("abc", "abc", 100)));
  PrintNumber(Sign(strcoll("a", "b")));
  PrintNumber(Sign(strcoll("b", "a")));
  PrintNumber(Sign(strcoll("same", "same")));

  // strchr, strrchr
  const char blank[] = "";
  const char run[] = "aaab";
  const char* text = "hello world";
  PrintNumber(Offset(text, strchr(text, 'h')));
  PrintNumber(Offset(text, strchr(text, 'l')));
  PrintNumber(Offset(text, strchr(text, 'd')));
  PrintNumber(Offset(text, strchr(text, 'z')));
  PrintNumber(Offset(text, strchr(text, 0)));
  PrintNumber(Offset(blank, strchr(blank, 0)));
  PrintNumber(Offset(text, strrchr(text, 'h')));
  PrintNumber(Offset(text, strrchr(text, 'l')));
  PrintNumber(Offset(text, strrchr(text, 'd')));
  PrintNumber(Offset(text, strrchr(text, 'z')));
  PrintNumber(Offset(text, strrchr(text, 0)));

  // strstr
  PrintNumber(Offset(text, strstr(text, "")));
  PrintNumber(Offset(text, strstr(text, "hello")));
  PrintNumber(Offset(text, strstr(text, "world")));
  PrintNumber(Offset(text, strstr(text, "o w")));
  PrintNumber(Offset(text, strstr(text, "worlds")));
  PrintNumber(Offset(text, strstr(text, "xyz")));
  PrintNumber(Offset(blank, strstr(blank, "")));
  PrintNumber(Offset(blank, strstr(blank, "a")));
  PrintNumber(Offset(run, strstr(run, "aab")));

  // strspn, strcspn, strpbrk
  PrintNumber((long)strspn("aabbcc", "ab"));
  PrintNumber((long)strspn("aabbcc", ""));
  PrintNumber((long)strspn("", "ab"));
  PrintNumber((long)strspn("abc", "abc"));
  PrintNumber((long)strspn("xabc", "abc"));
  PrintNumber((long)strcspn("aabbcc", "c"));
  PrintNumber((long)strcspn("aabbcc", ""));
  PrintNumber((long)strcspn("", "ab"));
  PrintNumber((long)strcspn("abc", "a"));
  PrintNumber((long)strcspn("abc", "xyz"));
  PrintNumber(Offset(text, strpbrk(text, "ow")));
  PrintNumber(Offset(text, strpbrk(text, "h")));
  PrintNumber(Offset(text, strpbrk(text, "d")));
  PrintNumber(Offset(text, strpbrk(text, "xyz")));
  PrintNumber(Offset(text, strpbrk(text, "")));

  // strxfrm
  char transformed[8];
  PrintNumber((long)strxfrm(transformed, "abcdef", 8));
  puts(transformed);
  PrintNumber((long)strxfrm(NULL, "abcdef", 0));
  PrintNumber((long)strxfrm(transformed, "", 8));
  PrintNumber(transformed[0]);

  // strdup, strndup
  char* duplicate = strdup("duplicate");
  puts(duplicate);
  PrintNumber(duplicate != NULL);
  free(duplicate);
  duplicate = strdup("");
  PrintNumber((long)strlen(duplicate));
  free(duplicate);
  char* part = strndup("abcdef", 3);
  puts(part);
  PrintNumber((long)strlen(part));
  free(part);
  part = strndup("ab", 10);
  puts(part);
  free(part);
  part = strndup("abc", 0);
  PrintNumber((long)strlen(part));
  free(part);

  // strtok
  char list[] = "  a,b;;c  ,d";
  const char* separators = " ,;";
  for (char* token = strtok(list, separators); token != NULL; token = strtok(NULL, separators))
  {
    fputs("[", stdout);
    fputs(token, stdout);
    fputs("]", stdout);
  }
  putchar('\n');
  char only[] = ",,,";
  PrintNumber(strtok(only, ",") == NULL);
  char none[] = "";
  PrintNumber(strtok(none, ",") == NULL);
  char single[] = "word";
  puts(strtok(single, ","));
  PrintNumber(strtok(NULL, ",") == NULL);
  char again[] = "x y";
  puts(strtok(again, " "));
  puts(strtok(NULL, " "));
  PrintNumber(strtok(NULL, " ") == NULL);
  return 0;
}
