// WideString.c — the routines of wchar.h that are string.h's over wide characters (stage 3b). A wide character is a
// UTF-32 code point held in an int, and each routine compares and copies one as a whole.
#include <stddef.h>
#include <string.h>
#include <wchar.h>

size_t wcslen(const wchar_t* _text)
{
  const wchar_t* end = _text;
  while (*end != 0)
  {
    ++end;
  }
  return (size_t)(end - _text);
}

wchar_t* wcscpy(wchar_t* restrict _target, const wchar_t* restrict _source)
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

wchar_t* wcsncpy(wchar_t* restrict _target, const wchar_t* restrict _source, size_t _count)
{
  size_t index = 0;
  while (index < _count && _source[index] != 0)
  {
    _target[index] = _source[index];
    ++index;
  }
  while (index < _count)
  {
    _target[index] = 0;
    ++index;
  }
  return _target;
}

wchar_t* wcscat(wchar_t* restrict _target, const wchar_t* restrict _source)
{
  wcscpy(_target + wcslen(_target), _source);
  return _target;
}

wchar_t* wcsncat(wchar_t* restrict _target, const wchar_t* restrict _source, size_t _count)
{
  wchar_t* end = _target + wcslen(_target);
  size_t index = 0;
  while (index < _count && _source[index] != 0)
  {
    end[index] = _source[index];
    ++index;
  }
  end[index] = 0;
  return _target;
}

int wcscmp(const wchar_t* _left, const wchar_t* _right)
{
  while (*_left != 0 && *_left == *_right)
  {
    ++_left;
    ++_right;
  }
  return *_left < *_right ? -1 : (*_left > *_right ? 1 : 0);
}

int wcsncmp(const wchar_t* _left, const wchar_t* _right, size_t _count)
{
  for (size_t index = 0; index < _count; ++index)
  {
    if (_left[index] != _right[index] || _left[index] == 0)
    {
      return _left[index] < _right[index] ? -1 : (_left[index] > _right[index] ? 1 : 0);
    }
  }
  return 0;
}

wchar_t* wcschr(const wchar_t* _text, wchar_t _value)
{
  while (*_text != _value)
  {
    if (*_text == 0)
    {
      return NULL;
    }
    ++_text;
  }
  return (wchar_t*)_text;
}

wchar_t* wcsrchr(const wchar_t* _text, wchar_t _value)
{
  const wchar_t* found = NULL;
  for (;; ++_text)
  {
    if (*_text == _value)
    {
      found = _text;
    }
    if (*_text == 0)
    {
      return (wchar_t*)found;
    }
  }
}

wchar_t* wcsstr(const wchar_t* _text, const wchar_t* _part)
{
  const size_t partLength = wcslen(_part);
  if (partLength == 0)
  {
    return (wchar_t*)_text;
  }
  for (; *_text != 0; ++_text)
  {
    if (wcsncmp(_text, _part, partLength) == 0)
    {
      return (wchar_t*)_text;
    }
  }
  return NULL;
}

size_t wcsspn(const wchar_t* _text, const wchar_t* _accepted)
{
  size_t count = 0;
  while (_text[count] != 0 && wcschr(_accepted, _text[count]) != NULL)
  {
    ++count;
  }
  return count;
}

size_t wcscspn(const wchar_t* _text, const wchar_t* _rejected)
{
  size_t count = 0;
  while (_text[count] != 0 && wcschr(_rejected, _text[count]) == NULL)
  {
    ++count;
  }
  return count;
}

wchar_t* wcspbrk(const wchar_t* _text, const wchar_t* _accepted)
{
  const wchar_t* found = _text + wcscspn(_text, _accepted);
  return *found == 0 ? NULL : (wchar_t*)found;
}

wchar_t* wcstok(wchar_t* restrict _text, const wchar_t* restrict _separators, wchar_t** restrict _rest)
{
  wchar_t* from = _text != NULL ? _text : *_rest;
  if (from == NULL)
  {
    return NULL;
  }
  from += wcsspn(from, _separators);
  if (*from == 0)
  {
    *_rest = NULL;
    return NULL;
  }
  wchar_t* end = from + wcscspn(from, _separators);
  if (*end == 0)
  {
    *_rest = NULL;
  }
  else
  {
    *end = 0;
    *_rest = end + 1;
  }
  return from;
}

wchar_t* wmemcpy(wchar_t* restrict _target, const wchar_t* restrict _source, size_t _count)
{
  memcpy(_target, _source, _count * sizeof(wchar_t));
  return _target;
}

wchar_t* wmemmove(wchar_t* _target, const wchar_t* _source, size_t _count)
{
  memmove(_target, _source, _count * sizeof(wchar_t));
  return _target;
}

wchar_t* wmemset(wchar_t* _target, wchar_t _value, size_t _count)
{
  for (size_t index = 0; index < _count; ++index)
  {
    _target[index] = _value;
  }
  return _target;
}

int wmemcmp(const wchar_t* _left, const wchar_t* _right, size_t _count)
{
  for (size_t index = 0; index < _count; ++index)
  {
    if (_left[index] != _right[index])
    {
      return _left[index] < _right[index] ? -1 : 1;
    }
  }
  return 0;
}

wchar_t* wmemchr(const wchar_t* _block, wchar_t _value, size_t _count)
{
  for (size_t index = 0; index < _count; ++index)
  {
    if (_block[index] == _value)
    {
      return (wchar_t*)(_block + index);
    }
  }
  return NULL;
}
