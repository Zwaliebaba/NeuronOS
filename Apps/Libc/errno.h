// errno.h — the library's, stage 3b (Design/Compiler.md, "The stages"): errno, and the three error numbers C names, with
// glibc's values. Nothing but the program clears errno, and the library sets it only where C says it does.
#pragma once

/// The one errno there is: a program is one thread, so one object holds it. Its address, for the macro below.
int* NcLibcErrno(void);

/// A modifiable lvalue of type int, as C asks.
#define errno (*NcLibcErrno())

#define EDOM 33
#define ERANGE 34
#define EILSEQ 84
