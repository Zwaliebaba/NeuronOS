// Tries whether a program confined as NeuronCore's services are (ADR-025) reaches the TPM through Windows's key store.
// Run by TryKeyChip.py: KeyChipConfined <tpm|software>. It starts itself again in a less privileged AppContainer, the
// way Platform/Windows/WindowsPort.cpp starts a service, first with no capability and then with more, and stops at the
// first set that is enough. A trial for the owner's PC, no part of the product. It ends with 0 if some set was enough.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <aclapi.h>
#include <bcrypt.h>
#include <ncrypt.h>
#include <sddl.h>
#include <userenv.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ncrypt.lib")
#pragma comment(lib, "userenv.lib")

namespace
{

constexpr wchar_t CONTAINER_NAME[] = L"NeuronCore.KeyChipTrial";
constexpr DWORD CHILD_WAIT_MILLISECONDS = 40'000;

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

/// Says how one step went, and whether it went well.
bool Step(const char* _name, SECURITY_STATUS _status)
{
  Say(std::string("  ") + (_status == ERROR_SUCCESS ? "ok      " : "REFUSED ") + _name +
      (_status == ERROR_SUCCESS ? "" : " (" + Hex(static_cast<unsigned long>(_status)) + ")"));
  return _status == ERROR_SUCCESS;
}

SECURITY_STATUS Make(NCRYPT_PROV_HANDLE _provider, const wchar_t* _algorithm, const std::wstring& _name)
{
  NCRYPT_KEY_HANDLE key = 0;
  SECURITY_STATUS status = NCryptCreatePersistedKey(_provider, &key, _algorithm, _name.c_str(), 0, 0);
  if (status == ERROR_SUCCESS)
    status = NCryptFinalizeKey(key, NCRYPT_SILENT_FLAG);
  if (key != 0)
    NCryptFreeObject(key);
  return status;
}

void Delete(NCRYPT_PROV_HANDLE _provider, const std::wstring& _name)
{
  NCRYPT_KEY_HANDLE key = 0;
  SECURITY_STATUS status = NCryptOpenKey(_provider, &key, _name.c_str(), 0, NCRYPT_SILENT_FLAG);
  if (status == ERROR_SUCCESS)
    status = NCryptDeleteKey(key, NCRYPT_SILENT_FLAG);
  Step("deleting its key", status);
}

/// Agrees with P-256's base point. The secret is then the x of the key's own public point, so no arithmetic is needed.
SECURITY_STATUS AgreeWithBasePoint(NCRYPT_PROV_HANDLE _provider, NCRYPT_KEY_HANDLE _key, bool& _outRight)
{
  static constexpr std::array<std::uint8_t, 64> BASE_POINT = {
    0x6B, 0x17, 0xD1, 0xF2, 0xE1, 0x2C, 0x42, 0x47, 0xF8, 0xBC, 0xE6, 0xE5, 0x63, 0xA4, 0x40, 0xF2, 0x77, 0x03, 0x7D, 0x81, 0x2D, 0xEB,
    0x33, 0xA0, 0xF4, 0xA1, 0x39, 0x45, 0xD8, 0x98, 0xC2, 0x96, 0x4F, 0xE3, 0x42, 0xE2, 0xFE, 0x1A, 0x7F, 0x9B, 0x8E, 0xE7, 0xEB, 0x4A,
    0x7C, 0x0F, 0x9E, 0x16, 0x2B, 0xCE, 0x33, 0x57, 0x6B, 0x31, 0x5E, 0xCE, 0xCB, 0xB6, 0x40, 0x68, 0x37, 0xBF, 0x51, 0xF5};
  struct Blob
  {
    BCRYPT_ECCKEY_BLOB header;
    std::array<std::uint8_t, 64> point;
  };
  static_assert(sizeof(Blob) == 72);
  Blob peerBlob{{BCRYPT_ECDH_PUBLIC_P256_MAGIC, 32}, BASE_POINT};
  Blob own{};
  std::array<std::uint8_t, 128> raw{};
  DWORD bytes = 0;
  NCRYPT_KEY_HANDLE peer = 0;
  NCRYPT_SECRET_HANDLE secret = 0;
  SECURITY_STATUS status =
    NCryptExportKey(_key, 0, BCRYPT_ECCPUBLIC_BLOB, nullptr, reinterpret_cast<PBYTE>(&own), sizeof(own), &bytes, NCRYPT_SILENT_FLAG);
  if (status == ERROR_SUCCESS)
    status = NCryptImportKey(_provider, 0, BCRYPT_ECCPUBLIC_BLOB, nullptr, &peer, reinterpret_cast<PBYTE>(&peerBlob), sizeof(peerBlob), 0);
  if (status == ERROR_SUCCESS)
    status = NCryptSecretAgreement(_key, peer, &secret, NCRYPT_SILENT_FLAG);
  if (status == ERROR_SUCCESS)
    status = NCryptDeriveKey(secret, BCRYPT_KDF_RAW_SECRET, nullptr, raw.data(), static_cast<DWORD>(raw.size()), &bytes, 0);
  _outRight = status == ERROR_SUCCESS && bytes == 32;
  for (std::size_t index = 0; _outRight && index < 32; ++index)
    _outRight = raw[index] == own.point[31 - index];
  if (secret != 0)
    NCryptFreeObject(secret);
  if (peer != 0)
    NCryptFreeObject(peer);
  return status;
}

/// What the confined program does. True if all that the broker needs works.
bool TryKeys(const wchar_t* _provider, const std::wstring& _ownName, const std::wstring& _outerName)
{
  NCRYPT_PROV_HANDLE provider = 0;
  if (!Step("opening the key store", NCryptOpenStorageProvider(&provider, _provider, 0)))
    return false;
  bool isGood = false;
  if (Step("making a key", Make(provider, BCRYPT_ECDH_P256_ALGORITHM, _ownName)))
  {
    NCRYPT_KEY_HANDLE key = 0;
    if (Step("opening it again by its name", NCryptOpenKey(provider, &key, _ownName.c_str(), 0, NCRYPT_SILENT_FLAG)))
    {
      bool isRight = false;
      isGood = Step("agreeing a raw secret", AgreeWithBasePoint(provider, key, isRight)) && isRight;
      if (!isRight)
        Say("  the secret is NOT right");
      NCryptFreeObject(key);
    }
    Delete(provider, _ownName);
  }
  NCRYPT_KEY_HANDLE outer = 0;
  const SECURITY_STATUS outerStatus = NCryptOpenKey(provider, &outer, _outerName.c_str(), 0, NCRYPT_SILENT_FLAG);
  Say(std::string("  for information: a key made outside its confinement ") +
      (outerStatus == ERROR_SUCCESS ? "CAN be opened" : "can't be opened (" + Hex(static_cast<unsigned long>(outerStatus)) + ")"));
  if (outer != 0)
    NCryptFreeObject(outer);
  NCryptFreeObject(provider);
  return isGood;
}

/// Lets the container run this program's file. The entry stays on this trial's own file and on no other.
bool Grant(std::wstring& _path, PSID _container)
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

/// Starts this program confined, holding the named capabilities, and waits for it. Its exit status, or an error.
DWORD RunConfined(std::wstring& _path, PSID _container, const std::vector<const wchar_t*>& _names, const std::wstring& _arguments)
{
  const auto derive = reinterpret_cast<decltype(&DeriveCapabilitySidsFromName)>(
    GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "DeriveCapabilitySidsFromName"));
  std::vector<SID_AND_ATTRIBUTES> held;
  for (const wchar_t* name : _names)
  {
    PSID* groups = nullptr;
    PSID* sids = nullptr;
    DWORD groupCount = 0;
    DWORD sidCount = 0;
    if (derive == nullptr || derive(name, &groups, &groupCount, &sids, &sidCount) == FALSE || sidCount == 0)
      return ERROR_NOT_FOUND;
    held.push_back({sids[0], SE_GROUP_ENABLED}); // freed with the process, which ends soon
  }
  SECURITY_CAPABILITIES capabilities{_container, held.empty() ? nullptr : held.data(), static_cast<DWORD>(held.size()), 0};
  DWORD lessPrivileged = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
  DWORD childPolicy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
  DWORD64 mitigations = PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON;
  HANDLE output = nullptr;
  if (DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_OUTPUT_HANDLE), GetCurrentProcess(), &output, 0, TRUE, DUPLICATE_SAME_ACCESS) ==
      FALSE)
    return GetLastError();

  SIZE_T bytes = 0;
  InitializeProcThreadAttributeList(nullptr, 5, 0, &bytes);
  std::vector<std::uint8_t> storage(bytes);
  auto* const list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdOutput = output;
  startup.StartupInfo.hStdError = output;
  startup.lpAttributeList = list;
  std::array<wchar_t, MAX_PATH> system{};
  GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
  std::wstring commandLine = L"\"" + _path + L"\" " + _arguments;
  PROCESS_INFORMATION created{};
  const bool isStarted =
    InitializeProcThreadAttributeList(list, 5, 0, &bytes) != FALSE &&
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr) &&
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, &lessPrivileged, sizeof(lessPrivileged),
                              nullptr, nullptr) &&
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &childPolicy, sizeof(childPolicy), nullptr, nullptr) &&
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigations, sizeof(mitigations), nullptr, nullptr) &&
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof(output), nullptr, nullptr) &&
    CreateProcessW(_path.c_str(), commandLine.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | DETACHED_PROCESS, nullptr,
                   system.data(), &startup.StartupInfo, &created) != FALSE;
  DWORD result = isStarted ? ERROR_SUCCESS : GetLastError();
  CloseHandle(output);
  if (!isStarted)
  {
    Say("  it can't be started (" + Hex(result) + ")");
    return result == ERROR_SUCCESS ? ERROR_GEN_FAILURE : result;
  }
  if (WaitForSingleObject(created.hProcess, CHILD_WAIT_MILLISECONDS) != WAIT_OBJECT_0)
  {
    Say("  it hangs, and is stopped");
    TerminateProcess(created.hProcess, ERROR_TIMEOUT);
    WaitForSingleObject(created.hProcess, INFINITE);
  }
  GetExitCodeProcess(created.hProcess, &result);
  if (result > 1)
    Say("  it ended with " + Hex(result));
  CloseHandle(created.hThread);
  CloseHandle(created.hProcess);
  return result;
}

int Trial(const std::wstring& _kind, const wchar_t* _provider)
{
  std::wstring path(32'768, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
  PSID container = nullptr;
  HRESULT made = CreateAppContainerProfile(CONTAINER_NAME, CONTAINER_NAME, L"NeuronCore trial", nullptr, 0, &container);
  if (made == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
    made = DeriveAppContainerSidFromAppContainerName(CONTAINER_NAME, &container);
  if (FAILED(made))
  {
    Say("the AppContainer can't be made (" + Hex(static_cast<unsigned long>(made)) + ")");
    return 2;
  }
  if (!Grant(path, container))
  {
    Say("the AppContainer can't be given this program's file");
    DeleteAppContainerProfile(CONTAINER_NAME);
    return 2;
  }

  const std::wstring name = L"NeuronCore confined trial " + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(GetCurrentProcessId());
  const std::wstring outerName = name + L"-outer";
  NCRYPT_PROV_HANDLE provider = 0;
  bool hasOuter = false;
  if (NCryptOpenStorageProvider(&provider, _provider, 0) == ERROR_SUCCESS)
    hasOuter = Make(provider, BCRYPT_ECDH_P256_ALGORITHM, outerName) == ERROR_SUCCESS;

  struct CapabilitySet
  {
    const char* says;
    std::vector<const wchar_t*> names;
  };
  const std::array<CapabilitySet, 5> sets = {{
    {"no capability, as the broker is today", {}},
    {"lpacCryptoServices", {L"lpacCryptoServices"}},
    {"registryRead", {L"registryRead"}},
    {"lpacCryptoServices and registryRead", {L"lpacCryptoServices", L"registryRead"}},
    {"lpacCryptoServices, registryRead and lpacCom", {L"lpacCryptoServices", L"registryRead", L"lpacCom"}},
  }};
  int result = 1;
  int number = 0;
  for (const CapabilitySet& set : sets)
  {
    Say(std::string("confined with ") + set.says + ":");
    const std::wstring arguments = L"child " + _kind + L" \"" + name + L"-" + std::to_wstring(++number) + L"\" \"" + outerName + L"\"";
    if (RunConfined(path, container, set.names, arguments) == 0)
    {
      Say("ENOUGH: " + std::string(set.says));
      result = 0;
      break;
    }
  }
  if (result != 0)
    Say("NOT ENOUGH: no set of capabilities that was tried");
  if (hasOuter)
  {
    NCRYPT_KEY_HANDLE outer = 0;
    if (NCryptOpenKey(provider, &outer, outerName.c_str(), 0, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS ||
        NCryptDeleteKey(outer, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS)
      Say("the trial's outer key could not be deleted");
  }
  if (provider != 0)
    NCryptFreeObject(provider);
  FreeSid(container);
  DeleteAppContainerProfile(CONTAINER_NAME);
  return result;
}

} // namespace

int wmain(int _argumentCount, wchar_t** _arguments)
{
  const std::vector<std::wstring> arguments(_arguments, _arguments + _argumentCount);
  const bool isChild = arguments.size() == 5 && arguments[1] == L"child";
  if (!isChild && arguments.size() != 2)
    return 2;
  const std::wstring& kind = arguments[isChild ? 2 : 1];
  if (kind != L"tpm" && kind != L"software")
    return 2;
  const wchar_t* const provider = kind == L"tpm" ? MS_PLATFORM_CRYPTO_PROVIDER : MS_KEY_STORAGE_PROVIDER;
  if (isChild)
    return TryKeys(provider, arguments[3], arguments[4]) ? 0 : 1;
  return Trial(kind, provider);
}
