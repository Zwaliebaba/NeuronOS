// locale.h — the library's, stage 3b (Design/Compiler.md, "The stages"): the one locale there is. It is the "C" locale in
// everything but its character encoding, which is UTF-8, so it is reported as "C.UTF-8". setlocale accepts it by that name
// and by the names of the "C" locale, and no other. The categories have glibc's values.
#pragma once

#include <limits.h>
#include <stddef.h>

#define LC_CTYPE 0
#define LC_NUMERIC 1
#define LC_TIME 2
#define LC_COLLATE 3
#define LC_MONETARY 4
#define LC_MESSAGES 5
#define LC_ALL 6

struct lconv
{
  char* decimal_point;
  char* thousands_sep;
  char* grouping;
  char* int_curr_symbol;
  char* currency_symbol;
  char* mon_decimal_point;
  char* mon_thousands_sep;
  char* mon_grouping;
  char* positive_sign;
  char* negative_sign;
  char int_frac_digits;
  char frac_digits;
  char p_cs_precedes;
  char p_sep_by_space;
  char n_cs_precedes;
  char n_sep_by_space;
  char p_sign_posn;
  char n_sign_posn;
  char int_p_cs_precedes;
  char int_p_sep_by_space;
  char int_n_cs_precedes;
  char int_n_sep_by_space;
  char int_p_sign_posn;
  char int_n_sign_posn;
};

/// Selecting a locale for a category from 0 to 6: a null `_name` only asks, and "", "C", "POSIX" and "C.UTF-8" all select
/// the one locale. The result is its name, "C.UTF-8", or a null pointer for a name that is not one of those and for a
/// category that is none of the six.
char* setlocale(int _category, const char* _name);

/// The numeric formatting of the locale: that of the "C" locale, a point and nothing else.
struct lconv* localeconv(void);
