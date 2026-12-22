// Ledger/Ledger.c
//
// The central object. It says each total it writes on its console, so that whoever runs the demonstrator sees that a
// write that was owed arrived, and arrived once.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Ledger/Ledger.h"
#include "Nc/NcValue.h"

/// The total as the object's value holds it: eight bytes, or none before the first post, which is a total of zero.
static NcResult ReadTotal(int64_t* _outTotal)
{
  uint8_t bytes[sizeof(int64_t)];
  uint32_t byteCount = 0;
  const NcResult result = NcValueRead(NC_IMPORT(NcValue), bytes, sizeof bytes, &byteCount);
  *_outTotal = 0;
  if (result.outcome == NcOutcomeDone && byteCount == sizeof bytes)
  {
    memcpy(_outTotal, bytes, sizeof bytes);
  }
  return result;
}

NcResult LedgerPost(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outTotal)
{
  (void)_ledger;
  (void)_waitNanoseconds;
  int64_t total = 0;
  NcResult result = ReadTotal(&total);
  if (result.outcome != NcOutcomeDone)
  {
    return result;
  }
  total += _amount;
  uint8_t bytes[sizeof total];
  memcpy(bytes, &total, sizeof bytes);
  result = NcValueWrite(NC_IMPORT(NcValue), bytes, sizeof bytes);
  if (result.outcome == NcOutcomeDone)
  {
    *_outTotal = total;
    printf("ledger: posted %lld, total %lld\n", (long long)_amount, (long long)total);
    fflush(stdout);
  }
  return result;
}

NcResult LedgerRead(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t* _outTotal)
{
  (void)_ledger;
  (void)_waitNanoseconds;
  return ReadTotal(_outTotal);
}
