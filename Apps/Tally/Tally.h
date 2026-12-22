// Tally/Tally.h
//
// The demonstrator's merge object: a count that every host keeps answering for, and that owes each addition to the
// central object (Design/ActiveObjects.md, "The demonstrator").
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_SPLITTABLE) Tally;
typedef struct Tally Tally;

/// Counts `_amount` here and posts it to the ledger. *Done* with `_outIsOwed` 1 where the ledger could not be reached
/// and the post is kept.
NcResult TallyRecord(Tally* _tally, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outValue, uint32_t* _outIsOwed) NC_WRITE;
NcResult TallyRead(Tally* _tally, uint64_t _waitNanoseconds, int64_t* _outValue) NC_READ;
