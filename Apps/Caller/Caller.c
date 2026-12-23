// Caller/Caller.c
//
// The demonstrator's caller: it records one amount on the merge object, and prints each outcome and each change of the
// object's state until the object owes nothing and is synced (Design/ActiveObjects.md, "The demonstrator"). The status
// is 0 when it got there, and 1 when it did not.
#include <stdint.h>
#include <stdio.h>

#include "Nc/NcWatch.h"
#include "Tally/Tally.h"

constexpr uint64_t CALL_WAIT_NANOSECONDS = 5'000'000'000;
constexpr uint64_t WATCH_WAIT_NANOSECONDS = 5'000'000'000;

/// How many times a write whose outcome is unknown is asked for again.
constexpr uint32_t RETRY_COUNT_MAX = 8;

/// How many waits in a row may pass without a change before the caller gives up.
constexpr uint32_t QUIET_WAIT_COUNT_MAX = 24;

static const char* OutcomeName(NcOutcome _outcome)
{
  static const char* const NAMES[] = {
    "done", "not yet synced", "not confirmed", "waiting for approval", "not available offline", "not committed", "conflict",
    "busy", "unreachable",    "rejected",      "unsupported version",  "not trusted",           "timed out",     "needs checking"};
  const uint32_t index = (uint32_t)_outcome - 1;
  return index < sizeof NAMES / sizeof NAMES[0] ? NAMES[index] : "unknown";
}

/// One line for an outcome, without its end, flushed by whoever ends it.
static void PrintOutcome(const char* _call, NcResult _result)
{
  printf("caller: %s: %s", _call, OutcomeName(_result.outcome));
  if (_result.detail != NcDetailNone)
  {
    printf(" (detail %u)", (unsigned)_result.detail);
  }
}

static void EndLine(void)
{
  putchar('\n');
  fflush(stdout);
}

static bool Read(Tally* _tally)
{
  int64_t value = 0;
  const NcResult result = TallyRead(_tally, CALL_WAIT_NANOSECONDS, &value);
  PrintOutcome("read", result);
  if (result.outcome == NcOutcomeDone)
  {
    printf(", the tally is %lld", (long long)value);
  }
  EndLine();
  return result.outcome == NcOutcomeDone;
}

/// Records the amount, and says in `_outNeverHappened` when it is known that this write never will.
static bool RecordOnce(Tally* _tally, bool* _outNeverHappened)
{
  int64_t value = 0;
  uint32_t isOwed = 0;
  NcResult result = TallyRecord(_tally, CALL_WAIT_NANOSECONDS, 1, &value, &isOwed);
  for (uint32_t retryCount = 0; result.outcome == NcOutcomeTimedOut && retryCount < RETRY_COUNT_MAX; ++retryCount)
  {
    PrintOutcome("record", result);
    EndLine();
    result = NC_RETRY(TallyRecord(_tally, CALL_WAIT_NANOSECONDS, 1, &value, &isOwed));
  }
  if (result.outcome == NcOutcomeNeedsChecking)
  {
    // It is not asked for again. What became of it can still be looked up.
    PrintOutcome("record", result);
    EndLine();
    result = NC_LOOK_UP(TallyRecord(_tally, CALL_WAIT_NANOSECONDS, 1, &value, &isOwed));
  }
  PrintOutcome("record", result);
  if (result.outcome == NcOutcomeDone)
  {
    printf(", the tally is %lld%s", (long long)value, isOwed != 0 ? ", the post is owed" : "");
  }
  EndLine();
  *_outNeverHappened = result.outcome == NcOutcomeNotCommitted && result.detail == NcDetailNeverHappened;
  return result.outcome == NcOutcomeDone;
}

static bool Record(Tally* _tally)
{
  bool neverHappened = false;
  // A write that never happened may be made again: it is another write, and can't be there twice.
  return RecordOnce(_tally, &neverHappened) || (neverHappened && RecordOnce(_tally, &neverHappened));
}

/// Prints each state the object takes, until it owes nothing and is synced.
static bool Watch(void)
{
  uint64_t version = 0;
  uint32_t quietCount = 0;
  while (quietCount < QUIET_WAIT_COUNT_MAX)
  {
    NcObjectState state;
    const NcResult result = NcWatchNext(NC_IMPORT(NcWatch), WATCH_WAIT_NANOSECONDS, version, &state);
    if (result.outcome == NcOutcomeTimedOut)
    {
      ++quietCount;
      continue;
    }
    if (result.outcome != NcOutcomeDone)
    {
      PrintOutcome("watch", result);
      EndLine();
      return false;
    }
    quietCount = 0;
    version = state.version;
    printf("caller: the object is %s, writes owed: %u", state.isNotYetSynced != 0 ? "not yet synced" : "synced",
           (unsigned)state.pendingIntentCount);
    EndLine();
    if (state.isNotYetSynced == 0 && state.pendingIntentCount == 0)
    {
      return true;
    }
  }
  printf("caller: gave up waiting for a change");
  EndLine();
  return false;
}

int main(void)
{
  Tally* const tally = NC_IMPORT(Tally);
  if (!Read(tally) || !Record(tally) || !Read(tally))
  {
    return 1;
  }
  const bool isSettled = Watch();
  return Read(tally) && isSettled ? 0 : 1;
}
