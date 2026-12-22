// Nc/NcCounter.h
//
// The counter of the merge object an activation runs on (ADR-068). Fused: the object is on the machine the activation
// runs on, and what reaches its other hosts is sync, which no app sees.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcCounter;
typedef struct NcCounter NcCounter;

/// Adds `_amount`, which may be negative.
NcResult NcCounterAdd(NcCounter* _counter, int64_t _amount) NC_WRITE;

/// The value as this host knows it.
NcResult NcCounterRead(NcCounter* _counter, int64_t* _outValue) NC_READ;
