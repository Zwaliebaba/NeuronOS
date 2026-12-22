// Nc/NcKept.h
//
// What an active object exports to be told how a write it had kept ended (ADR-068). The runtime calls it, once the
// outcome is written into the object.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcKept;
typedef struct NcKept NcKept;

/// `_token` is what the app gave NcKeeperKeep for this write.
NcResult NcKeptResolved(NcKept* _kept, uint64_t _token, NcOutcome _outcome, uint32_t _detail) NC_WRITE;
