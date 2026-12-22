// Nc/NcWatch.h
//
// What a caller is told of an object's state on its own machine, as it changes (ADR-068). A handle of it goes with a
// capability for one object. Splittable, so that each wait has a deadline (AGENTS.md R20): an app has no clock.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

typedef struct NcObjectState
{
  uint64_t version;            // rises with each change of the object on this machine, from 1
  uint32_t isNotYetSynced;     // 1 while a change here has not reached every host
  uint32_t pendingIntentCount; // writes the object still owes
} NcObjectState;

struct NC_INTERFACE(NC_SPLITTABLE) NcWatch;
typedef struct NcWatch NcWatch;

/// The object's state once its version is above `_afterVersion`, at once if it is already. *Timed out* when it did not
/// change in the time given, which leaves nothing to resolve.
NcResult NcWatchNext(NcWatch* _watch, uint64_t _waitNanoseconds, uint64_t _afterVersion, NcObjectState* _outState) NC_READ;
