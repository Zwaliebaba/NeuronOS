// Nc/NcContent.h
//
// The content of an object that one device decides, read and changed in parts, for an activation that runs on it
// (ADR-126). It may be far larger than a component's memory: up to 4 GiB. It is bytes, which only the app gives a meaning.
// Fused: the one activation of such an object runs on its deciding device.
//
// What is changed is committed as one, with the intent being served. Until then only this activation sees it, and if
// anything ends before, the content is as it was. An object holds one content: what NcValue wrote is read here as well.
// NcValue reads no content that was written here, and an activation writes with one of the two.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcContent;
typedef struct NcContent NcContent;

/// The most bytes that one call reads or writes.
#define NC_CONTENT_PART_BYTES_MAX 524288u

/// How many bytes the content has. An object nobody has written has none.
NcResult NcContentSize(NcContent* _content, uint64_t* _outByteCount) NC_READ;

/// The bytes from an offset on: as many as there is room for, up to NC_CONTENT_PART_BYTES_MAX, and fewer only where the
/// content ends. None at its end and behind it.
NcResult NcContentRead(NcContent* _content, uint64_t _offsetBytes, uint8_t* _outBytes NC_ROOM(_roomBytes, _outByteCount),
                       uint32_t _roomBytes, uint32_t* _outByteCount) NC_READ;

/// Takes `_removedBytes` away at an offset and puts `_bytes` in their place. As many as were removed overwrite them, none
/// removed inserts, no bytes given takes out, and at the end of the content it appends. The removed bytes have to be
/// there. A change of a few bytes stores and sends a few pieces of about a megabyte, however large the content is.
NcResult NcContentReplace(NcContent* _content, uint64_t _offsetBytes, uint64_t _removedBytes, const uint8_t* _bytes NC_COUNT(_byteCount),
                          uint32_t _byteCount) NC_WRITE;
