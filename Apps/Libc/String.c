// String.c — the routines of string.h that are not instructions (stage 1).
#include <stddef.h>
#include <string.h>

size_t strlen(const char* _text)
{
  const char* end = _text;
  while (*end != 0)
  {
    ++end;
  }
  return (size_t)(end - _text);
}
