// Errno.c — the object errno is (stage 3b).
#include <errno.h>

// Which threads may touch it: the program has one.
static int g_errno;

int* NcLibcErrno(void)
{
  return &g_errno;
}
