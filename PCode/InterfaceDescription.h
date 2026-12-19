// PCode/InterfaceDescription.h
//
// The one reader of an interface's description: the bytes that are hashed to name the interface
// (Design/Components.md, "The interface's encoding"). A description is read by a parser, unlike the code, so this
// is where untrusted bytes meet a table, and it has a fuzz target.
//
// The reader refuses whatever the encoding does not allow, and a description it accepts has exactly one spelling:
// a byte that carries no meaning is zero, and things of one kind that lie side by side are one run. So one interface
// has one hash (AGENTS.md R21). A name is shaped like a C identifier and no two operations of an interface share
// one, since a C header is what an interface is written as; a word C keeps for itself is not looked for. What the
// reader can't know from one description alone, the verifier checks: that the hashes an interface names are all
// different, and what a component does with the interface.
//
// A description that is read holds views of the bytes it was read from, which must outlive it. The fields have
// defaults only so that an empty one holds no value its type does not have; a description means something once the
// reader has filled it.
#pragma once

#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::PCode
{

/// Why a description was refused. Each is one rule, and each but TooLarge has a description in PCodeTests that breaks
/// it alone.
enum class DescriptionFault : std::uint32_t
{
  None = 0,
  Truncated,            // the bytes end before the description does
  TooLarge,             // more bytes than a component file can hold for one description
  UnsupportedVersion,   // not INTERFACE_ENCODING_VERSION
  BadLinkKind,          // neither fused nor splittable
  BadStateCount,        // not 1 to 254
  EmptyName,            // a name of no bytes
  NameNotIdentifier,    // a name that is not a C identifier
  BadOperationKind,     // neither a read nor a write
  BadProtocolAllowed,   // neither 0 nor 1
  BadProtocolState,     // a state after the call that is neither a state of the handle nor 255
  ProtocolNotZero,      // states after a call that is not allowed, which mean nothing and must be zero
  BadShape,             // not 1, 2 or 3
  BadElementBytes,      // not zero for one number or handle
  BadRunCount,          // not exactly 1 for one number or handle, or none for a block or an array
  BadValueKind,         // not 1 to 12
  BadHandleMode,        // a handle that is neither lent nor given, or a mode on something that is not a handle
  BadHandleInterface,   // a handle of a named interface that is not in the list, or an interface on something else
  BadCount,             // a run of nothing, or more than one of a single number or handle
  BadPlace,             // a single number or handle that is not at place zero
  RunsOverlap,          // a run that begins before the one ahead of it ends
  RunPastElement,       // a run that passes the element's size
  RunsNotMerged,        // two runs of one kind side by side, which must be written as one
  NamedInterfaceOrder,  // named interfaces that are not listed in the order they are first named
  NamedInterfaceUnused, // a named interface that no value names
  TrailingBytes,        // bytes after the last operation
  OperationNameRepeated // two operations of the interface with one name
};

/// Some number of the same kind of thing, side by side in memory.
struct ValueRun
{
  ValueKind kind = ValueKind::U8;
  HandleMode handleMode = HandleMode::None;
  std::uint16_t handleInterface = 0; // for a handle: 0 this interface, otherwise the place of a named interface, from 1
  std::uint32_t count = 0;
  std::uint32_t placeBytes = 0; // where the first one lies in the element
};

/// One parameter or one result.
struct ValueDescription
{
  ValueShape shape = ValueShape::One;
  std::uint32_t elementBytes = 0; // what one element takes in a component's memory; zero for one number or handle
  std::uint32_t firstRun = 0;     // in InterfaceDescription::runs
  std::uint32_t runCount = 0;
};

/// What a call does to a handle in one state.
struct ProtocolStep
{
  bool allowed = false;
  std::uint8_t stateWhenDone = 0; // the state after the call when its effect is done
  std::uint8_t stateWhenNone = 0; // the state after the call when its effect is none
};

struct OperationDescription
{
  std::span<const std::uint8_t> name;
  OperationKind kind = OperationKind::Read;
  std::uint8_t parameterCount = 0;
  std::uint8_t resultCount = 0;
  std::uint32_t firstProtocolStep = 0; // in InterfaceDescription::protocolSteps; one for each state
  std::uint32_t firstValue = 0;        // in InterfaceDescription::values; the parameters, then the results
};

struct InterfaceDescription
{
  LinkKind linkKind = LinkKind::Fused;
  std::uint8_t stateCount = 0;
  std::uint8_t namedInterfaceCount = 0;
  std::span<const std::uint8_t> name;
  std::span<const std::uint8_t> namedInterfaceHashes; // INTERFACE_HASH_BYTES each
  std::vector<OperationDescription> operations;
  std::vector<ProtocolStep> protocolSteps;
  std::vector<ValueDescription> values;
  std::vector<ValueRun> runs;

  [[nodiscard]] std::span<const ProtocolStep> ProtocolOf(const OperationDescription& _operation) const noexcept;
  [[nodiscard]] std::span<const ValueDescription> ParametersOf(const OperationDescription& _operation) const noexcept;
  [[nodiscard]] std::span<const ValueDescription> ResultsOf(const OperationDescription& _operation) const noexcept;
  [[nodiscard]] std::span<const ValueRun> RunsOf(const ValueDescription& _value) const noexcept;
};

/// Reads a description. On anything but None, `_outDescription` is not to be used.
[[nodiscard]] DescriptionFault ReadInterfaceDescription(std::span<const std::uint8_t> _bytes,
                                                        InterfaceDescription& _outDescription) noexcept;

/// True when the bytes are a C identifier in ASCII: a letter or an underscore, then letters, digits and underscores.
[[nodiscard]] bool IsIdentifier(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::PCode
