// Nc/NcKeeper.h
//
// How an activation asks its runtime to keep a write it could not finish (ADR-068; Design/ActiveObjects.md, "Calls").
// The runtime writes the request into the object as pending and sends it later, word for word.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcKeeper;
typedef struct NcKeeper NcKeeper;

/// Keeps the last write across a splittable link that this activation made and that ended *unreachable* or
/// *timed out*. Each attempt of the runtime's is given `_waitNanoseconds` (AGENTS.md R20). *Rejected* where there is
/// no such write. Once this is done, the call being served is to be answered *done*, saying that the work is owed.
NcResult NcKeeperKeep(NcKeeper* _keeper, uint64_t _waitNanoseconds) NC_WRITE;
