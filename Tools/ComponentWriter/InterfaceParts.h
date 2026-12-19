// Tools/ComponentWriter/InterfaceParts.h
//
// An interface as a front holds it — the assembler from the text form, the compiler from a C header — and the one
// function that turns a set of them into descriptions in the canonical encoding (Design/Components.md, "The
// interface's encoding") with the hash that names each. The numbers are written as they are given: a kind, a shape
// or a mode is the number PCode/InterfaceEncoding.h gives it, and one that is none of them is written all the same,
// for the verifier to refuse.
#pragma once

#include "Tools/ComponentWriter/WriteFault.h"
#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::ComponentWriter
{

/// As a run's handle target: a handle of the interface the run is written in.
inline constexpr std::uint32_t HANDLE_OF_ITSELF = 0xFFFFFFFFu;

/// A run of one kind in a value: so many of them, at a place in the element.
struct RunParts
{
  std::uint8_t kind = 0;
  std::uint8_t handleMode = 0;
  // For a handle only: the interface it is of, as its place among the interfaces handed in, or HANDLE_OF_ITSELF.
  std::uint32_t handleTarget = HANDLE_OF_ITSELF;
  std::uint32_t count = 0;
  std::uint32_t placeBytes = 0;
};

struct ValueParts
{
  std::uint8_t shape = 0;
  std::uint32_t elementBytes = 0;
  std::vector<RunParts> runs;
};

/// What an operation does to a handle in one protocol state.
struct ProtocolStepParts
{
  bool isAllowed = false;
  std::uint8_t stateWhenDone = 0;
  std::uint8_t stateWhenNone = 0;
};

struct OperationParts
{
  std::string_view name;
  std::uint8_t kind = 0;
  std::vector<ProtocolStepParts> protocol; // one for each state of the interface, in order
  std::vector<ValueParts> parameters;
  std::vector<ValueParts> results;
};

struct InterfaceParts
{
  std::string_view name;
  std::uint8_t linkKind = 0;
  std::uint32_t stateCount = 1;
  std::vector<OperationParts> operations;
};

/// An interface's description and the hash that names it: the hash of an interface, over the description
/// (AGENTS.md R28).
struct EncodedInterface
{
  std::vector<std::uint8_t> description;
  Crypto::Hash256 hash{};
};

/// Encodes every interface handed in, in the order they stand. One that passes handles of another holds the
/// other's hash, so the other is encoded first, whatever the order; the interfaces one names are numbered from 1 in
/// the order its values first name them. An interface is its hash: one that is in the set twice is named once,
/// through whichever of its places. All the descriptions together are no larger than `_bytesMax`.
[[nodiscard]] std::expected<std::vector<EncodedInterface>, WriteError> EncodeInterfaces(std::span<const InterfaceParts> _interfaces,
                                                                                        std::size_t _bytesMax) noexcept;

} // namespace Neuron::ComponentWriter
