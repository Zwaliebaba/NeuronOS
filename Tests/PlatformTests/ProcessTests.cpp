// Tests/PlatformTests/ProcessTests.cpp
//
// Processes, their start-up and their confinement, through the platform contract (ADR-025). The suite's process is the
// launcher here: it names an installation, and starts Tests/PortProbe, which reports over its channel what it was
// handed and what it could reach. The probe is an application, built in Debug and Release and not in Asan, so the
// suite's Asan run skips what needs it.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"
#include "Tests/PlatformTests/RegistryReach.h"

#include <windows.h>
#include <sddl.h>
#include <winternl.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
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

/// A test that needs the probe, which Asan does not build. There it is marked as ignored, so that vstest counts it as skipped and not
/// as passed (ADR-070).
#if defined(__SANITIZE_ADDRESS__)
#   define PROBE_TEST_METHOD(_name)     \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#else
#   define PROBE_TEST_METHOD(_name) TEST_METHOD(_name)
#endif

/// A test that takes minutes and looks at the PC and not at the code. It is skipped in the same way unless the build asks for it.
#if defined(WALK_THE_DRIVE)
#   define DRIVE_TEST_METHOD(_name) PROBE_TEST_METHOD(_name)
#else
#   define DRIVE_TEST_METHOD(_name)     \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#endif

constexpr std::string_view PROBE = "PortProbe";
// Starting a process and hearing from it takes well under a second; this long is a process that will not answer.
constexpr std::uint64_t PROCESS_WAIT_NANOSECONDS = 20'000'000'000;

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

std::string Utf8(const std::filesystem::path& _path)
{
  const std::u8string text = _path.u8string();
  return {text.begin(), text.end()};
}

/// The folder this suite names as its installation: always the same one, so that the probe's AppContainer, and the
/// entry the port gives it on the probe's executable, are the same from one run to the next.
std::filesystem::path InstallationFolder()
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCorePlatformTests";
  std::filesystem::create_directories(folder);
  return folder;
}

/// The folder of the probe's AppContainer profile, under the name the port gives the probe's AppContainer in this
/// suite's installation (ADR-025).
std::filesystem::path ProbeProfileFolder()
{
  std::uint64_t tag = 0xcbf2'9ce4'8422'2325u;
  for (const char byte : Utf8(InstallationFolder()))
  {
    tag ^= static_cast<std::uint8_t>(byte);
    tag *= 0x0000'0100'0000'01b3u;
  }
  std::array<wchar_t, MAX_PATH> local{};
  const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), static_cast<DWORD>(local.size()));
  Assert::IsTrue(length > 0 && length < local.size());
  return std::filesystem::path(local.data()) / L"Packages" / std::format(L"NeuronCore.{:016x}.{}", tag, L"PortProbe") / L"AC";
}

std::unique_ptr<Platform::Port> OpenLauncher()
{
  auto opened = Platform::OpenPort();
  if (!opened)
    Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
  const std::string installation = Utf8(InstallationFolder());
  const auto named = (*opened)->OpenInstallation(Bytes(installation));
  if (!named)
    Assert::Fail(std::format(L"OpenInstallation failed with fault {}", static_cast<std::uint32_t>(named.error())).c_str());
  return std::move(*opened);
}

Platform::ChannelPair CreatePair(Platform::Port& _port)
{
  const auto pair = _port.CreateChannelPair();
  Assert::IsTrue(pair.has_value());
  return *pair;
}

Platform::ProcessId StartProbe(Platform::Port& _port, std::string_view _startup, std::span<const Platform::ChannelId> _channels,
                               bool _receivesChannels = false, bool _network = false, std::uint32_t _place = 0)
{
  Platform::ProcessStart start{};
  start.program = PROBE;
  start.channels = _channels;
  start.startupBytes = Bytes(_startup);
  start.grants.receivesChannels = _receivesChannels;
  start.grants.network = _network;
  start.place = _place;
  const auto started = _port.StartProcess(start);
  if (!started)
    Assert::Fail(std::format(L"StartProcess failed with fault {}", static_cast<std::uint32_t>(started.error())).c_str());
  return *started;
}

/// What happened while waiting: the text of each message on each channel, which channels closed, and how each
/// process ended.
struct Heard
{
  std::map<Platform::ChannelId, std::vector<std::string>> messages;
  std::vector<Platform::ChannelId> closed;
  std::map<Platform::ProcessId, std::uint32_t> ended;
};

/// Waits, recording what happens, until _done says so; fails if that takes too long.
template <typename Fn> void WaitUntil(Platform::Port& _port, Heard& _heard, Fn _done)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + PROCESS_WAIT_NANOSECONDS;
  while (!_done())
  {
    const Platform::Event event = _port.Wait(deadline);
    if (std::holds_alternative<Platform::TimedOut>(event))
      Assert::Fail(L"the process did not answer in time");
    if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
      _heard.messages[message->channel].emplace_back(reinterpret_cast<const char*>(message->bytes.data()), message->bytes.size());
    else if (const auto* closed = std::get_if<Platform::ChannelClosed>(&event))
      _heard.closed.push_back(closed->channel);
    else if (const auto* ended = std::get_if<Platform::ProcessEnded>(&event))
      _heard.ended[ended->process] = ended->exitStatus;
  }
}

void ExpectFault(const std::expected<void, Platform::PortFault>& _result, Platform::PortFault _fault)
{
  Assert::IsFalse(_result.has_value());
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(_result.error()));
}

} // namespace

TEST_CLASS(ProcessTests)
{
public:
  TEST_METHOD(AnInstallationIsAFolderNamedOnce)
  {
    auto opened = Platform::OpenPort();
    Assert::IsTrue(opened.has_value());
    Platform::Port& port = **opened;
    ExpectFault(port.OpenInstallation({}), Platform::PortFault::Invalid);
    const std::string missing = Utf8(InstallationFolder() / L"NoSuchFolder");
    ExpectFault(port.OpenInstallation(Bytes(missing)), Platform::PortFault::Invalid);
    ExpectFault(port.OpenInstallation(Bytes("not \xC3 UTF-8")), Platform::PortFault::Invalid);
    const std::string installation = Utf8(InstallationFolder());
    Assert::IsTrue(port.OpenInstallation(Bytes(installation)).has_value());
    ExpectFault(port.OpenInstallation(Bytes(installation)), Platform::PortFault::Invalid);
  }

  TEST_METHOD(AProgramIsStartedOnlyByItsNameInAnInstallation)
  {
    auto opened = Platform::OpenPort();
    Assert::IsTrue(opened.has_value());
    Platform::ProcessStart start{};
    start.program = PROBE;
    const auto beforeInstallation = (*opened)->StartProcess(start);
    Assert::IsFalse(beforeInstallation.has_value());
    Assert::IsTrue(beforeInstallation.error() == Platform::PortFault::Invalid);
    opened->reset();

    auto port = OpenLauncher();
    for (const std::string_view name : {std::string_view(""), std::string_view("Port.Probe"), std::string_view("..\\PortProbe"),
                                        std::string_view("NoSuchProgram"), std::string_view("ThirtyThreeCharactersIsOneTooMany")})
    {
      start.program = name;
      const auto refused = port->StartProcess(start);
      Assert::IsFalse(refused.has_value());
      Assert::IsTrue(refused.error() == Platform::PortFault::Invalid);
    }
  }

  PROBE_TEST_METHOD(AProcessGetsItsStartupBytesAndChannelsInOrder)
  {
    auto port = OpenLauncher();
    const auto first = CreatePair(*port);
    const auto second = CreatePair(*port);
    const std::array handed{first.second, second.second};
    const auto process = StartProbe(*port, "echo\nhello", handed);

    // The ends it was handed are its own now, and name nothing here.
    ExpectFault(port->Send(first.second, Bytes("x")), Platform::PortFault::Invalid);

    Heard heard;
    WaitUntil(*port, heard, [&] { return heard.messages[first.first].size() >= 2 && !heard.messages[second.first].empty(); });
    Assert::AreEqual(std::string("echo\nhello"), heard.messages[first.first][0]);
    Assert::AreEqual(std::string("channel 0 of 2"), heard.messages[first.first][1]);
    Assert::AreEqual(std::string("channel 1 of 2"), heard.messages[second.first][0]);

    Assert::IsTrue(port->Send(second.first, Bytes("ping")).has_value());
    WaitUntil(*port, heard, [&] { return heard.messages[second.first].size() >= 2; });
    Assert::AreEqual(std::string("ping"), heard.messages[second.first][1]);

    port->CloseChannel(first.first);
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });
    Assert::AreEqual<std::uint32_t>(0u, heard.ended[process]);
  }

  PROBE_TEST_METHOD(AProcessThatEndsSaysHow)
  {
    auto port = OpenLauncher();
    const auto process = StartProbe(*port, "exit\n7", {});
    Heard heard;
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });
    Assert::AreEqual<std::uint32_t>(7u, heard.ended[process]);
  }

  PROBE_TEST_METHOD(AStoppedProcessEndsAtOnce)
  {
    auto port = OpenLauncher();
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, "wait", handed);
    port->StopProcess(process);
    Heard heard;
    WaitUntil(*port, heard,
              [&] { return heard.ended.contains(process) && std::ranges::find(heard.closed, pair.first) != heard.closed.end(); });
  }

  PROBE_TEST_METHOD(AProgramWhoseConsoleIsClosedHasTimeToStop)
  {
    // As a person starts the launcher: not through a port, and in a console of its own, whose window is not shown.
    HMODULE suite = nullptr;
    Assert::IsTrue(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                      reinterpret_cast<LPCWSTR>(&InstallationFolder), &suite) != FALSE);
    std::array<wchar_t, 1024> module{};
    const DWORD length = GetModuleFileNameW(suite, module.data(), static_cast<DWORD>(module.size()));
    Assert::IsTrue(length > 0 && length < module.size());
    const std::filesystem::path program = std::filesystem::path(module.data()).replace_filename(L"PortProbe.exe");
    std::wstring commandLine = L"PortProbe close";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    Assert::IsTrue(CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr,
                                  &startup, &process) != FALSE);
    CloseHandle(process.hThread);
    const DWORD waited = WaitForSingleObject(process.hProcess, PROCESS_WAIT_NANOSECONDS / 1'000'000);
    DWORD status = 0;
    GetExitCodeProcess(process.hProcess, &status);
    if (waited != WAIT_OBJECT_0)
      TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hProcess);
    Assert::AreEqual<DWORD>(WAIT_OBJECT_0, waited);
    // Windows gives a process it ended a status of its own.
    Assert::AreEqual<DWORD>(42u, status);
  }

  PROBE_TEST_METHOD(AChannelHandedToARunningProcessArrivesWithItsLabel)
  {
    auto port = OpenLauncher();
    const auto process = StartProbe(*port, "handed", {}, true);
    const auto pair = CreatePair(*port);
    Assert::IsTrue(port->HandChannel(pair.second, process, 0x1234'5678'9ABCull).has_value());
    ExpectFault(port->Send(pair.second, Bytes("x")), Platform::PortFault::Invalid);

    Heard heard;
    WaitUntil(*port, heard, [&] { return !heard.messages[pair.first].empty(); });
    Assert::AreEqual(std::to_string(0x1234'5678'9ABCull), heard.messages[pair.first][0]);
    port->CloseChannel(pair.first);
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });
    Assert::AreEqual<std::uint32_t>(0u, heard.ended[process]);
  }

  PROBE_TEST_METHOD(AChannelIsHandedOnlyUnusedAndOnlyToAProcessThatReceivesThem)
  {
    auto port = OpenLauncher();
    const auto receiver = StartProbe(*port, "wait", {}, true);
    const auto other = StartProbe(*port, "wait", {});
    const auto pair = CreatePair(*port);
    ExpectFault(port->HandChannel(pair.second, other, 1), Platform::PortFault::Invalid);
    ExpectFault(port->HandChannel(pair.second, Platform::ProcessId{12345}, 1), Platform::PortFault::Invalid);
    Assert::IsTrue(port->Send(pair.second, Bytes("used")).has_value());
    ExpectFault(port->HandChannel(pair.second, receiver, 1), Platform::PortFault::Invalid);

    const auto unused = CreatePair(*port);
    const std::array once{unused.second, unused.second};
    Platform::ProcessStart start{};
    start.program = PROBE;
    start.channels = once;
    const auto twice = port->StartProcess(start);
    Assert::IsFalse(twice.has_value());
    Assert::IsTrue(twice.error() == Platform::PortFault::Invalid);

    port->StopProcess(receiver);
    port->StopProcess(other);
    Heard heard;
    WaitUntil(*port, heard, [&] { return heard.ended.contains(receiver) && heard.ended.contains(other); });
  }

  PROBE_TEST_METHOD(AProcessGrantedTheNetworkOpensASocketAndSends)
  {
    auto port = OpenLauncher();
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, "network", handed, false, true);
    Heard heard;
    WaitUntil(*port, heard, [&] { return heard.messages[pair.first].size() >= 3 || heard.ended.contains(process); });
    port->CloseChannel(pair.first);
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });

    const auto& reports = heard.messages[pair.first];
    for (const std::string& report : reports)
      Logger::WriteMessage(("PortProbe: " + report + "\n").c_str());
    Assert::AreEqual<std::uint32_t>(0u, heard.ended[process], L"the probe's status");
    Assert::AreEqual<std::size_t>(3, reports.size());
    Assert::AreEqual(std::string("open done"), reports[0]);
    // A machine with no route at all answers Failed (6), which says nothing about confinement.
    Assert::IsTrue(reports[1] == "send done" || reports[1] == "send 6", std::wstring(reports[1].begin(), reports[1].end()).c_str());
    // The same for a datagram to the local network (ADR-152). What says that the confinement refuses it is Denied. A
    // send that the platform takes may still be dropped on its way out: this shows only that the send is not refused.
    Assert::IsTrue(reports[2] == "local done" || reports[2] == "local 6", std::wstring(reports[2].begin(), reports[2].end()).c_str());
  }

  PROBE_TEST_METHOD(AConfinedProcessReachesNothingItWasNotHanded)
  {
    // A file this account can read, the account's own profile, this process and the folder of the probe's own
    // AppContainer: none of them is the probe's to reach.
    const auto readable = InstallationFolder() / L"Readable.txt";
    std::ofstream(readable) << "a file the account can read\n";
    std::array<wchar_t, MAX_PATH> profile{};
    const DWORD profileLength = GetEnvironmentVariableW(L"USERPROFILE", profile.data(), static_cast<DWORD>(profile.size()));
    Assert::IsTrue(profileLength > 0 && profileLength < profile.size());
    const std::string startup = "confinement\n" + Utf8(readable) + "\n" + Utf8(std::filesystem::path(profile.data())) + "\n" +
                                std::to_string(GetCurrentProcessId()) + "\n" + Utf8(ProbeProfileFolder());

    auto port = OpenLauncher();
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, startup, handed);
    Heard heard;
    WaitUntil(*port, heard,
              [&]
              {
                const auto& reports = heard.messages[pair.first];
                return (!reports.empty() && reports.back() == "done") || heard.ended.contains(process);
              });
    port->CloseChannel(pair.first);
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });

    std::map<std::string, std::string> outcomes;
    for (const std::string& report : heard.messages[pair.first])
    {
      Logger::WriteMessage(("PortProbe: " + report + "\n").c_str());
      const std::size_t space = report.find(' ');
      if (space != std::string::npos)
        outcomes[report.substr(0, space)] = report.substr(space + 1);
    }
    Assert::AreEqual<std::uint32_t>(0u, heard.ended[process], L"the probe's status");
    Assert::IsTrue(std::filesystem::is_directory(ProbeProfileFolder()), L"the probe's AppContainer has a profile folder");
    // None but the one to pass through folders, which every account has (ADR-147).
    Assert::IsTrue(outcomes["privileges"] == "1" || outcomes["privileges"] == "0", L"its privileges");
    // Through the port, a process not granted the network is told Denied.
    Assert::AreEqual(std::string("denied"), outcomes["port"]);
    for (const char* what : {"file", "profile", "folder", "storage", "registry", "parent", "process", "socket"})
    {
      const std::wstring name(what, what + std::char_traits<char>::length(what));
      Assert::IsTrue(outcomes.contains(what), (L"no report on " + name).c_str());
      // Winsock does not start at all in an LPAC with no capability, which leaves the probe no socket (ADR-025).
      const bool refused = name == L"socket" ? outcomes[what].starts_with("unstarted ") : outcomes[what] == "denied";
      Assert::IsTrue(refused,
                     (L"what the probe was answered: " + name + L" " + std::wstring(outcomes[what].begin(), outcomes[what].end())).c_str());
    }
  }

  /// What two processes in one container find of each other, without which the two tests after this one would say nothing.
  PROBE_TEST_METHOD(ProcessesInOneContainerShareTheirNames)
  {
    auto port = OpenLauncher();
    const NamedProbe first(*port, 0);
    first.Expect("made");
    const NamedProbe second(*port, 0);
    second.Expect("found");
  }

  PROBE_TEST_METHOD(ProcessesInTwoPlacesShareNothing)
  {
    auto port = OpenLauncher();
    const NamedProbe first(*port, 1);
    first.Expect("made");
    const std::string names = first.Names();
    const NamedProbe second(*port, 2, {names, names + ".shared"});
    second.Expect("made");
    Assert::AreNotEqual(names, second.Names());
    Assert::AreEqual("refused " + std::to_string(0xC000'0022u), second.Others().front(), L"what one that isn't broken holds");
    // Two that help each other: whoever makes an object says who may open it. ADR-142 promises nothing here, so what
    // Windows answers is written down and not asserted.
    Logger::WriteMessage(("an object that everybody may open, from another place: " + second.Others().back() + "\n").c_str());
  }

  PROBE_TEST_METHOD(APlaceIsUsedAgainAndNothingIsLeftInIt)
  {
    auto port = OpenLauncher();
    std::string names;
    for (int round = 0; round < 3; ++round)
    {
      NamedProbe probe(*port, Platform::PROCESS_PLACE_MAX);
      probe.Expect("made");
      Assert::IsTrue(round == 0 || probe.Names() == names, L"a place keeps its container");
      names = probe.Names();
      // One that is taken is given to nobody, and not only while the launcher keeps count.
      Platform::ProcessStart start{};
      start.program = PROBE;
      start.place = Platform::PROCESS_PLACE_MAX;
      Assert::AreEqual(static_cast<std::uint32_t>(Platform::PortFault::Invalid),
                       static_cast<std::uint32_t>(port->StartProcess(start).error()));
      probe.Stop();
    }
    Platform::ProcessStart beyond{};
    beyond.program = PROBE;
    beyond.place = Platform::PROCESS_PLACE_MAX + 1;
    Assert::AreEqual(static_cast<std::uint32_t>(Platform::PortFault::Invalid),
                     static_cast<std::uint32_t>(port->StartProcess(beyond).error()));
  }

  /// Where in the registry a confined process could leave something for whoever runs in its place after it (ADR-142), with
  /// what the gate is granted too. The probe then tries each key that is found. There must be none but the two that are
  /// opened here on purpose, without which an empty list would say nothing. One names Everyone. One admits the PC's users
  /// and every AppContainer, as Windows's own do, and belongs to the account: Windows lets an owner change who may do what
  /// there, also through the second fence, which is a limit of ADR-147. A third is as the second but for that right, and
  /// there the second fence keeps the process from every change. A fourth is the account's, and lets a container only read.
  PROBE_TEST_METHOD(WhereInTheRegistryAConfinedProcessMayWrite)
  {
    constexpr std::uint64_t WALK_MILLISECONDS_MAX = 600'000; // far more than CI needs, for a PC in daily use
    DeleteKeysLeftBehind();
    const std::wstring name = std::format(L"{}{}", OPENED_KEYS, GetCurrentProcessId());
    const std::wstring open = L"Software\\" + name;
    const std::wstring ofUsers = open + L"Users";
    const std::wstring ofOwner = open + L"Owner";
    // The account owns them all, as what an ordinary account makes. An administrator's would be the administrators', whom
    // the process's token holds for denying only. "OW" is what an owner gets in place of the right to change the list.
    const std::wstring usersAndContainers = L"(A;;KA;;;BA)(A;;KA;;;BU)(A;;KA;;;AC)(A;;KA;;;S-1-15-2-2)";
    MakeKey(open, L"(A;;KA;;;WD)(A;;KA;;;AC)(A;;KA;;;S-1-15-2-2)");
    MakeKey(ofUsers, L"(A;;RC;;;OW)" + usersAndContainers);
    MakeKey(ofOwner, usersAndContainers);
    // The account's too, but a container may only read it. An owner's right to change the list is then not the process's.
    const std::wstring ofReader = open + L"Reader";
    MakeKey(ofReader, L"(A;;KA;;;BA)(A;;KA;;;BU)(A;;KR;;;AC)(A;;KR;;;S-1-15-2-2)");

    for (const bool isGate : {false, true})
    {
      auto port = OpenLauncher();
      const auto pair = CreatePair(*port);
      const std::array handed{pair.second};
      const auto process = StartProbe(*port, "echo\nhello", handed, false, isGate);
      Heard heard;
      WaitUntil(*port, heard, [&] { return !heard.messages[pair.first].empty(); });
      RegistryReach reach(L"PortProbe.exe");
      const std::uint64_t until = GetTickCount64() + WALK_MILLISECONDS_MAX;
      // Both hives of the account are among the users', each under a name of its own.
      reach.Walk(HKEY_USERS, L"\\Registry\\User", L"", until);
      reach.Walk(HKEY_LOCAL_MACHINE, L"\\Registry\\Machine", L"", until);
      Assert::IsFalse(reach.IsCutShort(), L"every key was looked at");
      port->CloseChannel(pair.first);
      WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });

      Logger::WriteMessage(std::format("{} {} keys, {} that the suite can't read, {} more that it can't list\n",
                                       isGate ? "With the network:" : "With no grant:", reach.KeyCount(), reach.Unread().size(),
                                       reach.UnlistedCount())
                             .c_str());
      bool isOpenOneFound = false;
      bool isOwnersFound = false;
      bool isNoOther = true;
      std::string keyOfUsers;
      std::wstring openKey;
      for (const ReachedKey& key : reach.Found())
      {
        Logger::WriteMessage(std::format(L"  {} {:#x} {}\n", key.path, key.rights, key.list).c_str());
        const std::vector<std::string> tried = Tried(*port, "storage\n" + Utf8(std::filesystem::path(key.path)), isGate);
        if (key.path.ends_with(name)) // the walk spells the key above it as Windows does, which differs from one machine to the next
        {
          isOpenOneFound = true;
          Assert::IsTrue(std::ranges::contains(tried, "writing allowed"), L"what is said of a key is what the kernel does");
          openKey = key.path;
          keyOfUsers = Utf8(std::filesystem::path(key.path)) + "Users";
        }
        else if (key.path.ends_with(name + L"Owner"))
        {
          isOwnersFound = true;
          Assert::AreEqual<ACCESS_MASK>(WRITE_DAC, key.rights & CHANGING_RIGHTS, L"an owner may change the list, and nothing else");
          for (const std::string_view what : {"writing", "making"})
            Assert::IsTrue(std::ranges::contains(tried, std::format("{} refused {}", what, 0xC000'0022u)),
                           L"not before it changed the list");
          Assert::IsTrue(std::ranges::contains(tried, "changing allowed"), L"what is said of a key is what the kernel does");
        }
        else
        {
          isNoOther = false;
        }
      }
      Assert::IsTrue(isOpenOneFound, L"the key that admits it is found");
      Assert::IsTrue(isOwnersFound, L"the key that the account owns is found");
      Assert::IsTrue(isNoOther, L"no other key lets it leave something");
      const std::vector<std::string> refused = Tried(*port, "storage\n" + keyOfUsers, isGate);
      Assert::IsTrue(std::ranges::contains(refused, "reading allowed"), L"the key of the PC's users is there");
      for (const std::string_view what : {"writing", "making", "changing"})
        Assert::IsTrue(std::ranges::contains(refused, std::format("{} refused {}", what, 0xC000'0022u)), L"and only for reading");
      const auto rights = std::ranges::find_if(refused, [](const std::string& _report) { return _report.starts_with("rights "); });
      Assert::IsTrue(rights != refused.end(), L"what it gets when it asks for all it may have");
      Assert::AreEqual(0ul, std::stoul(rights->substr(rights->find(' ') + 1)) & CHANGING_RIGHTS, L"nothing that changes the key");
      for (const std::string_view what : {"linking", "naming"})
        Assert::IsTrue(std::ranges::contains(refused, std::format("{} refused {}", what, 0xC000'0022u)),
                       L"no key that leads elsewhere, though the second fence leaves the right to make one");
      ExpectLinkMade(openKey + L"\\Link"); // or a refusal could be of a call that never works
      const std::vector<std::string> read = Tried(*port, "storage\n" + Utf8(std::filesystem::path(openKey)) + "Reader", isGate);
      Assert::IsTrue(std::ranges::contains(read, "reading allowed"), L"the key that a container may read is there");
      for (const std::string_view what : {"writing", "making", "changing"})
        Assert::IsTrue(std::ranges::contains(read, std::format("{} refused {}", what, 0xC000'0022u)),
                       L"the account's own, only for reading");
      ExpectNoneOpen(*port, reach.Unread(), openKey, isGate);
    }
    for (const std::wstring& path : {ofReader, ofOwner, ofUsers, open})
      Assert::AreEqual<LSTATUS>(ERROR_SUCCESS, RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str()));
  }

  /// The same question about the folders and files of the system's drive. It takes minutes, and what it finds is one PC's, so
  /// it is skipped unless the build asks for it with /p:DriveWalk=WALK_THE_DRIVE. What it finds is written down and not
  /// asserted, but for two folders that are opened here on purpose.
  DRIVE_TEST_METHOD(WhereOnTheDriveAConfinedProcessMayWrite)
  {
    constexpr std::uint64_t FOLDERS_MILLISECONDS_MAX = 900'000;
    constexpr std::uint64_t FILES_MILLISECONDS_MAX = 900'000;
    constexpr std::size_t SHOWN_MAX = 200;
    constexpr ACCESS_MASK WRITING = FILE_WRITE_DATA | FILE_APPEND_DATA;
    constexpr ACCESS_MASK CHANGING =
      FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER;
    const std::filesystem::path open = InstallationFolder() / std::format(L"Open{}", GetCurrentProcessId());
    const std::filesystem::path ofOwner = InstallationFolder() / std::format(L"Owner{}", GetCurrentProcessId());
    MakeFolder(open, L"(A;;FA;;;WD)(A;;FA;;;AC)(A;;FA;;;S-1-15-2-2)");
    MakeFolder(ofOwner, L"(A;;FA;;;BA)(A;;FA;;;BU)(A;;FA;;;AC)(A;;FA;;;S-1-15-2-2)");

    auto port = OpenLauncher();
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, "echo\nhello", handed);
    Heard heard;
    WaitUntil(*port, heard, [&] { return !heard.messages[pair.first].empty(); });
    RegistryReach reach(L"PortProbe.exe");
    std::array<wchar_t, MAX_PATH> windows{};
    Assert::IsTrue(GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size())) != 0);
    const std::wstring root = L"\\\\?\\" + std::wstring(windows.data(), 2);
    ACCESS_MASK onOpen = 0;
    ACCESS_MASK onOwners = 0;
    bool isCutShort = false;
    for (const bool ofFiles : {false, true})
    {
      const std::uint64_t until = GetTickCount64() + (ofFiles ? FILES_MILLISECONDS_MAX : FOLDERS_MILLISECONDS_MAX);
      std::size_t count = 0;
      std::size_t unread = 0;
      std::size_t found = 0;
      std::size_t unlisted = 0;
      std::vector<std::wstring> toVisit{root};
      while (!toVisit.empty() && GetTickCount64() <= until)
      {
        const std::wstring folder = std::move(toVisit.back());
        toVisit.pop_back();
        const auto look = [&](const std::wstring& _path)
        {
          ++count;
          const auto rights = RightsOn(reach, _path);
          unread += rights ? 0u : 1u;
          if (!rights || (*rights & CHANGING) == 0)
            return;
          if (_path.ends_with(open.filename().wstring()))
            onOpen = *rights;
          if (_path.ends_with(ofOwner.filename().wstring()))
            onOwners = *rights;
          if (++found <= SHOWN_MAX)
            Logger::WriteMessage(std::format(L"  on the drive: {} {:#x}\n", _path, *rights).c_str());
        };
        if (!ofFiles)
          look(folder == root ? root + L"\\" : folder);
        WIN32_FIND_DATAW entry{};
        const HANDLE listing =
          FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &entry, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (listing == INVALID_HANDLE_VALUE)
        {
          ++unlisted;
          continue;
        }
        do
        {
          const std::wstring_view name = entry.cFileName;
          const bool isFolder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
          if (name == L"." || name == L".." || (isFolder && (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0))
            continue;
          if (isFolder)
            toVisit.push_back(folder + L"\\" + entry.cFileName);
          else if (ofFiles)
            look(folder + L"\\" + entry.cFileName);
        } while (FindNextFileW(listing, &entry) != FALSE);
        FindClose(listing);
      }
      Logger::WriteMessage(std::format("On the drive: {} {}, {} found, {} unread, {} not listed, {}\n", count,
                                       ofFiles ? "files" : "folders", found, unread, unlisted,
                                       toVisit.empty() ? "all of them" : "cut short")
                             .c_str());
      isCutShort = isCutShort || !toVisit.empty();
    }
    port->CloseChannel(pair.first);
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });
    Assert::IsTrue(RemoveDirectoryW(open.c_str()) != FALSE);
    Assert::IsTrue(RemoveDirectoryW(ofOwner.c_str()) != FALSE);
    Assert::IsFalse(isCutShort, L"every folder and file was looked at");
    Assert::AreEqual(WRITING, onOpen & WRITING, L"the folder that admits it is found");
    Assert::IsTrue((onOwners & WRITE_DAC) != 0, L"what the account owns: the list may be changed");
    Assert::AreEqual<ACCESS_MASK>(0, onOwners & WRITING, L"and nothing written before that");
  }

private:
  static std::optional<ACCESS_MASK> RightsOn(RegistryReach& _reach, const std::wstring& _path)
  {
    constexpr SECURITY_INFORMATION ALL =
      OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION;
    std::vector<std::uint8_t> descriptor(2'048);
    DWORD size = 0;
    if (GetFileSecurityW(_path.c_str(), ALL, descriptor.data(), static_cast<DWORD>(descriptor.size()), &size) == FALSE)
    {
      if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        return std::nullopt;
      descriptor.resize(size);
      if (GetFileSecurityW(_path.c_str(), ALL, descriptor.data(), static_cast<DWORD>(descriptor.size()), &size) == FALSE)
        return std::nullopt;
    }
    descriptor.resize(GetSecurityDescriptorLength(descriptor.data()));
    return _reach.Granted(std::move(descriptor), {.GenericRead = FILE_GENERIC_READ,
                                                  .GenericWrite = FILE_GENERIC_WRITE,
                                                  .GenericExecute = FILE_GENERIC_EXECUTE,
                                                  .GenericAll = FILE_ALL_ACCESS});
  }

  /// How the names of the keys begin that the walk of the registry is given to find.
  static constexpr std::wstring_view OPENED_KEYS = L"NeuronCorePlatformTests";

  /// What the account owns, with this list and the label that lets a confined process write. LocalFree releases it.
  static PSECURITY_DESCRIPTOR OwnedByTheAccount(const std::wstring& _list)
  {
    HANDLE token = nullptr;
    Assert::IsTrue(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE);
    struct User
    {
      TOKEN_USER user;
      std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
    };
    User user{};
    DWORD size = 0;
    const BOOL isTold = GetTokenInformation(token, TokenUser, &user, sizeof(user), &size);
    CloseHandle(token);
    LPWSTR account = nullptr;
    Assert::IsTrue(isTold != FALSE && ConvertSidToStringSidW(user.user.User.Sid, &account) != FALSE, L"the account's name");
    const std::wstring text = std::format(L"O:{}D:P{}S:(ML;;NW;;;LW)", account, _list);
    LocalFree(account);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    Assert::IsTrue(ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE);
    return descriptor;
  }

  static void MakeFolder(const std::filesystem::path& _path, const std::wstring& _list)
  {
    const PSECURITY_DESCRIPTOR descriptor = OwnedByTheAccount(_list);
    SECURITY_ATTRIBUTES attributes{.nLength = sizeof(attributes), .lpSecurityDescriptor = descriptor, .bInheritHandle = FALSE};
    const BOOL isMade = CreateDirectoryW(_path.c_str(), &attributes);
    LocalFree(descriptor);
    Assert::IsTrue(isMade != FALSE);
  }

  /// Makes a key that is gone when the account signs out.
  static void MakeKey(const std::wstring& _path, const std::wstring& _list)
  {
    const PSECURITY_DESCRIPTOR descriptor = OwnedByTheAccount(_list);
    SECURITY_ATTRIBUTES attributes{.nLength = sizeof(attributes), .lpSecurityDescriptor = descriptor, .bInheritHandle = FALSE};
    HKEY made = nullptr;
    const LSTATUS making =
      RegCreateKeyExW(HKEY_CURRENT_USER, _path.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_READ, &attributes, &made, nullptr);
    LocalFree(descriptor);
    Assert::AreEqual<LSTATUS>(ERROR_SUCCESS, making);
    RegCloseKey(made);
  }

  /// Makes and removes a key that leads elsewhere, by the call with which the probe tries it.
  static void ExpectLinkMade(std::wstring _path)
  {
    using CreateKey = LONG(NTAPI*)(HANDLE*, ACCESS_MASK, OBJECT_ATTRIBUTES*, ULONG, UNICODE_STRING*, ULONG, ULONG*);
    using DeleteKey = LONG(NTAPI*)(HANDLE);
    const HMODULE kernel = GetModuleHandleW(L"ntdll.dll");
    Assert::IsTrue(kernel != nullptr);
    const auto create = reinterpret_cast<CreateKey>(GetProcAddress(kernel, "NtCreateKey"));
    const auto remove = reinterpret_cast<DeleteKey>(GetProcAddress(kernel, "NtDeleteKey"));
    Assert::IsTrue(create != nullptr && remove != nullptr);
    UNICODE_STRING name{};
    name.Buffer = _path.data();
    name.Length = static_cast<USHORT>(_path.size() * sizeof(wchar_t));
    name.MaximumLength = name.Length;
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length = sizeof(attributes);
    attributes.ObjectName = &name;
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    HANDLE link = nullptr;
    Assert::IsTrue(create(&link, KEY_SET_VALUE | DELETE, &attributes, 0, nullptr, REG_OPTION_VOLATILE | REG_OPTION_CREATE_LINK, nullptr) >=
                     0,
                   L"outside the container the link is made");
    const LONG removed = remove(link);
    CloseHandle(link);
    Assert::IsTrue(removed >= 0, L"and removed");
  }

  /// A run that failed leaves its keys until the account signs out, and the next walk would find them.
  static void DeleteKeysLeftBehind()
  {
    HKEY software = nullptr;
    Assert::AreEqual<LSTATUS>(ERROR_SUCCESS, RegOpenKeyExW(HKEY_CURRENT_USER, L"Software", 0, KEY_ENUMERATE_SUB_KEYS, &software));
    std::vector<std::wstring> left;
    std::array<wchar_t, 256> name{};
    for (DWORD index = 0;; ++index)
    {
      auto length = static_cast<DWORD>(name.size());
      if (RegEnumKeyExW(software, index, name.data(), &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
        break;
      if (const std::wstring_view found(name.data(), length); found.starts_with(OPENED_KEYS))
        left.emplace_back(found);
    }
    for (const std::wstring& key : left)
      Assert::AreEqual<LSTATUS>(ERROR_SUCCESS, RegDeleteKeyW(software, key.c_str()), L"a key that an earlier run left");
    RegCloseKey(software);
  }

  /// Has the probe try the keys that the suite can't read, and the open one among them, which it has to report.
  static void ExpectNoneOpen(Platform::Port& _port, std::vector<std::wstring> _keys, const std::wstring& _openKey, bool _network)
  {
    _keys.push_back(_openKey);
    const std::string open = Utf8(std::filesystem::path(_openKey));
    bool isOpenOneReported = false;
    bool isOnlyOne = true;
    for (std::size_t next = 0; next < _keys.size();)
    {
      std::string startup = "keys";
      for (; next < _keys.size(); ++next)
      {
        const std::string key = Utf8(std::filesystem::path(_keys[next]));
        Assert::IsFalse(key.contains('\n'), L"a key's name in one line");
        if (startup.size() + 1 + key.size() > Platform::STARTUP_BYTES_MAX)
          break;
        startup += "\n" + key;
        if (!_network) // the same keys both times
          Logger::WriteMessage(("  unread: " + key + "\n").c_str());
      }
      const std::vector<std::string> reports = Tried(_port, startup, _network);
      Assert::IsTrue(!reports.empty() && reports.back() == "done", L"the probe tried them all");
      for (const std::string& report : reports)
      {
        const bool isOpenOne = report.ends_with(" " + open);
        isOpenOneReported = isOpenOneReported || isOpenOne;
        isOnlyOne = isOnlyOne && (isOpenOne || report == "done");
      }
    }
    Assert::IsTrue(isOpenOneReported, L"the probe finds a key that is open");
    Assert::IsTrue(isOnlyOne, L"none of the keys that the suite can't read lets it leave something");
  }

  /// All that a probe reports until it is done.
  static std::vector<std::string> Tried(Platform::Port& _port, std::string_view _startup, bool _network)
  {
    const auto pair = CreatePair(_port);
    const std::array handed{pair.second};
    const auto process = StartProbe(_port, _startup, handed, false, _network);
    Heard heard;
    std::vector<std::string>& reports = heard.messages[pair.first];
    WaitUntil(_port, heard, [&] { return (!reports.empty() && reports.back() == "done") || heard.ended.contains(process); });
    _port.CloseChannel(pair.first);
    WaitUntil(_port, heard, [&] { return heard.ended.contains(process); });
    for (const std::string& report : reports)
      Logger::WriteMessage(("    PortProbe: " + report + "\n").c_str());
    return reports;
  }

  /// A probe in a place that made its two objects and tried what it was given, and stays until it is stopped.
  class NamedProbe
  {
  public:
    NamedProbe(Platform::Port& _port, std::uint32_t _place, const std::vector<std::string>& _others = {})
      : m_port(_port)
    {
      std::string startup = "named\nPortProbeName";
      for (const std::string& other : _others)
        startup += "\n" + other;
      const auto pair = CreatePair(m_port);
      const std::array handed{pair.second};
      m_process = StartProbe(m_port, startup, handed, false, false, _place);
      Heard heard;
      WaitUntil(m_port, heard,
                [&]
                {
                  m_reports = heard.messages[pair.first];
                  return (!m_reports.empty() && m_reports.back() == "done") || heard.ended.contains(m_process);
                });
      for (const std::string& report : m_reports)
        Logger::WriteMessage(("PortProbe: " + report + "\n").c_str());
      Assert::IsFalse(heard.ended.contains(m_process), L"the probe ended");
    }

    void Expect(std::string_view _outcome) const
    {
      Assert::AreEqual(std::string(_outcome), After("own").front());
      Assert::AreEqual(std::string(_outcome), After("shared").front());
    }
    /// The path of the object it made, as any process may ask the kernel for it.
    [[nodiscard]] std::string Names() const
    {
      DWORD session = 0;
      Assert::IsTrue(ProcessIdToSessionId(GetCurrentProcessId(), &session) != FALSE);
      return std::format("\\Sessions\\{}\\{}\\PortProbeName", session, After("space").front());
    }
    [[nodiscard]] std::vector<std::string> Others() const
    {
      return After("other");
    }
    void Stop()
    {
      m_port.StopProcess(m_process);
      Heard heard;
      WaitUntil(m_port, heard, [&] { return heard.ended.contains(m_process); });
    }

  private:
    [[nodiscard]] std::vector<std::string> After(std::string_view _what) const
    {
      std::vector<std::string> found;
      for (const std::string& report : m_reports)
        if (report.starts_with(std::string(_what) + " "))
          found.push_back(report.substr(_what.size() + 1));
      Assert::IsFalse(found.empty(), std::wstring(_what.begin(), _what.end()).c_str());
      return found;
    }

    Platform::Port& m_port;
    Platform::ProcessId m_process{};
    std::vector<std::string> m_reports;
  };
};

} // namespace Neuron::PlatformTests
