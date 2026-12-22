// Nc/NcValue.h
//
// The value of an object that one device decides, for an activation that runs on it (ADR-068). It is bytes, which only
// the app gives a meaning. Fused: the one activation of such an object runs on its deciding device.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

struct NC_INTERFACE(NC_FUSED) NcValue;
typedef struct NcValue NcValue;

/// The whole value. An object nobody has written has a value of no bytes.
NcResult NcValueRead(NcValue* _value, uint8_t* _outBytes NC_ROOM(_roomBytes, _outByteCount), uint32_t _roomBytes,
                     uint32_t* _outByteCount) NC_READ;

/// Replaces the value. The write is committed with the intent being served, in one durable step.
NcResult NcValueWrite(NcValue* _value, const uint8_t* _bytes NC_COUNT(_byteCount), uint32_t _byteCount) NC_WRITE;
