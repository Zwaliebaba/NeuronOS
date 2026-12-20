// Tools/NccCore/Source.h
//
// What ncc is given and where in it something stands (Design/Compiler.md, "The source set"). The core is handed every
// file at once, as a name and its bytes, and reads no file of the machine it runs on (AGENTS.md R13). A name is a
// relative path written with `/`, and an `#include` or an `#embed` finds a file in the set by its name and nowhere else.
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace Neuron::NccCore
{

/// One file of the set.
struct SourceFile
{
  std::string_view name;               // as an `#include` would write it, relative, with `/`
  std::span<const std::uint8_t> bytes; // UTF-8, unless the file is a resource
  bool isCompiled = false;             // a translation unit, and not a file that is only included
  bool isResource = false;             // bytes for an `#embed` and nothing else: any bytes, never read as text, never found by `#include`
};

/// The place a file index has when something belongs to no file of the set.
inline constexpr std::uint32_t NO_FILE = 0xFFFFFFFFu;

/// Where something stands: a file of the set by its index, a line and a column, both from 1. A column counts bytes.
struct Place
{
  std::uint32_t file = NO_FILE;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
};

} // namespace Neuron::NccCore
