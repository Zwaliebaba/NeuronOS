// Encoding/LauncherRecords.h
//
// What the launcher tells the services and they tell it (ADR-056): the bytes a service is started with, the three
// things the runtime asks of the launcher, the one the broker asks of it and the two things the launcher asks of a
// service. Calls between services
// are not here, and an app never sees any of this.
//
// The launcher is the one process that is not confined, so what it reads is as small as it can be: a call to it is
// always LAUNCHER_CALL_BYTES long, and holds which of three things is asked and one number.
#pragma once

#include "Encoding/EncodingFault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t SERVICE_START_VERSION = 1;
inline constexpr std::uint16_t LAUNCHER_CALL_VERSION = 1;
inline constexpr std::uint16_t LAUNCHER_ANSWER_VERSION = 1;
inline constexpr std::uint16_t SERVICE_CALL_VERSION = 1;
/// More than any of them needs.
inline constexpr std::size_t LAUNCHER_RECORD_BYTES_MAX = 64;

/// Every process of an installation that there is one of (Design/Platform.md, "What NeuronCore is on a machine").
enum class InstallationProcess : std::uint8_t
{
  Launcher = 1,
  Gate = 2,
  Broker = 3,
  ObjectStore = 4,
  RuntimeService = 5,
  Placement = 6,
  Screen = 7
};

inline constexpr std::size_t NETWORK_ADDRESS_BYTES = 16;

/// Where a machine is reached: an IPv6 address in network order, IPv4 held mapped (::ffff:a.b.c.d), and a UDP port
/// number, which is never zero.
struct NetworkAddress
{
  std::array<std::uint8_t, NETWORK_ADDRESS_BYTES> ipv6{};
  std::uint16_t portNumber = 0;

  bool operator==(const NetworkAddress&) const = default;
};

// ── What a service is started with ──

/// As many as a port hands a process when it starts.
inline constexpr std::size_t SERVICE_CHANNELS_MAX = 8;

/// The start-up bytes of a service. An instance is started with none: its one channel leads to the runtime.
struct ServiceStart
{
  InstallationProcess service = InstallationProcess::Gate; // never Launcher
  /// Who is at the other end of each channel, in the order the channels were handed over. The first is the launcher,
  /// nobody is named twice, and a service is not named to itself.
  std::vector<InstallationProcess> channels;
  /// Where the gate takes datagrams. There for the gate, and for nobody else.
  std::optional<NetworkAddress> ownAddress;
  /// Where the other installation of the first stage is, if there is one. For the broker, and for nobody else.
  std::optional<NetworkAddress> peerAddress;

  bool operator==(const ServiceStart&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServiceStart(const ServiceStart& _start) noexcept;
[[nodiscard]] std::expected<ServiceStart, EncodingFault> ReadServiceStart(std::span<const std::uint8_t> _bytes) noexcept;

// ── The numbers on a channel that is handed over later ──

/// The runtime numbers its instances from 1 to this. A number is free again once InstanceProcessEnded has named it.
inline constexpr std::uint64_t INSTANCE_NUMBER_MAX = (std::uint64_t{1} << 63u) - 1;

/// The label of a new channel to a service that was replaced. An instance's channel has the instance's number for its
/// label, and that is never as high.
[[nodiscard]] constexpr std::uint64_t LabelOf(InstallationProcess _process) noexcept
{
  return INSTANCE_NUMBER_MAX + 1 + static_cast<std::uint64_t>(_process);
}

// ── What the runtime and the broker ask of the launcher ──

/// A call to the launcher, and its answer, always have these many bytes.
inline constexpr std::size_t LAUNCHER_CALL_BYTES = 11;
inline constexpr std::size_t LAUNCHER_ANSWER_BYTES = 3;

/// Start an instance and hand over its channel, labelled with this number. The channel may arrive before the answer or
/// after it, and only an answer of Done promises one.
struct LaunchInstance
{
  std::uint64_t instance = 0;

  bool operator==(const LaunchInstance&) const = default;
};

/// End an instance at once. InstanceProcessEnded follows, as it does whenever an instance ends.
struct EndInstance
{
  std::uint64_t instance = 0;

  bool operator==(const EndInstance&) const = default;
};

/// Open the installation's door and start Intake at it, with a channel labelled with this number (ADR-142). The number is
/// one of the instances', and the process ends and is reported as an instance is.
struct LaunchIntake
{
  std::uint64_t instance = 0;

  bool operator==(const LaunchIntake&) const = default;
};

/// Start the process that asks a security key, and hand over its channel, labelled with this number (ADR-146). Only the
/// broker may ask it, and only the runtime the three above. The process ends by itself, and its channel closes as it does.
/// The number is the broker's own, from 1 to INSTANCE_NUMBER_MAX. It takes a new one each time, because a channel may
/// still be on its way when its process has ended.
struct AskSecurityKeyProcess
{
  std::uint64_t question = 0;

  bool operator==(const AskSecurityKeyProcess&) const = default;
};

using LauncherCall = std::variant<LaunchInstance, EndInstance, LaunchIntake, AskSecurityKeyProcess>;

enum class LauncherAnswer : std::uint8_t
{
  Done = 1,
  /// An instance has this number, or had it and InstanceProcessEnded has not been sent yet.
  NumberInUse = 2,
  /// As many instances run as the launcher starts, or a security key is being asked. The second is ordinary right after an
  /// answer: that process's channel closes a little before the launcher hears that it ended.
  TooMany = 3,
  /// The platform did not start it. Nothing is left of it.
  NotStarted = 4,
  /// No instance has this number. If one had, InstanceProcessEnded is on its way.
  NoSuchInstance = 5,
  /// Nobody sits at this machine, so it has no door.
  NoDoor = 6,
  /// A door is open, or was a moment ago. Or security keys were asked too often, or the last question wasn't answered.
  /// Later it works again.
  TooSoon = 7,
  /// Another program has the door's name. No door was opened.
  NameTaken = 8,
  /// No security key is asked where no screen runs, because nobody sits there.
  NoScreen = 9
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLauncherCall(const LauncherCall& _call) noexcept;
[[nodiscard]] std::expected<LauncherCall, EncodingFault> ReadLauncherCall(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLauncherAnswer(LauncherAnswer _answer) noexcept;
[[nodiscard]] std::expected<LauncherAnswer, EncodingFault> ReadLauncherAnswer(std::span<const std::uint8_t> _bytes) noexcept;

// ── What the launcher asks of a service ──
//
// Each is answered with an empty record.

/// Finish what must be finished, answer, and end with status 0. Every service is asked this. Whoever has not ended by
/// the call's deadline is ended.
struct StopService
{
  bool operator==(const StopService&) const = default;
};

/// An instance has ended, with the low 32 bits of its exit status. Only the runtime is told, once for each instance
/// whose start was answered Done.
struct InstanceProcessEnded
{
  std::uint64_t instance = 0;
  std::uint32_t exitStatus = 0;

  bool operator==(const InstanceProcessEnded&) const = default;
};

using ServiceCall = std::variant<StopService, InstanceProcessEnded>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServiceCall(const ServiceCall& _call) noexcept;
[[nodiscard]] std::expected<ServiceCall, EncodingFault> ReadServiceCall(std::span<const std::uint8_t> _bytes) noexcept;

// ── What the object store tells the launcher by how it ends ──
//
// With one of these starting again is no use, because the same store is refused the same way: the launcher stops the
// installation and says why (ADR-057). From any other service they mean nothing. They are well away from the small
// numbers, because the C runtime's abort ends a process with 3.

/// What a byte store holds is not there as it was stored (ADR-112).
inline constexpr std::uint32_t STATUS_STORE_DAMAGED = 100;
/// A whole record of a byte store is not one this build wrote. Nothing was changed.
inline constexpr std::uint32_t STATUS_STORE_UNREAD = 101;

// ── What the screen tells it ──

/// The person closed the window, which stops the installation, as closing the launcher's own window does (ADR-106).
inline constexpr std::uint32_t STATUS_SCREEN_CLOSED = 102;

// ── What the broker tells it ──

/// The device locks (ADR-144): the broker ends, and with it everything that held a key or what a key opened. All of it
/// starts again, locked.
inline constexpr std::uint32_t STATUS_DEVICE_LOCKS = 103;

} // namespace Neuron::Encoding
