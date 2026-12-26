// Tools/SimulatedPlatform/SimulatedPort.h
//
// The platform contract for one simulated process (ADR-045). It answers what the Windows port answers, refuses what
// it refuses, and confines nothing: a grant that was not given is checked here, by code, and code that goes round the
// port is not stopped. It is the process as well: what it was started with, what it holds, and how it ended.
#pragma once

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Platform/ProcessStart.h"
#include "Platform/Program.h"
#include "Platform/UdpAddress.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Schedule.h"
#include "Tools/SimulatedPlatform/SimulatedChannel.h"
#include "Tools/SimulatedPlatform/SimulatedNetwork.h"
#include "Tools/SimulatedPlatform/SimulatedSecurityKey.h"
#include "Tools/SimulatedPlatform/SimulatedStore.h"
#include "Tools/SimulatedPlatform/SimulatedWindow.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::SimulatedPlatform
{

class Simulation;
struct SimulatedInstallation;

/// Names a process of a simulation, whichever machine it runs on. It is not the ProcessId its launcher knows it by.
enum class ProcessNumber : std::uint32_t
{
};

/// What a process ends with when StopProcess, its launcher's end or a test ends it, as on Windows.
inline constexpr std::uint32_t STOPPED_EXIT_STATUS = 1;

/// Something that has arrived for a process and waits to be taken. It becomes an event only then, or nothing if what it
/// is about is gone by then.
using Arrival = std::function<std::optional<Platform::Event>()>;

class SimulatedPort final : public Platform::Port
{
public:
  /// A process a person starts is confined to nothing, and its installation is none until it opens one.
  SimulatedPort(Simulation& _simulation, ProcessNumber _number, MachineNumber _machine, std::string_view _program) noexcept;
  ~SimulatedPort() override;

  SimulatedPort(const SimulatedPort&) = delete;
  SimulatedPort& operator=(const SimulatedPort&) = delete;
  SimulatedPort(SimulatedPort&&) = delete;
  SimulatedPort& operator=(SimulatedPort&&) = delete;

  /// Runs the simulation until something has arrived for this process or its deadline has passed. Only a test calls
  /// it, for a process it drives by hand: a program's own port ends the test's process instead (Platform/Program.h).
  /// A wait that nothing can ever end returns TimedOut, where a real one would hang.
  [[nodiscard]] Platform::Event Wait(std::uint64_t _deadlineNanoseconds) noexcept override;

  [[nodiscard]] std::uint64_t MonotonicNanoseconds() const noexcept override;
  [[nodiscard]] std::int64_t WallClockNanoseconds() const noexcept override;

  [[nodiscard]] std::expected<void, Platform::PortFault> FillRandom(std::span<std::uint8_t> _bytes) noexcept override;

  [[nodiscard]] std::expected<Platform::RegionId, Platform::PortFault> ReserveRegion(std::uint64_t _sizeBytes) noexcept override;
  [[nodiscard]] std::span<std::uint8_t> RegionBytes(Platform::RegionId _region) noexcept override;
  void ReleaseRegion(Platform::RegionId _region) noexcept override;

  [[nodiscard]] std::span<const std::uint8_t> StartupBytes() const noexcept override;
  [[nodiscard]] std::span<const Platform::ChannelId> StartupChannels() const noexcept override;

  [[nodiscard]] std::expected<Platform::ChannelPair, Platform::PortFault> CreateChannelPair() noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> Send(Platform::ChannelId _channel,
                                                              std::span<const std::uint8_t> _bytes) noexcept override;
  void CloseChannel(Platform::ChannelId _channel) noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> HandChannel(Platform::ChannelId _channel, Platform::ProcessId _process,
                                                                     std::uint64_t _label) noexcept override;

  [[nodiscard]] std::expected<void, Platform::PortFault> OpenInstallation(std::span<const std::uint8_t> _installation) noexcept override;
  [[nodiscard]] std::expected<Platform::ProcessId, Platform::PortFault>
  StartProcess(const Platform::ProcessStart& _start) noexcept override;
  void StopProcess(Platform::ProcessId _process) noexcept override;

  [[nodiscard]] std::expected<Platform::ChannelId, Platform::PortFault> OpenDoor() noexcept override;
  [[nodiscard]] std::expected<Platform::ChannelId, Platform::PortFault> EnterDoor() noexcept override;

  [[nodiscard]] std::expected<Platform::SocketId, Platform::PortFault> OpenUdp(const Platform::UdpAddress& _bind) noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> SendDatagram(Platform::SocketId _socket, const Platform::UdpAddress& _to,
                                                                      std::span<const std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> SendToLocalNetwork(Platform::SocketId _socket, std::uint16_t _portNumber,
                                                                            std::span<const std::uint8_t> _bytes) noexcept override;
  void CloseSocket(Platform::SocketId _socket) noexcept override;

  [[nodiscard]] std::expected<Platform::StoreId, Platform::PortFault> OpenStore(std::string_view _name) noexcept override;
  [[nodiscard]] std::expected<Platform::RecordPlace, Platform::PortFault> Append(Platform::StoreId _store,
                                                                                 std::span<const std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> ReadRecord(Platform::StoreId _store,
                                                                    Platform::RecordPlace _place) noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> Flush(Platform::StoreId _store) noexcept override;
  void CloseStore(Platform::StoreId _store) noexcept override;
  [[nodiscard]] std::expected<Platform::StoreId, Platform::PortFault> RemoveStore(std::string_view _name) noexcept override;

  [[nodiscard]] std::expected<Platform::WindowId, Platform::PortFault> OpenWindow(std::string_view _title) noexcept override;
  [[nodiscard]] std::expected<void, Platform::PortFault> ShowFrame(Platform::WindowId _window, const Platform::Frame& _frame,
                                                                   const Platform::PixelRectangle& _changed) noexcept override;
  void CloseWindow(Platform::WindowId _window) noexcept override;

  [[nodiscard]] std::expected<void, Platform::PortFault> AskSecurityKey(const Platform::SecurityKeyQuestion& _question) noexcept override;
  void GiveUpSecurityKey() noexcept override;

  [[nodiscard]] std::expected<void, Platform::PortFault> WriteLine(std::string_view _text) noexcept override;

  // ── For the rest of the simulation ──

  /// Something has arrived for this process. A process that has ended hears nothing.
  void Arrive(Arrival _arrival) noexcept;

  /// Keeps an event's bytes until the next wait, and shows them.
  [[nodiscard]] std::span<const std::uint8_t> Hold(std::vector<std::uint8_t> _bytes) noexcept;

  /// The store has failed and said so: its number names nothing from here on.
  void ForgetStore(Platform::StoreId _store) noexcept;

private:
  // The simulation starts, runs and ends processes, and nothing else reaches into one.
  friend class Simulation;

  struct ChannelEnd
  {
    std::shared_ptr<SimulatedChannel> channel;
    ChannelSide side;
  };
  struct HandedEnd
  {
    ChannelEnd end;
    std::uint64_t label;
  };
  struct Region
  {
    std::unique_ptr<std::uint8_t[]> bytes;
    std::uint64_t sizeBytes;
  };

  [[nodiscard]] Platform::ChannelId AddEnd(const ChannelEnd& _end) noexcept;
  void BeginWait(std::uint64_t _deadlineNanoseconds) noexcept;
  /// The next event if there is one now, TimedOut if the deadline has passed, or nothing.
  [[nodiscard]] std::optional<Platform::Event> TakeEvent() noexcept;
  /// The first true time at which this process has a turn, or NEVER.
  [[nodiscard]] std::uint64_t TurnNanoseconds() const noexcept;
  void WriteNextLine() noexcept;
  /// Gives up everything the process held, as its end does.
  void LetGo(bool _byItself) noexcept;

  Simulation& m_simulation;
  ProcessNumber m_number;
  MachineNumber m_machine;
  std::string m_programName;
  std::uint32_t m_place = 0;
  std::uint64_t m_monotonicStartNanoseconds = 0;
  SeededNumbers m_random;

  // How it was started, and by whom: no one, for a process a person started.
  SimulatedPort* m_launcher = nullptr;
  Platform::ProcessId m_idAtLauncher{};
  bool m_confined = false;
  Platform::ProcessGrants m_grants{};
  SimulatedInstallation* m_installation = nullptr;
  std::vector<std::uint8_t> m_startupBytes;
  std::vector<Platform::ChannelId> m_startupChannels;

  // Its code, or none for a process a test drives by hand; and its turns.
  std::unique_ptr<Platform::Program> m_program;
  bool m_byHand = false;
  bool m_started = false;
  bool m_waiting = false;
  std::uint64_t m_deadlineNanoseconds = 0;
  std::uint64_t m_readyNanoseconds = 0; // true time: it is busy until then
  std::deque<Arrival> m_arrivals;
  Platform::Event m_handEvent; // what the test's wait returns
  std::vector<std::uint8_t> m_heldBytes;
  std::optional<std::uint32_t> m_exitStatus;

  std::map<std::uint32_t, Region> m_regions;
  std::uint32_t m_lastRegion = 0;
  std::uint64_t m_regionBytes = 0;

  std::map<std::uint32_t, ChannelEnd> m_channels;
  std::vector<std::uint32_t> m_freshChannels; // got since the last wait
  std::vector<ChannelEnd> m_closingChannels;  // closed here with something still on its way
  std::deque<HandedEnd> m_handed;             // handed to this process and not yet taken
  std::uint64_t m_lastHandedNanoseconds = 0;
  std::uint32_t m_lastChannel = 0;

  std::map<std::uint32_t, SimulatedPort*> m_children;
  std::uint32_t m_lastProcess = 0;

  std::map<std::uint32_t, std::shared_ptr<SimulatedSocket>> m_sockets;
  std::uint32_t m_lastSocket = 0;

  [[nodiscard]] std::expected<Platform::StoreId, Platform::PortFault> TakeStore(std::string_view _name) noexcept;

  struct OpenedStore
  {
    std::string name;
    std::shared_ptr<SimulatedStore> store;
  };
  std::map<std::uint32_t, OpenedStore> m_stores;
  std::uint32_t m_lastStore = 0;

  std::shared_ptr<SimulatedWindow> m_window;
  std::uint32_t m_lastWindow = 0;

  /// Ends the question with this, which the process hears of after a while.
  void ReplySecurityKey(SecurityKeyReply _reply, DelayRange _delay) noexcept;

  std::optional<AskedSecurityKey> m_securityKey;
  bool m_isSecurityKeyReplied = false;

  std::deque<std::string> m_consoleLines;
  std::size_t m_consoleBytes = 0;
  bool m_consoleWriting = false;
  bool m_consoleToldFull = false;
};

} // namespace Neuron::SimulatedPlatform
