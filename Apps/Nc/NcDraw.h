// Nc/NcDraw.h
//
// Writes the list of what to draw that NcViewShow takes (ADR-120). Every length is in steps of 1/64 of a unit, and a unit
// is 1/96 of an inch. A list that has no room left is not whole, and NcDrawIsWhole says so.
//
// A list is a tree of items. Everything drawn belongs to one, and an item says what it is and what it is called, so
// that a press can be traced to it and the screen can be told in words. An item's number stays the same from one list to
// the next for the same thing.
#pragma once

#include <stdint.h>
#include <string.h>

constexpr int32_t NC_DRAW_STEPS = 64; // in one unit

typedef enum NcDrawRole : uint32_t
{
  NcDrawRoleNone = 0,
  NcDrawRoleGroup = 4,
  NcDrawRoleHeading = 5,
  NcDrawRoleText = 6,
  NcDrawRoleButton = 8,
  NcDrawRoleTextField = 13,
  NcDrawRoleList = 16,
  NcDrawRoleListItem = 17,
  NcDrawRoleStatus = 31
} NcDrawRole;

// Bits of an item's state.
constexpr uint32_t NC_DRAW_DISABLED = 1;
constexpr uint32_t NC_DRAW_FOCUSABLE = 2;
constexpr uint32_t NC_DRAW_FOCUSED = 4;
constexpr uint32_t NC_DRAW_ACTIONABLE = 8;

typedef struct NcDrawBox
{
  int32_t x;
  int32_t y;
  int32_t width;
  int32_t height;
} NcDrawBox;

typedef struct NcDrawList
{
  uint8_t* bytes;
  uint32_t roomBytes;
  uint32_t byteCount;
  bool isFull;
} NcDrawList;

static inline void NcDrawNumber(NcDrawList* _list, uint32_t _number)
{
  if (_list->isFull || _list->roomBytes - _list->byteCount < 4)
  {
    _list->isFull = true;
    return;
  }
  for (uint32_t shift = 0; shift < 32; shift += 8)
  {
    _list->bytes[_list->byteCount++] = (uint8_t)(_number >> shift);
  }
}

static inline void NcDrawBytes(NcDrawList* _list, const char* _text)
{
  const size_t byteCount = strlen(_text);
  if (byteCount > _list->roomBytes)
  {
    _list->isFull = true;
    return;
  }
  NcDrawNumber(_list, (uint32_t)byteCount);
  const uint32_t filledBytes = ((uint32_t)byteCount + 3) / 4 * 4;
  if (_list->isFull || _list->roomBytes - _list->byteCount < filledBytes)
  {
    _list->isFull = true;
    return;
  }
  memset(_list->bytes + _list->byteCount, 0, filledBytes);
  memcpy(_list->bytes + _list->byteCount, _text, byteCount);
  _list->byteCount += filledBytes;
}

static inline void NcDrawPlace(NcDrawList* _list, NcDrawBox _box)
{
  NcDrawNumber(_list, (uint32_t)_box.x);
  NcDrawNumber(_list, (uint32_t)_box.y);
  NcDrawNumber(_list, (uint32_t)_box.width);
  NcDrawNumber(_list, (uint32_t)_box.height);
}

/// Begins a list in this room.
static inline NcDrawList NcDrawStart(uint8_t* _bytes, uint32_t _roomBytes)
{
  NcDrawList list = {.bytes = _bytes, .roomBytes = _roomBytes, .byteCount = 0, .isFull = false};
  NcDrawNumber(&list, 1); // the version
  return list;
}

/// Begins an item. What follows, up to its NcDrawEnd, is inside it and is placed from its corner. A name may be empty.
static inline void NcDrawBegin(NcDrawList* _list, uint32_t _item, NcDrawRole _role, uint32_t _states, NcDrawBox _box, const char* _name)
{
  NcDrawNumber(_list, 1);
  NcDrawNumber(_list, _item);
  NcDrawNumber(_list, _role);
  NcDrawNumber(_list, _states);
  NcDrawPlace(_list, _box);
  NcDrawNumber(_list, 0); // it is not scrolled
  NcDrawNumber(_list, 0);
  const bool hasName = _name[0] != '\0';
  NcDrawNumber(_list, hasName ? 1 : 0);
  if (hasName)
  {
    NcDrawBytes(_list, _name);
  }
}

static inline void NcDrawEnd(NcDrawList* _list)
{
  NcDrawNumber(_list, 2);
}

/// Colors are 0xAARRGGBB.
static inline void NcDrawFill(NcDrawList* _list, NcDrawBox _box, int32_t _radius, uint32_t _color)
{
  NcDrawNumber(_list, 3);
  NcDrawPlace(_list, _box);
  NcDrawNumber(_list, (uint32_t)_radius);
  NcDrawNumber(_list, _color);
}

static inline void NcDrawBorder(NcDrawList* _list, NcDrawBox _box, int32_t _radius, int32_t _lineWidth, uint32_t _color)
{
  NcDrawNumber(_list, 4);
  NcDrawPlace(_list, _box);
  NcDrawNumber(_list, (uint32_t)_radius);
  NcDrawNumber(_list, (uint32_t)_lineWidth);
  NcDrawNumber(_list, _color);
}

typedef enum NcDrawAlignment : uint32_t
{
  NcDrawAlignmentStart = 1,
  NcDrawAlignmentCenter = 2,
  NcDrawAlignmentEnd = 3
} NcDrawAlignment;

/// One line of text in the standard font, cut off with an ellipsis where it doesn't fit the width.
static inline void NcDrawText(NcDrawList* _list, int32_t _x, int32_t _y, int32_t _width, NcDrawAlignment _alignment, int32_t _size,
                              uint32_t _weight, uint32_t _color, const char* _text)
{
  NcDrawNumber(_list, 7);
  NcDrawNumber(_list, (uint32_t)_x);
  NcDrawNumber(_list, (uint32_t)_y);
  NcDrawNumber(_list, (uint32_t)_width);
  NcDrawNumber(_list, _alignment);
  NcDrawNumber(_list, 1); // it is not wrapped
  NcDrawNumber(_list, 2); // an ellipsis
  NcDrawNumber(_list, 1); // one line
  NcDrawNumber(_list, 0); // as high as the font asks for
  NcDrawNumber(_list, 0); // nothing is selected
  NcDrawNumber(_list, 1); // one run
  NcDrawNumber(_list, 1); // the standard font
  NcDrawNumber(_list, _weight);
  NcDrawNumber(_list, 1); // upright
  NcDrawNumber(_list, (uint32_t)_size);
  NcDrawNumber(_list, _color);
  NcDrawNumber(_list, 0); // no line under it
  NcDrawBytes(_list, _text);
}

static inline bool NcDrawIsWhole(const NcDrawList* _list)
{
  return !_list->isFull;
}
