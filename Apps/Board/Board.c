// Board/Board.c
//
// The first view: it shows the demonstrator's tally in the frame the workspace gives it, and records one more when its
// button is pressed (ADR-107). It keeps nothing of its own. The status is 0 once the person closed it.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Nc/NcDraw.h"
#include "Nc/NcView.h"
#include "Tally/Tally.h"

constexpr uint64_t CALL_WAIT_NANOSECONDS = 5'000'000'000;
constexpr uint64_t SHOW_WAIT_NANOSECONDS = 5'000'000'000;
/// How long the board waits for the person before it reads the tally again.
constexpr uint64_t EVENT_WAIT_NANOSECONDS = 2'000'000'000;

constexpr uint32_t LIST_ROOM_BYTES = 4096;
constexpr uint32_t TEXT_ROOM_BYTES = 4096;

/// The numbers of the items.
constexpr uint32_t ITEM_BOARD = 1;
constexpr uint32_t ITEM_TITLE = 2;
constexpr uint32_t ITEM_STATUS = 3;
constexpr uint32_t ITEM_RECORD = 4;

constexpr uint32_t BUTTON_PRIMARY = 1;
constexpr uint32_t KEY_SPACE = 51;
constexpr uint32_t KEY_ENTER = 52;

constexpr uint32_t INK = 0xFF1B2433;
constexpr uint32_t QUIET_INK = 0xFF5B6678;
constexpr uint32_t BUTTON_COLOR = 0xFF1F7A4D;
constexpr uint32_t WHITE = 0xFFFFFFFF;

typedef struct Board
{
  int32_t width;
  int64_t value;
  bool isKnown; // the tally was read
  bool hasFocus;
  char status[96];
} Board;

static NcDrawBox Units(int32_t _x, int32_t _y, int32_t _width, int32_t _height)
{
  return (NcDrawBox){.x = _x * NC_DRAW_STEPS, .y = _y * NC_DRAW_STEPS, .width = _width * NC_DRAW_STEPS, .height = _height * NC_DRAW_STEPS};
}

static bool Show(const Board* _board)
{
  static uint8_t g_bytes[LIST_ROOM_BYTES];
  const int32_t width = _board->width / NC_DRAW_STEPS;
  const int32_t inside = width > 48 ? width - 48 : 0;
  char title[64];
  if (_board->isKnown)
  {
    snprintf(title, sizeof title, "The tally is %lld", (long long)_board->value);
  }
  else
  {
    snprintf(title, sizeof title, "The tally");
  }

  NcDrawList list = NcDrawStart(g_bytes, sizeof g_bytes);
  NcDrawBegin(&list, ITEM_BOARD, NcDrawRoleGroup, 0, Units(0, 0, width, 200), "Board");
  NcDrawBegin(&list, ITEM_TITLE, NcDrawRoleHeading, 0, Units(24, 24, inside, 36), title);
  NcDrawText(&list, 0, 0, inside * NC_DRAW_STEPS, NcDrawAlignmentStart, 24 * NC_DRAW_STEPS, 700, INK, title);
  NcDrawEnd(&list);
  if (_board->status[0] != '\0')
  {
    NcDrawBegin(&list, ITEM_STATUS, NcDrawRoleStatus, 0, Units(24, 68, inside, 24), _board->status);
    NcDrawText(&list, 0, 0, inside * NC_DRAW_STEPS, NcDrawAlignmentStart, 14 * NC_DRAW_STEPS, 400, QUIET_INK, _board->status);
    NcDrawEnd(&list);
  }
  const uint32_t states = NC_DRAW_ACTIONABLE | NC_DRAW_FOCUSABLE | (_board->hasFocus ? NC_DRAW_FOCUSED : 0);
  NcDrawBegin(&list, ITEM_RECORD, NcDrawRoleButton, states, Units(24, 108, 140, 36), "Record 1");
  NcDrawFill(&list, Units(0, 0, 140, 36), 6 * NC_DRAW_STEPS, BUTTON_COLOR);
  if (_board->hasFocus)
  {
    NcDrawBorder(&list, Units(0, 0, 140, 36), 6 * NC_DRAW_STEPS, 2 * NC_DRAW_STEPS, INK);
  }
  NcDrawText(&list, 0, 8 * NC_DRAW_STEPS, 140 * NC_DRAW_STEPS, NcDrawAlignmentCenter, 14 * NC_DRAW_STEPS, 700, WHITE, "Record 1");
  NcDrawEnd(&list);
  NcDrawEnd(&list);
  return NcDrawIsWhole(&list) && NcViewShow(NC_IMPORT(NcView), SHOW_WAIT_NANOSECONDS, list.bytes, list.byteCount).outcome == NcOutcomeDone;
}

static void Say(Board* _board, const char* _words)
{
  snprintf(_board->status, sizeof _board->status, "%s", _words);
}

/// Reads the tally. True when something else is to be shown now.
static bool Read(Board* _board)
{
  int64_t value = 0;
  const NcResult result = TallyRead(NC_IMPORT(Tally), CALL_WAIT_NANOSECONDS, &value);
  if (result.outcome != NcOutcomeDone)
  {
    const bool wasKnown = _board->isKnown;
    _board->isKnown = false;
    Say(_board, "It can't be read now.");
    return wasKnown;
  }
  const bool isNew = !_board->isKnown || value != _board->value;
  _board->isKnown = true;
  _board->value = value;
  return isNew;
}

static void Record(Board* _board)
{
  int64_t value = 0;
  uint32_t isOwed = 0;
  const NcResult result = TallyRecord(NC_IMPORT(Tally), CALL_WAIT_NANOSECONDS, 1, &value, &isOwed);
  if (result.outcome == NcOutcomeDone)
  {
    _board->isKnown = true;
    _board->value = value;
    Say(_board, isOwed != 0 ? "Recorded here. The ledger is not reached yet." : "Recorded.");
  }
  else if (result.outcome == NcOutcomeTimedOut || result.outcome == NcOutcomeNeedsChecking)
  {
    Say(_board, "It is not known whether that was recorded. Look at the tally before you press again.");
  }
  else
  {
    Say(_board, "Nothing was recorded.");
  }
}

int main(void)
{
  static uint8_t g_text[TEXT_ROOM_BYTES];
  Board board = {.width = 0};
  uint32_t pressedItem = 0;
  while (true)
  {
    NcViewEvent event = {};
    uint32_t textBytes = 0;
    const NcResult result = NcViewNext(NC_IMPORT(NcView), EVENT_WAIT_NANOSECONDS, &event, g_text, sizeof g_text, &textBytes);
    bool isChanged = false;
    bool isAsked = false;
    if (result.outcome == NcOutcomeTimedOut)
    {
      isChanged = Read(&board);
    }
    else if (result.outcome != NcOutcomeDone)
    {
      return 1;
    }
    else if (event.kind == NcViewEventKindClosed)
    {
      return 0;
    }
    else if (event.kind == NcViewEventKindRoom)
    {
      board.width = event.across;
      if (!board.isKnown)
      {
        (void)Read(&board);
      }
      isChanged = true;
    }
    else if (event.kind == NcViewEventKindFocus)
    {
      board.hasFocus = event.across != 0;
      isChanged = true;
    }
    else if (event.kind == NcViewEventKindPressed)
    {
      pressedItem = event.button == BUTTON_PRIMARY ? event.item : 0;
    }
    else if (event.kind == NcViewEventKindReleased)
    {
      isAsked = event.button == BUTTON_PRIMARY && event.item == ITEM_RECORD && pressedItem == ITEM_RECORD;
      pressedItem = 0;
    }
    else if (event.kind == NcViewEventKindPressesLost)
    {
      pressedItem = 0;
    }
    else if (event.kind == NcViewEventKindKey)
    {
      isAsked = (event.key == KEY_ENTER || event.key == KEY_SPACE) && event.modifiers == 0;
    }
    if (isAsked)
    {
      Say(&board, "Recording ...");
      if (!Show(&board))
      {
        return 1;
      }
      Record(&board);
      isChanged = true;
    }
    if (isChanged && board.width != 0 && !Show(&board))
    {
      return 1;
    }
  }
}
