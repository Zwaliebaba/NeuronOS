// AppPackage/IntakeReport.cpp
#include "pch.h"
#include "AppPackage/IntakeReport.h"

namespace Neuron::AppPackage
{

std::array<std::uint8_t, INTAKE_REPORT_BYTES> WriteIntakeReport(const IntakeReport& _report) noexcept
{
  return {static_cast<std::uint8_t>(_report.outcome), static_cast<std::uint8_t>(_report.word)};
}

std::optional<IntakeReport> ReadIntakeReport(std::span<const std::uint8_t> _message) noexcept
{
  if (_message.size() != INTAKE_REPORT_BYTES || _message[0] == 0 || _message[0] > static_cast<std::uint8_t>(DoorOutcome::Handed) ||
      _message[1] == 0 || _message[1] > static_cast<std::uint8_t>(DOOR_WORD_LAST))
  {
    return std::nullopt;
  }
  const IntakeReport report{.outcome = static_cast<DoorOutcome>(_message[0]), .word = static_cast<DoorWord>(_message[1])};
  const bool isRefused = report.outcome == DoorOutcome::Refused;
  return isRefused == (report.word != DoorWord::Whole) ? std::optional(report) : std::nullopt;
}

} // namespace Neuron::AppPackage
