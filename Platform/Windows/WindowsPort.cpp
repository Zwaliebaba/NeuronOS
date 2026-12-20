// Platform/Windows/WindowsPort.cpp
//
// The rows of the platform contract that every process needs and none needs another process for: waiting, the
// clocks, randomness, memory, channels, the console and the request to stop (ADR-025).
#include "pch.h"

#include "Platform/Windows/WindowsPort.h"

#include "Platform/OpenPort.h"

#include <bcrypt.h>
#include <realtimeapiset.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>

// The platform's libraries are named here, in the port, and in no project file (AGENTS.md R12). Microsoft documents
// QueryInterruptTimePrecise in mincore.lib, and in no other import library.
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "mincore.lib")

namespace Neuron::Platform
{

namespace
{

/// What a completion the port posts to itself is about.
enum class CompletionKey : ULONG_PTR
{
  Stop = 1,
  ConsoleWritable = 2,
  Channel = 3,      // a channel's read or write finished: the platform's own completion
  ChannelBroken = 4 // a channel's read could not even start: posted by the port, for the end's read
};

constexpr std::uint64_t NANOSECONDS_PER_INTERRUPT_UNIT = 100;
constexpr std::uint64_t NANOSECONDS_PER_MILLISECOND = 1'000'000;
// From 1601-01-01, where a FILETIME counts from, to 1970-01-01, in a FILETIME's units of 100 ns.
constexpr std::int64_t FILETIME_UNITS_TO_1970 = 116'444'736'000'000'000;
constexpr std::size_t CONSOLE_LINE_END_BYTES = 2;

// What an end reads a message into at first. A longer message grows it, up to CHANNEL_MESSAGE_BYTES_MAX, for as long as
// that message is being read, so an end holds the ceiling only while a message that large is arriving.
constexpr std::size_t CHANNEL_READ_BYTES = std::size_t{64} << 10u;
// What the platform buffers in each direction of a pipe, on top of what the sending port holds. Advisory: the platform
// may round it.
constexpr DWORD PIPE_BUFFER_BYTES = DWORD{64} << 10u;
constexpr std::size_t PIPE_NAME_RANDOM_BYTES = 16;
constexpr std::uint64_t CHANNEL_DRAIN_NANOSECONDS_MAX = 10'000'000'000;
constexpr DWORD CHANNEL_DRAIN_POLL_MILLISECONDS = 100;
constexpr std::wstring_view PIPE_NAME_PREFIX = L"\\\\.\\pipe\\NeuronCore-";

// The request to stop arrives on a thread of the platform's, which reaches the open port only through these. They are
// written by Open and by the destructor, and read by the handler, always under g_stopLock.
SRWLOCK g_stopLock = SRWLOCK_INIT;
HANDLE g_stopPort = nullptr;
bool g_portOpen = false;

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

/// A pipe's security: read and write for the account this process runs as, and nothing for anyone else. The pipe's
/// name is used once, at once, by the process that made it, and this keeps anyone else from reaching it first.
class OwnerOnlySecurity
{
public:
  OwnerOnlySecurity() noexcept = default;
  OwnerOnlySecurity(const OwnerOnlySecurity&) = delete;
  OwnerOnlySecurity& operator=(const OwnerOnlySecurity&) = delete;
  OwnerOnlySecurity(OwnerOnlySecurity&&) = delete;
  OwnerOnlySecurity& operator=(OwnerOnlySecurity&&) = delete;
  ~OwnerOnlySecurity() = default;

  [[nodiscard]] bool Build() noexcept
  {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE)
      return false;
    DWORD lengthBytes = 0;
    const BOOL read = GetTokenInformation(token, TokenUser, &m_user, sizeof(m_user), &lengthBytes);
    CloseHandle(token);
    if (read == FALSE)
      return false;

    if (InitializeAcl(&m_acl.acl, sizeof(m_acl), ACL_REVISION) == FALSE ||
        AddAccessAllowedAce(&m_acl.acl, ACL_REVISION, GENERIC_READ | GENERIC_WRITE, m_user.token.User.Sid) == FALSE ||
        InitializeSecurityDescriptor(&m_descriptor, SECURITY_DESCRIPTOR_REVISION) == FALSE ||
        SetSecurityDescriptorDacl(&m_descriptor, TRUE, &m_acl.acl, FALSE) == FALSE)
      return false;
    m_attributes = SECURITY_ATTRIBUTES{sizeof(SECURITY_ATTRIBUTES), &m_descriptor, FALSE};
    return true;
  }

  [[nodiscard]] SECURITY_ATTRIBUTES* Attributes() noexcept
  {
    return &m_attributes;
  }

private:
  // Room for what each holds, laid out as the platform reads it: a token's user and its SID, and an ACL with one entry.
  struct User
  {
    TOKEN_USER token;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  };
  struct OneEntryAcl
  {
    ACL acl;
    ACCESS_ALLOWED_ACE entry;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  };

  User m_user{};
  OneEntryAcl m_acl{};
  SECURITY_DESCRIPTOR m_descriptor{};
  SECURITY_ATTRIBUTES m_attributes{};
};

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

  DrainChannels();
  for (const auto& [number, region] : m_regions)
    VirtualFree(region.base, 0, MEM_RELEASE);
  CloseHandle(m_completionPort);

  const ExclusiveLock lock(g_stopLock);
  g_portOpen = false;
}

// ── Waiting ──

Event WindowsPort::Wait(std::uint64_t _deadlineNanoseconds) noexcept
{
  ResumeDelivered();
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
    const BOOL dequeued = GetQueuedCompletionStatus(m_completionPort, &transferred, &key, &overlapped, timeoutMilliseconds);
    const DWORD error = dequeued != FALSE ? ERROR_SUCCESS : GetLastError();
    if (overlapped != nullptr)
    {
      // A completion of an operation, successful or not: only a channel's are posted with one.
      auto& operation = static_cast<ChannelOperation&>(*overlapped);
      const DWORD outcome = static_cast<CompletionKey>(key) == CompletionKey::ChannelBroken ? ERROR_BROKEN_PIPE : error;
      if (auto event = OnChannelCompleted(operation, transferred, outcome))
        return *event;
      continue;
    }
    if (dequeued != FALSE)
    {
      switch (static_cast<CompletionKey>(key))
      {
      case CompletionKey::Stop:
        return StopAsked{};
      case CompletionKey::ConsoleWritable:
        return ConsoleWritable{};
      case CompletionKey::Channel:
      case CompletionKey::ChannelBroken:
        break;
      }
      continue;
    }
    if (error != WAIT_TIMEOUT)
      std::abort(); // a port that cannot wait can do nothing at all
    if (MonotonicNanoseconds() >= _deadlineNanoseconds)
      return TimedOut{};
  }
}

// ── Time ──

std::uint64_t WindowsPort::MonotonicNanoseconds() const noexcept
{
  ULONGLONG interruptTime = 0;
  QueryInterruptTimePrecise(&interruptTime);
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

// ── IPC ──

std::expected<ChannelPair, PortFault> WindowsPort::CreateChannelPair() noexcept
{
  if (m_lastChannel > std::numeric_limits<std::uint32_t>::max() - 2)
    return std::unexpected(PortFault::Exhausted);

  // One pipe under a name no one can guess, which only this account may open, made as the first and only instance of
  // that name. This process opens it at once, which takes the one instance, so nothing else can, and the name is never
  // used again: from here on both ends are handles (ADR-025).
  std::array<std::uint8_t, PIPE_NAME_RANDOM_BYTES> random{};
  if (!FillRandom(random))
    return std::unexpected(PortFault::Failed);
  std::wstring name(PIPE_NAME_PREFIX);
  for (const std::uint8_t byte : random)
  {
    constexpr std::wstring_view DIGITS = L"0123456789abcdef";
    name += DIGITS[byte >> 4u];
    name += DIGITS[byte & 0x0Fu];
  }
  OwnerOnlySecurity security;
  if (!security.Build())
    return std::unexpected(PortFault::Failed);

  const HANDLE first = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                        PIPE_BUFFER_BYTES, PIPE_BUFFER_BYTES, 0, security.Attributes());
  if (first == INVALID_HANDLE_VALUE)
    return std::unexpected(PortFault::Exhausted);
  // Identification only: the end that made the pipe may learn who opened it, and may not act as them.
  const HANDLE second = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
  if (second == INVALID_HANDLE_VALUE)
  {
    CloseHandle(first);
    return std::unexpected(PortFault::Failed);
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (SetNamedPipeHandleState(second, &mode, nullptr, nullptr) == FALSE ||
      CreateIoCompletionPort(first, m_completionPort, static_cast<ULONG_PTR>(CompletionKey::Channel), 0) == nullptr ||
      CreateIoCompletionPort(second, m_completionPort, static_cast<ULONG_PTR>(CompletionKey::Channel), 0) == nullptr)
  {
    CloseHandle(second);
    CloseHandle(first);
    return std::unexpected(PortFault::Failed);
  }

  const ChannelPair pair{ChannelId{m_lastChannel + 1}, ChannelId{m_lastChannel + 2}};
  m_lastChannel += 2;
  for (const auto& [id, pipe] : {std::pair{pair.first, first}, std::pair{pair.second, second}})
  {
    auto end = std::make_unique<ChannelEnd>();
    end->id = id;
    end->pipe = pipe;
    end->read.end = end.get();
    end->read.kind = OperationKind::Read;
    end->write.end = end.get();
    end->write.kind = OperationKind::Write;
    end->received.resize(CHANNEL_READ_BYTES);
    ChannelEnd& posted = *end;
    m_channels.emplace(static_cast<std::uint32_t>(id), std::move(end));
    PostRead(posted);
  }
  return pair;
}

std::expected<void, PortFault> WindowsPort::Send(ChannelId _channel, std::span<const std::uint8_t> _bytes) noexcept
{
  const auto found = m_channels.find(static_cast<std::uint32_t>(_channel));
  if (found == m_channels.end() || _bytes.size() > CHANNEL_MESSAGE_BYTES_MAX)
    return std::unexpected(PortFault::Invalid);
  ChannelEnd& end = *found->second;
  if (end.peerGone)
    return std::unexpected(PortFault::Closed);
  if (end.outgoing.size() >= CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX || end.outgoingBytes + _bytes.size() > CHANNEL_BYTES_IN_FLIGHT_MAX)
  {
    end.toldFull = true;
    return std::unexpected(PortFault::Full);
  }
  end.outgoing.emplace_back(_bytes.begin(), _bytes.end());
  end.outgoingBytes += _bytes.size();
  if (!end.writing)
    PostWrite(end);
  return {};
}

void WindowsPort::CloseChannel(ChannelId _channel) noexcept
{
  const auto found = m_channels.find(static_cast<std::uint32_t>(_channel));
  if (found == m_channels.end())
    return;
  std::unique_ptr<ChannelEnd> end = std::move(found->second);
  m_channels.erase(found);
  if (m_deliveredChannel == static_cast<std::uint32_t>(_channel))
    m_deliveredChannel = 0;

  // Nothing more arrives, and what Send already accepted is still sent: the end stays until it is.
  end->closing = true;
  if (end->reading)
    CancelIoEx(end->pipe, &end->read);
  ChannelEnd& closing = *end;
  m_closingChannels.push_back(std::move(end));
  FinishIfDone(closing);
}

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

// ── IPC, inside the port ──

std::optional<Event> WindowsPort::OnChannelCompleted(ChannelOperation& _operation, DWORD _transferredBytes, DWORD _error) noexcept
{
  ChannelEnd& end = *_operation.end;
  if (_operation.kind == OperationKind::Read)
    return OnReadCompleted(end, _transferredBytes, _error);
  return OnWriteCompleted(end, _error);
}

std::optional<Event> WindowsPort::OnReadCompleted(ChannelEnd& _end, DWORD _transferredBytes, DWORD _error) noexcept
{
  _end.reading = false;
  if (_end.closing)
  {
    FinishIfDone(_end);
    return std::nullopt;
  }

  if (_error == ERROR_SUCCESS)
  {
    _end.receivedBytes += _transferredBytes;
    m_deliveredChannel = static_cast<std::uint32_t>(_end.id);
    return MessageArrived{_end.id, std::span<const std::uint8_t>(_end.received.data(), _end.receivedBytes)};
  }

  if (_error == ERROR_MORE_DATA)
  {
    // The message is longer than what the read had room for. The rest is read after it, once the buffer is long
    // enough, unless the whole is over the ceiling: a sender's port never sends that, so whatever sent it is not a
    // port keeping the contract, and the channel is treated as closed (AGENTS.md R16).
    _end.receivedBytes += _transferredBytes;
    DWORD leftBytes = 0;
    if (PeekNamedPipe(_end.pipe, nullptr, 0, nullptr, nullptr, &leftBytes) != FALSE && leftBytes != 0 &&
        _end.receivedBytes + leftBytes <= CHANNEL_MESSAGE_BYTES_MAX)
    {
      _end.received.resize(_end.receivedBytes + leftBytes);
      PostRead(_end);
      return std::nullopt;
    }
  }

  // The other end closed, its process ended, or the pipe broke: nothing more arrives, and nothing more is sent.
  _end.peerGone = true;
  LoseWrites(_end);
  return ChannelClosed{_end.id};
}

std::optional<Event> WindowsPort::OnWriteCompleted(ChannelEnd& _end, DWORD _error) noexcept
{
  _end.writing = false;
  if (_error != ERROR_SUCCESS)
  {
    // The read finds the same broken pipe and says ChannelClosed; a read already stopped is ended so that it does.
    _end.peerGone = true;
    LoseWrites(_end);
    if (_end.reading)
      CancelIoEx(_end.pipe, &_end.read);
    if (_end.closing)
      FinishIfDone(_end);
    return std::nullopt;
  }

  _end.outgoingBytes -= _end.outgoing.front().size();
  _end.outgoing.pop_front();
  if (!_end.outgoing.empty())
    PostWrite(_end);
  if (_end.closing)
  {
    FinishIfDone(_end);
    return std::nullopt;
  }
  if (_end.toldFull && !_end.peerGone && _end.outgoing.size() < CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX &&
      _end.outgoingBytes + CHANNEL_MESSAGE_BYTES_MAX <= CHANNEL_BYTES_IN_FLIGHT_MAX)
  {
    _end.toldFull = false;
    return ChannelWritable{_end.id};
  }
  return std::nullopt;
}

void WindowsPort::PostRead(ChannelEnd& _end) noexcept
{
  if (_end.receivedBytes == 0 && _end.received.size() != CHANNEL_READ_BYTES)
  {
    // A large message has been delivered: the end goes back to holding what an ordinary one needs.
    _end.received.resize(CHANNEL_READ_BYTES);
    _end.received.shrink_to_fit();
  }
  static_cast<OVERLAPPED&>(_end.read) = OVERLAPPED{};
  _end.reading = true;
  const auto roomBytes = static_cast<DWORD>(_end.received.size() - _end.receivedBytes);
  if (ReadFile(_end.pipe, _end.received.data() + _end.receivedBytes, roomBytes, nullptr, &_end.read) != FALSE)
    return;
  const DWORD error = GetLastError();
  if (error == ERROR_IO_PENDING || error == ERROR_MORE_DATA)
    return; // a completion follows, as it does for a read that finished at once
  // A read that failed at once has no completion. The port posts one, so that the end learns it the one way it learns
  // everything about its reads.
  if (PostQueuedCompletionStatus(m_completionPort, 0, static_cast<ULONG_PTR>(CompletionKey::ChannelBroken), &_end.read) == FALSE)
    std::abort(); // a port that cannot post to its own queue can keep none of its promises
}

void WindowsPort::PostWrite(ChannelEnd& _end) noexcept
{
  const std::vector<std::uint8_t>& message = _end.outgoing.front();
  static_cast<OVERLAPPED&>(_end.write) = OVERLAPPED{};
  _end.writing = true;
  if (WriteFile(_end.pipe, message.data(), static_cast<DWORD>(message.size()), nullptr, &_end.write) != FALSE ||
      GetLastError() == ERROR_IO_PENDING)
    return; // a completion follows
  _end.writing = false;
  _end.peerGone = true;
  LoseWrites(_end);
  if (_end.reading)
    CancelIoEx(_end.pipe, &_end.read);
}

void WindowsPort::ResumeDelivered() noexcept
{
  if (m_deliveredChannel == 0)
    return;
  const auto found = m_channels.find(m_deliveredChannel);
  m_deliveredChannel = 0;
  if (found == m_channels.end())
    return;
  ChannelEnd& end = *found->second;
  end.receivedBytes = 0;
  if (!end.peerGone)
  {
    PostRead(end);
    return;
  }
  // A write found the other end gone after this end's last read: the read path says ChannelClosed, as it always does.
  end.reading = true;
  if (PostQueuedCompletionStatus(m_completionPort, 0, static_cast<ULONG_PTR>(CompletionKey::ChannelBroken), &end.read) == FALSE)
    std::abort();
}

void WindowsPort::LoseWrites(ChannelEnd& _end) noexcept
{
  // The message being written stays until its completion arrives, because the platform still reads from it.
  while (_end.outgoing.size() > (_end.writing ? 1u : 0u))
  {
    _end.outgoingBytes -= _end.outgoing.back().size();
    _end.outgoing.pop_back();
  }
  _end.toldFull = false;
}

void WindowsPort::FinishIfDone(ChannelEnd& _end) noexcept
{
  if (_end.reading || _end.writing || (!_end.outgoing.empty() && !_end.peerGone))
    return;
  CloseHandle(_end.pipe);
  const auto found =
    std::ranges::find_if(m_closingChannels, [&](const std::unique_ptr<ChannelEnd>& _closing) { return _closing.get() == &_end; });
  if (found != m_closingChannels.end())
    m_closingChannels.erase(found);
}

void WindowsPort::DrainChannels() noexcept
{
  // Every operation still in flight is canceled, and its completion waited for, before any end is freed: until it
  // arrives, the platform may still write into the end.
  const auto busy = [this]() noexcept
  {
    const auto inFlight = [](const ChannelEnd& _end) { return _end.reading || _end.writing; };
    return std::ranges::any_of(m_channels, [&](const auto& _entry) { return inFlight(*_entry.second); }) ||
           std::ranges::any_of(m_closingChannels, [&](const auto& _end) { return inFlight(*_end); });
  };
  for (const auto& [number, end] : m_channels)
    CancelIoEx(end->pipe, nullptr);
  for (const auto& end : m_closingChannels)
    CancelIoEx(end->pipe, nullptr);
  const std::uint64_t deadline = MonotonicNanoseconds() + CHANNEL_DRAIN_NANOSECONDS_MAX;
  while (busy())
  {
    DWORD transferred = 0;
    ULONG_PTR key = 0;
    OVERLAPPED* overlapped = nullptr;
    GetQueuedCompletionStatus(m_completionPort, &transferred, &key, &overlapped, CHANNEL_DRAIN_POLL_MILLISECONDS);
    if (overlapped == nullptr)
    {
      // A canceled pipe operation completes at once. One that never does would be written into after it was freed,
      // and a hang would hide that, so the process ends instead.
      if (MonotonicNanoseconds() > deadline)
        std::abort();
      continue;
    }
    auto& operation = static_cast<ChannelOperation&>(*overlapped);
    (operation.kind == OperationKind::Read ? operation.end->reading : operation.end->writing) = false;
  }
  for (const auto& [number, end] : m_channels)
    CloseHandle(end->pipe);
  for (const auto& end : m_closingChannels)
    CloseHandle(end->pipe);
  m_channels.clear();
  m_closingChannels.clear();
}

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
