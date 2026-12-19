// Nc/NcProgram.h
//
// What ncc exports for a source that defines main (Design/Components.md, "Writing an interface"). Its one operation is
// carried out by the library, which builds argc and argv and calls main.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcProgram;
typedef struct NcProgram NcProgram;

// The arguments are bytes, each argument ended by a zero byte. The status is what main returned.
NcResult NcProgramRun(NcProgram* _program, const uint8_t* _arguments NC_COUNT(_argumentBytes), uint32_t _argumentBytes,
                      int32_t* _outStatus) NC_WRITE;
