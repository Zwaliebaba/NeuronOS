// Platform/Windows/WindowsPort.h
//
// The platform contract on Windows (ADR-025). Only the port includes this header: everything else reaches the port
// through Platform/Port.h, and gets it from OpenPort. The rows land one change at a time. A row not yet here answers
// Failed, gives no number, and has no event.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Platform/ProcessStart.h"
#include "Platform/UdpAddress.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>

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

  [[nodiscard]] std::expected<SocketId, PortFault> OpenUdp(const UdpAddress& _bind) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> SendDatagram(SocketId _socket, const UdpAddress& _to,
                                                            std::span<const std::uint8_t> _bytes) noexcept override;
  void CloseSocket(SocketId _socket) noexcept override;

  [[nodiscard]] std::expected<StoreId, PortFault> OpenStore(std::string_view _name) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Append(StoreId _store, std::span<const std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Flush(StoreId _store) noexcept override;
  void CloseStore(StoreId _store) noexcept override;

  [[nodiscard]] std::expected<void, PortFault> WriteLine(std::string_view _text) noexcept override;

private:
  /// A region as the platform gave it: whole pages, of which the caller sees sizeBytes.
  struct Region
  {
    void* base;
    std::uint64_t sizeBytes;
  };

  static DWORD WINAPI ConsoleWriterMain(void* _self) noexcept;
  void RunConsoleWriter() noexcept;
  [[nodiscard]] bool WriteToConsole(const std::string& _line) noexcept;

  HANDLE m_completionPort;

  std::map<std::uint32_t, Region> m_regions;
  std::uint32_t m_lastRegion = 0;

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
