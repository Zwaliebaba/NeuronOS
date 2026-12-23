// Tests/LauncherCoreTests/RealInstallationTests.cpp
//
// The launcher with an installation of stand-ins on the machine the suite runs on: real processes, confined by the
// real port. The simulated suites show what the launcher decides. This one shows that the platform carries it out: that
// each process holds its row, that one that ends is replaced, and that everything ends (ADR-056, ADR-057).
//
// Every stand-in is a copy of Tests/LauncherProbe under a name of its own, because what a program may reach is tied to
// its name. The probe is an application, built in Debug and Release and not in Asan, so the suite's Asan run skips this.
#include "pch.h"
#include "LauncherCore/InstallationPlan.h"
#include "LauncherCore/Launcher.h"
#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <windows.h>

#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LauncherCoreTests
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

constexpr std::string_view PROBE = "LauncherProbe";
/// In the order of the plan, without the screen, which is not started here.
constexpr std::array<std::string_view, LauncherCore::SERVICE_COUNT - 1> PROBE_PROGRAMS{
  "LauncherProbeObjectStore", "LauncherProbeGate", "LauncherProbeBroker", "LauncherProbePlacement", "LauncherProbeRuntimeService"};
constexpr std::string_view PROBE_INSTANCE_PROGRAM = "LauncherProbeInstance";
/// Each planned channel both ways, and the runtime its instance.
constexpr std::size_t GREETING_COUNT = 2 * (LauncherCore::SERVICE_CHANNELS.size() - 1) + 1;
/// Six processes start and answer in well under a second; this long is an installation that will not come up.
constexpr std::uint64_t WAIT_NANOSECONDS = 30'000'000'000;
constexpr std::uint64_t POLL_NANOSECONDS = 20'000'000;
constexpr DWORD WAIT_MILLISECONDS = 10'000;
constexpr UINT KILLED_STATUS = 7;

/// NeuronCore's own plan, carried out with the probe's copies.
[[nodiscard]] LauncherCore::InstallationPlan ProbePlan()
{
  LauncherCore::InstallationPlan plan = LauncherCore::NEURONCORE_PLAN;
  for (std::size_t index = 0; index < PROBE_PROGRAMS.size(); ++index)
  {
    plan.services[index].program = PROBE_PROGRAMS[index];
  }
  plan.instanceProgram = PROBE_INSTANCE_PROGRAM;
  return plan;
}

class UniqueHandle
{
public:
  explicit UniqueHandle(HANDLE _handle) noexcept
    : m_handle(_handle)
  {
  }
  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;
  UniqueHandle(UniqueHandle&&) = delete;
  UniqueHandle& operator=(UniqueHandle&&) = delete;
  ~UniqueHandle()
  {
    if (IsOpen())
    {
      CloseHandle(m_handle);
    }
  }

  [[nodiscard]] HANDLE Get() const noexcept
  {
    return m_handle;
  }
  [[nodiscard]] bool IsOpen() const noexcept
  {
    return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
  }

private:
  HANDLE m_handle;
};

/// The directory of this suite, which is where the port looks for a program.
[[nodiscard]] std::filesystem::path ProgramDirectory()
{
  HMODULE module = nullptr;
  Assert::IsTrue(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(&ProbePlan), &module) != FALSE);
  std::wstring path(32'768, L'\0');
  const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
  Assert::IsTrue(length > 0 && length < path.size());
  path.resize(length);
  return std::filesystem::path(path).parent_path();
}

[[nodiscard]] std::filesystem::path ProgramPath(std::string_view _program)
{
  return ProgramDirectory() / (std::string(_program) + ".exe");
}

void CopyProbe()
{
  std::vector<std::string_view> programs(PROBE_PROGRAMS.begin(), PROBE_PROGRAMS.end());
  programs.push_back(PROBE_INSTANCE_PROGRAM);
  for (const std::string_view program : programs)
  {
    std::filesystem::copy_file(ProgramPath(PROBE), ProgramPath(program), std::filesystem::copy_options::overwrite_existing);
  }
}

/// Always the same folder, so that the programs' AppContainers are the same from one run to the next.
[[nodiscard]] std::filesystem::path InstallationFolder()
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreLauncherCoreTests";
  std::filesystem::create_directories(folder);
  return folder;
}

[[nodiscard]] std::string CommandLine()
{
  const std::u8string folder = InstallationFolder().u8string();
  return std::format("--installation \"{}\" --address 127.0.0.1:4100 --peer [::1]:4200", std::string(folder.begin(), folder.end()));
}

/// A file in the place of this process's console output, which every process the port starts shares.
class ConsoleFile
{
public:
  ConsoleFile()
    : m_path(InstallationFolder() / L"Console.txt"),
      m_file(OpenEmpty(m_path)),
      m_before(GetStdHandle(STD_OUTPUT_HANDLE))
  {
    Assert::IsTrue(m_file.IsOpen());
    Assert::IsTrue(SetStdHandle(STD_OUTPUT_HANDLE, m_file.Get()) != FALSE);
  }
  ConsoleFile(const ConsoleFile&) = delete;
  ConsoleFile& operator=(const ConsoleFile&) = delete;
  ConsoleFile(ConsoleFile&&) = delete;
  ConsoleFile& operator=(ConsoleFile&&) = delete;
  ~ConsoleFile()
  {
    SetStdHandle(STD_OUTPUT_HANDLE, m_before);
  }

  /// The whole lines written so far.
  [[nodiscard]] std::vector<std::string> Lines() const
  {
    std::vector<std::string> lines;
    std::ifstream file(m_path, std::ios::binary);
    for (std::string line; std::getline(file, line) && line.ends_with('\r');)
    {
      line.pop_back();
      lines.push_back(line);
    }
    return lines;
  }

private:
  [[nodiscard]] static HANDLE OpenEmpty(const std::filesystem::path& _path)
  {
    std::filesystem::remove(_path);
    // Appending alone, so that no process writes over another's line.
    return CreateFileW(_path.c_str(), FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  }

  std::filesystem::path m_path;
  UniqueHandle m_file;
  HANDLE m_before;
};

class RealInstallation
{
public:
  RealInstallation()
  {
    CopyProbe();
    m_console = std::make_unique<ConsoleFile>();
    auto opened = Platform::OpenPort();
    if (!opened)
    {
      Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
    }
    m_port = std::move(*opened);
    m_launcher = std::make_unique<LauncherCore::Launcher>(
      *m_port, std::span(reinterpret_cast<const std::uint8_t*>(m_commandLine.data()), m_commandLine.size()), ProbePlan());
  }

  void LaunchAndSettle()
  {
    m_next = m_launcher->Start();
    WaitUntil([this] { return CountOf(": answered by ") == GREETING_COUNT; });
  }

  /// Runs the launcher as Platform::RunProgram does, until _done says so; fails if that takes too long.
  template <typename Fn> void WaitUntil(Fn _done)
  {
    const std::uint64_t deadline = m_port->MonotonicNanoseconds() + WAIT_NANOSECONDS;
    while (!_done())
    {
      const std::uint64_t now = m_port->MonotonicNanoseconds();
      if (m_next.exitStatus || deadline <= now)
      {
        LogConsole();
        Assert::Fail(m_next.exitStatus ? L"the launcher has ended" : L"what was waited for did not happen in time");
      }
      const Platform::Event event = m_port->Wait(std::min<std::uint64_t>(m_next.deadlineNanoseconds, now + POLL_NANOSECONDS));
      if (!std::holds_alternative<Platform::TimedOut>(event) || m_next.deadlineNanoseconds <= m_port->MonotonicNanoseconds())
      {
        m_next = m_launcher->OnEvent(event);
      }
    }
  }

  /// Asks the launcher to stop as Ctrl+C does, and gives the status it ends with.
  [[nodiscard]] std::uint32_t Stop()
  {
    m_next = m_launcher->OnEvent(Platform::StopAsked{});
    // A poll after the end would be a turn too many, so this does not go through the loop's own check for it.
    while (!m_next.exitStatus)
    {
      m_next = m_launcher->OnEvent(m_port->Wait(m_next.deadlineNanoseconds));
    }
    return *m_next.exitStatus;
  }

  /// As if the launcher's process were gone: the platform closes what it held.
  void LoseLauncher()
  {
    m_launcher.reset();
    m_port.reset();
  }

  [[nodiscard]] std::size_t CountOf(std::string_view _part) const
  {
    return static_cast<std::size_t>(
      std::ranges::count_if(m_console->Lines(), [_part](const std::string& _line) { return _line.contains(_part); }));
  }

  void RequireLine(std::string_view _text, std::size_t _count = 1) const
  {
    const auto lines = m_console->Lines();
    const auto count = static_cast<std::size_t>(std::ranges::count(lines, _text));
    if (count != _count)
    {
      LogConsole();
    }
    Assert::AreEqual(_count, count, std::wstring(_text.begin(), _text.end()).c_str());
  }

  void LogConsole() const
  {
    for (const std::string& line : m_console->Lines())
    {
      Logger::WriteMessage((line + "\n").c_str());
    }
  }

private:
  // Destroyed from the last to the first: the port ends the processes, and only then is their console gone.
  std::string m_commandLine = CommandLine();
  std::unique_ptr<ConsoleFile> m_console;
  std::unique_ptr<Platform::Port> m_port;
  std::unique_ptr<LauncherCore::Launcher> m_launcher;
  Platform::NextTurn m_next;
};

/// The process of this program that this process started, or none.
[[nodiscard]] std::optional<DWORD> FindProcess(std::string_view _program)
{
  const std::wstring name = std::wstring(_program.begin(), _program.end()) + L".exe";
  const UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
  Assert::IsTrue(snapshot.IsOpen());
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  for (BOOL found = Process32FirstW(snapshot.Get(), &entry); found != FALSE; found = Process32NextW(snapshot.Get(), &entry))
  {
    if (entry.th32ParentProcessID == GetCurrentProcessId() && name == entry.szExeFile)
    {
      return entry.th32ProcessID;
    }
  }
  return std::nullopt;
}

[[nodiscard]] HANDLE OpenRunning(std::string_view _program)
{
  const auto process = FindProcess(_program);
  Assert::IsTrue(process.has_value(), L"a process that should run does not");
  const HANDLE opened = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, process.value_or(0));
  Assert::IsNotNull(opened);
  return opened;
}

void Kill(std::string_view _program)
{
  const UniqueHandle process(OpenRunning(_program));
  Assert::IsTrue(TerminateProcess(process.Get(), KILLED_STATUS) != FALSE);
}

} // namespace

TEST_CLASS(RealInstallationTests)
{
public:
  PROBE_TEST_METHOD(ARealInstallationStartsWithEachProcessHoldingItsRowAndStops)
  {
    RealInstallation installation;
    installation.LaunchAndSettle();
    installation.RequireLine("Gate: started with Launcher Broker, address 4100, network granted, storage denied");
    installation.RequireLine("Broker: started with Launcher Gate ObjectStore RuntimeService, peer 4200, network denied, storage denied");
    installation.RequireLine("ObjectStore: started with Launcher Broker RuntimeService, network denied, storage granted");
    installation.RequireLine("RuntimeService: started with Launcher Broker ObjectStore Placement, network denied, storage denied");
    installation.RequireLine("Placement: started with Launcher RuntimeService, network denied, storage denied");
    installation.RequireLine("Instance: started with 1 channel, network denied, storage denied");

    Assert::AreEqual<std::uint32_t>(LauncherCore::EXIT_STOPPED, installation.Stop());
    for (const std::string_view program : PROBE_PROGRAMS)
    {
      Assert::IsFalse(FindProcess(program).has_value());
    }
  }

  PROBE_TEST_METHOD(RealServicesThatAreKilledAreReplacedAndReachedAgain)
  {
    RealInstallation installation;
    installation.LaunchAndSettle();
    Kill("LauncherProbePlacement");
    installation.WaitUntil(
      [&]
      {
        return installation.CountOf("RuntimeService: answered by Placement") == 2 &&
               installation.CountOf("Placement: answered by RuntimeService") == 2;
      });
    installation.RequireLine("Launcher: the placement scheduler ended with status 7 and is started again.");
    Kill("LauncherProbeGate");
    installation.WaitUntil([&] { return installation.CountOf(": answered by ") == GREETING_COUNT + 4; });
    installation.RequireLine("Gate: started with Launcher Broker, address 4100, network granted, storage denied", 2);
    Assert::AreEqual<std::size_t>(1, installation.CountOf("Broker: started"));
    Assert::AreEqual<std::size_t>(1, installation.CountOf("RuntimeService: started"));

    Kill("LauncherProbeBroker");
    installation.WaitUntil([&] { return installation.CountOf(": answered by ") == 2 * GREETING_COUNT + 4; });
    for (const std::string_view service : {"ObjectStore: started", "Broker: started", "RuntimeService: started"})
    {
      Assert::AreEqual<std::size_t>(2, installation.CountOf(service));
    }
    Assert::AreEqual<std::uint32_t>(LauncherCore::EXIT_STOPPED, installation.Stop());
  }

  PROBE_TEST_METHOD(TheRuntimeHearsOfARealInstanceThatEnds)
  {
    RealInstallation installation;
    installation.LaunchAndSettle();
    Kill(PROBE_INSTANCE_PROGRAM);
    installation.WaitUntil([&] { return installation.CountOf("RuntimeService: instance 1 ended with 7") == 1; });
    Assert::AreEqual<std::uint32_t>(LauncherCore::EXIT_STOPPED, installation.Stop());
  }

  PROBE_TEST_METHOD(EveryRealProcessEndsWithItsLauncher)
  {
    RealInstallation installation;
    installation.LaunchAndSettle();
    std::vector<std::unique_ptr<UniqueHandle>> processes;
    processes.reserve(PROBE_PROGRAMS.size() + 1);
    for (const std::string_view program : PROBE_PROGRAMS)
    {
      processes.push_back(std::make_unique<UniqueHandle>(OpenRunning(program)));
    }
    processes.push_back(std::make_unique<UniqueHandle>(OpenRunning(PROBE_INSTANCE_PROGRAM)));
    installation.LoseLauncher();
    for (const auto& process : processes)
    {
      Assert::AreEqual<DWORD>(WAIT_OBJECT_0, WaitForSingleObject(process->Get(), WAIT_MILLISECONDS));
    }
  }
};

} // namespace Neuron::LauncherCoreTests
