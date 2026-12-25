// Tests/PlatformTests/SecondFenceTests.cpp
//
// The trial of ADR-147: what is left of a confined process when its token is narrowed as well. The suite starts the probe
// itself, in the AppContainer the port made for it and as the port does, but with a token of its own making, and holds the
// start against each kind of token. The port doesn't change: this says which kind it could take.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"
#include "Tests/PlatformTests/RegistryReach.h"

#include <windows.h>
#include <sddl.h>
#include <userenv.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "userenv.lib")

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

/// The probe is not built in Asan. There a test that needs it is marked as ignored (ADR-070).
#if defined(__SANITIZE_ADDRESS__)
#   define FENCE_TEST_METHOD(_name)     \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#else
#   define FENCE_TEST_METHOD(_name) TEST_METHOD(_name)
#endif

constexpr DWORD FENCE_WAIT_MILLISECONDS = 20'000;

struct CloseHandleOf
{
  void operator()(HANDLE _handle) const noexcept
  {
    CloseHandle(_handle);
  }
};
using OwnedHandle = std::unique_ptr<void, CloseHandleOf>;

struct FreeLocal
{
  void operator()(void* _memory) const noexcept
  {
    LocalFree(_memory);
  }
};
using OwnedLocal = std::unique_ptr<void, FreeLocal>;

/// Which groups of the account count for denying only.
enum class Denied : std::uint8_t
{
  None,
  Users,
  Everyone,
  UsersAndEveryone,
  AllButLogon, // every group but the one of this logon
};

/// Who else a key or a file must admit, beside the account, its groups and the container.
enum class Restricted : std::uint8_t
{
  No,
  WritingToOwn,    // for writing: the account or this logon
  WritingToAll,    // for writing: the account, this logon or Everyone, as Windows holds its own write-restricted services
  WritingToNobody, // for writing: a name that stands on no list
  AllToOwn,        // for anything: the account or this logon
};

struct Fence
{
  const char* name = "";
  Denied denied = Denied::None;
  Restricted restricted = Restricted::No;
  bool isHelped = false;   // the first thread begins with the token of a process without this fence
  bool isOrdinary = false; // first made the token of an account that is no administrator, as the runner's is not
};

constexpr std::array FENCES{
  Fence{.name = "none"},
  Fence{.name = "Users", .denied = Denied::Users},
  Fence{.name = "Everyone", .denied = Denied::Everyone},
  Fence{.name = "Users, Everyone", .denied = Denied::UsersAndEveryone},
  Fence{.name = "all groups", .denied = Denied::AllButLogon},
  Fence{.name = "writing own", .restricted = Restricted::WritingToOwn},
  Fence{.name = "writing nobody", .restricted = Restricted::WritingToNobody},
  Fence{.name = "all own", .restricted = Restricted::AllToOwn},
  Fence{.name = "Users, writing own", .denied = Denied::Users, .restricted = Restricted::WritingToOwn},
  Fence{.name = "Users, helped", .denied = Denied::Users, .isHelped = true},
  Fence{.name = "Users, Everyone, helped", .denied = Denied::UsersAndEveryone, .isHelped = true},
  Fence{.name = "all groups, helped", .denied = Denied::AllButLogon, .isHelped = true},
  Fence{.name = "all own, helped", .restricted = Restricted::AllToOwn, .isHelped = true},
  Fence{.name = "all groups, all own, helped", .denied = Denied::AllButLogon, .restricted = Restricted::AllToOwn, .isHelped = true},
  Fence{.name = "writing own, helped", .restricted = Restricted::WritingToOwn, .isHelped = true},
  Fence{.name = "writing nobody, helped", .restricted = Restricted::WritingToNobody, .isHelped = true},
  Fence{.name = "writing own and Everyone", .restricted = Restricted::WritingToAll},
  Fence{.name = "ordinary", .isOrdinary = true},
  Fence{.name = "ordinary, Users", .denied = Denied::Users, .isOrdinary = true},
  Fence{.name = "ordinary, Users, helped", .denied = Denied::Users, .isHelped = true, .isOrdinary = true},
  Fence{.name = "ordinary, writing own", .restricted = Restricted::WritingToOwn, .isOrdinary = true},
  Fence{.name = "ordinary, writing own, helped", .restricted = Restricted::WritingToOwn, .isHelped = true, .isOrdinary = true},
  Fence{.name = "ordinary, writing own and Everyone", .restricted = Restricted::WritingToAll, .isOrdinary = true},
};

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

/// Lets the port start the probe once, which gives it its profile and the entry on its executable that lets it be read.
void LetThePortMakeTheContainer()
{
  auto opened = Platform::OpenPort();
  Assert::IsTrue(opened.has_value(), L"the port opens");
  Platform::Port& port = **opened;
  const std::string installation = Utf8(InstallationFolder());
  Assert::IsTrue(port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(installation.data()), installation.size()}).has_value());
  constexpr std::string_view STARTUP = "exit\n0";
  Platform::ProcessStart start{};
  start.program = "PortProbe";
  start.startupBytes = {reinterpret_cast<const std::uint8_t*>(STARTUP.data()), STARTUP.size()};
  Assert::IsTrue(port.StartProcess(start).has_value(), L"the port starts the probe");
  static_cast<void>(port.Wait(port.MonotonicNanoseconds() + 20'000'000'000));
}

std::wstring ContainerName()
{
  std::uint64_t tag = 0xcbf2'9ce4'8422'2325u;
  for (const char byte : Utf8(InstallationFolder()))
  {
    tag ^= static_cast<std::uint8_t>(byte);
    tag *= 0x0000'0100'0000'01b3u;
  }
  return std::format(L"NeuronCore.{:016x}.PortProbe", tag);
}

std::wstring TextOf(PSID _sid)
{
  LPWSTR text = nullptr;
  Assert::IsTrue(ConvertSidToStringSidW(_sid, &text) != FALSE);
  const OwnedLocal owned(text);
  return text;
}

OwnedLocal SidOf(const std::wstring& _text)
{
  PSID sid = nullptr;
  Assert::IsTrue(ConvertStringSidToSidW(_text.c_str(), &sid) != FALSE);
  return OwnedLocal(sid);
}

std::vector<std::uint8_t> OfToken(HANDLE _token, TOKEN_INFORMATION_CLASS _what)
{
  DWORD size = 0;
  GetTokenInformation(_token, _what, nullptr, 0, &size);
  std::vector<std::uint8_t> bytes(size);
  Assert::IsTrue(GetTokenInformation(_token, _what, bytes.data(), size, &size) != FALSE, L"what the suite's token says");
  return bytes;
}

/// The suite's own token, and the names in it.
class Account
{
public:
  Account()
  {
    constexpr DWORD ACCESS = TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT;
    HANDLE token = nullptr;
    Assert::IsTrue(OpenProcessToken(GetCurrentProcess(), ACCESS, &token) != FALSE);
    m_token.reset(token);
    m_user = OfToken(token, TokenUser);
    m_groups = OfToken(token, TokenGroups);
  }

  [[nodiscard]] PSID User() const noexcept
  {
    return reinterpret_cast<const TOKEN_USER*>(m_user.data())->User.Sid;
  }

  /// A copy of the token behind this fence, or none, with Windows's reason in GetLastError.
  [[nodiscard]] OwnedHandle Narrowed(const Fence& _fence) const
  {
    const OwnedLocal users = SidOf(L"S-1-5-32-545");
    const OwnedLocal everyone = SidOf(L"S-1-1-0");
    const OwnedLocal nobody = SidOf(L"S-1-5-21-1-2-3-4147"); // no account anywhere has it
    std::vector<SID_AND_ATTRIBUTES> denied;
    PSID logon = nullptr;
    const auto* const groups = reinterpret_cast<const TOKEN_GROUPS*>(m_groups.data());
    for (const SID_AND_ATTRIBUTES& group : std::span(&groups->Groups[0], groups->GroupCount))
    {
      const bool isLogon = (group.Attributes & SE_GROUP_LOGON_ID) == SE_GROUP_LOGON_ID;
      const bool isUsers = EqualSid(group.Sid, users.get()) != FALSE;
      const bool isEveryone = EqualSid(group.Sid, everyone.get()) != FALSE;
      if (isLogon)
      {
        logon = group.Sid;
      }
      const bool isDenied = _fence.denied == Denied::AllButLogon        ? !isLogon && (group.Attributes & SE_GROUP_INTEGRITY) == 0
                            : _fence.denied == Denied::UsersAndEveryone ? isUsers || isEveryone
                            : _fence.denied == Denied::Users            ? isUsers
                                                                        : _fence.denied == Denied::Everyone && isEveryone;
      if (isDenied)
      {
        denied.push_back({.Sid = group.Sid, .Attributes = 0});
      }
    }
    std::vector<SID_AND_ATTRIBUTES> restricting;
    if (_fence.restricted == Restricted::WritingToNobody)
    {
      restricting.push_back({.Sid = nobody.get(), .Attributes = 0});
    }
    else if (_fence.restricted != Restricted::No)
    {
      restricting.push_back({.Sid = User(), .Attributes = 0});
      if (logon != nullptr)
      {
        restricting.push_back({.Sid = logon, .Attributes = 0});
      }
      if (_fence.restricted == Restricted::WritingToAll)
      {
        restricting.push_back({.Sid = everyone.get(), .Attributes = 0});
      }
    }
    const bool isForWriting = _fence.restricted != Restricted::No && _fence.restricted != Restricted::AllToOwn;
    return Copy(isForWriting ? DWORD{WRITE_RESTRICTED} : 0u, _fence.isOrdinary, denied, restricting);
  }

  /// The token that a helped thread begins with. Windows lets a process behind restricting names act only as one that has
  /// such names too, so this one is held to every name that the account has, which holds it to nothing.
  [[nodiscard]] OwnedHandle Wide(const Fence& _fence) const
  {
    std::vector<SID_AND_ATTRIBUTES> restricting;
    if (_fence.restricted != Restricted::No)
    {
      restricting.push_back({.Sid = User(), .Attributes = 0});
      const auto* const groups = reinterpret_cast<const TOKEN_GROUPS*>(m_groups.data());
      for (const SID_AND_ATTRIBUTES& group : std::span(&groups->Groups[0], groups->GroupCount))
      {
        if ((group.Attributes & SE_GROUP_INTEGRITY) == 0)
        {
          restricting.push_back({.Sid = group.Sid, .Attributes = 0});
        }
      }
    }
    return Copy(0, _fence.isOrdinary, {}, restricting);
  }

private:
  /// An ordinary account's copy is made as the port makes its lowered token (ADR-146).
  [[nodiscard]] OwnedHandle Copy(DWORD _flags, bool _isOrdinary, std::vector<SID_AND_ATTRIBUTES> _denied,
                                 std::vector<SID_AND_ATTRIBUTES> _restricting) const
  {
    const OwnedLocal administrators = SidOf(L"S-1-5-32-544");
    const OwnedLocal medium = SidOf(L"S-1-16-8192");
    if (_isOrdinary)
    {
      _denied.push_back({.Sid = administrators.get(), .Attributes = 0});
    }
    HANDLE copy = nullptr;
    if (CreateRestrictedToken(m_token.get(), _flags | (_isOrdinary ? DWORD{LUA_TOKEN} : 0u), static_cast<DWORD>(_denied.size()),
                              _denied.data(), 0, nullptr, static_cast<DWORD>(_restricting.size()), _restricting.data(), &copy) == FALSE)
    {
      return nullptr;
    }
    OwnedHandle owned(copy);
    TOKEN_MANDATORY_LABEL label{{medium.get(), SE_GROUP_INTEGRITY}};
    if (_isOrdinary && SetTokenInformation(copy, TokenIntegrityLevel, &label, sizeof(label) + GetLengthSid(medium.get())) == FALSE)
    {
      return nullptr;
    }
    return owned;
  }

  OwnedHandle m_token;
  std::vector<std::uint8_t> m_user;
  std::vector<std::uint8_t> m_groups;
};

/// A key that every confined process may change, with the entries that Windows gives the one it leaves open, and a file for
/// the probe's container and the account.
class Targets
{
public:
  explicit Targets(const Account& _account, const std::wstring& _container)
  {
    const std::wstring account = TextOf(_account.User());
    const std::wstring name = std::format(L"Software\\NeuronCoreFenceTests{}", GetCurrentProcessId());
    SECURITY_ATTRIBUTES attributes{.nLength = sizeof(attributes), .lpSecurityDescriptor = nullptr, .bInheritHandle = FALSE};
    const OwnedLocal open = Described(L"D:P(A;;KA;;;BA)(A;;KA;;;BU)(A;;KA;;;AC)(A;;KA;;;S-1-15-2-2)S:(ML;;NW;;;LW)");
    attributes.lpSecurityDescriptor = open.get();
    HKEY made = nullptr;
    Assert::AreEqual<LSTATUS>(ERROR_SUCCESS, RegCreateKeyExW(HKEY_CURRENT_USER, name.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_READ,
                                                             &attributes, &made, nullptr));
    RegCloseKey(made);
    m_keyBelow = name;
    m_key = L"\\Registry\\User\\" + account + L"\\" + name;

    m_file = InstallationFolder() / std::format(L"fence{}.txt", GetCurrentProcessId());
    const OwnedLocal own = Described(std::format(L"D:P(A;;FA;;;{})(A;;FA;;;{})S:(ML;;NW;;;LW)", account, _container));
    attributes.lpSecurityDescriptor = own.get();
    const HANDLE file = CreateFileW(m_file.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_ALWAYS, 0, nullptr);
    Assert::IsTrue(file != INVALID_HANDLE_VALUE, L"the file is made");
    CloseHandle(file);
  }
  Targets(const Targets&) = delete;
  Targets& operator=(const Targets&) = delete;
  Targets(Targets&&) = delete;
  Targets& operator=(Targets&&) = delete;
  ~Targets()
  {
    RegDeleteKeyW(HKEY_CURRENT_USER, m_keyBelow.c_str());
    DeleteFileW(m_file.c_str());
  }

  [[nodiscard]] const std::wstring& Key() const noexcept
  {
    return m_key;
  }
  [[nodiscard]] const std::filesystem::path& File() const noexcept
  {
    return m_file;
  }

private:
  static OwnedLocal Described(const std::wstring& _text)
  {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    Assert::IsTrue(ConvertStringSecurityDescriptorToSecurityDescriptorW(_text.c_str(), SDDL_REVISION_1, &descriptor, nullptr) != FALSE);
    return OwnedLocal(descriptor);
  }

  std::wstring m_keyBelow;
  std::wstring m_key;
  std::filesystem::path m_file;
};

/// A probe that has not begun. It ends with this.
struct Started
{
  OwnedHandle process;
  OwnedHandle thread;

  explicit Started(const PROCESS_INFORMATION& _made)
    : process(_made.hProcess),
      thread(_made.hThread)
  {
  }
  Started(const Started&) = delete;
  Started& operator=(const Started&) = delete;
  Started(Started&&) = default;
  Started& operator=(Started&&) = delete;
  ~Started()
  {
    if (process != nullptr)
    {
      TerminateProcess(process.get(), 1);
    }
  }
};

/// Starts the probe as the port does, but for the token. Null, with Windows's reason in GetLastError, if that fails.
std::unique_ptr<Started> Start(HANDLE _token, PSID _container, const Targets& _targets)
{
  std::array<wchar_t, MAX_PATH> path{};
  // The probe lies beside the suite, which is a library in somebody else's program.
  HMODULE suite = nullptr;
  Assert::IsTrue(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(&FENCES), &suite) != FALSE);
  const DWORD length = GetModuleFileNameW(suite, path.data(), static_cast<DWORD>(path.size()));
  Assert::IsTrue(length > 0 && length < path.size());
  const std::filesystem::path probe = std::filesystem::path(path.data()).parent_path() / L"PortProbe.exe";

  std::wstring environment;
  const auto add = [&environment](const std::wstring& _name, const std::wstring& _value)
  { environment += _name + L"=" + _value + std::wstring(1, L'\0'); };
  const auto copy = [&add](const wchar_t* _name)
  {
    std::array<wchar_t, MAX_PATH> value{};
    const DWORD size = GetEnvironmentVariableW(_name, value.data(), static_cast<DWORD>(value.size()));
    if (size > 0 && size < value.size())
    {
      add(_name, value.data());
    }
  };
  copy(L"LOCALAPPDATA");
  add(L"NEURONCORE_FENCE_FILE", _targets.File().wstring());
  add(L"NEURONCORE_FENCE_KEY", _targets.Key());
  copy(L"SystemRoot");
  copy(L"TEMP");
  copy(L"TMP");
  environment.push_back(L'\0');

  // The gate's capabilities, so that a socket is tried as well.
  const OwnedLocal internet = SidOf(L"S-1-15-3-2");
  const OwnedLocal home = SidOf(L"S-1-15-3-3");
  const OwnedLocal registry =
    SidOf(L"S-1-15-3-1024-1065365936-1281604716-3511738428-1654721687-432734479-3232135806-4053264122-3456934681");
  std::array held{SID_AND_ATTRIBUTES{internet.get(), SE_GROUP_ENABLED}, SID_AND_ATTRIBUTES{home.get(), SE_GROUP_ENABLED},
                  SID_AND_ATTRIBUTES{registry.get(), SE_GROUP_ENABLED}};
  SECURITY_CAPABILITIES capabilities{_container, held.data(), static_cast<DWORD>(held.size()), 0};
  DWORD lessPrivileged = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
  DWORD childPolicy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
  DWORD64 mitigations = PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON;
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 4, 0, &size);
  std::vector<std::byte> storage(size);
  auto* const list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  Assert::IsTrue(InitializeProcThreadAttributeList(list, 4, 0, &size) != FALSE);
  const auto set = [list](DWORD_PTR _which, void* _value, SIZE_T _bytes)
  { Assert::IsTrue(UpdateProcThreadAttribute(list, 0, _which, _value, _bytes, nullptr, nullptr) != FALSE); };
  set(PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities));
  set(PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, &lessPrivileged, sizeof(lessPrivileged));
  set(PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &childPolicy, sizeof(childPolicy));
  set(PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigations, sizeof(mitigations));

  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.lpAttributeList = list;
  std::array<wchar_t, MAX_PATH> system{};
  GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
  std::wstring commandLine = L"\"" + probe.wstring() + L"\"";
  PROCESS_INFORMATION made{};
  const BOOL isMade = CreateProcessAsUserW(_token, probe.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                           EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS,
                                           environment.data(), system.data(), &startup.StartupInfo, &made);
  const DWORD error = GetLastError();
  DeleteProcThreadAttributeList(list);
  SetLastError(error);
  return isMade == FALSE ? nullptr : std::make_unique<Started>(made);
}

/// Lets the process's first thread begin with the token of another, which never begins itself.
bool Help(const Started& _process, const Started& _wide)
{
  HANDLE opened = nullptr;
  if (OpenProcessToken(_wide.process.get(), TOKEN_QUERY | TOKEN_DUPLICATE, &opened) == FALSE)
  {
    return false;
  }
  const OwnedHandle token(opened);
  HANDLE copy = nullptr;
  if (DuplicateTokenEx(token.get(), TOKEN_QUERY | TOKEN_IMPERSONATE, nullptr, SecurityImpersonation, TokenImpersonation, &copy) == FALSE)
  {
    return false;
  }
  const OwnedHandle acting(copy);
  HANDLE thread = _process.thread.get();
  return SetThreadToken(&thread, acting.get()) != FALSE;
}

// What the probe's exit status says, bit by bit, as Tests/PortProbe/FenceTrial.cpp has it.
constexpr DWORD MARK = 0x0E00'0000;
constexpr DWORD MARK_BITS = 0xFF00'0000;
constexpr std::array FOUND{"helped", "STILL HELPED", "random",    "thread",      "late library", "socket",
                           "pipe",   "file written", "file read", "KEY WRITTEN", "KEY REOPENED", "WINDOWS'S KEY"};

/// The bit of what is called so.
constexpr DWORD BitOf(std::string_view _name)
{
  return DWORD{1} << static_cast<DWORD>(std::ranges::find(FOUND, _name, [](const char* _found) { return std::string_view(_found); }) -
                                        FOUND.begin());
}

std::string Told(DWORD _status)
{
  if ((_status & MARK_BITS) != MARK)
  {
    return std::format("never got as far as its program: {:#x}", _status);
  }
  std::string told = "runs:";
  for (const char* const name : FOUND)
  {
    if ((_status & BitOf(name)) != 0)
    {
      told += std::string(" ") + name + ",";
    }
  }
  return told;
}

} // namespace

TEST_CLASS(SecondFenceTests)
{
public:
  FENCE_TEST_METHOD(WhatIsLeftBehindEachKindOfToken)
  {
    LetThePortMakeTheContainer();
    PSID derived = nullptr;
    Assert::IsTrue(SUCCEEDED(DeriveAppContainerSidFromAppContainerName(ContainerName().c_str(), &derived)));
    const std::unique_ptr<void, decltype(&FreeSid)> container(derived, &FreeSid);
    const Account account;
    const Targets targets(account, TextOf(container.get()));

    for (const Fence& fence : FENCES)
    {
      const OwnedHandle token = account.Narrowed(fence);
      if (token == nullptr)
      {
        Say(fence, std::format("no such token: {}", GetLastError()));
        continue;
      }
      const auto process = Start(token.get(), container.get(), targets);
      if (process == nullptr)
      {
        Say(fence, std::format("not started: {}", GetLastError()));
        continue;
      }
      if (fence.isHelped)
      {
        const OwnedHandle wide = account.Wide(fence);
        const auto helper = wide == nullptr ? nullptr : Start(wide.get(), container.get(), targets);
        if (helper == nullptr || !Help(*process, *helper))
        {
          Say(fence, std::format("not helped: {}", GetLastError()));
          continue;
        }
      }
      Assert::AreEqual<DWORD>(1, ResumeThread(process->thread.get()));
      if (WaitForSingleObject(process->process.get(), FENCE_WAIT_MILLISECONDS) != WAIT_OBJECT_0)
      {
        Say(fence, "never ended");
        continue;
      }
      DWORD status = 0;
      Assert::IsTrue(GetExitCodeProcess(process->process.get(), &status) != FALSE);
      Say(fence, Told(status));
      if (&fence == &FENCES.front())
      {
        // Without a second fence it is a process of the port's, which does its work, and which can change the key.
        constexpr DWORD WORKS = MARK | BitOf("random") | BitOf("thread") | BitOf("file written") | BitOf("KEY WRITTEN");
        Assert::AreEqual<DWORD>(WORKS, status & (MARK_BITS | WORKS), L"the trial can tell the two apart");
      }
    }
  }

  /// The same walk as in ProcessTests, for the kinds of token that say the most. The processes never begin.
  FENCE_TEST_METHOD(WhereInTheRegistryAProcessBehindASecondFenceMayWrite)
  {
    constexpr std::uint64_t WALK_MILLISECONDS_MAX = 60'000;
    LetThePortMakeTheContainer();
    PSID derived = nullptr;
    Assert::IsTrue(SUCCEEDED(DeriveAppContainerSidFromAppContainerName(ContainerName().c_str(), &derived)));
    const std::unique_ptr<void, decltype(&FreeSid)> container(derived, &FreeSid);
    const Account account;
    const Targets targets(account, TextOf(container.get()));
    for (const std::string_view name : {"ordinary", "ordinary, Users", "writing own and Everyone", "ordinary, writing own and Everyone"})
    {
      const auto fence = std::ranges::find(FENCES, name, [](const Fence& _fence) { return std::string_view(_fence.name); });
      Assert::IsTrue(fence != FENCES.end());
      const OwnedHandle token = account.Narrowed(*fence);
      const auto process = token == nullptr ? nullptr : Start(token.get(), container.get(), targets);
      if (process == nullptr)
      {
        Say(*fence, std::format("not started: {}", GetLastError()));
        continue;
      }
      RegistryReach reach(process->process.get());
      const std::uint64_t until = GetTickCount64() + WALK_MILLISECONDS_MAX;
      reach.Walk(HKEY_USERS, L"\\Registry\\User", L"", until);
      reach.Walk(HKEY_LOCAL_MACHINE, L"\\Registry\\Machine", L"SOFTWARE", until);
      reach.Walk(HKEY_LOCAL_MACHINE, L"\\Registry\\Machine", L"SYSTEM", until);
      Say(*fence, std::format("{} keys, {} unread{}", reach.KeyCount(), reach.UnreadCount(), reach.IsCutShort() ? ", cut short" : ""));
      for (const ReachedKey& key : reach.Found())
      {
        Logger::WriteMessage(std::format(L"  {} {:#x} {}\n", key.path, key.rights, key.list).c_str());
      }
    }
  }

private:
  static void Say(const Fence& _fence, const std::string& _what)
  {
    Logger::WriteMessage(std::format("Fence \"{}\" {}\n", _fence.name, _what).c_str());
  }
};

} // namespace Neuron::PlatformTests
