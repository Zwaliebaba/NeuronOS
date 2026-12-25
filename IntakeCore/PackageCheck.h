// IntakeCore/PackageCheck.h
//
// Everything about a package that can be told without running any of it (ADR-142): its parts and the maker's signature as
// AppPackage reads them, and each component by the reader that an instance has. What a component is linked to is in the
// manifest, and the runtime judges that itself.
#pragma once

#include "AppPackage/DoorWord.h"

#include <cstdint>
#include <span>

namespace Neuron::IntakeCore
{

/// Whole, or the first thing that is wrong. A build for a version of P-code that this one does not know is held to its
/// hash alone: no instance here will ever be handed it.
[[nodiscard]] AppPackage::DoorWord CheckPackage(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::IntakeCore
