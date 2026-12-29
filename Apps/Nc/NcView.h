// Nc/NcView.h
//
// The place on the screen that an app's view has (ADR-107). The view hands over a list of what to draw, made with
// Nc/NcDraw.h, and is told what the person did with it. What is drawn stays inside the frame the workspace gives it.
// Only a program that NeuronCore starts when the person opens the app is handed one. Splittable, so that each wait has
// a deadline (AGENTS.md R20): an app has no clock.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

typedef enum NcViewEventKind : uint32_t
{
  NcViewEventKindRoom = 1,        // the frame is `across` by `down` steps now; told first, before anything else
  NcViewEventKindPressed = 2,     // on `item` of the list, with `button`
  NcViewEventKindReleased = 3,    // the same; a press counts when it is let go on the item it began on
  NcViewEventKindScrolled = 4,    // over `item`, by `across` and `down` steps
  NcViewEventKindKey = 5,         // `key` with `modifiers`: a command, and not what it writes
  NcViewEventKindText = 6,        // the bytes, in UTF-8: what to write
  NcViewEventKindFocus = 7,       // the person's keys go to this view: `across` is 1, or 0 when they no longer do
  NcViewEventKindPressesLost = 8, // give up whatever a press or a key began, and finish none of it
  NcViewEventKindRefused = 9,     // the last list breaks a rule of ADR-120 and is not shown
  NcViewEventKindClosed = 10      // the person closed it: end the program. One that doesn't is ended a little later
} NcViewEventKind;

// Bits of NcViewEvent::modifiers.
constexpr uint32_t NC_VIEW_SHIFT = 1;
constexpr uint32_t NC_VIEW_CONTROL = 2;
constexpr uint32_t NC_VIEW_ALTERNATE = 4;
constexpr uint32_t NC_VIEW_REPEATED = 8; // the key is held down, and was not pressed anew

/// NcViewEvent::textOffset where the item has no text, or the pointer is not in it.
constexpr uint32_t NC_VIEW_NO_TEXT = 0xFFFF'FFFF;

/// Every number an event doesn't use is zero, except `textOffset`.
typedef struct NcViewEvent
{
  NcViewEventKind kind;
  uint32_t item;       // the number the list gave it; zero beside every item
  uint32_t textOffset; // where in the item's first text, in bytes
  uint32_t button;     // 1 for the primary one, 2 for the secondary one, 3 for the middle one
  uint32_t key;        // a number of Platform/Input.h
  uint32_t modifiers;
  int32_t across; // in steps of 1/64 of a unit, as in a list
  int32_t down;
} NcViewEvent;

struct NC_INTERFACE(NC_SPLITTABLE) NcView;
typedef struct NcView NcView;

/// Shows this list in place of the last one. *Done* once it was taken, which is before anyone can see it.
NcResult NcViewShow(NcView* _view, uint64_t _waitNanoseconds, const uint8_t* _list NC_COUNT(_listBytes), uint32_t _listBytes) NC_READ;

/// The next thing the person did. *Timed out* when nothing came in the time given, which leaves nothing to resolve. Text
/// that has no room is *rejected* as *result too large* and is told again. 4096 bytes are always enough.
NcResult NcViewNext(NcView* _view, uint64_t _waitNanoseconds, NcViewEvent* _outEvent, uint8_t* _outText NC_ROOM(_roomBytes, _outTextBytes),
                    uint32_t _roomBytes, uint32_t* _outTextBytes) NC_READ;
