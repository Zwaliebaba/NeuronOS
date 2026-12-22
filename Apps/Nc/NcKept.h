// Nc/NcKept.h
//
// What an active object exports to be told how a write it had kept ended (ADR-068). The runtime calls it, once the
// outcome is written into the object.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcKept;
typedef struct NcKept NcKept;

NcResult NcKeptResolved(NcKept* _kept, NcOutcome _outcome, uint32_t _detail) NC_WRITE;
