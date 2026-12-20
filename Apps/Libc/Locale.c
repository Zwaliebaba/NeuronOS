// Locale.c — setlocale and localeconv (stage 3b): one locale, "C" with UTF-8.
#include <locale.h>
#include <stddef.h>
#include <string.h>

// The name of the locale, which is the one answer setlocale gives. It is not const, for setlocale returns char*.
static char g_localeName[] = "C.UTF-8";

static char g_empty[] = "";
static char g_point[] = ".";

// The "C" locale's values: a point, no grouping, and CHAR_MAX where a field says it is not available.
static struct lconv g_lconv = {g_point,  g_empty,  g_empty,  g_empty,  g_empty,  g_empty,  g_empty,  g_empty,
                               g_empty,  g_empty,  CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
                               CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX};

char* setlocale(int _category, const char* _name)
{
  if (_category < LC_CTYPE || _category > LC_ALL)
  {
    return NULL;
  }
  if (_name != NULL && _name[0] != 0 && strcmp(_name, "C") != 0 && strcmp(_name, "POSIX") != 0 && strcmp(_name, "C.UTF-8") != 0)
  {
    return NULL;
  }
  return g_localeName;
}

struct lconv* localeconv(void)
{
  return &g_lconv;
}
