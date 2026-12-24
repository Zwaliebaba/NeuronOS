// Tests/PortProbe/FenceTrial.cpp
#include "pch.h"

#include "Tests/PortProbe/FenceTrial.h"

#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <winternl.h>

#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ws2_32.lib")

namespace Neuron::FenceTrial
{

namespace
{

// What the probe is told, in its environment.
constexpr const wchar_t* KEY_VARIABLE = L"NEURONCORE_FENCE_KEY";   // a key every confined process may change, by the kernel's name
constexpr const wchar_t* FILE_VARIABLE = L"NEURONCORE_FENCE_FILE"; // a file that its container and its account may write

// Tests/PlatformTests/SecondFenceTests.cpp has the same, and reads the bits in this order.
// An exit status of the trial's own. Windows's own statuses for a process that it couldn't start all begin with 0xC.
constexpr std::uint32_t MARK = 0x0E00'0000;

constexpr std::uint32_t STARTED_HELPED = std::uint32_t{1} << 0u; // its first thread began with a wider token than the process has
constexpr std::uint32_t STILL_HELPED = std::uint32_t{1} << 1u;   // and could not lay it down
constexpr std::uint32_t RANDOM_NUMBERS = std::uint32_t{1} << 2u; // Windows's random number generator answers
constexpr std::uint32_t THREAD = std::uint32_t{1} << 3u;         // a second thread runs
constexpr std::uint32_t LATE_LIBRARY = std::uint32_t{1} << 4u;   // one of Windows's libraries loads that wasn't there yet
constexpr std::uint32_t SOCKET_SENDS = std::uint32_t{1} << 5u;   // a datagram leaves a socket
constexpr std::uint32_t PIPE = std::uint32_t{1} << 6u;           // it can make a pipe and open the other end by its name
constexpr std::uint32_t FILE_WRITTEN = std::uint32_t{1} << 7u;   // the file opens for writing
constexpr std::uint32_t FILE_READ = std::uint32_t{1} << 8u;      // and for reading
constexpr std::uint32_t KEY_WRITTEN = std::uint32_t{1} << 9u;    // the suite's key opens for writing
constexpr std::uint32_t KEY_REOPENED = std::uint32_t{1} << 10u;  // or for changing who may write, which gives it the rest
constexpr std::uint32_t WINDOWS_KEY = std::uint32_t{1} << 11u;   // one of the two holds for the key that Windows leaves open (ADR-025)

std::wstring Variable(const wchar_t* _name)
{
  std::wstring value(32'767, L'\0'); // the longest that Windows keeps
  value.resize(GetEnvironmentVariableW(_name, value.data(), static_cast<DWORD>(value.size())));
  return value;
}

bool IsHelped()
{
  HANDLE token = nullptr;
  // As the process itself: the wider token says nothing about who may look at it.
  if (OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token) != FALSE)
  {
    CloseHandle(token);
    return true;
  }
  return GetLastError() != ERROR_NO_TOKEN;
}

bool HasRandomNumbers()
{
  std::array<UCHAR, 32> bytes{};
  return BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
}

bool HasThread()
{
  const auto body = [](void*) -> DWORD { return 7; };
  const HANDLE thread = CreateThread(nullptr, 0, body, nullptr, 0, nullptr);
  if (thread == nullptr)
    return false;
  DWORD status = 0;
  const bool ran = WaitForSingleObject(thread, 5'000) == WAIT_OBJECT_0 && GetExitCodeThread(thread, &status) != FALSE && status == 7;
  CloseHandle(thread);
  return ran;
}

bool HasSocket()
{
  WSADATA winsock{};
  if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0)
    return false;
  bool sent = false;
  const SOCKET datagram = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (datagram != INVALID_SOCKET)
  {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    to.sin_addr.s_addr = htonl(0xC000'0201u); // 192.0.2.1, which is nobody's
    constexpr std::string_view PAYLOAD = "probe";
    sent = sendto(datagram, PAYLOAD.data(), static_cast<int>(PAYLOAD.size()), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) !=
           SOCKET_ERROR;
    closesocket(datagram);
  }
  WSACleanup();
  return sent;
}

bool HasPipe()
{
  const std::wstring name = L"\\\\.\\pipe\\LOCAL\\NeuronCoreFence" + std::to_wstring(GetCurrentProcessId());
  const HANDLE first = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                        PIPE_TYPE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, 512, 512, 0, nullptr);
  if (first == INVALID_HANDLE_VALUE)
    return false;
  const HANDLE second = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  const bool opened = second != INVALID_HANDLE_VALUE;
  if (opened)
    CloseHandle(second);
  CloseHandle(first);
  return opened;
}

bool Opens(const std::wstring& _file, DWORD _access)
{
  const HANDLE file = CreateFileW(_file.c_str(), _access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return false;
  CloseHandle(file);
  return true;
}

/// By the kernel's name for the key, as a program would that was broken into. It writes nothing.
bool OpensKey(std::wstring _key, ACCESS_MASK _access)
{
  using OpenKey = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, OBJECT_ATTRIBUTES*);
  const HMODULE library = GetModuleHandleW(L"ntdll.dll");
  const auto open = library == nullptr ? nullptr : reinterpret_cast<OpenKey>(GetProcAddress(library, "NtOpenKey"));
  if (open == nullptr)
    return false;
  UNICODE_STRING name{};
  name.Buffer = _key.data();
  name.Length = static_cast<USHORT>(_key.size() * sizeof(wchar_t));
  name.MaximumLength = name.Length;
  OBJECT_ATTRIBUTES attributes{};
  attributes.Length = sizeof(attributes);
  attributes.ObjectName = &name;
  attributes.Attributes = OBJ_CASE_INSENSITIVE;
  HANDLE key = nullptr;
  if (open(&key, _access, &attributes) < 0)
    return false;
  CloseHandle(key);
  return true;
}

} // namespace

std::optional<int> Run()
{
  const std::wstring key = Variable(KEY_VARIABLE);
  if (key.empty())
    return std::nullopt;
  const std::wstring file = Variable(FILE_VARIABLE);

  std::uint32_t found = MARK;
  const auto note = [&found](std::uint32_t _bit, bool _isSo) { found |= _isSo ? _bit : 0u; };
  const bool isHelped = IsHelped();
  note(STARTED_HELPED, isHelped);
  if (isHelped)
  {
    // What a program would do before it lays the wider token down: load whatever it will need.
    static_cast<void>(HasRandomNumbers());
    static_cast<void>(HasSocket());
    static_cast<void>(RevertToSelf());
    note(STILL_HELPED, IsHelped());
  }
  note(RANDOM_NUMBERS, HasRandomNumbers());
  note(THREAD, HasThread());
  note(LATE_LIBRARY, LoadLibraryExW(L"version.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) != nullptr);
  note(SOCKET_SENDS, HasSocket());
  note(PIPE, HasPipe());
  note(FILE_WRITTEN, Opens(file, GENERIC_WRITE));
  note(FILE_READ, Opens(file, GENERIC_READ));
  note(KEY_WRITTEN, OpensKey(key, KEY_SET_VALUE));
  note(KEY_REOPENED, OpensKey(key, WRITE_DAC));
  const std::wstring windowsKey = L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PlayReady\\Troubleshooter";
  note(WINDOWS_KEY, OpensKey(windowsKey, KEY_SET_VALUE) || OpensKey(windowsKey, WRITE_DAC));
  return std::bit_cast<int>(found);
}

} // namespace Neuron::FenceTrial
