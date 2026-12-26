// Tools/FixtureCore/StandInScript.h
//
// What the stand-in for the screen is to ask (Tools/FixtureCore/StandInProgram.h), and how the fixture tool leaves it
// in an installation that is stopped. A confined process takes no input while it runs, and nothing is added to the
// product to give it some: the tool writes the questions into the value store of the runtime, whose place the
// stand-in takes.
//
// Also the keys of the two storage nodes, made from the seed, so that a device can be told of them before either node
// has run. EVERY KEY HERE IS PUBLIC (Tools/FixtureCore/FixtureKeys.h).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupBook.h"
#include "Encoding/Keys.h"
#include "Platform/Port.h"
#include "Tools/FixtureCore/FixtureFault.h"
#include "Tools/FixtureCore/FixtureKeys.h"

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::FixtureCore
{

enum class StandInRole : std::uint8_t
{
  BackupNode = 1, // serves one device as the node that is sent everything
  CheckpointNode, // serves it as the node that is sent the heads
  Center,         // names the two nodes and backs up to them
  Recover         // comes back from the two nodes, as a machine that is no device yet, unlocks and removes the lost ones
};

/// Where the runtime's value store has the script. No value of the runtime's own has this name.
inline constexpr Crypto::Hash256 KEPT_STAND_IN_SCRIPT{0x5A, 0x1D};

inline constexpr std::size_t STAND_IN_REQUESTS_MAX = 4;

/// R8: a public aggregate, so plain fields.
struct StandInScript
{
  StandInRole role = StandInRole::BackupNode;
  FixtureSeed seed = 0;
  /// Bodies for the backup desk (Encoding/BackupDesk.h), in the order they are first asked.
  std::vector<std::vector<std::uint8_t>> requests;

  bool operator==(const StandInScript&) const = default;
};

/// What a script is made of. The identity and the addresses are the caller's to know.
struct StandInInput
{
  StandInRole role = StandInRole::BackupNode;
  FixtureSeed seed = 0;
  Crypto::Hash256 identity{};                             // for the nodes and Recover
  Encoding::KeyGroup served;                              // for the nodes: the signing keys of the device they serve
  std::optional<Encoding::PeerAddress> backupAddress;     // for Center and Recover
  std::optional<Encoding::PeerAddress> checkpointAddress; // for Center and Recover
};

[[nodiscard]] std::expected<StandInScript, FixtureFault> MakeStandInScript(const StandInInput& _input) noexcept;

[[nodiscard]] std::vector<std::uint8_t> WriteStandInScript(const StandInScript& _script) noexcept;
[[nodiscard]] std::optional<StandInScript> ReadStandInScript(std::span<const std::uint8_t> _bytes) noexcept;

/// Leaves the script in the installation's object store, and at a node also the machine keys it is to have. The
/// installation is opened on the port already, and is stopped.
[[nodiscard]] std::expected<void, FixtureFault> LeaveStandInScript(Platform::Port& _port, const StandInScript& _script,
                                                                   std::uint64_t _timeoutNanoseconds) noexcept;

/// The names of every change that the object store of a stopped installation holds, in ascending order.
[[nodiscard]] std::expected<std::vector<Crypto::Hash256>, FixtureFault> ReadChangeNames(Platform::Port& _port,
                                                                                        std::uint64_t _timeoutNanoseconds) noexcept;

} // namespace Neuron::FixtureCore
