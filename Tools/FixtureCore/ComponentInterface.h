// Tools/FixtureCore/ComponentInterface.h
//
// The interface an active object is called by, taken from the component that runs it (Design/Components.md, "The
// component file"). The tool does not verify the component: the runtime does that before it runs one.
#pragma once

#include "Crypto/Hash256.h"
#include "Tools/FixtureCore/FixtureFault.h"

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace Neuron::FixtureCore
{

/// The hash of the description of the interface `_component` is called by: the one it exports that is its own. An
/// interface whose name begins with `Nc` is one NeuronCore offers, such as NcKept, which the runtime calls (ADR-068).
[[nodiscard]] std::expected<Crypto::Hash256, FixtureFault> ExportedInterfaceOf(std::span<const std::uint8_t> _component) noexcept;

/// One interface a component imports.
/// R8: a public aggregate, so plain fields.
struct ImportedInterface
{
  std::string name;
  Crypto::Hash256 hash{};
};

/// What `_component` imports, in the order it lists them, which is the order whoever starts it hands them in.
[[nodiscard]] std::expected<std::vector<ImportedInterface>, FixtureFault> ImportsOf(std::span<const std::uint8_t> _component) noexcept;

} // namespace Neuron::FixtureCore
