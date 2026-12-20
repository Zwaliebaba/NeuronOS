// NcLibcMultibyteState.h — what wchar.h and uchar.h share, and what the rest of the library includes through them: the
// conversion state of a multibyte character. The multibyte encoding is UTF-8 and always is, so the state holds a
// character that is part way through, in one direction or the other, and nothing else. It is initial when every field
// is zero, which a zero initializer makes it. No app includes this file: it reaches an app as `mbstate_t`.
#pragma once

#include <stdint.h>

typedef struct NcLibcMultibyteState NcLibcMultibyteState;

struct NcLibcMultibyteState
{
  uint32_t value;     // the code point so far of a character being read; for mbrtoc8, the code units still to give, low byte first
  uint16_t surrogate; // mbrtoc16: the low surrogate still to give. c16rtomb: the high surrogate waiting for its low one
  uint8_t remaining;  // the continuation bytes of the character being read that are still to come
  uint8_t length;     // how many bytes that character has in all, which gives its second byte its range
  uint8_t pending;    // mbrtoc8: how many code units are still to give
};
