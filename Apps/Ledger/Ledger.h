// Ledger/Ledger.h
//
// The demonstrator's central object: a total that one device decides (Design/ActiveObjects.md, "The demonstrator").
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_SPLITTABLE) Ledger;
typedef struct Ledger Ledger;

NcResult LedgerPost(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outTotal) NC_WRITE;
NcResult LedgerRead(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t* _outTotal) NC_READ;
