// Runtime/CallValues.h
//
// The one place where a call's values are copied between a component's memory and the bytes of a message
// (Design/Components.md, "What a call carries" and "A call's values"; ADR-009). Each routine is driven by the
// interface's table and by nothing a component says about itself, so the same four carry a call between two
// components of an instance, out to an interface the runtime provides, and in from outside (AGENTS.md R27).
//
// A call goes one way as a message and comes back as an answer:
//
//   caller's slots and memory --EncodeMessage--> message --DecodeMessage--> the called component's call area and slots
//   caller's memory <--DecodeAnswer-- answer <--EncodeAnswer-- the called component's call area
//
// The slots are those a call passes after its handle, as "What `calli` reads" lays them out, and they are the same
// on both sides but for the addresses in them: the caller's point into its own memory, and the called component's
// into its call area. Each routine checks everything before it writes anything, so one that does not return None
// has changed no memory.
//
// A handle is never among the bytes. It travels beside them, in a list in the order the handles are met. These routines
// read a handle's number where the sender put it and write the receiver's number where the receiver looks for it; what
// a number names, and whether it may be passed, is the instance's to say (ADR-046).
#pragma once

#include "PCode/InterfaceDescription.h"
#include "Runtime/Memory.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Runtime
{

/// Why a call's values could not be copied. The first two stop the instance, as the same mistake does in a load or a
/// store. The others refuse a call that has not been made, which is answered *rejected* with a detail of the same
/// name; in an answer they are the called component's fault, and stop the instance too (ADR-009).
enum class CallFault : std::uint32_t
{
  None = 0,
  OutsideMemory,  // an address the caller gave that is not in its memory
  ReadOnlyMemory, // an address for a result that lies where the caller can't write
  BadValue,       // a `bool` that is neither 0 nor 1, or bytes that are not this operation's values
  TooLarge,       // values that do not fit where they are going
  ResultTooLarge  // more elements returned than the caller made room for
};

/// What a handle passed as a value adds to the count of what a call carries: the bytes of its number.
inline constexpr std::uint64_t HANDLE_VALUE_BYTES = 8;

/// One handle passed as a value: the sender's number for it, and what the interface says of it.
struct HandleValue
{
  std::uint64_t number = 0;
  std::uint16_t handleInterface = 0; // 0 the interface that is called, otherwise the place of one it names, from 1
  PCode::HandleMode mode = PCode::HandleMode::None;
};

/// The slots a call of this operation passes for its values: those after the handle, and after the time to wait on a
/// splittable interface.
[[nodiscard]] std::uint32_t ValueSlotCount(const PCode::InterfaceDescription& _interface,
                                           const PCode::OperationDescription& _operation) noexcept;

/// Writes a call's message from the caller's slots and memory. Every address the caller gave is checked first,
/// those for results too, and in the order of the values: so a call with a bad address stops the caller before
/// anything is done. A message of more than `_messageBytesMax` bytes, with HANDLE_VALUE_BYTES for each handle beside
/// it, is TooLarge, and nothing is allocated for it. `_outMessage` is as long as what was written: a message when the answer is None, and nothing when a call is
/// refused before a byte is copied. For a BadValue it is as long as the message would have been: the buffer that
/// was being filled, which is not a message and is there to be counted. `_outHandles` is the list of the handles, and
/// is as long as the call passes handles whenever `_outMessage` is as long as the message.
[[nodiscard]] CallFault EncodeMessage(const PCode::InterfaceDescription& _interface, const PCode::OperationDescription& _operation,
                                      std::span<const std::uint64_t> _slots, const Memory& _memory, std::uint64_t _messageBytesMax,
                                      std::vector<std::uint8_t>& _outMessage, std::vector<HandleValue>& _outHandles) noexcept;

/// The handles that go with a message, or with an answer, in the order they are met. Their numbers are zero: a message
/// says how many there are and not which. BadValue when the bytes end too soon, or when there are not exactly
/// `_handleCount` of them. No more than that many are ever allocated.
[[nodiscard]] CallFault ListMessageHandles(const PCode::InterfaceDescription& _interface, const PCode::OperationDescription& _operation,
                                           std::span<const std::uint8_t> _message, std::size_t _handleCount,
                                           std::vector<HandleValue>& _outHandles) noexcept;
[[nodiscard]] CallFault ListAnswerHandles(const PCode::InterfaceDescription& _interface, const PCode::OperationDescription& _operation,
                                          std::span<const std::uint8_t> _answer, std::size_t _handleCount,
                                          std::vector<HandleValue>& _outHandles) noexcept;

/// The most handles an answer to this call can bring back: those of every result, with each counted array full.
[[nodiscard]] std::uint64_t ResultHandleCountMax(const PCode::InterfaceDescription& _interface,
                                                 const PCode::OperationDescription& _operation,
                                                 std::span<const std::uint64_t> _slots) noexcept;

/// Puts a message's values in a component's call area, the last `_callAreaBytes` bytes of its memory, and writes
/// the slots its exported function is called with. The values lie in order, each at the next address that is a
/// multiple of 8, and the room for each result follows them in the same way. What arrives is whole: the bytes of a
/// block that no run covers are zero, and so is the room for every result. `_outAreaBytes` is how many bytes of the
/// call area were written, zeros included: nothing when the message is refused. `_handleNumbers` are the receiver's
/// numbers for the handles that came with the message, and there must be exactly as many as the message passes.
[[nodiscard]] CallFault DecodeMessage(const PCode::InterfaceDescription& _interface, const PCode::OperationDescription& _operation,
                                      std::span<const std::uint8_t> _message, std::span<const std::uint64_t> _handleNumbers,
                                      const Memory& _memory, std::uint64_t _callAreaBytes, std::span<std::uint64_t> _outSlots,
                                      std::uint64_t& _outAreaBytes) noexcept;

/// Writes a call's answer from what the called component left in the room it was given. `_slots` are the ones
/// DecodeMessage wrote, kept by the runtime: the component's own copy is not asked.
[[nodiscard]] CallFault EncodeAnswer(const PCode::InterfaceDescription& _interface, const PCode::OperationDescription& _operation,
                                     std::span<const std::uint64_t> _slots, const Memory& _memory, std::vector<std::uint8_t>& _outAnswer,
                                     std::vector<HandleValue>& _outHandles) noexcept;

/// Writes an answer's results to the addresses the caller gave. Only the bytes a run covers are written, and of a
/// counted array only the elements that came back. `_handleNumbers` are the caller's numbers for the handles that came
/// with the answer.
[[nodiscard]] CallFault DecodeAnswer(const PCode::InterfaceDescription& _interface, const PCode::OperationDescription& _operation,
                                     std::span<const std::uint8_t> _answer, std::span<const std::uint64_t> _handleNumbers,
                                     std::span<const std::uint64_t> _slots, const Memory& _memory) noexcept;

} // namespace Neuron::Runtime
