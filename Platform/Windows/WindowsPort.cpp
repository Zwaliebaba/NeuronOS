// Platform/Windows/WindowsPort.cpp
//
// The rows of the platform contract that every process needs and none needs another process for: waiting, the
// clocks, randomness, memory, the console and the request to stop (ADR-025).
#include "pch.h"

#include "Platform/Windows/WindowsPort.h"

#include "Platform/OpenPort.h"

#include <bcrypt.h>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

#pragma comment(lib, "bcrypt.lib")

namespace Neuron::Platform
{

namespace
{

/// What a completion the port posts to itself is about.
enum class CompletionKey : ULONG_PTR
{
  Stop = 1,
  ConsoleWritable = 2
};

constexpr std::uint64_t NANOSECONDS_PER_INTERRUPT_UNIT = 100;
constexpr std::uint64_t NANOSECONDS_PER_MILLISECOND = 1'000'000;
// From 1601-01-01, where a FILETIME counts from, to 1970-01-01, in a FILETIME's units of 100 ns.
constexpr std::int64_t FILETIME_UNITS_TO_1970 = 116'444'736'000'000'000;
constexpr std::size_t CONSOLE_LINE_END_BYTES = 2;

using QueryInterruptTimeFunction = VOID(WINAPI*)(PULONGLONG);

// The request to stop arrives on a thread of the platform's, which reaches the open port only through these. They are
// written by Open and by the destructor, and read by the handler, always under g_stopLock.
SRWLOCK g_stopLock = SRWLOCK_INIT;
HANDLE g_stopPort = nullptr;
bool g_portOpen = false;
// Resolved once by Open and never changed after: Windows documents QueryInterruptTimePrecise in kernel32.dll, and
// asking for it by name keeps the port to what that DLL exports, without the umbrella import library that names it.
QueryInterruptTimeFunction g_queryInterruptTime = nullptr;

class ExclusiveLock
{
public:
  explicit ExclusiveLock(SRWLOCK& _lock) noexcept
    : m_lock(_lock)
  {
    AcquireSRWLockExclusive(&m_lock);
  }
  ~ExclusiveLock()
  {
    ReleaseSRWLockExclusive(&m_lock);
  }
  ExclusiveLock(const ExclusiveLock&) = delete;
  ExclusiveLock& operator=(const ExclusiveLock&) = delete;
  ExclusiveLock(ExclusiveLock&&) = delete;
  ExclusiveLock& operator=(ExclusiveLock&&) = delete;

private:
  SRWLOCK& m_lock;
};

BOOL WINAPI StopHandler(DWORD /*_controlType*/) noexcept
{
  const ExclusiveLock lock(g_stopLock);
  if (g_stopPort == nullptr)
    return FALSE;
  PostQueuedCompletionStatus(g_stopPort, 0, static_cast<ULONG_PTR>(CompletionKey::Stop), nullptr);
  return TRUE;
}

/// A line the console takes: valid UTF-8, with no control character in it.
[[nodiscard]] bool IsConsoleLine(std::string_view _text) noexcept
{
  for (const char character : _text)
  {
    const auto byte = static_cast<unsigned char>(character);
    if (byte < 0x20 || byte == 0x7F)
      return false;
  }
  if (_text.empty())
    return true;
  return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, _text.data(), static_cast<int>(_text.size()), nullptr, 0) > 0;
}

std::expected<void, PortFault> NotYet() noexcept
{
  return std::unexpected(PortFault::Failed);
}

} // namespace

std::expected<std::unique_ptr<Port>, PortFault> OpenPort() noexcept
{
  auto opened = WindowsPort::Open();
  if (!opened)
    return std::unexpected(opened.error());
  return std::unique_ptr<Port>(std::move(*opened));
}

std::expected<std::unique_ptr<WindowsPort>, PortFault> WindowsPort::Open() noexcept
{
  {
    const ExclusiveLock lock(g_stopLock);
    if (g_portOpen)
      return std::unexpected(PortFault::Invalid);
    g_portOpen = true;
  }
  auto closeOnFailure = [](PortFault _fault) noexcept
  {
    const ExclusiveLock lock(g_stopLock);
    g_portOpen = false;
    return std::unexpected(_fault);
  };

  if (g_queryInterruptTime == nullptr)
  {
    const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    const FARPROC found = kernel != nullptr ? GetProcAddress(kernel, "QueryInterruptTimePrecise") : nullptr;
    if (found == nullptr)
      return closeOnFailure(PortFault::Failed);
    g_queryInterruptTime = reinterpret_cast<QueryInterruptTimeFunction>(found);
  }

  const HANDLE completionPort = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
  if (completionPort == nullptr)
    return closeOnFailure(PortFault::Exhausted);

  auto port = std::make_unique<WindowsPort>(completionPort, GetStdHandle(STD_OUTPUT_HANDLE));
  port->m_consoleThread = CreateThread(nullptr, 0, &WindowsPort::ConsoleWriterMain, port.get(), 0, nullptr);
  if (port->m_consoleThread == nullptr)
  {
    port.reset();
    return closeOnFailure(PortFault::Exhausted);
  }

  {
    const ExclusiveLock lock(g_stopLock);
    g_stopPort = completionPort;
  }
  SetConsoleCtrlHandler(&StopHandler, TRUE);
  return port;
}

WindowsPort::WindowsPort(HANDLE _completionPort, HANDLE _consoleOutput) noexcept
  : m_completionPort(_completionPort),
    m_consoleOutput(_consoleOutput)
{
  DWORD mode = 0;
  if (m_consoleOutput == nullptr || m_consoleOutput == INVALID_HANDLE_VALUE)
    m_consoleClosed = true;
  else
    m_consoleIsConsole = GetConsoleMode(m_consoleOutput, &mode) != FALSE;
}

WindowsPort::~WindowsPort()
{
  SetConsoleCtrlHandler(&StopHandler, FALSE);
  {
    const ExclusiveLock lock(g_stopLock);
    if (g_stopPort == m_completionPort)
      g_stopPort = nullptr;
  }

  // The writer writes what is queued and then ends, so the last lines a process writes are not lost.
  if (m_consoleThread != nullptr)
  {
    {
      const ExclusiveLock lock(m_consoleLock);
      m_consoleStopping = true;
    }
    WakeConditionVariable(&m_consoleWake);
    WaitForSingleObject(m_consoleThread, INFINITE);
    CloseHandle(m_consoleThread);
  }

  for (const auto& [number, region] : m_regions)
    VirtualFree(region.base, 0, MEM_RELEASE);
  CloseHandle(m_completionPort);

  const ExclusiveLock lock(g_stopLock);
  g_portOpen = false;
}

// ── Waiting ──

Event WindowsPort::Wait(std::uint64_t _deadlineNanoseconds) noexcept
{
  for (;;)
  {
    const std::uint64_t now = MonotonicNanoseconds();
    DWORD timeoutMilliseconds = 0;
    if (_deadlineNanoseconds > now)
    {
      // Rounded up, so that a wait never ends before its deadline; GetQueuedCompletionStatus counts whole milliseconds.
      const std::uint64_t remaining = _deadlineNanoseconds - now;
      const std::uint64_t milliseconds = (remaining + NANOSECONDS_PER_MILLISECOND - 1) / NANOSECONDS_PER_MILLISECOND;
      timeoutMilliseconds = static_cast<DWORD>(std::min<std::uint64_t>(milliseconds, INFINITE - 1));
    }

    DWORD transferred = 0;
    ULONG_PTR key = 0;
    OVERLAPPED* overlapped = nullptr;
    if (GetQueuedCompletionStatus(m_completionPort, &transferred, &key, &overlapped, timeoutMilliseconds) != FALSE)
    {
      switch (static_cast<CompletionKey>(key))
      {
      case CompletionKey::Stop:
        return StopAsked{};
      case CompletionKey::ConsoleWritable:
        return ConsoleWritable{};
      }
      continue;
    }
    if (overlapped == nullptr && GetLastError() != WAIT_TIMEOUT)
      std::abort(); // a port that cannot wait can do nothing at all
    if (MonotonicNanoseconds() >= _deadlineNanoseconds)
      return TimedOut{};
  }
}

// ── Time ──

std::uint64_t WindowsPort::MonotonicNanoseconds() const noexcept
{
  ULONGLONG interruptTime = 0;
  g_queryInterruptTime(&interruptTime);
  return static_cast<std::uint64_t>(interruptTime) * NANOSECONDS_PER_INTERRUPT_UNIT;
}

std::int64_t WindowsPort::WallClockNanoseconds() const noexcept
{
  FILETIME now{};
  GetSystemTimePreciseAsFileTime(&now);
  const std::uint64_t units = (static_cast<std::uint64_t>(now.dwHighDateTime) << 32u) | now.dwLowDateTime;
  return (static_cast<std::int64_t>(units) - FILETIME_UNITS_TO_1970) * static_cast<std::int64_t>(NANOSECONDS_PER_INTERRUPT_UNIT);
}

// ── Randomness ──

std::expected<void, PortFault> WindowsPort::FillRandom(std::span<std::uint8_t> _bytes) noexcept
{
  while (!_bytes.empty())
  {
    const std::size_t chunk = std::min<std::size_t>(_bytes.size(), std::numeric_limits<ULONG>::max());
    const NTSTATUS status = BCryptGenRandom(nullptr, _bytes.data(), static_cast<ULONG>(chunk), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0)
      return std::unexpected(PortFault::Failed);
    _bytes = _bytes.subspan(chunk);
  }
  return {};
}

// ── Memory ──

std::expected<RegionId, PortFault> WindowsPort::ReserveRegion(std::uint64_t _sizeBytes) noexcept
{
  if (_sizeBytes == 0)
    return std::unexpected(PortFault::Invalid);
  if (m_lastRegion == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);
  void* base = VirtualAlloc(nullptr, static_cast<SIZE_T>(_sizeBytes), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (base == nullptr)
    return std::unexpected(PortFault::Exhausted);
  ++m_lastRegion;
  m_regions.emplace(m_lastRegion, Region{base, _sizeBytes});
  return RegionId{m_lastRegion};
}

std::span<std::uint8_t> WindowsPort::RegionBytes(RegionId _region) noexcept
{
  const auto found = m_regions.find(static_cast<std::uint32_t>(_region));
  if (found == m_regions.end())
    return {};
  return {static_cast<std::uint8_t*>(found->second.base), static_cast<std::size_t>(found->second.sizeBytes)};
}

void WindowsPort::ReleaseRegion(RegionId _region) noexcept
{
  const auto found = m_regions.find(static_cast<std::uint32_t>(_region));
  if (found == m_regions.end())
    return;
  VirtualFree(found->second.base, 0, MEM_RELEASE);
  m_regions.erase(found);
}

// ── Start-up: with the processes row ──

std::span<const std::uint8_t> WindowsPort::StartupBytes() const noexcept
{
  return {};
}

std::span<const ChannelId> WindowsPort::StartupChannels() const noexcept
{
  return {};
}

// ── IPC: not yet ──

std::expected<ChannelPair, PortFault> WindowsPort::CreateChannelPair() noexcept
{
  return std::unexpected(PortFault::Failed);
}

std::expected<void, PortFault> WindowsPort::Send(ChannelId /*_channel*/, std::span<const std::uint8_t> /*_bytes*/) noexcept
{
  return NotYet();
}

void WindowsPort::CloseChannel(ChannelId /*_channel*/) noexcept {}

std::expected<void, PortFault> WindowsPort::HandChannel(ChannelId /*_channel*/, ProcessId /*_process*/, std::uint64_t /*_label*/) noexcept
{
  return NotYet();
}

// ── Processes: not yet ──

std::expected<void, PortFault> WindowsPort::OpenInstallation(std::span<const std::uint8_t> /*_installation*/) noexcept
{
  return NotYet();
}

std::expected<ProcessId, PortFault> WindowsPort::StartProcess(const ProcessStart& /*_start*/) noexcept
{
  return std::unexpected(PortFault::Failed);
}

void WindowsPort::StopProcess(ProcessId /*_process*/) noexcept {}

// ── Network: not yet ──

std::expected<SocketId, PortFault> WindowsPort::OpenUdp(const UdpAddress& /*_bind*/) noexcept
{
  return std::unexpected(PortFault::Failed);
}

std::expected<void, PortFault> WindowsPort::SendDatagram(SocketId /*_socket*/, const UdpAddress& /*_to*/,
                                                         std::span<const std::uint8_t> /*_bytes*/) noexcept
{
  return NotYet();
}

void WindowsPort::CloseSocket(SocketId /*_socket*/) noexcept {}

// ── Storage: not yet ──

std::expected<StoreId, PortFault> WindowsPort::OpenStore(std::string_view /*_name*/) noexcept
{
  return std::unexpected(PortFault::Failed);
}

std::expected<void, PortFault> WindowsPort::Append(StoreId /*_store*/, std::span<const std::uint8_t> /*_bytes*/) noexcept
{
  return NotYet();
}

std::expected<void, PortFault> WindowsPort::Flush(StoreId /*_store*/) noexcept
{
  return NotYet();
}

void WindowsPort::CloseStore(StoreId /*_store*/) noexcept {}

// ── Console ──

std::expected<void, PortFault> WindowsPort::WriteLine(std::string_view _text) noexcept
{
  if (_text.size() > CONSOLE_LINE_BYTES_MAX || !IsConsoleLine(_text))
    return std::unexpected(PortFault::Invalid);
  {
    const ExclusiveLock lock(m_consoleLock);
    if (m_consoleClosed)
      return std::unexpected(PortFault::Closed);
    if (m_consoleBytes + _text.size() + CONSOLE_LINE_END_BYTES > CONSOLE_BYTES_IN_FLIGHT_MAX)
    {
      m_consoleToldFull = true;
      return std::unexpected(PortFault::Full);
    }
    m_consoleLines.emplace_back(_text);
    m_consoleBytes += _text.size() + CONSOLE_LINE_END_BYTES;
  }
  WakeConditionVariable(&m_consoleWake);
  return {};
}

DWORD WINAPI WindowsPort::ConsoleWriterMain(void* _self) noexcept
{
  static_cast<WindowsPort*>(_self)->RunConsoleWriter();
  return 0;
}

void WindowsPort::RunConsoleWriter() noexcept
{
  AcquireSRWLockExclusive(&m_consoleLock);
  for (;;)
  {
    while (m_consoleLines.empty() && !m_consoleStopping)
      SleepConditionVariableSRW(&m_consoleWake, &m_consoleLock, INFINITE, 0);
    if (m_consoleLines.empty())
      break;

    std::string line = std::move(m_consoleLines.front());
    m_consoleLines.pop_front();
    ReleaseSRWLockExclusive(&m_consoleLock);
    const bool written = WriteToConsole(line);
    AcquireSRWLockExclusive(&m_consoleLock);

    m_consoleBytes -= line.size() + CONSOLE_LINE_END_BYTES;
    if (!written)
    {
      // A console that failed once is gone: what is queued is dropped, and every later line is told Closed.
      m_consoleClosed = true;
      m_consoleLines.clear();
      m_consoleBytes = 0;
    }
    if (m_consoleToldFull && m_consoleBytes + CONSOLE_LINE_BYTES_MAX + CONSOLE_LINE_END_BYTES <= CONSOLE_BYTES_IN_FLIGHT_MAX)
    {
      m_consoleToldFull = false;
      PostQueuedCompletionStatus(m_completionPort, 0, static_cast<ULONG_PTR>(CompletionKey::ConsoleWritable), nullptr);
    }
  }
  ReleaseSRWLockExclusive(&m_consoleLock);
}

bool WindowsPort::WriteToConsole(const std::string& _line) noexcept
{
  if (m_consoleIsConsole)
  {
    // A console shows what it is given in UTF-16 whatever its code page, so nothing about it has to be changed.
    const int units = _line.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, _line.data(), static_cast<int>(_line.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(units), L'\0');
    if (units > 0)
      MultiByteToWideChar(CP_UTF8, 0, _line.data(), static_cast<int>(_line.size()), wide.data(), units);
    wide += L"\r\n";
    DWORD written = 0;
    return WriteConsoleW(m_consoleOutput, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr) != FALSE;
  }
  const std::string bytes = _line + "\r\n";
  DWORD written = 0;
  return WriteFile(m_consoleOutput, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != FALSE && written == bytes.size();
}

} // namespace Neuron::Platform
