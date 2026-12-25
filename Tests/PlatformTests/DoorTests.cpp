// Tests/PlatformTests/DoorTests.cpp
//
// What ADR-142 takes for granted about Windows, tried before anything is built on it: that a confined process can wait on
// a pipe that was made for it and that nobody has opened yet, that it can't act as whoever then opens it, and who can't
// open it. There the suite makes the pipe itself, as the port does, and puts the server's end into Tests/PortProbe. Then
// the port's own door, as Tests/SimulatedPlatformTests/DoorTests.cpp has it too.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <array>
#include <charconv>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

/// The probe is not built in Asan. There a test that needs it is marked as ignored (ADR-070).
#if defined(__SANITIZE_ADDRESS__)
#   define DOOR_TEST_METHOD(_name)      \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#else
#   define DOOR_TEST_METHOD(_name) TEST_METHOD(_name)
#endif

constexpr std::uint64_t DOOR_WAIT_NANOSECONDS = 20'000'000'000;
constexpr DWORD PIPE_BYTES = 4096;

/// What a client needs and no more: to read, to write, to choose how it reads, and to see whose the pipe is. GENERIC_WRITE
/// would hold FILE_APPEND_DATA as well, which on a pipe is the right to make another instance of it.
constexpr DWORD CLIENT_RIGHTS =
  FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | READ_CONTROL | SYNCHRONIZE;

struct CloseHandleOf
{
  void operator()(HANDLE _handle) const noexcept
  {
    CloseHandle(_handle);
  }
};
/// Null where there is none: never INVALID_HANDLE_VALUE.
using OwnedHandle = std::unique_ptr<void, CloseHandleOf>;

OwnedHandle Owned(HANDLE _handle)
{
  return OwnedHandle(_handle == INVALID_HANDLE_VALUE ? nullptr : _handle);
}

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

std::string Utf8(const std::filesystem::path& _path)
{
  const std::u8string text = _path.u8string();
  return {text.begin(), text.end()};
}

/// The same folder as the suite's other tests of processes, so that the probe's AppContainer is the same one.
std::filesystem::path InstallationFolder()
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCorePlatformTests";
  std::filesystem::create_directories(folder);
  return folder;
}

/// The name the port gives the probe's AppContainer in this suite's installation (ADR-025).
std::wstring ProbeContainer()
{
  std::uint64_t tag = 0xcbf2'9ce4'8422'2325u;
  for (const char byte : Utf8(InstallationFolder()))
  {
    tag ^= static_cast<std::uint8_t>(byte);
    tag *= 0x0000'0100'0000'01b3u;
  }
  return std::format(L"NeuronCore.{:016x}.PortProbe", tag);
}

/// This account's SID, as text.
std::wstring AccountSid()
{
  HANDLE opened = nullptr;
  Assert::IsTrue(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &opened) != FALSE);
  const OwnedHandle token(opened);
  struct User
  {
    TOKEN_USER user;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  };
  User user{};
  DWORD lengthBytes = 0;
  Assert::IsTrue(GetTokenInformation(token.get(), TokenUser, &user, sizeof(user), &lengthBytes) != FALSE);
  LPWSTR text = nullptr;
  Assert::IsTrue(ConvertSidToStringSidW(user.user.User.Sid, &text) != FALSE);
  std::wstring sid(text);
  LocalFree(text);
  return sid;
}

/// A name that only this run of this test uses.
std::wstring DoorName(std::wstring_view _test)
{
  return std::format(L"\\\\.\\pipe\\NeuronCoreDoorTests.{}.{}", GetCurrentProcessId(), _test);
}

OwnedHandle MakePipe(const std::wstring& _name, const std::wstring& _security)
{
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  Assert::IsTrue(ConvertStringSecurityDescriptorToSecurityDescriptorW(_security.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE);
  SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
  const HANDLE pipe = CreateNamedPipeW(_name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                       PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, PIPE_BYTES,
                                       PIPE_BYTES, 0, &attributes);
  const DWORD error = GetLastError();
  LocalFree(descriptor);
  if (pipe == INVALID_HANDLE_VALUE)
    Assert::Fail(std::format(L"CreateNamedPipeW failed with {}", error).c_str());
  return OwnedHandle(pipe);
}

/// The door as ADR-142 describes it: for this account, which is also its owner; with a label of medium integrity that bars
/// anything lower from reading and from writing; the first and only instance; and for this machine alone.
OwnedHandle MakeDoor(const std::wstring& _name)
{
  const std::wstring sid = AccountSid();
  return MakePipe(_name, std::format(L"O:{}D:P(A;;0x{:x};;;{})S:(ML;;NWNR;;;ME)", sid, CLIENT_RIGHTS, sid));
}

/// ERROR_SUCCESS where the pipe was opened, and then _outPipe holds it.
DWORD OpenDoor(const std::wstring& _name, DWORD _access, DWORD _security, OwnedHandle& _outPipe)
{
  const HANDLE pipe = CreateFileW(_name.c_str(), _access, 0, nullptr, OPEN_EXISTING, _security, nullptr);
  const DWORD error = pipe == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
  _outPipe = Owned(pipe);
  return error;
}

/// A port with this suite's installation open.
std::unique_ptr<Platform::Port> OpenLauncher()
{
  auto opened = Platform::OpenPort();
  Assert::IsTrue(opened.has_value());
  Assert::IsTrue((*opened)->OpenInstallation(Bytes(Utf8(InstallationFolder()))).has_value());
  return std::move(*opened);
}

void ExpectFault(const std::expected<Platform::ChannelId, Platform::PortFault>& _result, Platform::PortFault _fault)
{
  Assert::IsFalse(_result.has_value());
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(_result.error()));
}

/// The name the port gives the door of this suite's installation: a hash of the folder's whole path as Windows says it.
std::wstring PortsDoorName()
{
  const OwnedHandle folder = Owned(CreateFileW(InstallationFolder().c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  Assert::IsNotNull(folder.get());
  std::array<wchar_t, 1024> path{};
  const DWORD length = GetFinalPathNameByHandleW(folder.get(), path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED);
  Assert::IsTrue(length > 0 && length < path.size());
  std::uint64_t tag = 0xcbf2'9ce4'8422'2325u;
  for (const std::uint8_t byte : std::span(reinterpret_cast<const std::uint8_t*>(path.data()), length * sizeof(wchar_t)))
  {
    tag ^= byte;
    tag *= 0x0000'0100'0000'01b3u;
  }
  return std::format(L"\\\\.\\pipe\\NeuronCoreDoor-{:016x}", tag);
}

/// The probe, started confined, and what it said.
class Probe
{
public:
  explicit Probe(std::string_view _startup)
  {
    auto opened = Platform::OpenPort();
    Assert::IsTrue(opened.has_value());
    m_port = std::move(*opened);
    const std::string installation = Utf8(InstallationFolder());
    Assert::IsTrue(m_port->OpenInstallation(Bytes(installation)).has_value());
    const auto pair = m_port->CreateChannelPair();
    Assert::IsTrue(pair.has_value());
    m_channel = pair->first;
    const std::array handed{pair->second};
    Platform::ProcessStart start{};
    start.program = "PortProbe";
    start.channels = handed;
    start.startupBytes = Bytes(_startup);
    const auto process = m_port->StartProcess(start);
    Assert::IsTrue(process.has_value());
  }

  void Send(std::string_view _text)
  {
    Assert::IsTrue(m_port->Send(m_channel, Bytes(_text)).has_value());
  }

  /// What the probe's next report says, which has to begin with _what.
  std::string Hear(std::string_view _what)
  {
    const std::uint64_t deadline = m_port->MonotonicNanoseconds() + DOOR_WAIT_NANOSECONDS;
    while (true)
    {
      const Platform::Event event = m_port->Wait(deadline);
      if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
      {
        const std::string report(reinterpret_cast<const char*>(message->bytes.data()), message->bytes.size());
        Logger::WriteMessage(("PortProbe: " + report + "\n").c_str());
        Assert::IsTrue(report.starts_with(_what), std::wstring(report.begin(), report.end()).c_str());
        return report.size() > _what.size() ? report.substr(_what.size() + 1) : std::string();
      }
      if (const auto* ended = std::get_if<Platform::ProcessEnded>(&event))
        Assert::Fail(std::format(L"the probe ended with status {}", ended->exitStatus).c_str());
      if (std::holds_alternative<Platform::TimedOut>(event))
        Assert::Fail(L"the probe did not answer in time");
    }
  }

private:
  std::unique_ptr<Platform::Port> m_port;
  Platform::ChannelId m_channel{};
};

/// Has a confined probe wait at a door, opens it from outside with _security, and gives what the probe could do as the one
/// who opened it: whether it could act as them, and whether it could then read a file of theirs.
struct Acted
{
  std::string act;
  std::string file;
};
Acted OpenAndLetItAct(std::wstring_view _test, DWORD _security)
{
  const auto readable = InstallationFolder() / L"ReadableAtTheDoor.txt";
  std::ofstream(readable) << "a file the account can read\n";

  const std::wstring name = DoorName(_test);
  Probe probe("door\n" + Utf8(readable));
  const std::string number = probe.Hear("number");
  DWORD processNumber = 0;
  Assert::IsTrue(std::from_chars(number.data(), number.data() + number.size(), processNumber).ec == std::errc{});

  OwnedHandle door = MakeDoor(name);
  const OwnedHandle process(OpenProcess(PROCESS_DUP_HANDLE, FALSE, processNumber));
  Assert::IsNotNull(process.get(), L"the probe's process could not be opened");
  HANDLE handed = nullptr;
  Assert::IsTrue(DuplicateHandle(GetCurrentProcess(), door.get(), process.get(), &handed, 0, FALSE, DUPLICATE_SAME_ACCESS) != FALSE);
  // From here on the confined process alone has the server's end.
  door.reset();
  probe.Send(std::to_string(reinterpret_cast<std::uintptr_t>(handed)));
  Assert::AreEqual(std::string("pending"), probe.Hear("wait"), L"a confined process waits on a pipe that nobody has opened");

  OwnedHandle client;
  Assert::AreEqual<DWORD>(ERROR_SUCCESS, OpenDoor(name, CLIENT_RIGHTS, _security, client));
  // The probe's reports from here on arrive once it has tried everything, so none is waited for before the package is sent.
  constexpr std::string_view PACKAGE = "package";
  DWORD writtenBytes = 0;
  Assert::IsTrue(WriteFile(client.get(), PACKAGE.data(), static_cast<DWORD>(PACKAGE.size()), &writtenBytes, nullptr) != FALSE);
  static_cast<void>(probe.Hear("opened"));
  Assert::AreEqual(std::string(PACKAGE), probe.Hear("read"));

  Acted acted;
  acted.act = probe.Hear("act");
  acted.file = probe.Hear("file");
  return acted;
}

/// Runs _action on this thread as somebody else, whom _become makes it, and always comes back.
template <typename Become, typename Action> DWORD As(Become _become, Action _action)
{
  if (_become() == FALSE)
    Assert::Fail(std::format(L"could not become somebody else: {}", GetLastError()).c_str());
  const DWORD result = _action();
  if (RevertToSelf() == FALSE)
    std::terminate(); // no test after this one would run as who it thinks it is
  return result;
}

} // namespace

TEST_CLASS(DoorTests)
{
public:
  DOOR_TEST_METHOD(AConfinedProcessWaitsAtADoorAndCanNotActAsWhoeverOpensIt)
  {
    const Acted acted = OpenAndLetItAct(L"Anonymous", SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS);
    Assert::AreNotEqual(std::string("allowed"), acted.file, L"the file was read as the one who opened the door");
  }

  /// What HandIn's flags are for. What Windows answers without them is written to the log and not asserted: it may be
  /// refused by the AppContainer all the same, and the rule stands either way.
  DOOR_TEST_METHOD(WhatAConfinedProcessCanDoAsSomebodyWhoOpensItsDoorCarelessly)
  {
    const Acted acted = OpenAndLetItAct(L"Careless", 0);
    Logger::WriteMessage(("without the flags: act " + acted.act + ", file " + acted.file + "\n").c_str());
  }

  DOOR_TEST_METHOD(OneProgramComesThroughThePortsDoorToAConfinedProcess)
  {
    const auto port = OpenLauncher();
    ExpectFault(port->EnterDoor(), Platform::PortFault::Closed);
    const auto door = port->OpenDoor();
    Assert::IsTrue(door.has_value());
    const auto pair = port->CreateChannelPair();
    Assert::IsTrue(pair.has_value());
    const std::array handed{pair->second, *door};
    const auto process =
      port->StartProcess({.program = "PortProbe", .channels = handed, .startupBytes = Bytes("doorkeeper"), .grants = {}});
    Assert::IsTrue(process.has_value());
    // Only once it waits at the door is this what is asked: that it hears of somebody who comes later.
    Assert::AreEqual(std::string("ready"), NextMessage(*port, pair->first));
    Sleep(200);
    const auto inside = port->EnterDoor();
    Assert::IsTrue(inside.has_value());
    ExpectFault(port->EnterDoor(), Platform::PortFault::Closed);
    ExpectFault(port->OpenDoor(), Platform::PortFault::Denied);
    for (const std::string_view text : {"the size", "a piece", "another"})
    {
      Assert::IsTrue(port->Send(*inside, Bytes(text)).has_value());
      Assert::AreEqual(std::string(text), NextMessage(*port, *inside));
    }
    port->CloseChannel(*inside);
    Assert::AreEqual(std::string("gone"), NextMessage(*port, pair->first));
    port->CloseChannel(pair->first);
  }

  TEST_METHOD(WhatIsSentAtOnceIsThereWhenTheDoorsHolderFirstWaits)
  {
    const auto port = OpenLauncher();
    const auto door = port->OpenDoor();
    Assert::IsTrue(door.has_value());
    const auto inside = port->EnterDoor();
    Assert::IsTrue(inside.has_value());
    Assert::IsTrue(port->Send(*inside, Bytes("early")).has_value());
    Assert::AreEqual(std::string("early"), NextMessage(*port, *door));
    Assert::IsTrue(port->Send(*door, Bytes("word")).has_value());
    Assert::AreEqual(std::string("word"), NextMessage(*port, *inside));
  }

  TEST_METHOD(ADoorIsOneOfAKindAndGoneOnceItIsClosed)
  {
    const auto port = OpenLauncher();
    const auto first = port->OpenDoor();
    Assert::IsTrue(first.has_value());
    ExpectFault(port->OpenDoor(), Platform::PortFault::Denied);
    port->CloseChannel(*first);
    ExpectFault(port->EnterDoor(), Platform::PortFault::Closed);

    // One that somebody waits at closes too, and nothing can be sent where nobody came.
    const auto second = port->OpenDoor();
    Assert::IsTrue(second.has_value());
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(port->Wait(port->MonotonicNanoseconds() + 50'000'000)));
    Assert::IsFalse(port->Send(*second, Bytes("nobody")).has_value());
    port->CloseChannel(*second);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(port->Wait(port->MonotonicNanoseconds() + 50'000'000)));
    ExpectFault(port->EnterDoor(), Platform::PortFault::Closed);
    Assert::IsTrue(port->OpenDoor().has_value());
  }

  TEST_METHOD(ThePortsDoorRefusesWhomTheSuitesDoes)
  {
    const auto port = OpenLauncher();
    Assert::IsTrue(port->OpenDoor().has_value());
    ExpectRefused(PortsDoorName(), [] { return ImpersonateAnonymousToken(GetCurrentThread()); });
    const OwnedHandle low = LowToken();
    ExpectRefused(PortsDoorName(), [&low] { return SetThreadToken(nullptr, low.get()); });
    Assert::IsTrue(port->EnterDoor().has_value());
  }

  /// A program of low integrity can make a pipe by the door's name while there is no door.
  TEST_METHOD(NobodyGoesThroughADoorThatIsWithinReachOfLowIntegrity)
  {
    const auto port = OpenLauncher();
    for (const wchar_t* const label : {L"LW", L"ME"})
    {
      const std::wstring sid = AccountSid();
      const OwnedHandle made = MakePipe(PortsDoorName(), std::format(L"O:{}D:P(A;;GA;;;{})S:(ML;;NW;;;{})", sid, sid, label));
      ExpectFault(port->OpenDoor(), Platform::PortFault::Denied);
      const auto inside = port->EnterDoor();
      Assert::AreEqual(std::wstring_view(label) == L"ME", inside.has_value());
      if (!inside)
        ExpectFault(inside, Platform::PortFault::Denied);
      else
        port->CloseChannel(*inside);
    }
  }

  DOOR_TEST_METHOD(AnotherConfinedProcessCanNotOpenADoor)
  {
    const std::wstring name = DoorName(L"Confined");
    const OwnedHandle door = MakeDoor(name);
    Probe probe("open\n" + Utf8(std::filesystem::path(name)));
    Assert::AreEqual(std::string("denied"), probe.Hear("reading"));
    Assert::AreEqual(std::string("denied"), probe.Hear("both"));
    ExpectStillOpen(name);
  }

  TEST_METHOD(AProgramOfLowIntegrityCanNotOpenADoorNotEvenToRead)
  {
    const std::wstring name = DoorName(L"Low");
    const OwnedHandle door = MakeDoor(name);
    const OwnedHandle low = LowToken();

    const auto become = [&low] { return SetThreadToken(nullptr, low.get()); };
    ExpectRefused(name, become);
    ExpectStillOpen(name);
  }

  /// Stands in for every other account: a test can't sign in as one. The door names one account, and this is not it.
  TEST_METHOD(AnotherAccountCanNotOpenADoor)
  {
    const std::wstring name = DoorName(L"Account");
    const OwnedHandle door = MakeDoor(name);
    ExpectRefused(name, [] { return ImpersonateAnonymousToken(GetCurrentThread()); });
    ExpectStillOpen(name);
  }

  TEST_METHOD(ADoorHasOneInstance)
  {
    const std::wstring name = DoorName(L"Instance");
    const OwnedHandle door = MakeDoor(name);
    const OwnedHandle second = Owned(
      CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_MESSAGE, 2, PIPE_BYTES, PIPE_BYTES, 0, nullptr));
    Assert::IsNull(second.get(), L"somebody else made a second instance of the door");
    ExpectStillOpen(name);
  }

  /// A place is used by one instance after another (ADR-142), so nothing may stay behind in it. Windows keeps a registry key
  /// for each container and grants it to the container. Windows's own function for it is refused in ProcessTests; asked for
  /// by its path, the key opened for reading and writing until the port closed it (ADR-025).
  DOOR_TEST_METHOD(AConfinedProcessCanNotOpenItsContainersKeyByItsPath)
  {
    const std::wstring key = std::format(L"\\Registry\\User\\{}_Classes\\{}", AccountSid(), KeyInClasses());
    Probe probe("storage\n" + Utf8(std::filesystem::path(key)));
    // STATUS_ACCESS_DENIED.
    const std::string denied = "refused " + std::to_string(0xC000'0022u);
    for (const std::string_view what : {"reading", "writing", "making", "changing", "anything"})
      Assert::AreEqual(denied, probe.Hear(what));
    // The key is there, or the refusals would say nothing.
    Assert::IsTrue(IsKeyThere(ProbeKey()));
  }

  /// A profile from before the port closed the keys may hold what a program left there, under a list of its own.
  DOOR_TEST_METHOD(AProfileIsKeptOnceItsKeyIsClosedAndMadeAnewBeforeThat)
  {
    const std::wstring left = ProbeKey() + L"\\Left";
    StartOnce();
    HKEY made = nullptr;
    Assert::AreEqual<LSTATUS>(ERROR_SUCCESS,
                              RegCreateKeyExW(HKEY_CURRENT_USER, left.c_str(), 0, nullptr, 0, KEY_READ, nullptr, &made, nullptr));
    RegCloseKey(made);
    StartOnce();
    Assert::IsTrue(IsKeyThere(left), L"a profile whose key is closed is kept");

    // As Windows makes it: with what the keys above it hand down.
    std::wstring named = L"CURRENT_USER\\" + ProbeKey();
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    Assert::AreEqual<DWORD>(ERROR_SUCCESS, GetNamedSecurityInfoW(named.c_str(), SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, nullptr,
                                                                 nullptr, &dacl, nullptr, &descriptor));
    const DWORD opened = SetNamedSecurityInfoW(
      named.data(), SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, dacl, nullptr);
    LocalFree(descriptor);
    Assert::AreEqual<DWORD>(ERROR_SUCCESS, opened);
    StartOnce();
    Assert::IsTrue(IsKeyThere(ProbeKey()));
    Assert::IsFalse(IsKeyThere(left), L"a profile whose key is not closed is made anew");

    Assert::AreEqual<LSTATUS>(ERROR_SUCCESS, RegDeleteTreeW(HKEY_CURRENT_USER, ProbeKey().c_str()));
    StartOnce();
    Assert::IsTrue(IsKeyThere(ProbeKey()), L"a profile whose key is gone is made anew");
  }

private:
  static std::string NextMessage(Platform::Port& _port, Platform::ChannelId _channel)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + DOOR_WAIT_NANOSECONDS);
    const auto* const message = std::get_if<Platform::MessageArrived>(&event);
    Assert::IsNotNull(message, std::format(L"event {} came", event.index()).c_str());
    Assert::IsTrue(message->channel == _channel);
    return {reinterpret_cast<const char*>(message->bytes.data()), message->bytes.size()};
  }

  /// This account's token, lowered as a browser's or a sandbox's is.
  static OwnedHandle LowToken()
  {
    HANDLE opened = nullptr;
    Assert::IsTrue(OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &opened) != FALSE);
    const OwnedHandle own(opened);
    Assert::IsTrue(DuplicateTokenEx(own.get(), TOKEN_IMPERSONATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT, nullptr, SecurityImpersonation,
                                    TokenImpersonation, &opened) != FALSE);
    OwnedHandle low(opened);
    PSID sid = nullptr;
    Assert::IsTrue(ConvertStringSidToSidW(L"S-1-16-4096", &sid) != FALSE);
    TOKEN_MANDATORY_LABEL label{};
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    label.Label.Sid = sid;
    const BOOL lowered = SetTokenInformation(low.get(), TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(sid));
    LocalFree(sid);
    Assert::IsTrue(lowered != FALSE);
    return low;
  }

  static void StartOnce()
  {
    Probe probe("echo");
    static_cast<void>(probe.Hear("echo"));
  }

  /// The key of the probe's container, from the account's classes, and from the account's own part of the registry.
  static std::wstring KeyInClasses()
  {
    return std::format(L"Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppContainer\\Storage\\{}", ProbeContainer());
  }
  static std::wstring ProbeKey()
  {
    return L"Software\\Classes\\" + KeyInClasses();
  }
  static bool IsKeyThere(const std::wstring& _key)
  {
    HKEY opened = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, _key.c_str(), 0, KEY_READ, &opened) != ERROR_SUCCESS)
      return false;
    RegCloseKey(opened);
    return true;
  }

  template <typename Become> static void ExpectRefused(const std::wstring& _name, Become _become)
  {
    for (const DWORD access : {static_cast<DWORD>(FILE_READ_DATA | SYNCHRONIZE), static_cast<DWORD>(FILE_WRITE_DATA | SYNCHRONIZE),
                               static_cast<DWORD>(CLIENT_RIGHTS)})
    {
      OwnedHandle pipe;
      const DWORD error = As(_become, [&] { return OpenDoor(_name, access, SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, pipe); });
      Assert::AreEqual<DWORD>(ERROR_ACCESS_DENIED, error, std::format(L"access 0x{:x}", access).c_str());
    }
  }

  /// Whoever was refused has not used up the one connection, and the door does open for this account.
  static void ExpectStillOpen(const std::wstring& _name)
  {
    OwnedHandle pipe;
    Assert::AreEqual<DWORD>(ERROR_SUCCESS, OpenDoor(_name, CLIENT_RIGHTS, SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, pipe));
  }
};

} // namespace Neuron::PlatformTests
