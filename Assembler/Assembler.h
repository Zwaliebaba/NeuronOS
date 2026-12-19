// Assembler/Assembler.h
//
// The assembler's core: the text form of P-code to the bytes of a component file (Design/Components.md, "The text
// form"). It touches no platform: a text comes in as a buffer and a component goes out as one, and reading and
// writing files is PasmTool's (AGENTS.md R13).
//
// The assembler writes what it is told. It works out everything that can be counted, and it checks nothing the
// verifier checks: a text that asks for a component the verifier will refuse is assembled as written, because the
// verifier's tests need one for every rule.
#pragma once

#include "Assembler/AssembleFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string_view>
#include <vector>

namespace Neuron::Assembler
{

/// The largest text the assembler reads, and the largest component it writes (AGENTS.md R16).
inline constexpr std::size_t ASSEMBLER_TEXT_BYTES_MAX = std::size_t{16} * 1024 * 1024;
inline constexpr std::size_t ASSEMBLER_COMPONENT_BYTES_MAX = std::size_t{64} * 1024 * 1024;

/// Assembles a text into a component file's bytes.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, AssembleError> Assemble(std::string_view _text) noexcept;

} // namespace Neuron::Assembler
