// String.c — the routines of string.h that are not instructions (stages 1 and 2a).
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

// Where strtok left off: the rest of the text it was last given, or null.
static char* g_tokenRest;

void* memchr(const void* _block, int _value, size_t _byteCount)
{
  const unsigned char* bytes = (const unsigned char*)_block;
  const unsigned char wanted = (unsigned char)_value;
  for (size_t index = 0; index < _byteCount; ++index)
  {
    if (bytes[index] == wanted)
    {
      return (void*)(bytes + index);
    }
  }
  return NULL;
}

void* memccpy(void* restrict _target, const void* restrict _source, int _value, size_t _byteCount)
{
  unsigned char* target = (unsigned char*)_target;
  const unsigned char* source = (const unsigned char*)_source;
  const unsigned char wanted = (unsigned char)_value;
  for (size_t index = 0; index < _byteCount; ++index)
  {
    target[index] = source[index];
    if (source[index] == wanted)
    {
      return (void*)(target + index + 1);
    }
  }
  return NULL;
}

size_t strlen(const char* _text)
{
  const char* end = _text;
  while (*end != 0)
  {
    ++end;
  }
  return (size_t)(end - _text);
}

char* strcpy(char* restrict _target, const char* restrict _source)
{
  size_t index = 0;
  while (_source[index] != 0)
  {
    _target[index] = _source[index];
    ++index;
  }
  _target[index] = 0;
  return _target;
}

char* strncpy(char* restrict _target, const char* restrict _source, size_t _byteCount)
{
  size_t index = 0;
  while (index < _byteCount && _source[index] != 0)
  {
    _target[index] = _source[index];
    ++index;
  }
  while (index < _byteCount)
  {
    _target[index] = 0;
    ++index;
  }
  return _target;
}

char* strcat(char* restrict _target, const char* restrict _source)
{
  strcpy(_target + strlen(_target), _source);
  return _target;
}

char* strncat(char* restrict _target, const char* restrict _source, size_t _byteCount)
{
  char* end = _target + strlen(_target);
  size_t index = 0;
  while (index < _byteCount && _source[index] != 0)
  {
    end[index] = _source[index];
    ++index;
  }
  end[index] = 0;
  return _target;
}

int strcmp(const char* _left, const char* _right)
{
  const unsigned char* left = (const unsigned char*)_left;
  const unsigned char* right = (const unsigned char*)_right;
  while (*left != 0 && *left == *right)
  {
    ++left;
    ++right;
  }
  return (int)*left - (int)*right;
}

int strncmp(const char* _left, const char* _right, size_t _byteCount)
{
  const unsigned char* left = (const unsigned char*)_left;
  const unsigned char* right = (const unsigned char*)_right;
  for (size_t index = 0; index < _byteCount; ++index)
  {
    if (left[index] != right[index] || left[index] == 0)
    {
      return (int)left[index] - (int)right[index];
    }
  }
  return 0;
}

int strcoll(const char* _left, const char* _right)
{
  return strcmp(_left, _right);
}

char* strchr(const char* _text, int _value)
{
  const char wanted = (char)_value;
  while (*_text != wanted)
  {
    if (*_text == 0)
    {
      return NULL;
    }
    ++_text;
  }
  return (char*)_text;
}

char* strrchr(const char* _text, int _value)
{
  const char wanted = (char)_value;
  const char* found = NULL;
  for (;; ++_text)
  {
    if (*_text == wanted)
    {
      found = _text;
    }
    if (*_text == 0)
    {
      return (char*)found;
    }
  }
}

char* strstr(const char* _text, const char* _part)
{
  const size_t partLength = strlen(_part);
  if (partLength == 0)
  {
    return (char*)_text;
  }
  for (; *_text != 0; ++_text)
  {
    if (strncmp(_text, _part, partLength) == 0)
    {
      return (char*)_text;
    }
  }
  return NULL;
}

size_t strspn(const char* _text, const char* _accepted)
{
  size_t count = 0;
  while (_text[count] != 0 && strchr(_accepted, _text[count]) != NULL)
  {
    ++count;
  }
  return count;
}

size_t strcspn(const char* _text, const char* _rejected)
{
  size_t count = 0;
  while (_text[count] != 0 && strchr(_rejected, _text[count]) == NULL)
  {
    ++count;
  }
  return count;
}

char* strpbrk(const char* _text, const char* _accepted)
{
  const char* found = _text + strcspn(_text, _accepted);
  return *found == 0 ? NULL : (char*)found;
}

char* strtok(char* restrict _text, const char* restrict _separators)
{
  char* from = _text != NULL ? _text : g_tokenRest;
  if (from == NULL)
  {
    return NULL;
  }
  from += strspn(from, _separators);
  if (*from == 0)
  {
    g_tokenRest = NULL;
    return NULL;
  }
  char* end = from + strcspn(from, _separators);
  if (*end == 0)
  {
    g_tokenRest = NULL;
  }
  else
  {
    *end = 0;
    g_tokenRest = end + 1;
  }
  return from;
}

size_t strxfrm(char* restrict _target, const char* restrict _source, size_t _byteCount)
{
  if (_byteCount != 0)
  {
    strncpy(_target, _source, _byteCount);
  }
  return strlen(_source);
}

char* strdup(const char* _text)
{
  const size_t length = strlen(_text);
  char* copy = (char*)malloc(length + 1);
  if (copy != NULL)
  {
    memcpy(copy, _text, length + 1);
  }
  return copy;
}

char* strndup(const char* _text, size_t _byteCount)
{
  size_t length = 0;
  while (length < _byteCount && _text[length] != 0)
  {
    ++length;
  }
  char* copy = (char*)malloc(length + 1);
  if (copy != NULL)
  {
    memcpy(copy, _text, length);
    copy[length] = 0;
  }
  return copy;
}
