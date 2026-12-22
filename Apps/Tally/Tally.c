// Tally/Tally.c
//
// The merge object. An addition is counted here first, then posted to the ledger. Where the ledger can't be reached,
// the runtime is asked to keep the post, and the answer is *done* with the work owed (Design/ActiveObjects.md, "Calls").
#include <stdint.h>
#include <stdio.h>

#include "Ledger/Ledger.h"
#include "Nc/NcCounter.h"
#include "Nc/NcKeeper.h"
#include "Nc/NcKept.h"
#include "Tally/Tally.h"

/// The most one attempt to post is given. The runtime takes less where the call being served has less left.
constexpr uint64_t TALLY_POST_WAIT_NANOSECONDS = 2'000'000'000;

NcResult TallyRecord(Tally* _tally, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outValue, uint32_t* _outIsOwed)
{
  (void)_tally;
  (void)_waitNanoseconds;
  NcResult result = NcCounterAdd(NC_IMPORT(NcCounter), _amount);
  if (result.outcome != NcOutcomeDone)
  {
    return result;
  }

  int64_t total = 0;
  uint32_t isOwed = 0;
  result = LedgerPost(NC_IMPORT(Ledger), TALLY_POST_WAIT_NANOSECONDS, _amount, &total);
  if (result.outcome == NcOutcomeUnreachable || result.outcome == NcOutcomeTimedOut || result.outcome == NcOutcomeBusy ||
      result.outcome == NcOutcomeNotCommitted)
  {
    // The amount is the token, so the line that says how the post ended says which one it was.
    result = NcKeeperKeep(NC_IMPORT(NcKeeper), TALLY_POST_WAIT_NANOSECONDS, (uint64_t)_amount);
    isOwed = 1;
  }
  if (result.outcome != NcOutcomeDone)
  {
    return result;
  }

  result = NcCounterRead(NC_IMPORT(NcCounter), _outValue);
  *_outIsOwed = isOwed;
  return result;
}

NcResult TallyRead(Tally* _tally, uint64_t _waitNanoseconds, int64_t* _outValue)
{
  (void)_tally;
  (void)_waitNanoseconds;
  return NcCounterRead(NC_IMPORT(NcCounter), _outValue);
}

NcResult NcKeptResolved(NcKept* _kept, uint64_t _token, NcOutcome _outcome, uint32_t _detail)
{
  (void)_kept;
  printf("tally: the kept post of %lld ended with outcome %u, detail %u\n", (long long)_token, (unsigned)_outcome, (unsigned)_detail);
  fflush(stdout);
  return (NcResult){NcOutcomeDone, NcDetailNone};
}
