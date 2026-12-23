// BrokerCore/LogSyncs.h
//
// When this device last read each other device's key events to their end (Design/Identity.md, "When a suspension
// bites"; ADR-076). The store says so in every round, after the broker has taken what the round brought. It is kept in
// memory alone: a broker that has just started has a view that is not fresh until a round has run.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/Freshness.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace Neuron::BrokerCore
{

/// As many devices as a store runs rounds with (ADR-063).
inline constexpr std::size_t LOG_SYNCS_MAX = 64;

class LogSyncs
{
public:
  /// The device's key events were read to their end at this time. Beyond the bound, the oldest reading is forgotten.
  void Note(const Crypto::Hash256& _device, std::uint64_t _atNanoseconds) noexcept;

  /// The readings, as the rules take them.
  [[nodiscard]] std::vector<Rules::LogSync> InSeconds() const noexcept;

private:
  std::map<Crypto::Hash256, std::uint64_t> m_atNanoseconds;
};

} // namespace Neuron::BrokerCore
