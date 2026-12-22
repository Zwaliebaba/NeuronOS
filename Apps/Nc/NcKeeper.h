// Nc/NcKeeper.h
//
// How an activation asks its runtime to keep a write it could not finish (ADR-068; Design/ActiveObjects.md, "Calls").
// The runtime writes the request into the object as pending and sends it later, word for word.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcKeeper;
typedef struct NcKeeper NcKeeper;

/// Keeps the last write across a splittable link that this activation made and that ended *unreachable*, *timed out*,
/// *busy* or *not committed*; any other outcome is the receiver's word on it, and there is nothing to keep. Each attempt
/// of the runtime's is given `_waitNanoseconds` (AGENTS.md R20). `_token` is the app's own number for the write, which
/// comes back to it with how the write ended. *Rejected* where there is no such write. Once this is done, the call being
/// served is to be answered *done*, saying that the work is owed: with any other outcome the kept write is dropped with
/// the call's other changes.
NcResult NcKeeperKeep(NcKeeper* _keeper, uint64_t _waitNanoseconds, uint64_t _token) NC_WRITE;
