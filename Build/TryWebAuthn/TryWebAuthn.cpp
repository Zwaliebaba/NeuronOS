// Tries which processes can ask a security key through Windows's WebAuthn (ADR-145). No key is needed: what counts is
// whether Windows's own window appears. A trial, no part of the product.
//   TryWebAuthn            looks at this Windows, asks unconfined, then confined as NeuronCore's processes are (ADR-025)
//   TryWebAuthn hold           a confined process with a window, as the screen's is
//   TryWebAuthn ask <window>   one question, by a process that the first form started
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <aclapi.h>
#include <userenv.h>
#include <webauthn.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "userenv.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "delayimp.lib") // user32 is loaded only by the process that lists windows

namespace
{

constexpr wchar_t CONTAINER_NAME[] = L"NeuronCore.WebAuthnTrial";
constexpr DWORD ASK_MILLISECONDS = 60'000;
constexpr DWORD CANCEL_AFTER_MILLISECONDS = 50'000;
constexpr DWORD LOOK_AFTER_MILLISECONDS = 4'000;
constexpr DWORD CHILD_WAIT_MILLISECONDS = 1'000;

void Say(const std::string& _line)
{
  const std::string line = _line + "\r\n";
  DWORD written = 0;
  WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
}

std::string Hex(unsigned long _value)
{
  std::array<char, 16> text{};
  std::snprintf(text.data(), text.size(), "0x%08lX", _value);
  return text.data();
}

std::string Narrow(const std::wstring& _text)
{
  std::string narrow;
  for (const wchar_t letter : _text)
    narrow += letter >= L' ' && letter < 127 ? static_cast<char>(letter) : '?';
  return narrow;
}

HMODULE Library()
{
  return LoadLibraryExW(L"webauthn.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

template <typename Function> Function* Find(HMODULE _library, const char* _name)
{
  return reinterpret_cast<Function*>(GetProcAddress(_library, _name));
}

/// One question to a security key, as P36 would ask it. Ends with 0 if Windows took it, whatever it then answered.
int Ask(HWND _window)
{
  const HMODULE library = Library();
  if (library == nullptr)
  {
    Say("  webauthn.dll can't be loaded (" + Hex(GetLastError()) + ")");
    return 1;
  }
  const auto version = Find<decltype(WebAuthNGetApiVersionNumber)>(library, "WebAuthNGetApiVersionNumber");
  const auto ask = Find<decltype(WebAuthNAuthenticatorGetAssertion)>(library, "WebAuthNAuthenticatorGetAssertion");
  const auto nameOf = Find<decltype(WebAuthNGetErrorName)>(library, "WebAuthNGetErrorName");
  if (version == nullptr || ask == nullptr)
    return 1;
  Say("  webauthn.dll is loaded, version " + std::to_string(version()));
  std::string json = R"({"type":"webauthn.get","challenge":"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA","origin":"https://trial.invalid"})";
  WEBAUTHN_CLIENT_DATA data{WEBAUTHN_CLIENT_DATA_CURRENT_VERSION, static_cast<DWORD>(json.size()), reinterpret_cast<PBYTE>(json.data()),
                            WEBAUTHN_HASH_ALGORITHM_SHA_256};
  WEBAUTHN_AUTHENTICATOR_GET_ASSERTION_OPTIONS options{};
  options.dwVersion = WEBAUTHN_AUTHENTICATOR_GET_ASSERTION_OPTIONS_VERSION_4;
  options.dwTimeoutMilliseconds = ASK_MILLISECONDS;
  options.dwAuthenticatorAttachment = WEBAUTHN_AUTHENTICATOR_ATTACHMENT_CROSS_PLATFORM;
  options.dwUserVerificationRequirement = WEBAUTHN_USER_VERIFICATION_REQUIREMENT_REQUIRED;
  GUID cancellation{};
  const auto getId = Find<decltype(WebAuthNGetCancellationId)>(library, "WebAuthNGetCancellationId");
  static const auto cancel = Find<decltype(WebAuthNCancelCurrentOperation)>(library, "WebAuthNCancelCurrentOperation");
  if (getId != nullptr && cancel != nullptr && SUCCEEDED(getId(&cancellation)))
  {
    options.pCancellationId = &cancellation;
    CloseHandle(CreateThread(
      nullptr, 0,
      [](void* _id) -> DWORD
      {
        Sleep(CANCEL_AFTER_MILLISECONDS);
        Say("  cancelled, with " + Hex(static_cast<unsigned long>(cancel(static_cast<const GUID*>(_id)))));
        return 0;
      },
      &cancellation, 0, nullptr));
  }
  PWEBAUTHN_ASSERTION assertion = nullptr;
  const ULONGLONG start = GetTickCount64();
  const HRESULT result = ask(_window, L"trial.invalid", &data, &options, &assertion);
  Say("  the question came back after " + std::to_string(GetTickCount64() - start) + " ms with " + Hex(static_cast<unsigned long>(result)) +
      (nameOf == nullptr ? "" : " " + Narrow(nameOf(result))));
  return 0;
}

BOOL CALLBACK Collect(HWND _window, LPARAM _list)
{
  if (IsWindowVisible(_window) != FALSE)
    reinterpret_cast<std::vector<HWND>*>(_list)->push_back(_window);
  return TRUE;
}

std::vector<HWND> Windows()
{
  std::vector<HWND> windows;
  EnumWindows(&Collect, reinterpret_cast<LPARAM>(&windows));
  return windows;
}

std::string Describe(HWND _window)
{
  std::array<wchar_t, 128> kind{};
  std::array<wchar_t, 128> title{};
  std::array<wchar_t, 512> program{};
  DWORD process = 0;
  auto programLength = static_cast<DWORD>(program.size());
  GetClassNameW(_window, kind.data(), static_cast<int>(kind.size()));
  GetWindowTextW(_window, title.data(), static_cast<int>(title.size()));
  GetWindowThreadProcessId(_window, &process);
  const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
  if (handle != nullptr)
  {
    QueryFullProcessImageNameW(handle, 0, program.data(), &programLength);
    CloseHandle(handle);
  }
  return "\"" + Narrow(title.data()) + "\" of class " + Narrow(kind.data()) + " by " + Narrow(program.data());
}

/// Lets the container run this program's file.
bool Grant(std::wstring _path, PSID _container)
{
  PACL dacl = nullptr;
  PACL updated = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (GetNamedSecurityInfoW(_path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor) !=
      ERROR_SUCCESS)
    return false;
  EXPLICIT_ACCESS_W access{};
  access.grfAccessPermissions = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
  access.grfAccessMode = SET_ACCESS;
  access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
  access.Trustee.ptstrName = static_cast<LPWSTR>(_container);
  const bool isGranted =
    SetEntriesInAclW(1, &access, dacl, &updated) == ERROR_SUCCESS &&
    SetNamedSecurityInfoW(_path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, updated, nullptr) == ERROR_SUCCESS;
  LocalFree(updated);
  LocalFree(descriptor);
  return isGranted;
}

/// How a process is started. Without a container it is not confined at all.
struct Confinement
{
  std::string says;
  PSID container = nullptr;
  bool isDrawing = false; // as the Screen process, which may reach user32
  std::vector<const wchar_t*> capabilities{};
  bool isLimited = false; // no AppContainer, but a job and what Windows lets a process give up
  bool isLow = false;     // low integrity
  bool isBare = false;    // no privileges and not an administrator
};

/// This account's token with less in it. Low integrity lets a process write next to nothing.
HANDLE LowerToken(bool _isLow, bool _isBare)
{
  HANDLE own = nullptr;
  HANDLE low = nullptr;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &own) == FALSE)
    return nullptr;
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> administrators{};
  auto bytes = static_cast<DWORD>(administrators.size());
  CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators.data(), &bytes);
  SID_AND_ATTRIBUTES denied{administrators.data(), 0};
  const BOOL isMade = CreateRestrictedToken(own, _isBare ? DISABLE_MAX_PRIVILEGE : 0, _isBare ? 1 : 0, _isBare ? &denied : nullptr, 0, nullptr, 0, nullptr, &low);
  CloseHandle(own);
  if (isMade == FALSE)
    return nullptr;
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> level{}; // medium is what an ordinary program of a person has
  bytes = static_cast<DWORD>(level.size());
  CreateWellKnownSid(_isLow ? WinLowLabelSid : WinMediumLabelSid, nullptr, level.data(), &bytes);
  TOKEN_MANDATORY_LABEL label{{level.data(), SE_GROUP_INTEGRITY}};
  return SetTokenInformation(low, TokenIntegrityLevel, &label, sizeof(label) + bytes) == FALSE ? nullptr : low;
}

/// Starts this program to ask once, and says which windows appeared meanwhile.
void Run(const std::wstring& _path, const Confinement& _confinement, HWND _window, PROCESS_INFORMATION* _outHeld = nullptr)
{
  Say(_confinement.says + (_outHeld != nullptr ? ", only to hold a window:" : _window == nullptr ? ", naming no window:" : ", naming a window of another process:"));
  const auto derive = reinterpret_cast<decltype(&DeriveCapabilitySidsFromName)>(
    GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "DeriveCapabilitySidsFromName"));
  std::vector<SID_AND_ATTRIBUTES> held;
  for (const wchar_t* name : _confinement.capabilities)
  {
    PSID* groups = nullptr;
    PSID* sids = nullptr;
    DWORD groupCount = 0;
    DWORD sidCount = 0;
    if (derive == nullptr || derive(name, &groups, &groupCount, &sids, &sidCount) == FALSE || sidCount == 0)
      return Say("  no such capability");
    held.push_back({sids[0], SE_GROUP_ENABLED});
  }
  SECURITY_CAPABILITIES capabilities{_confinement.container, held.data(), static_cast<DWORD>(held.size()), 0};
  DWORD lessPrivileged = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
  DWORD childPolicy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
  DWORD64 mitigations = _confinement.isDrawing ? PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON
                                               : PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON;
  HANDLE output = nullptr;
  DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_OUTPUT_HANDLE), GetCurrentProcess(), &output, 0, TRUE, DUPLICATE_SAME_ACCESS);
  SIZE_T bytes = 0;
  InitializeProcThreadAttributeList(nullptr, 6, 0, &bytes);
  std::vector<std::uint8_t> storage(bytes);
  auto* const list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdOutput = output;
  startup.StartupInfo.hStdError = output;
  startup.lpAttributeList = list;
  std::wstring commandLine = L"\"" + _path + (_outHeld != nullptr ? L"\" hold" : L"\" ask " + std::to_wstring(reinterpret_cast<std::uintptr_t>(_window)));
  PROCESS_INFORMATION created{};
  bool isStarted = InitializeProcThreadAttributeList(list, 6, 0, &bytes) != FALSE &&
                   UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof(output), nullptr, nullptr) != FALSE;
  if (isStarted && _confinement.container != nullptr)
    isStarted =
      UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr) &&
      UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, &lessPrivileged, sizeof(lessPrivileged),
                                nullptr, nullptr) &&
      UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &childPolicy, sizeof(childPolicy), nullptr, nullptr) &&
      UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigations, sizeof(mitigations), nullptr, nullptr);
  constexpr DWORD64 GIVEN_UP = PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON |
                               PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
                               PROCESS_CREATION_MITIGATION_POLICY_BLOCK_NON_MICROSOFT_BINARIES_ALWAYS_ON |
                               PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
                               PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON |
                               PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON;
  // This program is not signed by Microsoft, and that policy starts nothing else: it is left out of what is tried.
  DWORD64 givenUp = GIVEN_UP & ~PROCESS_CREATION_MITIGATION_POLICY_BLOCK_NON_MICROSOFT_BINARIES_ALWAYS_ON;
  HANDLE job = nullptr;
  HANDLE token = nullptr;
  if (isStarted && _confinement.isLimited)
  {
    job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
      JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    JOBOBJECT_BASIC_UI_RESTRICTIONS noUse{JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_WRITECLIPBOARD |
                                          JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS |
                                          JOB_OBJECT_UILIMIT_GLOBALATOMS | JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_EXITWINDOWS};
    isStarted = SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE &&
                SetInformationJobObject(job, JobObjectBasicUIRestrictions, &noUse, sizeof(noUse)) != FALSE &&
                UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr) != FALSE &&
                UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &childPolicy, sizeof(childPolicy), nullptr,
                                          nullptr) != FALSE &&
                UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &givenUp, sizeof(givenUp), nullptr, nullptr) !=
                  FALSE;
    if (_confinement.isLow || _confinement.isBare)
    {
      token = LowerToken(_confinement.isLow, _confinement.isBare);
      isStarted = isStarted && token != nullptr;
    }
  }
  const std::vector<HWND> before = Windows();
  isStarted = isStarted && CreateProcessAsUserW(token, _path.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                                          EXTENDED_STARTUPINFO_PRESENT | DETACHED_PROCESS, nullptr, nullptr, &startup.StartupInfo,
                                          &created) != FALSE;
  const DWORD error = GetLastError();
  CloseHandle(output);
  if (!isStarted)
    return Say("  it can't be started (" + Hex(error) + ")");
  if (_outHeld != nullptr)
  {
    *_outHeld = created;
    return;
  }
  if (WaitForSingleObject(created.hProcess, LOOK_AFTER_MILLISECONDS) != WAIT_OBJECT_0)
  {
    bool hasAny = false;
    for (const HWND window : Windows())
    {
      bool isNew = true;
      for (const HWND old : before)
        isNew = isNew && old != window;
      if (isNew)
        Say("  WINDOW " + Describe(window));
      hasAny = hasAny || isNew;
    }
    if (!hasAny)
      Say("  still asking, and no window appeared");
  }
  // Windows's window may outlast the time given with the question, so the process is ended.
  if (WaitForSingleObject(created.hProcess, CHILD_WAIT_MILLISECONDS) != WAIT_OBJECT_0)
  {
    Say("  no answer in time, so it is ended");
    if (job != nullptr)
      TerminateJobObject(job, ERROR_TIMEOUT);
    else
      TerminateProcess(created.hProcess, ERROR_TIMEOUT);
    WaitForSingleObject(created.hProcess, INFINITE);
  }
  DWORD result = 0;
  GetExitCodeProcess(created.hProcess, &result);
  if (result > 1)
    Say("  it ended with " + Hex(result));
  CloseHandle(created.hThread);
  CloseHandle(created.hProcess);
  if (job != nullptr)
    CloseHandle(job);
  for (int wait = 0; wait < 10; ++wait)
  {
    Sleep(100);
    std::string left;
    for (const HWND window : Windows())
    {
      if (std::find(before.begin(), before.end(), window) == before.end())
        left += " " + Describe(window);
    }
    Say("  after " + std::to_string((wait + 1) * 100) + " ms:" + (left.empty() ? " no new window" : left));
    if (left.empty())
      break;
  }
  Sleep(1'500);
  for (const HWND window : Windows())
  {
    bool isNew = true;
    for (const HWND old : before)
      isNew = isNew && old != window;
    if (isNew)
      Say("  STILL THERE after the process ended: " + Describe(window));
  }
}

/// The first visible window of a process, or none.
HWND WindowOf(DWORD _process)
{
  for (const HWND window : Windows())
  {
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner == _process)
      return window;
  }
  return nullptr;
}

int Hold()
{
  CreateWindowExW(0, L"STATIC", L"NeuronCore confined trial", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 200, 600, 400, nullptr, nullptr,
                  nullptr, nullptr);
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0)
    DispatchMessageW(&message);
  return 0;
}

int Trial()
{
  const HMODULE library = Library();
  const auto version = library == nullptr ? nullptr : Find<decltype(WebAuthNGetApiVersionNumber)>(library, "WebAuthNGetApiVersionNumber");
  Say("WebAuthn's functions: " + (version == nullptr ? std::string("missing") : "version " + std::to_string(version())));
  std::wstring path(32'768, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
  const HWND window = CreateWindowExW(0, L"STATIC", L"NeuronCore trial", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 600, 400, nullptr,
                                      nullptr, nullptr, nullptr);
  SetForegroundWindow(window);

  PSID container = nullptr;
  HRESULT made = CreateAppContainerProfile(CONTAINER_NAME, CONTAINER_NAME, L"NeuronCore trial", nullptr, 0, &container);
  if (made == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
    made = DeriveAppContainerSidFromAppContainerName(CONTAINER_NAME, &container);
  if (FAILED(made) || !Grant(path, container))
  {
    Say("the AppContainer can't be made (" + Hex(static_cast<unsigned long>(made)) + ")");
    return 2;
  }
  PROCESS_INFORMATION holder{};
  Run(path, {"confined as the screen", container, true}, nullptr, &holder);
  Sleep(3'000);
  const HWND held = holder.hProcess == nullptr ? nullptr : WindowOf(holder.dwProcessId);
  Say(held == nullptr ? "the confined process has no window" : "the confined process has " + Describe(held));
  Confinement limited{"in a job and with what a process can give up"};
  limited.isLimited = true;
  limited.says = "the same, with medium integrity, no privileges and no administrator";
  limited.isBare = true;
  Run(path, limited, held);
  Run(path, limited, held); // whether an old window is in the way of the next question
  if (holder.hProcess != nullptr)
    TerminateProcess(holder.hProcess, 0);
  FreeSid(container);
  DeleteAppContainerProfile(CONTAINER_NAME);
  return 0;
}

} // namespace

int wmain(int _argumentCount, wchar_t** _arguments)
{
  if (_argumentCount == 3 && std::wstring(_arguments[1]) == L"ask")
    return Ask(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(std::stoull(_arguments[2]))));
  if (_argumentCount == 2 && std::wstring(_arguments[1]) == L"hold")
    return Hold();
  return Trial();
}
