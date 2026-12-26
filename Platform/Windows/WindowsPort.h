// Platform/Windows/WindowsPort.h
//
// The platform contract on Windows (ADR-025). Only the port includes this header: everything else reaches the port
// through Platform/Port.h, and gets it from OpenPort.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include "Platform/Windows/UdpSocket.h"

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Platform/ProcessStart.h"
#include "Platform/UdpAddress.h"
#include "Platform/Windows/UserFunctions.h"
#include "Platform/Windows/WindowsSecurityKey.h"
#include "Platform/Windows/WindowsStore.h"
#include "Platform/Windows/WindowsWindow.h"
#include "Platform/Windows/WipedBytes.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::Platform
{

class WindowsPort final : public Port
{
public:
  /// Opens the port for this process, or Invalid while another is open.
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsPort>, PortFault> Open() noexcept;

  WindowsPort(HANDLE _completionPort, HANDLE _consoleOutput) noexcept;
  ~WindowsPort() override;

  WindowsPort(const WindowsPort&) = delete;
  WindowsPort& operator=(const WindowsPort&) = delete;
  WindowsPort(WindowsPort&&) = delete;
  WindowsPort& operator=(WindowsPort&&) = delete;

  [[nodiscard]] Event Wait(std::uint64_t _deadlineNanoseconds) noexcept override;

  [[nodiscard]] std::uint64_t MonotonicNanoseconds() const noexcept override;
  [[nodiscard]] std::int64_t WallClockNanoseconds() const noexcept override;

  [[nodiscard]] std::expected<void, PortFault> FillRandom(std::span<std::uint8_t> _bytes) noexcept override;

  [[nodiscard]] std::expected<RegionId, PortFault> ReserveRegion(std::uint64_t _sizeBytes) noexcept override;
  [[nodiscard]] std::span<std::uint8_t> RegionBytes(RegionId _region) noexcept override;
  void ReleaseRegion(RegionId _region) noexcept override;

  [[nodiscard]] std::span<const std::uint8_t> StartupBytes() const noexcept override;
  [[nodiscard]] std::span<const ChannelId> StartupChannels() const noexcept override;

  [[nodiscard]] std::expected<ChannelPair, PortFault> CreateChannelPair() noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Send(ChannelId _channel, std::span<const std::uint8_t> _bytes) noexcept override;
  void CloseChannel(ChannelId _channel) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> HandChannel(ChannelId _channel, ProcessId _process, std::uint64_t _label) noexcept override;

  [[nodiscard]] std::expected<void, PortFault> OpenInstallation(std::span<const std::uint8_t> _installation) noexcept override;
  [[nodiscard]] std::expected<ProcessId, PortFault> StartProcess(const ProcessStart& _start) noexcept override;
  void StopProcess(ProcessId _process) noexcept override;

  [[nodiscard]] std::expected<ChannelId, PortFault> OpenDoor() noexcept override;
  [[nodiscard]] std::expected<ChannelId, PortFault> EnterDoor() noexcept override;

  [[nodiscard]] std::expected<SocketId, PortFault> OpenUdp(const UdpAddress& _bind) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> SendDatagram(SocketId _socket, const UdpAddress& _to,
                                                            std::span<const std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> SendToLocalNetwork(SocketId _socket, std::uint16_t _portNumber,
                                                                  std::span<const std::uint8_t> _bytes) noexcept override;
  void CloseSocket(SocketId _socket) noexcept override;

  [[nodiscard]] std::expected<StoreId, PortFault> OpenStore(std::string_view _name) noexcept override;
  [[nodiscard]] std::expected<RecordPlace, PortFault> Append(StoreId _store, std::span<const std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> ReadRecord(StoreId _store, RecordPlace _place) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Flush(StoreId _store) noexcept override;
  void CloseStore(StoreId _store) noexcept override;
  [[nodiscard]] std::expected<StoreId, PortFault> RemoveStore(std::string_view _name) noexcept override;

  [[nodiscard]] std::expected<WindowId, PortFault> OpenWindow(std::string_view _title) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> ShowFrame(WindowId _window, const Frame& _frame,
                                                         const PixelRectangle& _changed) noexcept override;
  void CloseWindow(WindowId _window) noexcept override;

  [[nodiscard]] std::expected<void, PortFault> AskSecurityKey(const SecurityKeyQuestion& _question) noexcept override;
  void GiveUpSecurityKey() noexcept override;

  [[nodiscard]] std::expected<void, PortFault> WriteLine(std::string_view _text) noexcept override;

private:
  /// A region as the platform gave it: whole pages, of which the caller sees sizeBytes.
  struct Region
  {
    void* base;
    std::uint64_t sizeBytes;
  };

  struct ChannelEnd;

  enum class OperationKind : std::uint8_t
  {
    Read,
    Write
  };

  /// One read or write a channel's end has in flight. The platform is handed the OVERLAPPED, and the completion that
  /// comes back for it names the end and which of its two operations finished.
  struct ChannelOperation : OVERLAPPED
  {
    ChannelEnd* end = nullptr;
    OperationKind kind = OperationKind::Read;
  };

  /// What an end is for. A process names only its channels; the start-up pipes are the port's own, and it never shows
  /// them above it.
  enum class EndRole : std::uint8_t
  {
    Channel,
    StartupToChild,     // the launcher's end of a process's start-up pipe: the record, then each handed channel
    StartupFromLauncher // a process's end of it, kept open only when it was granted receivesChannels
  };

  /// One end of a channel: a pipe, the one read it keeps posted, and the messages Send accepted that the pipe has not
  /// yet taken, of which the front one is being written. An end that was closed stays until what it was sending is
  /// sent and its operations have finished, because the platform writes into them until then. An end is tied to this
  /// process's completion port, and read from, only once this process uses it: until then it can still be handed to
  /// another process, which ties it to its own. What it holds of a message is wiped once the message is delivered,
  /// written or lost (ADR-146).
  struct ChannelEnd
  {
    ChannelId id{};
    EndRole role = EndRole::Channel;
    HANDLE pipe = nullptr;
    ChannelOperation read{};
    ChannelOperation write{};
    bool associated = false;
    bool readStarted = false;
    bool sent = false;
    bool reading = false;
    bool connecting = false; // the read in flight is for a door that nobody came through yet, and brings no bytes
    bool writing = false;
    WipedBytes received;
    std::size_t receivedBytes = 0;
    std::deque<WipedBytes> outgoing;
    std::size_t outgoingBytes = 0;
    bool toldFull = false;
    bool peerGone = false;
    bool closing = false;
  };

  /// A process this one started, until its end has been reported.
  struct ProcessRecord
  {
    ProcessId id{};
    HANDLE completionPort = nullptr; // where the platform's wait posts the process's end
    HANDLE process = nullptr;
    HANDLE job = nullptr;
    HANDLE wait = nullptr;
    HANDLE askingAt = nullptr;    // held so that its number names no other process while this one looks for its window
    std::uint32_t startupEnd = 0; // the launcher's end of the start-up pipe, while channels may still be handed in
    std::string program;
    std::uint32_t place = 0;
  };

  [[nodiscard]] std::expected<void, PortFault> ReadStartup() noexcept;
  [[nodiscard]] ChannelEnd* AddEnd(HANDLE _pipe, EndRole _role) noexcept;
  [[nodiscard]] std::expected<void, PortFault> StartSockets() noexcept;
  [[nodiscard]] std::optional<Event> OnSocketCompleted(OVERLAPPED& _overlapped, DWORD _transferredBytes, DWORD _error) noexcept;
  [[nodiscard]] UdpSocket* SocketOfOperation(const OVERLAPPED& _overlapped) noexcept;
  void ResumeSockets() noexcept;
  [[nodiscard]] bool Associate(ChannelEnd& _end) noexcept;
  static void ForgetReceived(ChannelEnd& _end) noexcept;
  [[nodiscard]] std::expected<void, PortFault> Queue(ChannelEnd& _end, std::span<const std::uint8_t> _bytes) noexcept;
  void CloseEnd(std::uint32_t _channel) noexcept;
  void StartFreshReads() noexcept;
  [[nodiscard]] std::optional<Event> OnHandedIn(std::span<const std::uint8_t> _message) noexcept;
  [[nodiscard]] std::optional<Event> OnProcessEnded(std::uint32_t _process) noexcept;
  static void CALLBACK ProcessEndedCallback(void* _record, BOOLEAN _timedOut) noexcept;
  void EndProcesses() noexcept;

  [[nodiscard]] std::expected<StoreId, PortFault> StartStore(StoreTask _task, std::string_view _name) noexcept;
  [[nodiscard]] std::expected<void, PortFault> FindStoreDirectory() noexcept;
  [[nodiscard]] std::optional<Event> OnStore(std::uint32_t _store) noexcept;
  void EndStores() noexcept;

  [[nodiscard]] std::optional<Event> OnWindow(std::uint32_t _window) noexcept;

  [[nodiscard]] std::optional<Event> OnChannelCompleted(ChannelOperation& _operation, DWORD _transferredBytes, DWORD _error) noexcept;
  [[nodiscard]] std::optional<Event> OnReadCompleted(ChannelEnd& _end, DWORD _transferredBytes, DWORD _error) noexcept;
  [[nodiscard]] std::optional<Event> OnWriteCompleted(ChannelEnd& _end, DWORD _error) noexcept;
  void PostRead(ChannelEnd& _end) noexcept;
  void PostWrite(ChannelEnd& _end) noexcept;
  void ResumeDelivered() noexcept;
  void LoseWrites(ChannelEnd& _end) noexcept;
  void FinishIfDone(ChannelEnd& _end) noexcept;
  void Drain() noexcept;

  static DWORD WINAPI ConsoleWriterMain(void* _self) noexcept;
  void RunConsoleWriter() noexcept;
  [[nodiscard]] bool WriteToConsole(const std::string& _line) noexcept;

  HANDLE m_completionPort;

  std::map<std::uint32_t, Region> m_regions;
  std::uint32_t m_lastRegion = 0;

  std::map<std::uint32_t, std::unique_ptr<ChannelEnd>> m_channels;
  std::vector<std::unique_ptr<ChannelEnd>> m_closingChannels;
  std::uint32_t m_lastChannel = 0;
  // The end whose message the last Wait returned. Its next read is posted by the next Wait, so that the bytes it
  // returned stay as they were until then.
  std::uint32_t m_deliveredChannel = 0;
  // Ends made or handed in since the last Wait, whose first read the next Wait posts.
  std::vector<std::uint32_t> m_freshChannels;

  // Sockets by number, and those closed whose operations have not all completed. The platform's socket library is
  // started when the first socket is opened.
  std::map<std::uint32_t, std::unique_ptr<UdpSocket>> m_sockets;
  std::vector<std::unique_ptr<UdpSocket>> m_closingSockets;
  std::uint32_t m_lastSocket = 0;
  bool m_socketsStarted = false;

  // What this process was started with (ADR-025).
  std::vector<std::uint8_t> m_startupBytes;
  std::vector<ChannelId> m_startupChannels;

  // The installation, once named, and the processes started in it.
  bool m_installationOpen = false;
  std::wstring m_installationPath;
  std::uint64_t m_installationTag = 0;
  std::map<std::uint32_t, std::unique_ptr<ProcessRecord>> m_processes;
  std::uint32_t m_lastProcess = 0;

  // The byte stores (ADR-035). A process a port started learns where they are from its start-up record, if it was
  // granted storage; any other finds them in the installation it opened. A closed store stays until its thread has let
  // go of its file.
  bool m_startedByPort = false;
  std::wstring m_storeDirectory;
  std::map<std::uint32_t, std::unique_ptr<WindowsStore>> m_stores;
  std::vector<std::unique_ptr<WindowsStore>> m_closingStores;
  std::uint32_t m_lastStore = 0;
  // The store whose record the last Wait returned, whose bytes stay as they were until the next.
  std::uint32_t m_deliveredStore = 0;

  // The window, and those that were closed and whose threads have not ended (ADR-122). What they call is found when the
  // first is opened.
  std::unique_ptr<UserFunctions> m_user;
  std::unique_ptr<WindowsWindow> m_window;
  std::vector<std::unique_ptr<WindowsWindow>> m_closingWindows;
  std::uint32_t m_lastWindow = 0;

  // Whether this process may ask a security key, and at the window of which process; and the question it has asked, until
  // the Wait after the one that returned its answer.
  bool m_asksSecurityKeys = false;
  DWORD m_askingAt = 0;
  std::unique_ptr<WindowsSecurityKey> m_securityKey;
  bool m_isSecurityKeyDelivered = false;

  // The console's queue, shared with the writer thread and touched only under m_consoleLock. The writer takes lines
  // from the front, and posts ConsoleWritable to the completion port once a writer that was told Full has room again.
  HANDLE m_consoleOutput;
  bool m_consoleIsConsole = false;
  HANDLE m_consoleThread = nullptr;
  SRWLOCK m_consoleLock = SRWLOCK_INIT;
  CONDITION_VARIABLE m_consoleWake = CONDITION_VARIABLE_INIT;
  std::deque<std::string> m_consoleLines;
  std::size_t m_consoleBytes = 0;
  bool m_consoleToldFull = false;
  bool m_consoleClosed = false;
  bool m_consoleStopping = false;
};

} // namespace Neuron::Platform
