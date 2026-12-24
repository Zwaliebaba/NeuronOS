// Tools/PackCore/PackApp.h
//
// Makes the package of an app out of the components that ncc built, for `HandIn` to bring in (ADR-142). It signs
// nothing: a publisher's keys are for another tool.
#pragma once

#include "AppPackage/PackageFile.h"
#include "RuntimeServiceCore/AppLinks.h"

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::PackCore
{

enum class PackFault : std::uint8_t
{
  NoComponent,
  ComponentRefused, // the reader doesn't take it, so nothing could run it
  WrongLinks,       // an import that nothing here provides, or that two of the components do
  NotWritten        // more, or larger, than a package may hold
};

struct PackRefusal
{
  PackFault fault = PackFault::NotWritten;
  std::size_t componentIndex = 0; // of the refused one

  bool operator==(const PackRefusal&) const = default;
};

/// The package's bytes. The manifest says of each component what the component itself says.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, PackRefusal> PackApp(const RuntimeServiceCore::AppLabel& _label,
                                                                            std::span<const std::vector<std::uint8_t>> _files) noexcept;

} // namespace Neuron::PackCore
