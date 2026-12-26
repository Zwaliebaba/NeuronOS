// Encoding/TaskRegions.h
//
// A task limited to regions (Design/Workspace.md, "Sensitivity"; ADR-093): signed by the device that decides the task,
// and held by every device of yours as a credential. It is no part of the task's object, where whoever may write the
// task could widen it.
//
// Every limit that stands counts, so one that arrives late can only take regions away. BrokerCore/RegionLimits.h says
// which stand.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/RegionName.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t TASK_REGIONS_VERSION = 1;
inline constexpr std::size_t TASK_REGIONS_BYTES_MAX = std::size_t{64} * 1024;

/// How many earlier limits one may take the place of.
inline constexpr std::size_t TASK_REGIONS_REPLACES_MAX = 1024;

struct TaskRegions
{
  Crypto::Hash256 task{};
  SigningDevice signer;
  Crypto::Hash256 salt{}; // random, so that nothing can name it before it is made
  bool isLimited = true;
  std::vector<RegionName> regions; // those that are allowed, in ascending order, each once; none if it does not limit
  /// The limits it takes the place of. It does so only while its signer decides the task. In ascending order.
  std::vector<Crypto::Hash256> replaces;

  bool operator==(const TaskRegions&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTaskRegions(const TaskRegions& _limit) noexcept;
[[nodiscard]] std::expected<TaskRegions, EncodingFault> ReadTaskRegions(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
