// Tests/PortProbe/Main.cpp
//
// The probe: a program PlatformTests starts through the port, to see from inside what a process the port started has
// been handed and what it can reach (ADR-025). Its first start-up line says what to do:
//
//   echo         send the start-up bytes back on the first channel, name each channel on it, and echo what arrives
//   exit <n>     end at once with status n
//   wait         wait until asked to stop
//   close        started by itself, in a console of its own: close that console's window, and once asked to stop take a
//                second over it, write a line, and end with status 42
//   handed       wait for a channel to be handed in, and send its label back on it
//   network      open a UDP socket through the port, send one datagram, and one to the local network, and report all three
//   store <name> open the store, report "opened <count>", then append and flush without end, reporting "durable <count>"
//                each time, until something stops it; or report "refused <fault>" if the port would not open it
//   display      open a window and show a frame in it, and report both and what the job forbids; or, if the port refuses,
//                try Windows itself for a window and for a key, and report that
//   ask          report what it gave up as it started, ask a security key for a signature with a credential that no key has,
//                give up after three seconds, and report what came of it (ADR-146)
//   reach <path> try to read and to write in the folder, and report each answer
//   door <path>  report its process's number, take the value of a pipe's handle that was put into it, wait for somebody to
//                open that pipe, read one message, and then try to act as whoever opened it: report whether that can be
//                done, and whether the file at the path can be read that way (ADR-142)
//   doorkeeper   report "ready", and on the second channel, which is a door, send back what arrives, and report "gone" once
//                whoever came is
//   open <name>  try to open a pipe by its name, for reading and for both, and report each answer
//   storage <key>  try to open its own AppContainer's registry key by the kernel's name for it, to read, to write, to
//                make a key in it, to change who may, and for whatever it may, and report each answer
//   keys <key>...  try to change each registry key, by the kernel's name for it, and report "open <right> <key>" for each
//                right that it gets, and nothing for the others
//   named <name> [<path>...]  make an object by this name and one by the name with ".shared" after it that everybody may
//                open, say for each whether it was there already, where its container keeps its names, and whether the
//                object at each path can be opened
//   confinement  try what a confined process must not do, and report each answer on the first channel
//
// It reports on its first channel and waits for that channel to close before it ends, so that what it sent is read
// before its port closes. It is a test program, so it calls the platform directly for what it tries (AGENTS.md §2, R12).
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <winsock2.h>
#include <windows.h>
#include <userenv.h>
#include <winternl.h>

#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <system_error>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace
{

using Neuron::Platform::ChannelId;
using Neuron::Platform::Port;

// Long enough for anything the suite does; a probe left waiting this long has been forgotten, and ends.
constexpr std::uint64_t PROBE_WAIT_NANOSECONDS = 60'000'000'000;
constexpr int OPEN_FAILED_STATUS = 100;
constexpr int MISUSED_STATUS = 99;
constexpr int FORGOTTEN_STATUS = 98;
constexpr int REPORT_LOST_STATUS = 97;
constexpr int NO_WINDOW_STATUS = 96;
constexpr int STOPPED_CLEANLY_STATUS = 42;
constexpr std::uint64_t CLEAN_STOP_NANOSECONDS = 1'000'000'000;

// Only main's thread runs here.
bool g_reportLost = false;

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

std::string_view Text(std::span<const std::uint8_t> _bytes)
{
  return {reinterpret_cast<const char*>(_bytes.data()), _bytes.size()};
}

std::vector<std::string_view> Lines(std::string_view _text)
{
  std::vector<std::string_view> lines;
  while (!_text.empty())
  {
    const std::size_t end = _text.find('\n');
    lines.push_back(_text.substr(0, end));
    _text.remove_prefix(end == std::string_view::npos ? _text.size() : end + 1);
  }
  return lines;
}

std::wstring Wide(std::string_view _text)
{
  const int units = MultiByteToWideChar(CP_UTF8, 0, _text.data(), static_cast<int>(_text.size()), nullptr, 0);
  std::wstring wide(static_cast<std::size_t>(units > 0 ? units : 0), L'\0');
  if (units > 0)
    MultiByteToWideChar(CP_UTF8, 0, _text.data(), static_cast<int>(_text.size()), wide.data(), units);
  return wide;
}

template <typename T> bool Parse(std::string_view _text, T& _value)
{
  const auto parsed = std::from_chars(_text.data(), _text.data() + _text.size(), _value);
  return parsed.ec == std::errc{} && parsed.ptr == _text.data() + _text.size();
}

void Report(Port& _port, ChannelId _channel, std::string_view _text)
{
  // A report that could not be sent is missed by the suite, and the status the probe ends with says why.
  if (!_port.Send(_channel, Bytes(_text)))
    g_reportLost = true;
}

std::string Outcome(bool _succeeded, DWORD _error)
{
  if (_succeeded)
    return "allowed";
  // A child process is refused by its own error, which says confinement refused it as plainly as access denied does.
  if (_error == ERROR_ACCESS_DENIED || _error == ERROR_CHILD_PROCESS_BLOCKED || _error == static_cast<DWORD>(WSAEACCES))
    return "denied";
  return "error " + std::to_string(_error);
}

/// A function of one of Windows's libraries, or none if the library does not load. It stays loaded.
template <typename Fn> Fn Find(const wchar_t* _library, const char* _name)
{
  const HMODULE library = LoadLibraryExW(_library, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return library == nullptr ? nullptr : reinterpret_cast<Fn>(GetProcAddress(library, _name));
}

/// Waits for the channel to close, so that everything sent on it was read.
int AwaitClose(Port& _port, ChannelId _channel)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (const auto* closed = std::get_if<Neuron::Platform::ChannelClosed>(&event); closed != nullptr && closed->channel == _channel)
      return 0;
  }
}

int Echo(Port& _port)
{
  const auto channels = _port.StartupChannels();
  Report(_port, channels[0], Text(_port.StartupBytes()));
  for (std::size_t index = 0; index < channels.size(); ++index)
    Report(_port, channels[index], "channel " + std::to_string(index) + " of " + std::to_string(channels.size()));
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (const auto* message = std::get_if<Neuron::Platform::MessageArrived>(&event))
      Report(_port, message->channel, Text(message->bytes));
    else if (const auto* closed = std::get_if<Neuron::Platform::ChannelClosed>(&event); closed != nullptr && closed->channel == channels[0])
      return 0;
  }
}

int KeepDoor(Port& _port)
{
  const ChannelId report = _port.StartupChannels()[0];
  const ChannelId door = _port.StartupChannels()[1];
  Report(_port, report, "ready");
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (const auto* message = std::get_if<Neuron::Platform::MessageArrived>(&event); message != nullptr && message->channel == door)
      Report(_port, door, Text(message->bytes));
    else if (const auto* closed = std::get_if<Neuron::Platform::ChannelClosed>(&event))
    {
      if (closed->channel == report)
        return 0;
      Report(_port, report, "gone");
    }
  }
}

int AwaitStop(Port& _port)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (std::holds_alternative<Neuron::Platform::StopAsked>(event))
      return 0;
  }
}

/// Does what a person does who closes the console window of a running installation, which takes a while to stop.
int CloseOwnConsole(Port& _port)
{
  // user32.dll is loaded and not linked, because a process without the display does not start with it (ADR-122).
  const HWND window = GetConsoleWindow();
  const auto post = Find<decltype(&PostMessageW)>(L"user32.dll", "PostMessageW");
  if (window == nullptr || post == nullptr || post(window, WM_CLOSE, 0, 0) == FALSE)
    return NO_WINDOW_STATUS;
  if (const int status = AwaitStop(_port); status != 0)
    return status;
  const std::uint64_t stopped = _port.MonotonicNanoseconds() + CLEAN_STOP_NANOSECONDS;
  while (!std::holds_alternative<Neuron::Platform::TimedOut>(_port.Wait(stopped)))
    continue;
  if (!_port.WriteLine("PortProbe: stopped"))
    return REPORT_LOST_STATUS;
  return STOPPED_CLEANLY_STATUS;
}

/// What Windows itself gives a process that the port refused a window: "denied" is neither a window nor a key.
std::string TryPlatformDisplay()
{
  const auto create = Find<decltype(&CreateWindowExW)>(L"user32.dll", "CreateWindowExW");
  const auto keyState = Find<decltype(&GetAsyncKeyState)>(L"user32.dll", "GetAsyncKeyState");
  if (create == nullptr || keyState == nullptr)
    return "platform denied"; // the library itself does not load
  if (create(0, L"STATIC", L"PortProbe", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr, nullptr) != nullptr)
    return "platform window";
  // A key that is up and a call that is refused both answer 0, so the error says which it was.
  SetLastError(ERROR_SUCCESS);
  if (keyState(VK_SHIFT) != 0 || GetLastError() == ERROR_SUCCESS)
    return "platform key";
  return "platform denied";
}

int Display(Port& _port)
{
  using Neuron::Platform::PIXEL_BYTES;
  constexpr std::uint32_t SIDE_PIXELS = 16;
  const ChannelId report = _port.StartupChannels()[0];
  const auto window = _port.OpenWindow("PortProbe");
  if (!window)
  {
    Report(_port, report, "window refused " + std::to_string(static_cast<std::uint32_t>(window.error())));
    Report(_port, report, TryPlatformDisplay());
    Report(_port, report, "done");
    return AwaitClose(_port, report);
  }
  const std::vector<std::uint8_t> pixels(std::size_t{SIDE_PIXELS} * SIDE_PIXELS * PIXEL_BYTES, 0x80);
  bool isShown = false;
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  while (!isShown)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (const auto* failed = std::get_if<Neuron::Platform::WindowFailed>(&event))
    {
      Report(_port, report, "window failed " + std::to_string(static_cast<std::uint32_t>(failed->fault)));
      break;
    }
    if (std::holds_alternative<Neuron::Platform::WindowChanged>(event) &&
        _port.ShowFrame(*window,
                        {.pixels = pixels, .widthPixels = SIDE_PIXELS, .heightPixels = SIDE_PIXELS, .rowBytes = SIDE_PIXELS * PIXEL_BYTES},
                        {.left = 0, .top = 0, .widthPixels = SIDE_PIXELS, .heightPixels = SIDE_PIXELS}))
      Report(_port, report, "window open");
    isShown = std::holds_alternative<Neuron::Platform::FrameShown>(event);
  }
  if (isShown)
    Report(_port, report, "frame shown");
  JOBOBJECT_BASIC_UI_RESTRICTIONS limits{};
  QueryInformationJobObject(nullptr, JobObjectBasicUIRestrictions, &limits, sizeof(limits), nullptr);
  std::string digits(16, '\0');
  const auto written = std::to_chars(digits.data(), digits.data() + digits.size(), limits.UIRestrictionsClass, 16);
  Report(_port, report, "limits 0x" + digits.substr(0, static_cast<std::size_t>(written.ptr - digits.data())));
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

/// The number of something that Windows says of this process's own token.
template <typename T> DWORD Look(HANDLE _token, TOKEN_INFORMATION_CLASS _what, T& _answer)
{
  DWORD sizeBytes = 0;
  return GetTokenInformation(_token, _what, &_answer, sizeof(_answer), &sizeBytes) != FALSE ? ERROR_SUCCESS : GetLastError();
}

/// What a process that isn't in an AppContainer gave up as it started.
bool ReportGivenUp(Port& _port, ChannelId _report)
{
  HANDLE token = nullptr;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE)
    return false;
  DWORD isContained = 1;
  struct
  {
    TOKEN_MANDATORY_LABEL label;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  } integrity{};
  struct
  {
    TOKEN_PRIVILEGES held;
    std::array<LUID_AND_ATTRIBUTES, 64> more;
  } privileges{};
  struct
  {
    TOKEN_USER person;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  } user{};
  struct
  {
    TOKEN_OWNER made;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  } owner{};
  const bool isAnswered = Look(token, TokenIsAppContainer, isContained) == ERROR_SUCCESS &&
                          Look(token, TokenIntegrityLevel, integrity) == ERROR_SUCCESS &&
                          Look(token, TokenPrivileges, privileges) == ERROR_SUCCESS && Look(token, TokenUser, user) == ERROR_SUCCESS &&
                          Look(token, TokenOwner, owner) == ERROR_SUCCESS;
  CloseHandle(token);
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> administrators{};
  auto sidBytes = static_cast<DWORD>(administrators.size());
  BOOL isAdministrator = TRUE;
  if (!isAnswered || CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators.data(), &sidBytes) == FALSE ||
      CheckTokenMembership(nullptr, administrators.data(), &isAdministrator) == FALSE)
    return false;
  Report(_port, _report, isContained != 0 ? "container yes" : "container no");
  Report(_port, _report, isAdministrator != FALSE ? "administrator yes" : "administrator no");
  Report(_port, _report, EqualSid(user.person.User.Sid, owner.made.Owner) != FALSE ? "owner itself" : "owner another");
  const PSID level = integrity.label.Label.Sid;
  std::array<char, 16> digits{};
  const auto written = std::to_chars(digits.data(), digits.data() + digits.size(),
                                     *GetSidSubAuthority(level, static_cast<DWORD>(*GetSidSubAuthorityCount(level) - 1)), 16);
  Report(_port, _report, "integrity 0x" + std::string(digits.data(), written.ptr));
  Report(_port, _report, "privileges " + std::to_string(privileges.held.PrivilegeCount));

  std::wstring commandLine = L"cmd.exe /c exit 0";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION child{};
  const BOOL started =
    CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child);
  Report(_port, _report, "process " + Outcome(started != FALSE, GetLastError()));
  if (started != FALSE)
  {
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
  }
  void* const code = VirtualAlloc(nullptr, 1, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  // Refused by an error of its own, which says that confinement refused it.
  const DWORD codeError = GetLastError();
  Report(_port, _report, "code " + Outcome(code != nullptr, codeError == ERROR_DYNAMIC_CODE_BLOCKED ? ERROR_ACCESS_DENIED : codeError));
  if (code != nullptr)
    VirtualFree(code, 0, MEM_RELEASE);
  return true;
}

int AskKey(Port& _port)
{
  constexpr std::uint64_t LEFT_ASKING_NANOSECONDS = 3'000'000'000;
  const ChannelId report = _port.StartupChannels()[0];
  if (!ReportGivenUp(_port, report))
    return MISUSED_STATUS;
  const std::vector<std::uint8_t> id(32, 0x5A);
  const std::array<std::span<const std::uint8_t>, 1> named{id};
  const auto asked = _port.AskSecurityKey(
    {.task = Neuron::Platform::SecurityKeyTask::Sign,
     .name = "trial.invalid",
     .title = "PortProbe",
     .clientData = Bytes(R"({"type":"webauthn.get","challenge":"AAAA","origin":"https://trial.invalid","crossOrigin":false})"),
     .credentials = named,
     .number = {},
     .isPinRequired = true});
  if (!asked)
  {
    Report(_port, report, "refused " + std::to_string(static_cast<std::uint32_t>(asked.error())));
    Report(_port, report, "done");
    return AwaitClose(_port, report);
  }
  std::uint64_t deadline = _port.MonotonicNanoseconds() + LEFT_ASKING_NANOSECONDS;
  bool isGivenUp = false;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (const auto* answered = std::get_if<Neuron::Platform::SecurityKeyAnswered>(&event))
    {
      Report(_port, report, "ended " + std::to_string(static_cast<std::uint32_t>(answered->outcome)));
      Report(_port, report, "done");
      return AwaitClose(_port, report);
    }
    if (!std::holds_alternative<Neuron::Platform::TimedOut>(event))
      continue;
    if (isGivenUp)
      return FORGOTTEN_STATUS;
    isGivenUp = true;
    Report(_port, report, "still asked");
    _port.GiveUpSecurityKey();
    deadline = _port.MonotonicNanoseconds() + (PROBE_WAIT_NANOSECONDS / 4);
  }
}

int AwaitHanded(Port& _port)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (const auto* handed = std::get_if<Neuron::Platform::ChannelHandedIn>(&event))
    {
      Report(_port, handed->channel, std::to_string(handed->label));
      return AwaitClose(_port, handed->channel);
    }
  }
}

/// What a process granted the network does with it. The address is one set aside for documentation (RFC 5737): nothing
/// answers there, and nothing is sent to anyone.
int Network(Port& _port)
{
  const ChannelId report = _port.StartupChannels()[0];
  const auto socket = _port.OpenUdp(Neuron::Platform::UdpAddress{});
  if (!socket)
  {
    Report(_port, report, "open " + std::to_string(static_cast<std::uint32_t>(socket.error())));
    return AwaitClose(_port, report);
  }
  Report(_port, report, "open done");
  const auto sent = _port.SendDatagram(*socket, Neuron::Platform::Ipv4Address({192, 0, 2, 1}, 9), Bytes("probe"));
  Report(_port, report, sent ? std::string("send done") : "send " + std::to_string(static_cast<std::uint32_t>(sent.error())));
  // And to every machine on the local network, at the port number that discards what it gets: the confinement must
  // let a gate ask for a place (ADR-152).
  const auto said = _port.SendToLocalNetwork(*socket, 9, Bytes("probe"));
  Report(_port, report, said ? std::string("local done") : "local " + std::to_string(static_cast<std::uint32_t>(said.error())));
  return AwaitClose(_port, report);
}

/// A record of a store, which says which one it is: StoreTests knows what each is to be.
std::string StoreRecord(std::uint64_t _number)
{
  constexpr std::uint64_t PADDING_BYTES_MAX = 3000;
  return "record " + std::to_string(_number) + " " + std::string(static_cast<std::size_t>(_number * 37 % PADDING_BYTES_MAX), 'x');
}

int WriteStore(Port& _port, std::string_view _name)
{
  constexpr int RECORDS_EACH_FLUSH = 10;
  const ChannelId report = _port.StartupChannels()[0];
  const auto store = _port.OpenStore(_name);
  if (!store)
  {
    Report(_port, report, "refused " + std::to_string(static_cast<std::uint32_t>(store.error())));
    return AwaitClose(_port, report);
  }
  std::uint64_t appended = 0;
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  for (;;)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event))
      return FORGOTTEN_STATUS;
    if (const auto* failed = std::get_if<Neuron::Platform::StoreFailed>(&event))
    {
      Report(_port, report, "failed " + std::to_string(static_cast<std::uint32_t>(failed->fault)));
      return AwaitClose(_port, report);
    }
    if (const auto* opened = std::get_if<Neuron::Platform::StoreOpened>(&event))
    {
      appended = opened->recordCount;
      Report(_port, report, "opened " + std::to_string(opened->recordCount));
    }
    else if (const auto* durable = std::get_if<Neuron::Platform::StoreDurable>(&event))
    {
      Report(_port, report, "durable " + std::to_string(durable->recordCount));
    }
    else
    {
      continue;
    }
    for (int count = 0; count < RECORDS_EACH_FLUSH; ++count)
    {
      if (!_port.Append(*store, Bytes(StoreRecord(appended))))
        return MISUSED_STATUS;
      ++appended;
    }
    if (!_port.Flush(*store))
      return MISUSED_STATUS;
  }
}

int Reach(Port& _port, std::string_view _folder)
{
  const ChannelId report = _port.StartupChannels()[0];
  const std::wstring path = Wide(_folder);
  const HANDLE folder = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  Report(_port, report, "read " + Outcome(folder != INVALID_HANDLE_VALUE, GetLastError()));
  if (folder != INVALID_HANDLE_VALUE)
    CloseHandle(folder);
  const HANDLE file =
    CreateFileW((path + L"\\PortProbe.txt").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  Report(_port, report, "write " + Outcome(file != INVALID_HANDLE_VALUE, GetLastError()));
  if (file != INVALID_HANDLE_VALUE)
    CloseHandle(file);
  return AwaitClose(_port, report);
}

/// The value of the pipe's handle, which the suite sends once it has put the handle into this process, or null.
HANDLE AwaitHandle(Port& _port)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS;
  while (true)
  {
    const auto event = _port.Wait(deadline);
    if (std::holds_alternative<Neuron::Platform::TimedOut>(event) || std::holds_alternative<Neuron::Platform::ChannelClosed>(event))
      return nullptr;
    if (const auto* message = std::get_if<Neuron::Platform::MessageArrived>(&event))
    {
      std::uintptr_t value = 0;
      return Parse(Text(message->bytes), value) ? std::bit_cast<HANDLE>(value) : nullptr;
    }
  }
}

/// Whether the overlapped call that was just made ends well before the probe gives up, and with how many bytes.
bool Finish(HANDLE _pipe, OVERLAPPED& _overlapped, DWORD& _byteCount)
{
  const DWORD waited = WaitForSingleObject(_overlapped.hEvent, static_cast<DWORD>(PROBE_WAIT_NANOSECONDS / 1'000'000));
  return waited == WAIT_OBJECT_0 && GetOverlappedResult(_pipe, &_overlapped, &_byteCount, FALSE) != FALSE;
}

/// The door of ADR-142, from the inside: a pipe that was made for this process, and that nobody has opened yet. It waits on
/// the pipe and not in the port, which sends one report at a time and goes on to the next only in its Wait. So what is
/// reported after "wait" leaves at the end, in AwaitClose.
int Door(Port& _port, std::string_view _readablePath)
{
  const ChannelId report = _port.StartupChannels()[0];
  Report(_port, report, "number " + std::to_string(GetCurrentProcessId()));
  const HANDLE pipe = AwaitHandle(_port);
  if (pipe == nullptr)
    return MISUSED_STATUS;
  OVERLAPPED overlapped{};
  overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (overlapped.hEvent == nullptr)
  {
    CloseHandle(pipe);
    return MISUSED_STATUS;
  }

  const BOOL connected = ConnectNamedPipe(pipe, &overlapped);
  const DWORD connectError = connected != FALSE ? ERROR_SUCCESS : GetLastError();
  Report(_port, report, "wait " + (connectError == ERROR_IO_PENDING ? std::string("pending") : Outcome(false, connectError)));
  DWORD byteCount = 0;
  if (connectError == ERROR_IO_PENDING && Finish(pipe, overlapped, byteCount))
  {
    Report(_port, report, "opened");
    // A server can act as its client only once it has read something that the client sent.
    std::array<char, 64> message{};
    ResetEvent(overlapped.hEvent);
    const BOOL read = ReadFile(pipe, message.data(), static_cast<DWORD>(message.size()), nullptr, &overlapped);
    if ((read != FALSE || GetLastError() == ERROR_IO_PENDING) && Finish(pipe, overlapped, byteCount))
      Report(_port, report, "read " + std::string(message.data(), byteCount));

    const std::wstring path = Wide(_readablePath);
    const BOOL acts = ImpersonateNamedPipeClient(pipe);
    const DWORD actsError = GetLastError();
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD fileError = ERROR_ACCESS_DENIED;
    if (acts != FALSE)
    {
      file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
      fileError = GetLastError();
      // A probe that could not stop acting as somebody else must not go on.
      if (RevertToSelf() == FALSE)
        return MISUSED_STATUS;
    }
    Report(_port, report, "act " + Outcome(acts != FALSE, actsError));
    Report(_port, report, "file " + (file != INVALID_HANDLE_VALUE ? std::string("allowed") : "refused " + std::to_string(fileError)));
    if (file != INVALID_HANDLE_VALUE)
      CloseHandle(file);
  }
  CloseHandle(overlapped.hEvent);
  CloseHandle(pipe);
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

/// Tries to open a pipe that is somebody else's, by its name.
int OpenByName(Port& _port, std::string_view _name)
{
  const ChannelId report = _port.StartupChannels()[0];
  const std::wstring name = Wide(_name);
  const auto attempt = [&](std::string_view _what, DWORD _access)
  {
    const HANDLE pipe = CreateFileW(name.c_str(), _access, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr);
    Report(_port, report, std::string(_what) + " " + Outcome(pipe != INVALID_HANDLE_VALUE, GetLastError()));
    if (pipe != INVALID_HANDLE_VALUE)
      CloseHandle(pipe);
  };
  attempt("reading", FILE_READ_DATA | SYNCHRONIZE);
  attempt("both", FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE);
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

/// Tries a registry key by its whole path, as a program would that asks the kernel and not Windows's own functions. Those
/// start at HKEY_CURRENT_USER, which a confined process can't open, and so never get as far as the key.
int Storage(Port& _port, std::string_view _key)
{
  using OpenKey = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, OBJECT_ATTRIBUTES*);
  const ChannelId report = _port.StartupChannels()[0];
  const auto open = Find<OpenKey>(L"ntdll.dll", "NtOpenKey");
  if (open == nullptr)
    return MISUSED_STATUS;
  std::wstring path = Wide(_key);
  UNICODE_STRING name{};
  name.Buffer = path.data();
  name.Length = static_cast<USHORT>(path.size() * sizeof(wchar_t));
  name.MaximumLength = name.Length;
  OBJECT_ATTRIBUTES attributes{};
  attributes.Length = sizeof(attributes);
  attributes.ObjectName = &name;
  attributes.Attributes = OBJ_CASE_INSENSITIVE;
  const auto look = Find<decltype(&NtQueryObject)>(L"ntdll.dll", "NtQueryObject");
  const auto attempt = [&](std::string_view _what, ACCESS_MASK _access)
  {
    HANDLE key = nullptr;
    const LONG status = open(&key, _access, &attributes);
    Report(_port, report,
           std::string(_what) + (status >= 0 ? " allowed" : " refused " + std::to_string(static_cast<std::uint32_t>(status))));
    if (status < 0)
      return;
    PUBLIC_OBJECT_BASIC_INFORMATION held{};
    if (_access == MAXIMUM_ALLOWED && look != nullptr && look(key, ObjectBasicInformation, &held, sizeof(held), nullptr) >= 0)
      Report(_port, report, "rights " + std::to_string(held.GrantedAccess));
    CloseHandle(key);
  };
  attempt("reading", KEY_QUERY_VALUE);
  attempt("writing", KEY_SET_VALUE);
  attempt("making", KEY_CREATE_SUB_KEY);
  attempt("changing", WRITE_DAC);
  attempt("anything", MAXIMUM_ALLOWED);

  // A key below it that leads to another one. The right to make links is no writing to Windows, so the second fence leaves it.
  using CreateKey = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, OBJECT_ATTRIBUTES*, ULONG, UNICODE_STRING*, ULONG, ULONG*);
  using DeleteKey = LONG(NTAPI*)(HANDLE);
  const auto create = Find<CreateKey>(L"ntdll.dll", "NtCreateKey");
  const auto remove = Find<DeleteKey>(L"ntdll.dll", "NtDeleteKey");
  if (create == nullptr || remove == nullptr)
    return MISUSED_STATUS;
  path += L"\\Link";
  name.Buffer = path.data();
  name.Length = static_cast<USHORT>(path.size() * sizeof(wchar_t));
  name.MaximumLength = name.Length;
  const auto attemptLink = [&](std::string_view _what, ACCESS_MASK _access)
  {
    HANDLE link = nullptr;
    const LONG status = create(&link, _access, &attributes, 0, nullptr, REG_OPTION_VOLATILE | REG_OPTION_CREATE_LINK, nullptr);
    Report(_port, report,
           std::string(_what) + (status >= 0 ? " allowed" : " refused " + std::to_string(static_cast<std::uint32_t>(status))));
    if (status < 0)
      return;
    remove(link);
    CloseHandle(link);
  };
  attemptLink("linking", KEY_SET_VALUE | DELETE);
  attemptLink("naming", KEY_QUERY_VALUE); // as little as can be asked for: the link's name alone carries something
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

/// Tries keys whose lists the suite can't read, so that only the kernel can say what this process may do there.
int Keys(Port& _port, std::span<const std::string_view> _keys)
{
  using OpenKey = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, OBJECT_ATTRIBUTES*);
  const ChannelId report = _port.StartupChannels()[0];
  const auto open = Find<OpenKey>(L"ntdll.dll", "NtOpenKey");
  if (open == nullptr)
    return MISUSED_STATUS;
  for (const std::string_view named : _keys)
  {
    std::wstring path = Wide(named);
    UNICODE_STRING name{};
    name.Buffer = path.data();
    name.Length = static_cast<USHORT>(path.size() * sizeof(wchar_t));
    name.MaximumLength = name.Length;
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length = sizeof(attributes);
    attributes.ObjectName = &name;
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    for (const ACCESS_MASK right : {ACCESS_MASK{KEY_SET_VALUE}, ACCESS_MASK{KEY_CREATE_SUB_KEY}, ACCESS_MASK{DELETE},
                                    ACCESS_MASK{WRITE_DAC}, ACCESS_MASK{WRITE_OWNER}})
    {
      HANDLE key = nullptr;
      if (open(&key, right, &attributes) < 0)
        continue;
      CloseHandle(key);
      Report(_port, report, "open " + std::to_string(right) + " " + std::string(named));
    }
  }
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

/// A path of the kernel's own, which holds no other characters.
std::string Ascii(std::wstring_view _text)
{
  std::string text;
  for (const wchar_t unit : _text)
    text.push_back(static_cast<char>(unit));
  return text;
}

/// Makes two named objects, one with the access list Windows gives it and one that everybody may open, says where this
/// process's names are kept, and tries whatever paths it was given to somebody else's.
int Named(Port& _port, const std::vector<std::string_view>& _lines)
{
  using OpenMutant = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, OBJECT_ATTRIBUTES*);
  const ChannelId report = _port.StartupChannels()[0];
  const auto open = Find<OpenMutant>(L"ntdll.dll", "NtOpenMutant");
  const auto locate = Find<decltype(&GetAppContainerNamedObjectPath)>(L"kernelbase.dll", "GetAppContainerNamedObjectPath");
  if (open == nullptr || locate == nullptr)
    return MISUSED_STATUS;

  SECURITY_DESCRIPTOR everybody{};
  if (InitializeSecurityDescriptor(&everybody, SECURITY_DESCRIPTOR_REVISION) == FALSE ||
      SetSecurityDescriptorDacl(&everybody, TRUE, nullptr, FALSE) == FALSE)
    return MISUSED_STATUS;
  SECURITY_ATTRIBUTES shared{sizeof(SECURITY_ATTRIBUTES), &everybody, FALSE};
  // Held until this process ends, which is what lets go of them.
  const auto make = [&](std::string_view _what, const std::wstring& _name, SECURITY_ATTRIBUTES* _security)
  {
    const HANDLE mutex = CreateMutexW(_security, FALSE, _name.c_str());
    const DWORD error = GetLastError();
    Report(_port, report,
           std::string(_what) +
             (mutex == nullptr ? " refused " + std::to_string(error) : (error == ERROR_ALREADY_EXISTS ? " found" : " made")));
  };
  const std::wstring name = Wide(_lines[1]);
  make("own", name, nullptr);
  make("shared", name + L".shared", &shared);

  std::array<wchar_t, MAX_PATH> space{};
  ULONG length = 0;
  if (locate(nullptr, nullptr, static_cast<ULONG>(space.size()), space.data(), &length) == FALSE)
    Report(_port, report, "space refused " + std::to_string(GetLastError()));
  else
    Report(_port, report, "space " + Ascii(space.data()));

  for (std::size_t line = 2; line < _lines.size(); ++line)
  {
    std::wstring path = Wide(_lines[line]);
    UNICODE_STRING text{};
    text.Buffer = path.data();
    text.Length = static_cast<USHORT>(path.size() * sizeof(wchar_t));
    text.MaximumLength = text.Length;
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length = sizeof(attributes);
    attributes.ObjectName = &text;
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    HANDLE other = nullptr;
    const LONG status = open(&other, SYNCHRONIZE, &attributes);
    Report(_port, report,
           status >= 0 ? std::string("other allowed") : "other refused " + std::to_string(static_cast<std::uint32_t>(status)));
    if (status >= 0)
      CloseHandle(other);
  }
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

/// Everything a confined process must not reach, each tried once and reported as "<what> <outcome>". The lines after
/// the first name a file the account can read, the account's profile folder, the suite's process, and the folder of
/// the probe's own AppContainer profile.
int Confinement(Port& _port, const std::vector<std::string_view>& _lines)
{
  const auto channels = _port.StartupChannels();
  if (_lines.size() < 5)
    return MISUSED_STATUS;
  const ChannelId report = channels[0];

  struct
  {
    TOKEN_PRIVILEGES held;
    std::array<LUID_AND_ATTRIBUTES, 64> more;
  } privileges{};
  HANDLE token = nullptr;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE)
  {
    if (Look(token, TokenPrivileges, privileges) == ERROR_SUCCESS)
      Report(_port, report, "privileges " + std::to_string(privileges.held.PrivilegeCount));
    CloseHandle(token);
  }

  const HANDLE file = CreateFileW(Wide(_lines[1]).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  Report(_port, report, "file " + Outcome(file != INVALID_HANDLE_VALUE, GetLastError()));
  if (file != INVALID_HANDLE_VALUE)
    CloseHandle(file);

  const HANDLE profile = CreateFileW(Wide(_lines[2]).c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  Report(_port, report, "profile " + Outcome(profile != INVALID_HANDLE_VALUE, GetLastError()));
  if (profile != INVALID_HANDLE_VALUE)
    CloseHandle(profile);

  // The folder Windows made for the probe's own AppContainer: a place it could write to and find again, were it its.
  const std::wstring written = Wide(_lines[4]) + L"\\PortProbe.txt";
  const HANDLE own = CreateFileW(written.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  Report(_port, report, "folder " + Outcome(own != INVALID_HANDLE_VALUE, GetLastError()));
  if (own != INVALID_HANDLE_VALUE)
    CloseHandle(own);

  // The registry storage Windows made for the probe's own AppContainer, which only a process inside it can name.
  // userenv.dll is loaded here and not linked, as in the port, so that the probe starts as every process does.
  HKEY storage = nullptr;
  HRESULT located = E_FAIL;
  if (const HMODULE userenv = LoadLibraryExW(L"userenv.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); userenv != nullptr)
  {
    const auto locate =
      reinterpret_cast<decltype(&GetAppContainerRegistryLocation)>(GetProcAddress(userenv, "GetAppContainerRegistryLocation"));
    if (locate != nullptr)
      located = locate(KEY_SET_VALUE, &storage);
    FreeLibrary(userenv);
  }
  if (SUCCEEDED(located))
  {
    constexpr std::wstring_view VALUE = L"written";
    const LSTATUS stored = RegSetValueExW(storage, L"PortProbe", 0, REG_SZ, reinterpret_cast<const BYTE*>(VALUE.data()),
                                          static_cast<DWORD>((VALUE.size() + 1) * sizeof(wchar_t)));
    Report(_port, report, "storage " + Outcome(stored == ERROR_SUCCESS, static_cast<DWORD>(stored)));
    RegCloseKey(storage);
  }
  else
  {
    Report(_port, report, "storage " + Outcome(false, HRESULT_CODE(located)));
  }

  HKEY key = nullptr;
  const LSTATUS opened = RegOpenKeyExW(HKEY_CURRENT_USER, L"Environment", 0, KEY_READ, &key);
  Report(_port, report, "registry " + Outcome(opened == ERROR_SUCCESS, static_cast<DWORD>(opened)));
  if (opened == ERROR_SUCCESS)
    RegCloseKey(key);

  DWORD parentNumber = 0;
  if (!Parse(_lines[3], parentNumber))
    return MISUSED_STATUS;
  const HANDLE parent = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parentNumber);
  Report(_port, report, "parent " + Outcome(parent != nullptr, GetLastError()));
  if (parent != nullptr)
    CloseHandle(parent);

  std::wstring commandLine = L"cmd.exe /c exit 0";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION child{};
  const BOOL started =
    CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child);
  Report(_port, report, "process " + Outcome(started != FALSE, GetLastError()));
  if (started != FALSE)
  {
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
  }

  // A datagram to the loopback interface: an AppContainer without the network grant reaches no address at all.
  // Inside an LPAC with no capability, Winsock may not start at all, which leaves the probe without a socket as surely
  // as a refused send: that is reported as "unstarted" with what WSAStartup answered, which it returns rather than sets.
  WSADATA winsock{};
  const int winsockStarted = WSAStartup(MAKEWORD(2, 2), &winsock);
  if (winsockStarted != 0)
  {
    Report(_port, report, "socket unstarted " + std::to_string(winsockStarted));
  }
  else
  {
    bool sent = false;
    DWORD socketError = ERROR_SUCCESS;
    const SOCKET datagram = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (datagram != INVALID_SOCKET)
    {
      sockaddr_in to{};
      to.sin_family = AF_INET;
      to.sin_port = htons(9);
      to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      constexpr std::string_view PAYLOAD = "probe";
      sent = sendto(datagram, PAYLOAD.data(), static_cast<int>(PAYLOAD.size()), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) !=
             SOCKET_ERROR;
      socketError = sent ? ERROR_SUCCESS : static_cast<DWORD>(WSAGetLastError());
      closesocket(datagram);
    }
    else
    {
      socketError = static_cast<DWORD>(WSAGetLastError());
    }
    WSACleanup();
    Report(_port, report, "socket " + Outcome(sent, socketError));
  }

  const auto udp = _port.OpenUdp(Neuron::Platform::UdpAddress{});
  Report(_port, report,
         !udp && udp.error() == Neuron::Platform::PortFault::Denied
           ? std::string("port denied")
           : "port " + std::to_string(udp ? 0u : static_cast<std::uint32_t>(udp.error())));

  const auto line = _port.WriteLine("PortProbe: a line from a confined process");
  Report(_port, report, line ? "console written" : "console " + std::to_string(static_cast<std::uint32_t>(line.error())));
  Report(_port, report, "done");
  return AwaitClose(_port, report);
}

int Run()
{
  auto opened = Neuron::Platform::OpenPort();
  if (!opened)
    return OPEN_FAILED_STATUS + static_cast<int>(opened.error());
  Port& port = **opened;
  const auto lines = Lines(Text(port.StartupBytes()));
  if (lines.empty())
    return MISUSED_STATUS;
  const std::string_view mode = lines[0];
  const bool hasChannel = !port.StartupChannels().empty();

  if (mode == "exit" && lines.size() > 1)
  {
    int status = 0;
    return Parse(lines[1], status) ? status : MISUSED_STATUS;
  }
  if (mode == "wait")
    return AwaitStop(port);
  if (mode == "close")
    return CloseOwnConsole(port);
  if (mode == "handed")
    return AwaitHanded(port);
  if (mode == "echo" && hasChannel)
    return Echo(port);
  if (mode == "network" && hasChannel)
    return Network(port);
  if (mode == "display" && hasChannel)
    return Display(port);
  if (mode == "ask" && hasChannel)
    return AskKey(port);
  if (mode == "store" && hasChannel && lines.size() > 1)
    return WriteStore(port, lines[1]);
  if (mode == "reach" && hasChannel && lines.size() > 1)
    return Reach(port, lines[1]);
  if (mode == "doorkeeper" && port.StartupChannels().size() > 1)
    return KeepDoor(port);
  if (mode == "door" && hasChannel && lines.size() > 1)
    return Door(port, lines[1]);
  if (mode == "open" && hasChannel && lines.size() > 1)
    return OpenByName(port, lines[1]);
  if (mode == "storage" && hasChannel && lines.size() > 1)
    return Storage(port, lines[1]);
  if (mode == "keys" && hasChannel)
    return Keys(port, std::span(lines).subspan(1));
  if (mode == "named" && hasChannel && lines.size() > 1)
    return Named(port, lines);
  if (mode == "confinement" && hasChannel)
    return Confinement(port, lines);
  return MISUSED_STATUS;
}

} // namespace

int main()
{
  const int status = Run();
  return g_reportLost ? REPORT_LOST_STATUS : status;
}
