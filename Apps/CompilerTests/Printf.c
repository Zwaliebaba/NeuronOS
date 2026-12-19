// Apps/CompilerTests/Printf.c
//
// printf and its kind for integers, characters and strings (C23 7.23.6.1), as a compiler test (ADR-015). What it
// prints and the status it ends with are below.
//
// expect status: 0
// expect output: plain text, 100% sure
// expect output: [42] [-42] [+42] [ 42] [0]
// expect output: [   42] [42   ] [00042] [-0042] [  -42]
// expect output: [  007] [007  ] [] []
// expect output: [ff] [FF] [0xff] [0XFF] [0x0000ff] [377] [0377] [0] [101] [0b101]
// expect output: [4294967295] [18446744073709551615] [-9223372036854775808] [9223372036854775807]
// expect output: [-128] [255] [-32768] [65535] [12345678901] [42] [-7]
// expect output: [x] [  y] [z  ] [hello] [  hel] [hel  ] [] [  ]
// expect output: [    9] [9    ] [  abc] [ab]
// expect output: 1234567 5 7
// expect output: [hello, 42!] 10
// expect output: [abcd] 9
// expect output: [] 3
// expect output: 25 [the answer is 42, as said]
// expect output: to standard output
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

static int Report(char* _buffer, size_t _capacity, const char* _format, ...)
{
  va_list list;
  va_start(list, _format);
  const int count = vsnprintf(_buffer, _capacity, _format, list);
  va_end(list);
  return count;
}

int main(void)
{
  printf("plain text, %d%% sure\n", 100);
  printf("[%d] [%i] [%+d] [% d] [%d]\n", 42, -42, 42, 42, 0);
  printf("[%5d] [%-5d] [%05d] [%05d] [%5d]\n", 42, 42, 42, -42, -42);
  printf("[%5.3d] [%-5.3d] [%.0d] [%.0d]\n", 7, 7, 0, 0 * 1 + 0);
  printf("[%x] [%X] [%#x] [%#X] [%#08x] [%o] [%#o] [%#o] [%b] [%#b]\n", 255u, 255u, 255u, 255u, 255u, 255u, 255u, 0u, 5u, 5u);
  printf("[%u] [%llu] [%lld] [%ld]\n", 4294967295u, 18446744073709551615ull, (long long)INT64_MIN, (long)INT64_MAX);
  printf("[%hhd] [%hhu] [%hd] [%hu] [%zu] [%jd] [%td]\n", -128, 255, -32768, 65535, (size_t)12345678901ull, (intmax_t)42, (ptrdiff_t)-7);
  printf("[%c] [%3c] [%-3c] [%s] [%5.3s] [%-5.3s] [%.0s] [%2s]\n", 'x', 'y', 'z', "hello", "hello", "hello", "hello", "");
  printf("[%*d] [%-*d] [%*.*s] [%.*s]\n", 5, 9, 5, 9, 5, 3, "abcdef", 2, "abcdef");
  int before = 0;
  int after = 0;
  printf("12345%n67%n", &before, &after);
  printf(" %d %d\n", before, after);
  char buffer[32];
  const int written = sprintf(buffer, "%s, %d!", "hello", 42);
  printf("[%s] %d\n", buffer, written);
  char letters[] = "abcdefghi";
  char small[5];
  const int wanted = snprintf(small, sizeof small, "%s", letters);
  printf("[%s] %d\n", small, wanted);
  const int counted = snprintf(NULL, 0, "%d", 123);
  printf("[] %d\n", counted);
  char said[64];
  const int length = Report(said, sizeof said, "the answer is %d, %s", 42, "as said");
  printf("%d [%s]\n", length, said);
  fprintf(stdout, "to %s output\n", "standard");
  return 0;
}
