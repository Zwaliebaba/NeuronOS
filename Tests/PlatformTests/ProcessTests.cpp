// Tests/PlatformTests/ProcessTests.cpp
//
// Processes, their start-up and their confinement, through the platform contract (ADR-025). The suite's process is the
// launcher here: it names an installation, and starts Tests/PortProbe, which reports over its channel what it was
// handed and what it could reach. The probe is an application, built in Debug and Release and not in Asan, so the
// suite's Asan run skips what needs it.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <windows.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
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

/// Whether the probe is built beside this suite: it is in every configuration but Asan.
bool ProbeIsBuilt()
{
#if defined(__SANITIZE_ADDRESS__)
  Logger::WriteMessage("PortProbe is not built in Asan: skipped\n");
  return false;
#else
  return true;
#endif
}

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
                               bool _receivesChannels = false, bool _network = false)
{
  Platform::ProcessStart start{};
  start.program = PROBE;
  start.channels = _channels;
  start.startupBytes = Bytes(_startup);
  start.grants.receivesChannels = _receivesChannels;
  start.grants.network = _network;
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
    start.program = PROBE;
    start.grants.storage = true;
    const auto storage = port->StartProcess(start);
    Assert::IsFalse(storage.has_value());
    Assert::IsTrue(storage.error() == Platform::PortFault::Failed);
  }

  TEST_METHOD(AProcessGetsItsStartupBytesAndChannelsInOrder)
  {
    if (!ProbeIsBuilt())
      return;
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

  TEST_METHOD(AProcessThatEndsSaysHow)
  {
    if (!ProbeIsBuilt())
      return;
    auto port = OpenLauncher();
    const auto process = StartProbe(*port, "exit\n7", {});
    Heard heard;
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });
    Assert::AreEqual<std::uint32_t>(7u, heard.ended[process]);
  }

  TEST_METHOD(AStoppedProcessEndsAtOnce)
  {
    if (!ProbeIsBuilt())
      return;
    auto port = OpenLauncher();
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, "wait", handed);
    port->StopProcess(process);
    Heard heard;
    WaitUntil(*port, heard,
              [&] { return heard.ended.contains(process) && std::ranges::find(heard.closed, pair.first) != heard.closed.end(); });
  }

  TEST_METHOD(AChannelHandedToARunningProcessArrivesWithItsLabel)
  {
    if (!ProbeIsBuilt())
      return;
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

  TEST_METHOD(AChannelIsHandedOnlyUnusedAndOnlyToAProcessThatReceivesThem)
  {
    if (!ProbeIsBuilt())
      return;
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

  TEST_METHOD(AProcessGrantedTheNetworkOpensASocketAndSends)
  {
    if (!ProbeIsBuilt())
      return;
    auto port = OpenLauncher();
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, "network", handed, false, true);
    Heard heard;
    WaitUntil(*port, heard, [&] { return heard.messages[pair.first].size() >= 2 || heard.ended.contains(process); });
    port->CloseChannel(pair.first);
    WaitUntil(*port, heard, [&] { return heard.ended.contains(process); });

    const auto& reports = heard.messages[pair.first];
    for (const std::string& report : reports)
      Logger::WriteMessage(("PortProbe: " + report + "\n").c_str());
    Assert::AreEqual<std::uint32_t>(0u, heard.ended[process], L"the probe's status");
    Assert::AreEqual<std::size_t>(2, reports.size());
    Assert::AreEqual(std::string("open done"), reports[0]);
    // A machine with no route at all answers Failed (6), which says nothing about confinement.
    Assert::IsTrue(reports[1] == "send done" || reports[1] == "send 6", std::wstring(reports[1].begin(), reports[1].end()).c_str());
  }

  TEST_METHOD(LoopbackExperimentTemporary)
  {
    if (!ProbeIsBuilt())
      return;
    auto port = OpenLauncher();
    const auto mine = port->OpenUdp(Platform::Ipv4Address({127, 0, 0, 1}, 47001));
    Assert::IsTrue(mine.has_value());
    const auto pair = CreatePair(*port);
    const std::array handed{pair.second};
    const auto process = StartProbe(*port, "loopback\n47001\n47002", handed, false, true);
    bool sentToProbe = false;
    bool done = false;
    const std::uint64_t deadline = port->MonotonicNanoseconds() + PROCESS_WAIT_NANOSECONDS;
    while (!done)
    {
      const Platform::Event event = port->Wait(deadline);
      if (std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::ProcessEnded>(event))
        break;
      if (std::holds_alternative<Platform::DatagramArrived>(event))
        Logger::WriteMessage("EXPERIMENT launcher received from probe\n");
      if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
      {
        const std::string text(reinterpret_cast<const char*>(message->bytes.data()), message->bytes.size());
        Logger::WriteMessage(("EXPERIMENT probe: " + text + "\n").c_str());
        if (text == "ready")
          sentToProbe = port->SendDatagram(*mine, Platform::Ipv4Address({127, 0, 0, 1}, 47002), Bytes("hi")).has_value();
        done = text == "done";
      }
    }
    Logger::WriteMessage(sentToProbe ? "EXPERIMENT launcher sent\n" : "EXPERIMENT launcher did not send\n");
    port->StopProcess(process);
  }

  TEST_METHOD(AConfinedProcessReachesNothingItWasNotHanded)
  {
    if (!ProbeIsBuilt())
      return;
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
};

} // namespace Neuron::PlatformTests
