// Tests/SystemTests/RealInstallationsTests.cpp
//
// The demonstrator's four steps between two real installations on the machine the suite runs on (ADR-070): Launcher.exe
// twice, each with the confined processes it starts, over UDP on the loopback interface. The simulated tests show what
// the services do in every order. This one shows that they do it on Windows, with the port, the confinement and the
// files of the product.
//
// The programs and the apps are built in Debug and Release and not in Asan, so the suite's Asan run skips this.
#include "pch.h"
#include "LauncherCore/Launcher.h" // before <windows.h>, whose min and max are macros

#include "Tests/SystemTests/LoopbackRelay.h"

#include <windows.h>

#include <sddl.h>
#include <userenv.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "userenv.lib")

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// Whether the programs and the apps are built beside this suite: they are in every configuration but Asan.
[[nodiscard]] bool ProgramsAreBuilt()
{
#if defined(__SANITIZE_ADDRESS__)
  Logger::WriteMessage("Launcher, Fixture and the apps are not built in Asan: skipped\n");
  return false;
#else
  return true;
#endif
}

using Clock = std::chrono::steady_clock;

/// The hard limit on everything the test waits for, together (AGENTS.md §6): a hang is a failure.
constexpr std::chrono::seconds TEST_LIMIT{240};
/// How long the link stays cut once the edge has said that work is owed.
constexpr std::chrono::seconds CUT_HOLD{5};
constexpr std::chrono::milliseconds POLL_INTERVAL{50};
constexpr DWORD STOP_MILLISECONDS = 30'000;
constexpr DWORD ENDED_MILLISECONDS = 10'000;
constexpr UINT KILLED_STATUS = 7;

constexpr std::string_view GATE_PROGRAM = "Gate";
constexpr std::array<std::string_view, 5> OTHER_PROGRAMS{"ObjectStore", "Broker", "Placement", "RuntimeService", "Instance"};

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

/// The directory of this suite, where the programs and the components are built too.
[[nodiscard]] std::filesystem::path ProgramDirectory()
{
  HMODULE module = nullptr;
  Assert::IsTrue(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(&ProgramsAreBuilt), &module) != FALSE);
  std::wstring path(32'768, L'\0');
  const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
  Assert::IsTrue(length > 0 && length < path.size());
  path.resize(length);
  return std::filesystem::path(path).parent_path();
}

[[nodiscard]] std::string Utf8(const std::filesystem::path& _path)
{
  const std::u8string text = _path.u8string();
  return {text.begin(), text.end()};
}

/// An empty folder for an installation: always the same one, so that its programs' AppContainers, and the exemption an
/// administrator may have given its gate, are the same from one run to the next.
[[nodiscard]] std::filesystem::path EmptyFolder(std::string_view _name)
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreSystemTests" / _name;
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);
  return folder;
}

// ── The loopback exemption ──

class UniqueSid
{
public:
  /// The AppContainer the port gives a program of an installation (ADR-025), by the folder the launcher is given.
  UniqueSid(std::string_view _installation, std::string_view _program)
  {
    std::uint64_t tag = 0xcbf2'9ce4'8422'2325u;
    for (const char byte : _installation)
    {
      tag ^= static_cast<std::uint8_t>(byte);
      tag *= 0x0000'0100'0000'01b3u;
    }
    m_name = std::format(L"NeuronCore.{:016x}.{}", tag, std::wstring(_program.begin(), _program.end()));
    Assert::IsTrue(SUCCEEDED(DeriveAppContainerSidFromAppContainerName(m_name.c_str(), &m_sid)));
  }
  UniqueSid(const UniqueSid&) = delete;
  UniqueSid& operator=(const UniqueSid&) = delete;
  UniqueSid(UniqueSid&&) = delete;
  UniqueSid& operator=(UniqueSid&&) = delete;
  ~UniqueSid()
  {
    FreeSid(m_sid);
  }

  [[nodiscard]] PSID Get() const noexcept
  {
    return m_sid;
  }

  /// Makes its profile, as the port does when it first starts the program, so that there is something to exempt.
  void MakeProfile() const
  {
    PSID made = nullptr;
    const HRESULT result = CreateAppContainerProfile(m_name.c_str(), m_name.c_str(), L"NeuronCore", nullptr, 0, &made);
    Assert::IsTrue(SUCCEEDED(result) || result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS), L"the gate's profile must be made");
    if (made != nullptr)
    {
      FreeSid(made);
    }
  }

  [[nodiscard]] std::wstring Text() const
  {
    LPWSTR text = nullptr;
    Assert::IsTrue(ConvertSidToStringSidW(m_sid, &text) != FALSE);
    std::wstring copy(text);
    LocalFree(text);
    return copy;
  }

private:
  std::wstring m_name;
  PSID m_sid = nullptr;
};

/// The machine's list of AppContainers that may send to this machine's own addresses. The two functions are in no import
/// library that Microsoft names, so they are found when they are needed.
class LoopbackExemptions
{
public:
  LoopbackExemptions()
    : m_library(LoadLibraryExW(L"FirewallAPI.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
  {
    Assert::IsTrue(m_library != nullptr);
    m_get = reinterpret_cast<GetFn>(GetProcAddress(m_library, "NetworkIsolationGetAppContainerConfig"));
    m_set = reinterpret_cast<SetFn>(GetProcAddress(m_library, "NetworkIsolationSetAppContainerConfig"));
    Assert::IsTrue(m_get != nullptr && m_set != nullptr);
  }
  LoopbackExemptions(const LoopbackExemptions&) = delete;
  LoopbackExemptions& operator=(const LoopbackExemptions&) = delete;
  LoopbackExemptions(LoopbackExemptions&&) = delete;
  LoopbackExemptions& operator=(LoopbackExemptions&&) = delete;
  ~LoopbackExemptions()
  {
    FreeLibrary(m_library);
  }

  using Sid = std::vector<std::uint8_t>;

  [[nodiscard]] static Sid Copy(PSID _sid)
  {
    const auto* const bytes = static_cast<const std::uint8_t*>(_sid);
    return {bytes, bytes + GetLengthSid(_sid)};
  }

  [[nodiscard]] std::vector<Sid> Read() const
  {
    DWORD count = 0;
    PSID_AND_ATTRIBUTES entries = nullptr;
    Assert::AreEqual<DWORD>(ERROR_SUCCESS, m_get(&count, &entries), L"the loopback exemptions must be read");
    std::vector<Sid> sids;
    for (DWORD index = 0; index < count; ++index)
    {
      sids.push_back(Copy(entries[index].Sid));
      HeapFree(GetProcessHeap(), 0, entries[index].Sid);
    }
    HeapFree(GetProcessHeap(), 0, entries);
    return sids;
  }

  /// Replaces the whole list, which only an administrator may.
  [[nodiscard]] DWORD Write(std::vector<Sid> _sids) const
  {
    std::vector<SID_AND_ATTRIBUTES> entries;
    entries.reserve(_sids.size());
    for (Sid& sid : _sids)
    {
      entries.push_back({.Sid = sid.data(), .Attributes = 0});
    }
    return m_set(static_cast<DWORD>(entries.size()), entries.empty() ? nullptr : entries.data());
  }

private:
  using GetFn = DWORD(WINAPI*)(DWORD*, PSID_AND_ATTRIBUTES*);
  using SetFn = DWORD(WINAPI*)(DWORD, PSID_AND_ATTRIBUTES);

  HMODULE m_library;
  GetFn m_get = nullptr;
  SetFn m_set = nullptr;
};

/// Lets the gates of two installations, and nothing else of them, send to this machine (ADR-037). What it added to the
/// machine's list it takes out again.
class GateExemption
{
public:
  GateExemption(std::string_view _center, std::string_view _edge)
    : m_before(m_exemptions.Read())
  {
    const std::array<UniqueSid, 2> gates{UniqueSid(_center, GATE_PROGRAM), UniqueSid(_edge, GATE_PROGRAM)};
    auto wanted = m_before;
    std::wstring missing;
    for (const UniqueSid& gate : gates)
    {
      gate.MakeProfile();
      auto sid = LoopbackExemptions::Copy(gate.Get());
      if (std::ranges::find(m_before, sid) == m_before.end())
      {
        wanted.push_back(std::move(sid));
        missing += L" CheckNetIsolation LoopbackExempt -a -p=" + gate.Text() + L";";
      }
    }
    if (missing.empty())
    {
      return;
    }
    if (m_exemptions.Write(wanted) != ERROR_SUCCESS)
    {
      Assert::Fail(
        (L"The gates may not send over loopback, and only an administrator can let them. Run the suite elevated, or once:" + missing)
          .c_str());
    }
    m_isChanged = true;
    RequireOnlyGates(_center, _edge, wanted.size());
  }
  GateExemption(const GateExemption&) = delete;
  GateExemption& operator=(const GateExemption&) = delete;
  GateExemption(GateExemption&&) = delete;
  GateExemption& operator=(GateExemption&&) = delete;
  ~GateExemption()
  {
    if (m_isChanged)
    {
      static_cast<void>(m_exemptions.Write(m_before));
    }
  }

private:
  void RequireOnlyGates(std::string_view _center, std::string_view _edge, std::size_t _count) const
  {
    const auto now = m_exemptions.Read();
    bool isRight = now.size() == _count;
    for (const std::string_view installation : {_center, _edge})
    {
      const auto isExempt = [&now, installation](std::string_view _program)
      { return std::ranges::find(now, LoopbackExemptions::Copy(UniqueSid(installation, _program).Get())) != now.end(); };
      isRight = isRight && isExempt(GATE_PROGRAM) && std::ranges::none_of(OTHER_PROGRAMS, isExempt);
    }
    if (!isRight)
    {
      static_cast<void>(m_exemptions.Write(m_before)); // the destructor of what did not come to be does not run
      Assert::Fail(L"the loopback exemption must cover the two gates and no other program");
    }
  }

  LoopbackExemptions m_exemptions;
  std::vector<LoopbackExemptions::Sid> m_before;
  bool m_isChanged = false;
};

// ── The processes ──

/// A console for the programs to share with this process, which is how one of them can be asked to stop. A test host may
/// have been started without one.
class SharedConsole
{
public:
  SharedConsole() noexcept
    : m_isMade(AllocConsole() != FALSE)
  {
  }
  SharedConsole(const SharedConsole&) = delete;
  SharedConsole& operator=(const SharedConsole&) = delete;
  SharedConsole(SharedConsole&&) = delete;
  SharedConsole& operator=(SharedConsole&&) = delete;
  ~SharedConsole()
  {
    if (m_isMade)
    {
      FreeConsole();
    }
  }

private:
  bool m_isMade;
};

/// A program that this suite started, in a process group of its own, writing to a file of its own. If it still runs when
/// this goes, it is ended, and every process it started ends with it (ADR-025).
class RunningProgram
{
public:
  RunningProgram(std::string_view _program, const std::string& _arguments, std::filesystem::path _outputPath)
    : m_outputPath(std::move(_outputPath))
  {
    SECURITY_ATTRIBUTES inheritable{.nLength = sizeof(SECURITY_ATTRIBUTES), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    // Appending alone, so that no process writes over another's line.
    const UniqueHandle output(CreateFileW(m_outputPath.c_str(), FILE_APPEND_DATA | SYNCHRONIZE,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inheritable, CREATE_ALWAYS,
                                          FILE_ATTRIBUTE_NORMAL, nullptr));
    Assert::IsTrue(output.IsOpen());

    // Only this handle is inherited: the test host has handles of its own, which are none of a NeuronCore process's.
    SIZE_T listBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listBytes);
    std::vector<std::uint8_t> listStorage(listBytes);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(listStorage.data());
    Assert::IsTrue(InitializeProcThreadAttributeList(list, 1, 0, &listBytes) != FALSE);
    HANDLE inherited = output.Get();
    const bool isListed = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, static_cast<void*>(&inherited),
                                                    sizeof(inherited), nullptr, nullptr) != FALSE;

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = output.Get();
    startup.StartupInfo.hStdError = output.Get();
    startup.lpAttributeList = list;
    const std::filesystem::path path = ProgramDirectory() / (std::string(_program) + ".exe");
    std::wstring commandLine =
      L"\"" + path.wstring() + L"\" " + std::filesystem::path(std::u8string(_arguments.begin(), _arguments.end())).wstring();
    PROCESS_INFORMATION started{};
    const bool isStarted = isListed && CreateProcessW(path.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                                                      EXTENDED_STARTUPINFO_PRESENT | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr,
                                                      &startup.StartupInfo, &started) != FALSE;
    const DWORD error = isStarted ? ERROR_SUCCESS : GetLastError();
    DeleteProcThreadAttributeList(list);
    if (!isStarted)
    {
      Assert::Fail(std::format(L"{} did not start: error {}", path.wstring(), error).c_str());
    }
    CloseHandle(started.hThread);
    m_process = std::make_unique<UniqueHandle>(started.hProcess);
    m_processGroup = started.dwProcessId;
  }
  RunningProgram(const RunningProgram&) = delete;
  RunningProgram& operator=(const RunningProgram&) = delete;
  RunningProgram(RunningProgram&&) = delete;
  RunningProgram& operator=(RunningProgram&&) = delete;
  ~RunningProgram()
  {
    if (!ExitStatus(0))
    {
      TerminateProcess(m_process->Get(), KILLED_STATUS);
      WaitForSingleObject(m_process->Get(), ENDED_MILLISECONDS);
    }
  }

  /// The status it ended with, or nothing if it still runs after this long.
  [[nodiscard]] std::optional<DWORD> ExitStatus(DWORD _waitMilliseconds) const
  {
    DWORD status = 0;
    if (WaitForSingleObject(m_process->Get(), _waitMilliseconds) != WAIT_OBJECT_0 || GetExitCodeProcess(m_process->Get(), &status) == FALSE)
    {
      return std::nullopt;
    }
    return status;
  }

  /// As Ctrl+Break in its console does, which reaches this program alone: what a launcher starts has no console.
  void AskToStop() const
  {
    Assert::IsTrue(GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, m_processGroup) != FALSE, L"the program must be asked to stop");
  }

  /// The whole lines written so far that have this in them.
  [[nodiscard]] std::vector<std::string> Lines(std::string_view _part = {}) const
  {
    std::vector<std::string> lines;
    std::ifstream file(m_outputPath, std::ios::binary);
    for (std::string line; std::getline(file, line) && line.ends_with('\r');)
    {
      line.pop_back();
      if (line.contains(_part))
      {
        lines.push_back(line);
      }
    }
    return lines;
  }

private:
  std::filesystem::path m_outputPath;
  std::unique_ptr<UniqueHandle> m_process;
  DWORD m_processGroup = 0;
};

/// The two installations of the first stage, with the relay between them. Every wait counts against one limit.
class RealPair
{
public:
  RealPair()
    : m_centerFolder(EmptyFolder("Center")),
      m_edgeFolder(EmptyFolder("Edge")),
      m_consoleFolder(EmptyFolder("Console")),
      m_exemption(Utf8(m_centerFolder), Utf8(m_edgeFolder))
  {
    const std::filesystem::path components = ProgramDirectory();
    const RunningProgram fixture("Fixture",
                                 std::format("--seed 1 --center \"{}\" --edge \"{}\" --merge \"{}\" --central \"{}\" --caller \"{}\"",
                                             Utf8(m_centerFolder), Utf8(m_edgeFolder), Utf8(components / "Tally.component"),
                                             Utf8(components / "Ledger.component"), Utf8(components / "Caller.component")),
                                 m_consoleFolder / "Fixture.txt");
    WaitUntil(L"the fixture must be written in time", [&fixture] { return fixture.ExitStatus(0).has_value(); });
    if (fixture.ExitStatus(0) != DWORD{0})
    {
      Log("fixture", fixture);
      Assert::Fail(L"the fixture tool must write both installations");
    }
  }

  /// The edge only once the center runs: the port of each gives its AppContainers an entry on the same executables, and
  /// two launchers that write an executable's entries at one moment would lose one of the two (ADR-070).
  void LaunchBoth()
  {
    m_center = Launch(m_centerFolder, "Center.txt", m_relay.Center());
    WaitUntilSaid(*m_center, "the installation is running");
    m_edge = Launch(m_edgeFolder, "Edge.txt", m_relay.Edge());
    WaitUntilSaid(*m_edge, "the installation is running");
  }

  [[nodiscard]] const RunningProgram& Center() const
  {
    return *m_center;
  }
  [[nodiscard]] const RunningProgram& Edge() const
  {
    return *m_edge;
  }
  [[nodiscard]] LoopbackRelay& Relay()
  {
    return m_relay;
  }

  void WaitUntilSaid(const RunningProgram& _program, std::string_view _part)
  {
    WaitUntil((L"was not said in time: " + std::wstring(_part.begin(), _part.end())).c_str(),
              [&_program, _part] { return !_program.Lines(_part).empty(); });
  }

  void RequireLines(const RunningProgram& _program, std::string_view _part, const std::vector<std::string>& _expected) const
  {
    if (_program.Lines(_part) != _expected)
    {
      Fail((L"not the lines that were expected with: " + std::wstring(_part.begin(), _part.end())).c_str());
    }
  }

  void RequireStops(const RunningProgram& _program) const
  {
    _program.AskToStop();
    if (_program.ExitStatus(STOP_MILLISECONDS) != DWORD{LauncherCore::EXIT_STOPPED})
    {
      Fail(L"an installation must stop when it is asked");
    }
  }

  void Fail(const wchar_t* _what) const
  {
    for (const auto& [name, program] : {std::pair("center", m_center.get()), std::pair("edge", m_edge.get())})
    {
      if (program != nullptr)
      {
        Log(name, *program);
      }
    }
    Assert::Fail(_what);
  }

private:
  template <typename Fn> void WaitUntil(const wchar_t* _what, Fn _isDone)
  {
    while (!_isDone())
    {
      const bool hasEnded = (m_center && m_center->ExitStatus(0)) || (m_edge && m_edge->ExitStatus(0));
      if (hasEnded || m_limit <= Clock::now())
      {
        Fail(hasEnded ? L"a launcher has ended" : _what);
      }
      std::this_thread::sleep_for(POLL_INTERVAL);
    }
  }

  static void Log(std::string_view _name, const RunningProgram& _program)
  {
    for (const std::string& line : _program.Lines())
    {
      Logger::WriteMessage(std::format("{}: {}\n", _name, line).c_str());
    }
  }

  [[nodiscard]] std::unique_ptr<RunningProgram> Launch(const std::filesystem::path& _folder, std::string_view _outputName,
                                                       const LoopbackRelay::PortNumbers& _portNumbers) const
  {
    return std::make_unique<RunningProgram>(
      "Launcher",
      std::format("--installation \"{}\" --address 127.0.0.1:{} --peer 127.0.0.1:{}", Utf8(_folder), _portNumbers.own, _portNumbers.peer),
      m_consoleFolder / _outputName);
  }

  // Destroyed from the last to the first: the installations end before their exemption is taken back.
  Clock::time_point m_limit = Clock::now() + TEST_LIMIT;
  std::filesystem::path m_centerFolder;
  std::filesystem::path m_edgeFolder;
  std::filesystem::path m_consoleFolder;
  SharedConsole m_sharedConsole;
  GateExemption m_exemption;
  LoopbackRelay m_relay;
  std::unique_ptr<RunningProgram> m_center;
  std::unique_ptr<RunningProgram> m_edge;
};

} // namespace

TEST_CLASS(RealInstallationsTests)
{
public:
  TEST_METHOD(TheFourStepsOfTheDemonstratorOnWindows)
  {
    if (!ProgramsAreBuilt())
    {
      return;
    }
    // 1 and 2: the merge object is hosted on both and the central one at the center, and the network is cut.
    RealPair pair;
    pair.LaunchBoth();

    // 3: the edge keeps answering for the merge object, and says that it is not yet synced and that work is owed.
    pair.WaitUntilSaid(pair.Edge(), "caller: the object is ");
    pair.RequireLines(pair.Edge(), "caller: ",
                      {"caller: read: done, the tally is 0", "caller: record: done, the tally is 1, the post is owed",
                       "caller: read: done, the tally is 1", "caller: the object is not yet synced, writes owed: 1"});
    std::this_thread::sleep_for(CUT_HOLD);
    pair.RequireLines(pair.Center(), "ledger: ", {});
    pair.RequireLines(pair.Edge(), "tally: ", {});
    if (pair.Relay().ArrivedCount() == 0)
    {
      pair.Fail(L"no gate sent anything, so what is cut is not the relay: is the loopback exemption in force?");
    }

    // 4: the network returns, the merge object reconciles, and the kept intent completes once.
    pair.Relay().Restore();
    pair.WaitUntilSaid(pair.Edge(), "program 1 ended with status");
    pair.RequireLines(pair.Edge(), "program 1 ended with status", {"program 1 ended with status 0"});
    pair.RequireLines(pair.Edge(), "tally: ", {"tally: the kept post of 1 ended with outcome 1, detail 0"});
    pair.RequireLines(pair.Center(), "ledger: ", {"ledger: posted 1, total 1"});
    pair.WaitUntilSaid(pair.Edge(), "caller: the object is synced, writes owed: 0");

    pair.RequireStops(pair.Edge());
    pair.RequireStops(pair.Center());
    pair.RequireLines(pair.Center(), "ledger: ", {"ledger: posted 1, total 1"});
  }
};

} // namespace Neuron::SystemTests
