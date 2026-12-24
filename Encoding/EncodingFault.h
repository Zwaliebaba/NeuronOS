// Encoding/EncodingFault.h
//
// Why a record could not be read, or could not be written. One list serves both ways: the rules a record obeys are
// stated once, and the writer refuses to write what the reader would refuse to read (ADR-043).
#pragma once

#include <cstdint>

namespace Neuron::Encoding
{

/// The first rule that was broken, in the order the record is laid out.
enum class EncodingFault : std::uint32_t
{
  None = 0,
  Truncated,          // the bytes end before the record does
  TooLarge,           // more bytes than this kind of record may have
  TrailingBytes,      // bytes after the record's end
  UnsupportedVersion, // a version of the encoding this build does not know: the outcome of the same name
  UnknownNumber,      // a kind, a mode, a flag or an algorithm that this version of the encoding has no meaning for
  CountOutOfRange,    // a list with fewer or more elements than it may have
  SizeOutOfRange,     // a key, a signature or other run of bytes that is empty or passes its ceiling
  NameMissing,        // 32 zero bytes where something has to be named
  NotInOrder,         // a list that is a set, and is not in its one order or names something twice
  BadLink,            // a place on a signing chain whose number and hash do not fit each other
  TimeOutOfRange,     // a time that is zero or past what a port's clock can say, or an end that is not after its start
  Contradiction,      // two fields that are each allowed and can't both be true
  NotPlainText        // a name to be shown that is not well-formed UTF-8, or that has a control character in it
};

} // namespace Neuron::Encoding
