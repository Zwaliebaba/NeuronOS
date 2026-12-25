// AppPackage/IntakeReport.h
//
// What Intake tells the runtime, on the one channel between them (ADR-142): one message that says how the door closed,
// and after Handed the package as PackageTransfer.h sends it. The runtime believes none of it: it reads the package as if
// Intake had been taken over by what was in it.
#pragma once

#include "AppPackage/DoorWord.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::AppPackage
{

enum class DoorOutcome : std::uint8_t
{
  NobodyCame = 1,
  NothingWhole = 2, // somebody used the door, and brought no whole package
  Refused = 3,      // a package came, and `word` says what is wrong with it
  Handed = 4        // nothing is wrong with it, and it follows
};

/// R8: a public aggregate, so plain fields.
struct IntakeReport
{
  DoorOutcome outcome = DoorOutcome::NobodyCame;
  DoorWord word = DoorWord::Whole; // of a refusal; Whole with every other outcome

  bool operator==(const IntakeReport&) const = default;
};

inline constexpr std::size_t INTAKE_REPORT_BYTES = 2;

[[nodiscard]] std::array<std::uint8_t, INTAKE_REPORT_BYTES> WriteIntakeReport(const IntakeReport& _report) noexcept;
[[nodiscard]] std::optional<IntakeReport> ReadIntakeReport(std::span<const std::uint8_t> _message) noexcept;

} // namespace Neuron::AppPackage
