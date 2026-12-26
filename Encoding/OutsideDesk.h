// Encoding/OutsideDesk.h
//
// What the person at the screen asks about machines that are not theirs, and what the broker answers (ADR-093): which
// ones this device knows, and to which regions a task is limited. It is desk 7 of the owner's door
// (Encoding/OwnerRequest.h), and the bytes give no authority there either. Knowing a machine lets nothing leave.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/RegionName.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t OUTSIDE_REQUEST_VERSION = 1;
inline constexpr std::uint16_t OUTSIDE_RESULT_VERSION = 1;
inline constexpr std::size_t OUTSIDE_REQUEST_BYTES_MAX = std::size_t{32} * 1024;
inline constexpr std::size_t OUTSIDE_RESULT_BYTES_MAX = std::size_t{256} * 1024;

/// Know this machine from here on, or know it as this and no longer as it was written down.
struct AskKnowMachine
{
  OutsideMachine machine;

  bool operator==(const AskKnowMachine&) const = default;
};

/// Know it no more. Its session ends, and what waits for an answer from it gets none.
struct AskForgetMachine
{
  Crypto::Hash256 machine{}; // the name of its keys

  bool operator==(const AskForgetMachine&) const = default;
};

struct AskMachines
{
  bool operator==(const AskMachines&) const = default;
};

/// Limit a task to these regions, in place of every limit this device holds for it. With none, the task is not limited
/// any more. Only at the device that decides the task.
struct AskLimitRegions
{
  Crypto::Hash256 task{};
  std::vector<RegionName> regions; // in ascending order, each once

  bool operator==(const AskLimitRegions&) const = default;
};

struct AskTaskRegions
{
  Crypto::Hash256 task{};

  bool operator==(const AskTaskRegions&) const = default;
};

using OutsideRequest = std::variant<AskKnowMachine, AskForgetMachine, AskMachines, AskLimitRegions, AskTaskRegions>;

struct MachineIsKnown
{
  Crypto::Hash256 machine{};

  bool operator==(const MachineIsKnown&) const = default;
};

struct MachineIsForgotten
{
  bool operator==(const MachineIsForgotten&) const = default;
};

struct MachinesAre
{
  std::vector<OutsideMachine> machines; // in ascending order of the names of their keys

  bool operator==(const MachinesAre&) const = default;
};

/// How a task is limited now, by every limit this device holds. Limited to no region is what is left of two limits that
/// have none in common: nothing of the task leaves until you limit it again.
struct TaskRegionsAre
{
  RegionLimit limit;

  bool operator==(const TaskRegionsAre&) const = default;
};

/// The answer to AskLimitRegions and to AskTaskRegions is the same.
using OutsideResult = std::variant<MachineIsKnown, MachineIsForgotten, MachinesAre, TaskRegionsAre>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideRequest(const OutsideRequest& _request) noexcept;
[[nodiscard]] std::expected<OutsideRequest, EncodingFault> ReadOutsideRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideResult(const OutsideResult& _result) noexcept;
[[nodiscard]] std::expected<OutsideResult, EncodingFault> ReadOutsideResult(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
