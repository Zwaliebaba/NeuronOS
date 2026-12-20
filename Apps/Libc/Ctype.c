// Ctype.c — the routines of ctype.h (stage 2a). The "C" locale is ASCII: a value outside 0 to 127 is in no class and is
// its own case, EOF included. Nothing indexes a table, so no argument reads outside an object.
#include <ctype.h>

int isdigit(int _character)
{
  return _character >= '0' && _character <= '9';
}

int islower(int _character)
{
  return _character >= 'a' && _character <= 'z';
}

int isupper(int _character)
{
  return _character >= 'A' && _character <= 'Z';
}

int isalpha(int _character)
{
  return islower(_character) || isupper(_character);
}

int isalnum(int _character)
{
  return isalpha(_character) || isdigit(_character);
}

int isxdigit(int _character)
{
  return isdigit(_character) || (_character >= 'a' && _character <= 'f') || (_character >= 'A' && _character <= 'F');
}

int isblank(int _character)
{
  return _character == ' ' || _character == '\t';
}

int isspace(int _character)
{
  return _character == ' ' || (_character >= '\t' && _character <= '\r');
}

int iscntrl(int _character)
{
  return (_character >= 0 && _character < ' ') || _character == 127;
}

int isgraph(int _character)
{
  return _character > ' ' && _character < 127;
}

int isprint(int _character)
{
  return _character >= ' ' && _character < 127;
}

int ispunct(int _character)
{
  return isgraph(_character) && !isalnum(_character);
}

int tolower(int _character)
{
  return isupper(_character) ? _character - 'A' + 'a' : _character;
}

int toupper(int _character)
{
  return islower(_character) ? _character - 'a' + 'A' : _character;
}
