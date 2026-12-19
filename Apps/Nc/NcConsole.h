// Nc/NcConsole.h
//
// Where a program's output goes (Design/Components.md, "Writing an interface"). Fused: the console is on the machine
// the instance runs on.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

typedef enum NcConsoleStream : uint32_t
{
  NcConsoleStreamOutput = 1,
  NcConsoleStreamError = 2
} NcConsoleStream;

struct NC_INTERFACE(NC_FUSED) NcConsole;
typedef struct NcConsole NcConsole;

NcResult NcConsoleWrite(NcConsole* _console, NcConsoleStream _stream, const uint8_t* _bytes NC_COUNT(_byteCount),
                        uint32_t _byteCount) NC_WRITE;
