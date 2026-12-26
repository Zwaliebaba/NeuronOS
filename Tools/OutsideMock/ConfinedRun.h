// Tools/OutsideMock/ConfinedRun.h
//
// Runs one operation of one component in this process, with nothing of its own to reach: every call the component makes
// comes to whoever runs it, who answers it or ends the run. It is what the mock runs components with (ADR-092,
// ADR-093), and what a test plays the runtime's check with.
#pragma once

#include "Crypto/Hash256.h"
#include "PCode/Outcome.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::OutsideMock
{

inline constexpr std::uint64_t CONFINED_STEPS_MAX = std::uint64_t{1} << 24u;
inline constexpr std::uint64_t CONFINED_MEMORY_BYTES_MAX = std::uint64_t{16} * 1024 * 1024;
inline constexpr std::uint64_t CONFINED_FRAME_SLOTS_MAX = std::uint64_t{1} << 16u;
inline constexpr std::uint64_t CONFINED_MESSAGE_BYTES_MAX = std::uint64_t{16} * 1024;

struct ConfinedCall
{
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  std::span<const std::uint8_t> values;
};

struct ConfinedAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::vector<std::uint8_t> values; // only where the outcome's effect is done
};

/// What the component's operation returned.
struct Ran
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::vector<std::uint8_t> values;

  bool operator==(const Ran&) const = default;
};

/// Answers a call that the component makes, or ends the run.
using OnConfinedCall = std::function<std::optional<ConfinedAnswer>(const ConfinedCall&)>;

/// None where the component does not verify, exports no such operation, passes a handle, runs too long, faults, or makes
/// a call that gets no answer.
[[nodiscard]] std::optional<Ran> RunConfined(std::span<const std::uint8_t> _component, const Crypto::Hash256& _interfaceHash,
                                             std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                             const OnConfinedCall& _onCall) noexcept;

} // namespace Neuron::OutsideMock
