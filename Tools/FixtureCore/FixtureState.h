// Tools/FixtureCore/FixtureState.h
//
// The starting state of the two installations of the first stage (Design/ActiveObjects.md, "What the first stage is
// made of"; ADR-066): the key-event log, the certificates, the task, the two active objects, their hosting decisions,
// the two tokens and each device's keys, as the records its object store is to hold. It is a function of its input and
// of nothing else: no clock, no random number (AGENTS.md R21).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Change.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StoreRecord.h"
#include "Tools/FixtureCore/FixtureFault.h"
#include "Tools/FixtureCore/FixtureKeys.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::FixtureCore
{

// What the content of each of the fixture's objects is. No registry of these numbers exists yet (ADR-066).
inline constexpr std::uint32_t OBJECT_TYPE_COUNTER = 1; // the merge object
inline constexpr std::uint32_t OBJECT_TYPE_CENTRAL = 2; // the object the central machine decides
inline constexpr std::uint32_t OBJECT_TYPE_TASK = 3;

/// Certificates, tokens and hosting decisions all last this long from the time that is given.
inline constexpr std::uint64_t LIFETIME_SECONDS = 365ull * 24 * 60 * 60;

/// What is wrong with the published app, for a test that shows it is refused. The tool itself makes none of these.
enum class AppFlaw : std::uint8_t
{
  None,
  SignedByTheNode,       // the edge machine published it, which no node may
  LinkToTheWrongExporter // a link leads to a component that does not export what it names
};

struct FixtureInput
{
  FixtureSeed seed = 0;
  std::uint64_t issuedAtSeconds = 0; // since 1970-01-01 00:00 UTC; never zero
  std::span<const std::uint8_t> mergeComponent;
  std::span<const std::uint8_t> centralComponent;
  std::span<const std::uint8_t> callerComponent;               // empty: the edge gets none
  std::vector<std::span<const std::uint8_t>> helperComponents; // of the same app, which run beside one of the others
  AppFlaw flaw = AppFlaw::None;
  /// The edge is a second home device that someone sits at. For the test of two screens and the run with short
  /// days alone: no demonstrator is so.
  /// The caller, if one is given, is then on both.
  bool isEdgeHome = false;
  /// Beside the last one: that second device is a cache device, such as a phone. For tests alone too.
  bool isEdgeCache = false;
  /// The central machine starts the caller too, so that each machine writes and the other receives the write.
  bool isBothWays = false;
  /// Each version of the central object is its whole value, as of an app's own object, so that old ones may go
  /// (ADR-130). For a test and the run with short days alone: the demonstrator's ledger keeps everything.
  bool isCentralWhole = false;
  /// The central machine is the only one: the edge is a machine that joins it later by a code, with keys it draws itself
  /// (Design/Demonstrator.md, "On two machines"). The center's own keys, and the key of the app's epoch, come from this
  /// number instead of from `seed`, so that a tool that draws it gives each installation keys of its own. The root keys
  /// and the recovery key still come from `seed`: they stand for what a person carries. `edgeRecords` is then empty, and
  /// so are the names that are the edge's.
  std::optional<FixtureSeed> centerOnlySeed = std::nullopt;
  /// The center starts locked, and opens when somebody types this at its lock page (ADR-144): six to 64 bytes. The lock
  /// is a stand-in's all the same and protects nothing. Empty: its broker opens the lock by itself, as the edge's does.
  std::string_view centerLockTyped = {};
};

/// The names everything in a fixture goes by.
struct FixtureNames
{
  Crypto::Hash256 identity{};
  Crypto::Hash256 centerDevice{};
  Crypto::Hash256 edgeDevice{};
  Crypto::Hash256 centerCertificate{};
  Crypto::Hash256 edgeCertificate{};
  Crypto::Hash256 task{};
  Crypto::Hash256 approval{}; // marks the task not sensitive, which lets the edge, a node, host its objects
  Crypto::Hash256 app{};      // the object whose one version publishes every component given
  Crypto::Hash256 mergeObject{};
  Crypto::Hash256 centralObject{};
  Crypto::Hash256 callerToken{}; // the edge device's, to invoke the merge object
  Crypto::Hash256 objectToken{}; // the merge object's, to invoke the central object
  std::optional<Crypto::Hash256> callerComponent;
  Crypto::Hash256 appEpoch{}; // the epoch the app's one version is written in: wrapped for both machines and the recovery key
};

/// The records of each installation's object store, in the order they are appended.
struct FixtureState
{
  FixtureNames names;
  std::vector<std::vector<std::uint8_t>> centerRecords;
  std::vector<std::vector<std::uint8_t>> edgeRecords;
};

[[nodiscard]] std::expected<FixtureState, FixtureFault> BuildFixture(const FixtureInput& _input) noexcept;

/// What a device gives a device that joined it by a code (JoinedSteps.h).
struct JoinedGrantInput
{
  Encoding::SigningDevice signer;  // the device that gives, which decides the task
  Crypto::Hash256 workingSecret{}; // of its working key, for Ed25519
  Crypto::Hash256 task{};
  Crypto::Hash256 app{};
  Crypto::Hash256 mergeObject{};
  std::optional<Crypto::Hash256> centralObject; // for a device that takes both objects over, and is `device` itself
  Crypto::Hash256 device{};                     // the one that joined
  Encoding::LogPosition position;               // what made the signer an heir
  std::uint64_t issuedAtNanoseconds = 0;
};

/// The decisions that the joined device may host the app and the merge object, and the token its caller invokes that
/// object with, as records of the object store. With a central object also that it may host that one, and the merge
/// object's token to invoke it.
[[nodiscard]] std::expected<std::vector<std::vector<std::uint8_t>>, FixtureFault>
GrantJoinedDevice(const JoinedGrantInput& _input) noexcept;

/// The record that has the joined device's runtime start the caller. A runtime starts a program once, and tells one from
/// another by its entry, so `_run` is a number that was not used at that device before.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, FixtureFault>
StartCallerAtJoinedDevice(std::span<const std::uint8_t> _mergeComponent, std::span<const std::uint8_t> _callerComponent,
                          const Crypto::Hash256& _app, const Crypto::Hash256& _mergeObject, const Crypto::Hash256& _device,
                          const Crypto::Hash256& _token, std::uint64_t _run) noexcept;

} // namespace Neuron::FixtureCore
