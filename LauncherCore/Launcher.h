// LauncherCore/Launcher.h
//
// The launcher (Design/Platform.md, "What NeuronCore is on a machine"; ADR-056, ADR-057). It starts the services, each
// confined to its row of the plan, hands each its channels to the others, starts an instance when the runtime asks and
// hands the runtime its channel, replaces what ends, and stops everything when the person asks.
//
// It is not confined, and neither is the process it starts to ask a security key (ADR-146), but no other. So it holds
// nothing worth taking and reads as little as it can: its command line, which is the person's, and calls of a fixed size
// from the runtime and the broker. It reads no content, no key and no datagram, and no other service can call it at all.
#pragma once

#include "Encoding/LauncherRecords.h"
#include "Ipc/ChannelLink.h"
#include "LauncherCore/InstallationPlan.h"
#include "LauncherCore/LauncherOptions.h"
#include "LauncherCore/RestartDelay.h"
#include "LauncherCore/SecurityKeyLimit.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Platform/ProcessStart.h"
#include "Platform/Program.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::LauncherCore
{

/// How the launcher ends.
inline constexpr std::uint32_t EXIT_STOPPED = 0;         // every service ended when it was asked
inline constexpr std::uint32_t EXIT_NOT_STARTED = 1;     // the installation could not be started
inline constexpr std::uint32_t EXIT_NOT_UNDERSTOOD = 2;  // the command line
inline constexpr std::uint32_t EXIT_STOPPED_ROUGHLY = 3; // a service had to be ended, or ended with something wrong
inline constexpr std::uint32_t EXIT_STORE_REFUSED = 4;   // the object store can't use what is stored, and a person has to see to it

/// Instances that run at once, those that are ending or not yet reported included (AGENTS.md R16).
inline constexpr std::size_t INSTANCE_COUNT_MAX = 256;
static_assert(INSTANCE_COUNT_MAX <= Platform::PROCESS_PLACE_MAX, "each instance that runs has a place of its own (ADR-142)");

/// How long the door stays shut after the one before it (ADR-142). It is kept here so that a runtime that is started again,
/// or that somebody has taken over, can't have one open without a break.
inline constexpr std::uint64_t BETWEEN_DOORS_NANOSECONDS = 10'000'000'000;
/// How long Intake may be there: the five minutes of its door, and time to hand over what came.
inline constexpr std::uint64_t INTAKE_NANOSECONDS = 360'000'000'000;

/// How long all services together have to stop. Windows gives a console program five seconds once its window is closed.
inline constexpr std::uint64_t STOP_NANOSECONDS = 4'000'000'000;

class Launcher final : public Platform::Program
{
public:
  /// The command line is what a person gave (LauncherOptions.h). The port, the command line and what the plan's names
  /// view outlive the launcher.
  Launcher(Platform::Port& _port, std::span<const std::uint8_t> _commandLine, const InstallationPlan& _plan = NEURONCORE_PLAN) noexcept;
  ~Launcher() override;

  Launcher(const Launcher&) = delete;
  Launcher& operator=(const Launcher&) = delete;
  Launcher(Launcher&&) = delete;
  Launcher& operator=(Launcher&&) = delete;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  /// One service: running or ending while it has a process, and waiting to be replaced alone while it has a time for it.
  struct Service
  {
    std::optional<Platform::ProcessId> process;
    std::unique_ptr<Ipc::ChannelLink> link;
    std::uint64_t startedNanoseconds = 0;
    std::optional<std::uint64_t> replaceAtNanoseconds;
    RestartDelay delay;
  };

  /// An instance, or Intake, that has not ended. Its number is gone when the runtime it was started for is, or if that runtime was
  /// never told that it started.
  struct Instance
  {
    std::optional<std::uint64_t> number;
    std::uint32_t place = 0; // which no other instance is in until this one has ended (ADR-142). Intake has none
    std::uint64_t endAtNanoseconds = Platform::WAIT_FOREVER;
  };

  enum class Phase : std::uint8_t
  {
    Running,
    /// Everything has been ended, and is started again once it is gone and the wait is over.
    Restarting,
    Stopping
  };

  using Channels = std::vector<Platform::ChannelId>;

  // ── Starting ──
  [[nodiscard]] std::expected<void, Platform::PortFault> StartAll() noexcept;
  /// Starts a service with its ends of these channels, the launcher's first.
  [[nodiscard]] std::expected<void, Platform::PortFault> StartService(std::size_t _index, Platform::ChannelId _launcherEnd,
                                                                      std::span<const Platform::ChannelId> _handed) noexcept;
  void ReplaceAlone(std::size_t _index) noexcept;
  void CloseAll(const Channels& _channels) noexcept;

  // ── Ending ──
  void OnProcessEnded(const Platform::ProcessEnded& _ended) noexcept;
  void OnServiceEnded(std::size_t _index, std::uint32_t _exitStatus) noexcept;
  void EndServiceFor(std::size_t _index, std::string_view _reason) noexcept;
  /// Ends every process there is, to start all of them again after this wait.
  void RestartAll(std::uint64_t _delayNanoseconds) noexcept;
  /// Ends the instances of a runtime that is gone. Nobody is told.
  void DropInstances() noexcept;
  /// Ends the process that asks a security key, if there is one. Windows's window goes with it.
  void EndSecurityKey() noexcept;

  // ── Calls ──
  /// Takes everything that has arrived on the links. True if there was anything.
  bool TakeCallEvents() noexcept;
  void OnCallEvent(std::size_t _index, const Ipc::CallEvent& _event) noexcept;
  void OnCall(std::size_t _index, const Ipc::CallArrived& _arrived) noexcept;
  [[nodiscard]] Encoding::LauncherAnswer Carry(const Encoding::LaunchInstance& _start) noexcept;
  [[nodiscard]] Encoding::LauncherAnswer Carry(const Encoding::EndInstance& _stop) noexcept;
  [[nodiscard]] Encoding::LauncherAnswer Carry(const Encoding::AskSecurityKeyProcess& _ask) noexcept;
  [[nodiscard]] Encoding::LauncherAnswer Carry(const Encoding::LaunchIntake& _start) noexcept;
  /// Why no process can be started under this number, or Done.
  [[nodiscard]] Encoding::LauncherAnswer MayStart(std::uint64_t _number) const noexcept;
  /// Starts a process under this number and hands the runtime its channel. The process gets the other end after the
  /// channels it is handed besides, which stay the caller's when it is not started.
  [[nodiscard]] Encoding::LauncherAnswer StartNumbered(std::uint64_t _number, std::string_view _program, Channels _handed,
                                                       const Instance& _instance) noexcept;
  void EndOverdue(std::uint64_t _nowNanoseconds) noexcept;
  /// The lowest place no instance is in. There is one as long as fewer than INSTANCE_COUNT_MAX of them run.
  [[nodiscard]] std::uint32_t FreePlace() const noexcept;
  void ReportEndedInstances() noexcept;

  // ── Stopping ──
  /// Stops the installation for good, because every start would end the same way.
  void StopForStore(std::uint32_t _exitStatus) noexcept;
  void BeginStop() noexcept;
  void GoOnStopping() noexcept;

  /// Does what is due, sends what waits, and says when the launcher wants to be woken.
  [[nodiscard]] Platform::NextTurn EndTurn() noexcept;
  /// A line for the person, made of these parts after the launcher's name.
  void Say(std::initializer_list<std::string_view> _parts) noexcept;

  /// Whether an installation started with these options has this service.
  [[nodiscard]] bool IsThere(InstallationProcess _service) const noexcept;
  [[nodiscard]] std::size_t IndexOf(InstallationProcess _service) const noexcept;
  [[nodiscard]] bool NothingRuns() const noexcept;

  Platform::Port& m_port;
  std::span<const std::uint8_t> m_commandLine;
  InstallationPlan m_plan;
  LauncherOptions m_options;
  Phase m_phase = Phase::Running;
  std::optional<std::uint32_t> m_exitStatus;

  std::array<Service, SERVICE_COUNT> m_services;
  std::uint64_t m_allStartedNanoseconds = 0;
  std::uint64_t m_restartAtNanoseconds = 0;
  RestartDelay m_allDelay;

  std::map<Platform::ProcessId, Instance> m_instances;
  std::deque<Encoding::InstanceProcessEnded> m_endedInstances; // not yet reported
  std::uint64_t m_nextDoorNanoseconds = 0;

  std::optional<Platform::ProcessId> m_securityKey; // the process that asks one, until its end is heard of
  SecurityKeyLimit m_securityKeyLimit;

  std::uint64_t m_stopDeadlineNanoseconds = 0;
  std::size_t m_stillToStop = 0; // the services before this one in the plan, which stop later
  bool m_isStopAsked = false;    // of the last of them
  bool m_isStopRough = false;
  bool m_isStoreRefused = false;

  std::uint64_t m_lostLineCount = 0; // that the console had no room for
};

} // namespace Neuron::LauncherCore
