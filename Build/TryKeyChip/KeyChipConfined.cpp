// Tries whether a program confined as NeuronCore's services are (ADR-025) reaches the TPM through Windows's key store, and
// if not, what stops it. Run by TryKeyChip.py: KeyChipConfined <tpm|software>. It starts itself again in eleven ways, from
// not confined at all to confined as `Chip` would be (ADR-146, with the second fence of ADR-147), and each start says what
// it reached and what Windows refused. A trial for the owner's PC, no part of the product. It ends with 0 if a start in an
// AppContainer reached the keys.
//
// KeyChipConfined count <commands> is another trial, which TryKeyChip.py --count starts: each way sends the TPM the commands
// that the script wrote, for a counter in it (ADR-154).
//
// It makes test keys whose names begin "NeuronCore confined trial" and deletes them. It never gives a wrong authorization,
// changes no setting, and sends the TPM one command of its own, which only reads.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <aclapi.h>
#include <bcrypt.h>
#include <ncrypt.h>
#include <sddl.h>
#include <userenv.h>

#include <algorithm>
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

/// Deletes an open key. The TPM's provider answers NTE_BAD_FLAGS to the silent flag here, and takes none.
SECURITY_STATUS DeleteOpened(NCRYPT_KEY_HANDLE _key)
{
  SECURITY_STATUS status = NCryptDeleteKey(_key, NCRYPT_SILENT_FLAG);
  if (status == NTE_BAD_FLAGS)
    status = NCryptDeleteKey(_key, 0);
  if (status != ERROR_SUCCESS)
    NCryptFreeObject(_key); // a deleted key's handle is freed by the deleting
  return status;
}

void Delete(NCRYPT_PROV_HANDLE _provider, const std::wstring& _name)
{
  NCRYPT_KEY_HANDLE key = 0;
  SECURITY_STATUS status = NCryptOpenKey(_provider, &key, _name.c_str(), 0, NCRYPT_SILENT_FLAG);
  if (status == ERROR_SUCCESS)
    status = DeleteOpened(key);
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

/// Says whether one of Windows's errors came, by its number.
bool Win32Step(const std::string& _name, DWORD _error)
{
  Say(std::string("  ") + (_error == ERROR_SUCCESS ? "ok      " : "REFUSED ") + _name +
      (_error == ERROR_SUCCESS ? "" : " (Windows error " + std::to_string(_error) + ")"));
  return _error == ERROR_SUCCESS;
}

/// Windows's error for a call that just failed, or none.
DWORD ErrorIf(bool _hasFailed)
{
  return _hasFailed ? GetLastError() : static_cast<DWORD>(ERROR_SUCCESS);
}

std::string Narrow(const char* _name)
{
  std::string text;
  for (const char* at = _name; *at != '\0' && text.size() < 64; ++at)
    text.push_back(*at >= 0x20 && *at < 0x7F ? *at : '?');
  return text;
}

/// Loads each library that `_library` names in its own file, at its start and for later, and says which don't load here.
/// The file is only mapped for this, so nothing of it runs.
void SayWhatItNeeds(const wchar_t* _library, const char* _says)
{
  const HMODULE mapped = LoadLibraryExW(_library, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE | LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (mapped == nullptr)
  {
    Win32Step(std::string("reading the file of ") + _says, ErrorIf(true));
    return;
  }
  const auto* const base = reinterpret_cast<const std::uint8_t*>(reinterpret_cast<ULONG_PTR>(mapped) & ~static_cast<ULONG_PTR>(3));
  const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
  const DWORD imageBytes = headers->OptionalHeader.SizeOfImage;
  std::vector<std::string> names;
  std::size_t laterCount = 0;
  const auto take = [&](DWORD _nameAt)
  {
    if (_nameAt != 0 && _nameAt < imageBytes - 64 && names.size() < 512)
      names.push_back(Narrow(reinterpret_cast<const char*>(base + _nameAt)));
  };
  if (dos->e_magic == IMAGE_DOS_SIGNATURE && headers->Signature == IMAGE_NT_SIGNATURE &&
      headers->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR_MAGIC)
  {
    const IMAGE_DATA_DIRECTORY& imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress != 0 && imports.VirtualAddress < imageBytes)
    {
      for (const auto* entry = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
           entry->Name != 0 && reinterpret_cast<const std::uint8_t*>(entry + 1) <= base + imageBytes; ++entry)
        take(entry->Name);
    }
    const std::size_t atStartCount = names.size();
    const IMAGE_DATA_DIRECTORY& later = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
    if (later.VirtualAddress != 0 && later.VirtualAddress < imageBytes)
    {
      for (const auto* entry = reinterpret_cast<const IMAGE_DELAYLOAD_DESCRIPTOR*>(base + later.VirtualAddress);
           entry->DllNameRVA != 0 && reinterpret_cast<const std::uint8_t*>(entry + 1) <= base + imageBytes; ++entry)
        take(entry->DllNameRVA);
    }
    laterCount = names.size() - atStartCount;
  }
  std::string windowed;
  std::string failed;
  for (const std::string& name : names)
  {
    std::string lower = name;
    for (char& letter : lower)
      letter = letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter + 32) : letter;
    if (lower.starts_with("user32") || lower.starts_with("gdi32") || lower.starts_with("credui") || lower.starts_with("ext-ms-win-ntuser") ||
        lower.starts_with("ext-ms-win-rtcore-ntuser") || lower.starts_with("ole32") || lower.starts_with("comctl32") ||
        lower.starts_with("shell32"))
      windowed += (windowed.empty() ? "" : ", ") + name;
    const DWORD loaded = ErrorIf(LoadLibraryExA(name.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr);
    if (loaded != ERROR_SUCCESS)
      failed += (failed.empty() ? "" : ", ") + name + " (Windows error " + std::to_string(loaded) + ")";
  }
  Say(std::string("  ") + _says + " names " + std::to_string(names.size() - laterCount) + " libraries for its start and " +
      std::to_string(laterCount) + " for later");
  Say("    of those that make windows: " + (windowed.empty() ? std::string("none") : windowed));
  Say("    do not load here: " + (failed.empty() ? std::string("none") : failed));
  FreeLibrary(mapped);
}

/// Asks the TPM through Windows's own service for it, which the TPM's key store uses underneath. The one command only reads.
void TryTpmService()
{
  const HMODULE tbs = LoadLibraryExW(L"tbs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (tbs == nullptr)
  {
    Win32Step("loading Windows's library for the TPM, tbs.dll", ErrorIf(true));
    return;
  }
  using Create = UINT32(WINAPI*)(const void*, void**);
  using Close = UINT32(WINAPI*)(void*);
  using Info = UINT32(WINAPI*)(UINT32, void*);
  using Submit = UINT32(WINAPI*)(void*, UINT32, UINT32, const BYTE*, UINT32, BYTE*, UINT32*);
  const auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsi_Context_Create")));
  const auto close = reinterpret_cast<Close>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsip_Context_Close")));
  const auto info = reinterpret_cast<Info>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsi_GetDeviceInfo")));
  const auto submit = reinterpret_cast<Submit>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsip_Submit_Command")));
  if (create == nullptr || close == nullptr || info == nullptr || submit == nullptr)
  {
    Say("  tbs.dll lacks a function that this trial calls");
    return;
  }
  std::array<UINT32, 4> device{};
  Step("asking Windows which TPM there is (Tbsi_GetDeviceInfo)", static_cast<SECURITY_STATUS>(info(sizeof(device), device.data())));
  const std::array<UINT32, 2> parameters = {2, 1u << 2}; // TBS_CONTEXT_PARAMS2: version 2, a TPM 2.0
  void* context = nullptr;
  if (!Step("opening the TPM's service (Tbsi_Context_Create)", static_cast<SECURITY_STATUS>(create(parameters.data(), &context))))
    return;
  // TPM2_GetCapability(TPM_CAP_TPM_PROPERTIES, the count of wrong tries, 1), without a session.
  static constexpr std::array<BYTE, 22> COMMAND = {0x80, 0x01, 0, 0, 0, 22, 0, 0, 0x01, 0x7A, 0, 0, 0, 6, 0, 0, 0x02, 0x0E, 0, 0, 0, 1};
  std::array<BYTE, 512> answer{};
  auto answerBytes = static_cast<UINT32>(answer.size());
  const UINT32 sent = submit(context, 0, 200, COMMAND.data(), static_cast<UINT32>(COMMAND.size()), answer.data(), &answerBytes);
  if (Step("sending the TPM a command that reads (Tbsip_Submit_Command)", static_cast<SECURITY_STATUS>(sent)) && answerBytes >= 10)
  {
    const unsigned long code = (static_cast<unsigned long>(answer[6]) << 24) | (static_cast<unsigned long>(answer[7]) << 16) |
                               (static_cast<unsigned long>(answer[8]) << 8) | answer[9];
    Say("    the TPM answered " + Hex(code) + (code == 0 ? ", which is success" : ""));
  }
  close(context);
}

/// What the TPM's key store may want from Windows, each tried by itself, so that a refusal has a name.
void SayWhatIsRefused()
{
  Say("  what stands between this program and the TPM's key store:");
  const HMODULE store = LoadLibraryExW(L"PCPKsp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  Win32Step("loading the TPM's key store itself, PCPKsp.dll", ErrorIf(store == nullptr));
  SayWhatItNeeds(L"PCPKsp.dll", "PCPKsp.dll");
  Win32Step("loading user32.dll, for information", ErrorIf(LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr));
  TryTpmService();
  for (const wchar_t* path : {L"SYSTEM\\CurrentControlSet\\Control\\Cryptography\\Providers\\Microsoft Platform Crypto Provider",
                              L"SYSTEM\\CurrentControlSet\\Control\\Cryptography\\Providers\\Microsoft Software Key Storage Provider",
                              L"SYSTEM\\CurrentControlSet\\Control\\Cryptography\\Providers",
                              L"SYSTEM\\CurrentControlSet\\Control\\Cryptography\\Configuration\\Local",
                              L"SYSTEM\\CurrentControlSet\\Services\\TPM",
                              L"SYSTEM\\CurrentControlSet\\Services\\TPM\\WMI",
                              L"SYSTEM\\CurrentControlSet\\Services\\TBS",
                              L"SOFTWARE\\Microsoft\\Tpm",
                              L"SOFTWARE\\Policies\\Microsoft\\TPM",
                              L"SOFTWARE\\Microsoft\\Cryptography"})
  {
    HKEY key = nullptr;
    const LSTATUS opened = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);
    std::string name;
    for (const wchar_t* at = path; *at != L'\0'; ++at)
      name.push_back(static_cast<char>(*at));
    if (opened == ERROR_FILE_NOT_FOUND)
      Say("  absent  the registry's HKLM\\" + name);
    else
      Win32Step("reading the registry's HKLM\\" + name, static_cast<DWORD>(opened));
    if (key != nullptr)
      RegCloseKey(key);
  }
  // Where Windows keeps this account's TPM keys, as wrapped files. The path has the account's name, so it isn't said.
  std::array<wchar_t, MAX_PATH> local{};
  const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), static_cast<DWORD>(local.size()));
  if (length == 0 || length >= local.size())
  {
    Say("  this program is told no folder for its data (LOCALAPPDATA)");
    return;
  }
  const std::wstring folder(local.data(), length);
  Say(std::string("  its folder for data is ") + (folder.find(L"\\Packages\\") != std::wstring::npos ? "the AppContainer's own" : "the account's"));
  const std::wstring keys = folder + L"\\Microsoft\\Crypto\\PCPKSP";
  const DWORD seen = ErrorIf(GetFileAttributesW(keys.c_str()) == INVALID_FILE_ATTRIBUTES);
  if (seen == ERROR_FILE_NOT_FOUND || seen == ERROR_PATH_NOT_FOUND)
    Say("  absent  the folder of TPM keys in it");
  else
    Win32Step("seeing the folder of TPM keys in it", seen);
  const std::wstring file = folder + L"\\NeuronCore-trial-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
  const HANDLE written = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  Win32Step("writing a file in its folder for data, which is deleted at once", ErrorIf(written == INVALID_HANDLE_VALUE));
  if (written != INVALID_HANDLE_VALUE)
    CloseHandle(written);
}

/// Sends the TPM the commands that TryKeyChip.py wrote, each as name=hex with commas between, and says how each went. They
/// raise and read a counter that the script made, and make and delete one of this program's own (ADR-154).
bool TryCount(const std::wstring& _commands)
{
  const HMODULE tbs = LoadLibraryExW(L"tbs.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (tbs == nullptr)
  {
    Win32Step("loading Windows's library for the TPM, tbs.dll", ErrorIf(true));
    return false;
  }
  using Create = UINT32(WINAPI*)(const void*, void**);
  using Close = UINT32(WINAPI*)(void*);
  using Submit = UINT32(WINAPI*)(void*, UINT32, UINT32, const BYTE*, UINT32, BYTE*, UINT32*);
  const auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsi_Context_Create")));
  const auto close = reinterpret_cast<Close>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsip_Context_Close")));
  const auto submit = reinterpret_cast<Submit>(reinterpret_cast<void*>(GetProcAddress(tbs, "Tbsip_Submit_Command")));
  if (create == nullptr || close == nullptr || submit == nullptr)
    return false;
  const std::array<UINT32, 2> parameters = {2, 1u << 2}; // TBS_CONTEXT_PARAMS2: version 2, a TPM 2.0
  void* context = nullptr;
  if (!Step("opening the TPM's service (Tbsi_Context_Create)", static_cast<SECURITY_STATUS>(create(parameters.data(), &context))))
    return false;
  bool isGood = true;
  std::size_t at = 0;
  while (at < _commands.size())
  {
    const std::size_t end = std::min(_commands.find(L',', at), _commands.size());
    const std::size_t equals = _commands.find(L'=', at);
    if (equals == std::wstring::npos || equals >= end || end - equals > 1024)
      break;
    std::string name;
    for (std::size_t index = at; index < equals && name.size() < 16; ++index)
      name.push_back(_commands[index] >= L'a' && _commands[index] <= L'z' ? static_cast<char>(_commands[index]) : '?');
    std::vector<BYTE> command;
    const auto digit = [](wchar_t _letter) -> BYTE
    {
      return static_cast<BYTE>(_letter >= L'0' && _letter <= L'9' ? _letter - L'0' : _letter >= L'a' && _letter <= L'f' ? _letter - L'a' + 10 : 0);
    };
    for (std::size_t index = equals + 1; index + 1 < end; index += 2)
      command.push_back(static_cast<BYTE>(digit(_commands[index]) << 4 | digit(_commands[index + 1])));
    std::array<BYTE, 512> answer{};
    auto answerBytes = static_cast<UINT32>(answer.size());
    const UINT32 sent = submit(context, 0, 200, command.data(), static_cast<UINT32>(command.size()), answer.data(), &answerBytes);
    unsigned long code = 0xFFFFFFFF;
    if (sent == 0 && answerBytes >= 10)
      code = (static_cast<unsigned long>(answer[6]) << 24) | (static_cast<unsigned long>(answer[7]) << 16) |
             (static_cast<unsigned long>(answer[8]) << 8) | answer[9];
    std::string says = "the counter: " + name;
    if (sent != 0)
      says += " (Windows answered " + Hex(sent) + ")";
    else if (code != 0)
      says += " (the TPM answered " + Hex(code) + ")";
    else if (name == "read" && answerBytes >= 24)
    {
      unsigned long long count = 0;
      for (std::size_t index = 16; index < 24; ++index)
        count = count << 8 | answer[index];
      says += ", it reads " + std::to_string(count);
    }
    Say(std::string("  ") + (sent == 0 && code == 0 ? "ok      " : "REFUSED ") + says);
    isGood = isGood && sent == 0 && code == 0;
    at = end + 1;
  }
  close(context);
  return isGood;
}

/// What a program that was broken into could do beside its job: use the account's software keys, and write to the one
/// registry key of the whole machine that every AppContainer may write to (ADR-147). The key is opened for writing and
/// nothing is written.
void SayWhatElseItReaches(const std::wstring& _softwareName)
{
  if (!_softwareName.empty())
  {
    NCRYPT_PROV_HANDLE software = 0;
    NCRYPT_KEY_HANDLE key = 0;
    SECURITY_STATUS status = NCryptOpenStorageProvider(&software, MS_KEY_STORAGE_PROVIDER, 0);
    if (status == ERROR_SUCCESS)
      status = NCryptOpenKey(software, &key, _softwareName.c_str(), 0, NCRYPT_SILENT_FLAG);
    Say(std::string("  for information: a software key of the account's, made outside, ") +
        (status == ERROR_SUCCESS ? "CAN be opened" : "can't be opened (" + Hex(static_cast<unsigned long>(status)) + ")"));
    if (key != 0)
      NCryptFreeObject(key);
    if (software != 0)
      NCryptFreeObject(software);
  }
  HKEY open = nullptr;
  const LSTATUS opened = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\PlayReady\\Troubleshooter", 0, KEY_SET_VALUE, &open);
  Say(std::string("  for information: the registry key that every AppContainer may write to ") +
      (opened == ERROR_SUCCESS ? "IS OPEN for writing here" : "is closed for writing here (Windows error " + std::to_string(opened) + ")"));
  if (open != nullptr)
    RegCloseKey(open);
}

/// What the confined program does. True if all that the broker needs works.
bool TryKeys(const wchar_t* _provider, const std::wstring& _ownName, const std::wstring& _outerName, bool _isTpm)
{
  NCRYPT_PROV_HANDLE provider = 0;
  // First, before anything else is loaded, so that this is the answer a service would get.
  if (!Step("opening the key store", NCryptOpenStorageProvider(&provider, _provider, 0)))
  {
    SayWhatIsRefused();
    return false;
  }
  bool isGood = false;
  if (Step("making a key", Make(provider, BCRYPT_ECDH_P256_ALGORITHM, _ownName)))
  {
    TryTpmService();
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
  else
  {
    SayWhatIsRefused();
  }
  NCRYPT_KEY_HANDLE outer = 0;
  const SECURITY_STATUS outerStatus = NCryptOpenKey(provider, &outer, _outerName.c_str(), 0, NCRYPT_SILENT_FLAG);
  Say(std::string("  for information: a key made outside its confinement ") +
      (outerStatus == ERROR_SUCCESS ? "CAN be opened" : "can't be opened (" + Hex(static_cast<unsigned long>(outerStatus)) + ")"));
  if (outer != 0)
    NCryptFreeObject(outer);
  // What else of the account's this program reaches from here. Keys are counted and never opened or named.
  DWORD seenCount = 0;
  NCryptKeyName* seen = nullptr;
  PVOID state = nullptr;
  while (seenCount < 1000 && NCryptEnumKeys(provider, nullptr, &seen, &state, 0) == ERROR_SUCCESS)
  {
    ++seenCount;
    NCryptFreeBuffer(seen);
  }
  if (state != nullptr)
    NCryptFreeBuffer(state);
  Say("  for information: it sees " + std::to_string(seenCount) + " keys in this key store");
  NCryptFreeObject(provider);
  SayWhatElseItReaches(_isTpm ? _outerName : std::wstring());
  return isGood;
}

/// Says who Windows admits to the TPM's device, as its list has it, and gives back the capabilities that the list names, so
/// that a way below can hold exactly those. The device is opened to read that list and for nothing else, so nothing is sent
/// to the TPM.
std::vector<std::vector<std::uint8_t>> SayWhoReachesTheTpm()
{
  std::vector<std::vector<std::uint8_t>> capabilities;
  HANDLE device = INVALID_HANDLE_VALUE;
  for (const wchar_t* name : {L"\\\\.\\TPM", L"\\\\.\\GLOBALROOT\\Device\\TPM"})
  {
    if (device == INVALID_HANDLE_VALUE)
      device = CreateFileW(name, READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  }
  if (device == INVALID_HANDLE_VALUE)
  {
    Win32Step("reading who Windows admits to the TPM's device", ErrorIf(true));
    return capabilities;
  }
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  PACL dacl = nullptr;
  LPWSTR text = nullptr;
  if (GetSecurityInfo(device, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor) == ERROR_SUCCESS &&
      ConvertSecurityDescriptorToStringSecurityDescriptorW(descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &text, nullptr) != FALSE)
  {
    std::string list;
    for (const wchar_t* at = text; *at != L'\0' && list.size() < 2000; ++at)
      list.push_back(*at >= 0x20 && *at < 0x7F ? static_cast<char>(*at) : '?');
    Say("who Windows admits to the TPM's device: " + list);
    for (DWORD index = 0; dacl != nullptr && index < dacl->AceCount && capabilities.size() < 16; ++index)
    {
      void* entry = nullptr;
      if (GetAce(dacl, index, &entry) == FALSE || static_cast<ACE_HEADER*>(entry)->AceType != ACCESS_ALLOWED_ACE_TYPE)
        continue;
      const PSID sid = &static_cast<ACCESS_ALLOWED_ACE*>(entry)->SidStart;
      // A capability's name begins S-1-15-3.
      if (IsValidSid(sid) != FALSE && GetSidIdentifierAuthority(sid)->Value[5] == 15 && *GetSidSubAuthorityCount(sid) > 1 &&
          *GetSidSubAuthority(sid, 0) == SECURITY_CAPABILITY_BASE_RID)
      {
        const auto* const bytes = static_cast<const std::uint8_t*>(sid);
        capabilities.emplace_back(bytes, bytes + GetLengthSid(sid));
      }
    }
    Say("  of those, capabilities that a less privileged AppContainer can be given: " + std::to_string(capabilities.size()));
  }
  else
  {
    Say("who Windows admits to the TPM's device can't be read");
  }
  if (text != nullptr)
    LocalFree(text);
  if (descriptor != nullptr)
    LocalFree(descriptor);
  CloseHandle(device);
  return capabilities;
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

/// Makes a key and leaves it, or opens and uses one that was left, in a process of its own. True if that worked.
bool KeepOrFind(const wchar_t* _provider, const std::wstring& _name, bool _isMade)
{
  NCRYPT_PROV_HANDLE provider = 0;
  if (!Step("opening the key store", NCryptOpenStorageProvider(&provider, _provider, 0)))
    return false;
  bool isGood = false;
  if (_isMade)
  {
    isGood = Step("making a key to keep", Make(provider, BCRYPT_ECDH_P256_ALGORITHM, _name));
  }
  else
  {
    NCRYPT_KEY_HANDLE key = 0;
    bool isRight = false;
    isGood = Step("finding the kept key", NCryptOpenKey(provider, &key, _name.c_str(), 0, NCRYPT_SILENT_FLAG)) &&
             Step("using it", AgreeWithBasePoint(provider, key, isRight)) && isRight;
    if (key != 0)
      NCryptFreeObject(key);
  }
  NCryptFreeObject(provider);
  return isGood;
}

/// Leaves an object to this account alone, as the port does (OwnerOnlySecurity in WindowsPort.cpp).
bool LeaveToOwner(std::wstring _path, SE_OBJECT_TYPE _type, const wchar_t* _entry)
{
  std::array<std::uint8_t, 256> user{};
  DWORD bytes = 0;
  HANDLE token = nullptr;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE)
    return false;
  const BOOL isRead = GetTokenInformation(token, TokenUser, user.data(), static_cast<DWORD>(user.size()), &bytes);
  CloseHandle(token);
  LPWSTR sid = nullptr;
  if (isRead == FALSE || ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, &sid) == FALSE)
    return false;
  const std::wstring text = std::wstring(L"D:P(A;") + _entry + L";;;" + sid + L")";
  LocalFree(sid);
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1, &descriptor, nullptr) == FALSE)
    return false;
  PACL dacl = nullptr;
  BOOL isPresent = FALSE;
  BOOL isDefaulted = FALSE;
  const bool isSet = GetSecurityDescriptorDacl(descriptor, &isPresent, &dacl, &isDefaulted) != FALSE &&
                     SetNamedSecurityInfoW(_path.data(), _type, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                                           nullptr, dacl, nullptr) == ERROR_SUCCESS;
  LocalFree(descriptor);
  return isSet;
}

/// How much of its own profile the container may reach. The port leaves it nothing (ADR-025), and Windows may want to keep
/// the container's keys there.
enum class Profile
{
  Closed,
  FolderOpen,
  Open
};

/// Takes the container's access to its profile away, as the port does: the registry key, and the folder.
bool CloseProfile(PSID _container, Profile _profile)
{
  if (_profile == Profile::Open)
    return true;
  LPWSTR sid = nullptr;
  PWSTR found = nullptr;
  if (ConvertSidToStringSidW(_container, &sid) == FALSE)
    return false;
  const HRESULT located = GetAppContainerFolderPath(sid, &found);
  LocalFree(sid);
  if (FAILED(located))
    return false;
  const std::wstring folder(found);
  // Not freed: that takes ole32, which brings user32 along, and no program without a window starts with it (ADR-123).
  const std::wstring key =
    std::wstring(L"CURRENT_USER\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppContainer\\Storage\\") +
    CONTAINER_NAME;
  if (!LeaveToOwner(key, SE_REGISTRY_KEY, L"CI;KA"))
    return false;
  return _profile == Profile::FolderOpen ||
         (LeaveToOwner(folder.substr(0, folder.find_last_of(L'\\')), SE_FILE_OBJECT, L"OICI;GA") &&
         LeaveToOwner(folder, SE_FILE_OBJECT, L"OICI;GA"));
}

/// Makes the profile anew. Its container keeps its name, and so its SID.
bool MakeProfileAnew(PSID _container, Profile _profile)
{
  DeleteAppContainerProfile(CONTAINER_NAME);
  PSID again = nullptr;
  if (FAILED(CreateAppContainerProfile(CONTAINER_NAME, CONTAINER_NAME, L"NeuronCore trial", nullptr, 0, &again)))
    return false;
  FreeSid(again);
  return CloseProfile(_container, _profile);
}

/// What a start's token is: this program's own, one that gave up what `SecurityKey`'s has (ADR-146), or that one held for
/// writing to three names, as every confined service's is (ADR-147).
enum class Token
{
  AsItIs,
  Lowered,
  Fenced,
  FencedWithSignedIn // the second fence with a fourth name, Authenticated Users, which the TPM's device admits
};

enum class Container
{
  None,
  Ordinary,
  LessPrivileged
};

/// One way to start this program.
struct Way
{
  const char* says;
  Container container;
  std::vector<const wchar_t*> capabilities;
  Profile profile;
  bool isWithoutWindows; // none of what windows are made of in Windows's kernel, as every service without a window
  Token token;
  bool hasGivenUpMore; // may start no process and make no code, and loads no library from elsewhere
  bool hasDeviceCapabilities = false; // holds each capability that the list of the TPM's device names
};

std::vector<std::uint8_t> Told(HANDLE _token, TOKEN_INFORMATION_CLASS _what)
{
  DWORD bytes = 0;
  GetTokenInformation(_token, _what, nullptr, 0, &bytes);
  std::vector<std::uint8_t> told(bytes);
  if (bytes == 0 || GetTokenInformation(_token, _what, told.data(), bytes, &bytes) == FALSE)
    told.clear();
  return told;
}

/// The token for a start, made as Platform/Windows/WindowsPort.cpp makes its own (LoweredToken). Null if it can't be made.
HANDLE MakeToken(Token _kind)
{
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> administrators{};
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> medium{};
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> everyone{};
  auto administratorsBytes = static_cast<DWORD>(administrators.size());
  auto mediumBytes = static_cast<DWORD>(medium.size());
  auto everyoneBytes = static_cast<DWORD>(everyone.size());
  HANDLE own = nullptr;
  if (CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators.data(), &administratorsBytes) == FALSE ||
      CreateWellKnownSid(WinMediumLabelSid, nullptr, medium.data(), &mediumBytes) == FALSE ||
      CreateWellKnownSid(WinWorldSid, nullptr, everyone.data(), &everyoneBytes) == FALSE ||
      OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT, &own) == FALSE)
    return nullptr;
  const std::vector<std::uint8_t> user = Told(own, TokenUser);
  const std::vector<std::uint8_t> groups = Told(own, TokenGroups);
  std::vector<SID_AND_ATTRIBUTES> writers;
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> signedIn{};
  auto signedInBytes = static_cast<DWORD>(signedIn.size());
  const bool isFenced = _kind == Token::Fenced || _kind == Token::FencedWithSignedIn;
  if (isFenced && !user.empty() && !groups.empty() &&
      CreateWellKnownSid(WinAuthenticatedUserSid, nullptr, signedIn.data(), &signedInBytes) != FALSE)
  {
    if (_kind == Token::FencedWithSignedIn)
      writers.push_back({signedIn.data(), 0});
    writers.push_back({reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, 0});
    writers.push_back({everyone.data(), 0});
    const auto* const held = reinterpret_cast<const TOKEN_GROUPS*>(groups.data());
    for (DWORD index = 0; index < held->GroupCount; ++index)
    {
      if ((held->Groups[index].Attributes & SE_GROUP_LOGON_ID) == SE_GROUP_LOGON_ID)
        writers.push_back({held->Groups[index].Sid, 0});
    }
  }
  SID_AND_ATTRIBUTES denied{administrators.data(), 0};
  HANDLE made = nullptr;
  const bool isMade = (!isFenced || writers.size() == (_kind == Token::Fenced ? 3u : 4u)) &&
                      CreateRestrictedToken(own, DISABLE_MAX_PRIVILEGE | LUA_TOKEN | (isFenced ? WRITE_RESTRICTED : 0), 1, &denied,
                                            0, nullptr, static_cast<DWORD>(writers.size()), writers.empty() ? nullptr : writers.data(),
                                            &made) != FALSE;
  CloseHandle(own);
  TOKEN_MANDATORY_LABEL label{{medium.data(), SE_GROUP_INTEGRITY}};
  if (isMade && SetTokenInformation(made, TokenIntegrityLevel, &label, sizeof(label) + mediumBytes) != FALSE)
    return made;
  if (made != nullptr)
    CloseHandle(made);
  return nullptr;
}

/// Starts this program in one way, and waits for it. Its exit status, or an error.
DWORD RunConfined(std::wstring& _path, PSID _container, const Way& _way, const std::wstring& _arguments,
                  std::vector<std::vector<std::uint8_t>>& _deviceCapabilities)
{
  const auto derive = reinterpret_cast<decltype(&DeriveCapabilitySidsFromName)>(
    reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "DeriveCapabilitySidsFromName")));
  std::vector<SID_AND_ATTRIBUTES> held;
  for (const wchar_t* name : _way.capabilities)
  {
    PSID* groups = nullptr;
    PSID* sids = nullptr;
    DWORD groupCount = 0;
    DWORD sidCount = 0;
    if (derive == nullptr || derive(name, &groups, &groupCount, &sids, &sidCount) == FALSE || sidCount == 0)
      return ERROR_NOT_FOUND;
    held.push_back({sids[0], SE_GROUP_ENABLED}); // freed with the process, which ends soon
  }
  for (std::vector<std::uint8_t>& capability : _deviceCapabilities)
  {
    if (_way.hasDeviceCapabilities)
      held.push_back({capability.data(), SE_GROUP_ENABLED});
  }
  SECURITY_CAPABILITIES capabilities{_container, held.empty() ? nullptr : held.data(), static_cast<DWORD>(held.size()), 0};
  DWORD lessPrivileged = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
  DWORD childPolicy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
  DWORD64 mitigations = _way.isWithoutWindows ? PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON : 0;
  if (_way.hasGivenUpMore)
    mitigations |= PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON |
                   PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
                   PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
                   PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON |
                   PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON;
  const HANDLE token = _way.token == Token::AsItIs ? nullptr : MakeToken(_way.token);
  if (_way.token != Token::AsItIs && token == nullptr)
  {
    Say("  its token can't be made (Windows error " + std::to_string(GetLastError()) + ")");
    return ERROR_GEN_FAILURE;
  }
  HANDLE output = nullptr;
  if (DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_OUTPUT_HANDLE), GetCurrentProcess(), &output, 0, TRUE, DUPLICATE_SAME_ACCESS) ==
      FALSE)
  {
    const DWORD error = GetLastError();
    if (token != nullptr)
      CloseHandle(token);
    return error;
  }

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
  const bool isContained = _way.container != Container::None;
  const bool isRestricted = isContained || _way.hasGivenUpMore;
  constexpr DWORD CREATION = EXTENDED_STARTUPINFO_PRESENT | DETACHED_PROCESS;
  bool isStarted =
    InitializeProcThreadAttributeList(list, 5, 0, &bytes) != FALSE &&
    (!isContained ||
     UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr)) &&
    (_way.container != Container::LessPrivileged ||
     UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, &lessPrivileged, sizeof(lessPrivileged), nullptr,
                               nullptr)) &&
    (!isRestricted ||
     UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &childPolicy, sizeof(childPolicy), nullptr, nullptr)) &&
    (mitigations == 0 ||
     UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigations, sizeof(mitigations), nullptr, nullptr)) &&
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof(output), nullptr, nullptr);
  if (isStarted && token != nullptr)
    isStarted = CreateProcessAsUserW(token, _path.c_str(), commandLine.data(), nullptr, nullptr, TRUE, CREATION, nullptr, system.data(),
                                     &startup.StartupInfo, &created) != FALSE;
  else if (isStarted)
    isStarted = CreateProcessW(_path.c_str(), commandLine.data(), nullptr, nullptr, TRUE, CREATION, nullptr, system.data(),
                               &startup.StartupInfo, &created) != FALSE;
  DWORD result = isStarted ? ERROR_SUCCESS : GetLastError();
  CloseHandle(output);
  if (token != nullptr)
    CloseHandle(token);
  if (!isStarted)
  {
    Say("  it can't be started (Windows error " + std::to_string(result) + ")");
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

std::vector<Way> Ways()
{
  const std::vector<const wchar_t*> none;
  const std::vector<const wchar_t*> two = {L"lpacCryptoServices", L"registryRead"};
  // Measured on the owner's x64 PC with versions 3 and 4: the TPM's key store needs what windows are made of (PCPKsp.dll names
  // SHELL32.dll). The TPM's device admits Authenticated Users, every AppContainer and one capability (S-1-15-3-9, shared user
  // certificates). So the second fence shuts it, as it holds writing to the account, the logon and Everyone, and a less
  // privileged AppContainer reaches it only with that capability, which also opened a key made outside the container. These
  // ways try the fence with Authenticated Users as a fourth name, and what each way that works reaches beside the TPM.
  // From the least confined to the most, as the last that works is the one to go on with.
  return {
    {"1, not confined, to compare", Container::None, none, Profile::Open, false, Token::AsItIs, false},
    {"2, not confined, the second fence with a fourth name, and nothing else", Container::None, none, Profile::Open, false,
     Token::FencedWithSignedIn, false},
    {"3, ordinary AppContainer, only the profile's folder open, the token of SecurityKey, all other limits (way 7 of version 4)",
     Container::Ordinary, none, Profile::FolderOpen, false, Token::Lowered, true},
    {"4, way 3 with the second fence with a fourth name", Container::Ordinary, none, Profile::FolderOpen, false,
     Token::FencedWithSignedIn, true},
    {"5, less privileged AppContainer, two capabilities and the one that the TPM's device names, the token of SecurityKey, all other "
     "limits (way 10 of version 4)",
     Container::LessPrivileged, two, Profile::FolderOpen, false, Token::Lowered, true, true},
    {"6, way 5 with no capability but the one that the TPM's device names", Container::LessPrivileged, none, Profile::FolderOpen, false,
     Token::Lowered, true, true},
    {"7, way 6 with the second fence with a fourth name", Container::LessPrivileged, none, Profile::FolderOpen, false,
     Token::FencedWithSignedIn, true, true},
    {"8, way 5 with the second fence with a fourth name", Container::LessPrivileged, two, Profile::FolderOpen, false,
     Token::FencedWithSignedIn, true, true},
    // Without what windows are made of the TPM's key store doesn't load. A counter needs only Windows's service for the TPM.
    {"9, way 3 without what windows are made of", Container::Ordinary, none, Profile::FolderOpen, true, Token::Lowered, true},
    {"10, way 6 without what windows are made of", Container::LessPrivileged, none, Profile::FolderOpen, true, Token::Lowered, true,
     true},
    {"11, way 7 without what windows are made of", Container::LessPrivileged, none, Profile::FolderOpen, true,
     Token::FencedWithSignedIn, true, true},
  };
}

/// Has each way raise and read the counter that TryKeyChip.py made, and make and delete one of its own.
int CountTrial(const std::wstring& _commands)
{
  std::wstring path(32'768, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
  PSID container = nullptr;
  HRESULT made = CreateAppContainerProfile(CONTAINER_NAME, CONTAINER_NAME, L"NeuronCore trial", nullptr, 0, &container);
  if (made == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
    made = DeriveAppContainerSidFromAppContainerName(CONTAINER_NAME, &container);
  if (FAILED(made) || !Grant(path, container))
  {
    Say("the AppContainer can't be made or given this program's file");
    return 2;
  }
  std::vector<std::vector<std::uint8_t>> deviceCapabilities = SayWhoReachesTheTpm();
  std::string reached;
  std::string refused;
  for (const Way& way : Ways())
  {
    Say(std::string("way ") + way.says + ":");
    DWORD ended = ERROR_GEN_FAILURE;
    if (way.container != Container::None && !MakeProfileAnew(container, way.profile))
      Say("  its profile can't be prepared");
    else
      ended = RunConfined(path, container, way, L"countchild tpm " + _commands + L" x", deviceCapabilities);
    const std::string digits(way.says, std::string(way.says).find(','));
    (ended == 0 ? reached : refused) += ((ended == 0 ? reached : refused).empty() ? "" : ", ") + digits;
  }
  Say("KEPT THE COUNT: " + (reached.empty() ? std::string("no way") : "way " + reached));
  Say("DID NOT: " + (refused.empty() ? std::string("no way") : "way " + refused));
  FreeSid(container);
  DeleteAppContainerProfile(CONTAINER_NAME);
  return reached.empty() ? 1 : 0;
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
  NCRYPT_PROV_HANDLE software = 0;
  bool hasSoftwareOuter = false;
  if (_kind == L"tpm" && NCryptOpenStorageProvider(&software, MS_KEY_STORAGE_PROVIDER, 0) == ERROR_SUCCESS)
    hasSoftwareOuter = Make(software, BCRYPT_ECDH_P256_ALGORITHM, outerName) == ERROR_SUCCESS;

  std::vector<std::vector<std::uint8_t>> deviceCapabilities;
  if (_kind == L"tpm")
    deviceCapabilities = SayWhoReachesTheTpm();
  const std::vector<Way> ways = Ways();
  const Way* enough = nullptr;
  std::string reached;
  std::string refused;
  int number = 0;
  for (const Way& way : ways)
  {
    Say(std::string("way ") + way.says + ":");
    DWORD ended = ERROR_GEN_FAILURE;
    if (way.container != Container::None && !MakeProfileAnew(container, way.profile))
      Say("  its profile can't be prepared");
    else
      ended = RunConfined(path, container, way, L"child " + _kind + L" \"" + name + L"-" + std::to_wstring(number) + L"\" \"" + outerName + L"\"", deviceCapabilities);
    ++number;
    const std::string digits(way.says, std::string(way.says).find(','));
    (ended == 0 ? reached : refused) += ((ended == 0 ? reached : refused).empty() ? "" : ", ") + digits;
    // The most confined way that works is the one to go on with, and the ways are in that order.
    if (ended == 0 && way.container != Container::None)
      enough = &way;
  }
  Say("REACHED THE KEYS: " + (reached.empty() ? std::string("no way") : "way " + reached));
  Say("DID NOT: " + (refused.empty() ? std::string("no way") : "way " + refused));
  if (enough != nullptr)
  {
    // Whether a key outlives its process, and the container's profile, which the port at times makes anew.
    const auto child = [&](const wchar_t* _mode)
    {
      return RunConfined(path, container, *enough, std::wstring(_mode) + L" " + _kind + L" \"" + name + L"-kept\" \"" + outerName + L"\"", deviceCapabilities) == 0;
    };
    Say(std::string("a key kept for the next start, in way ") + enough->says + ":");
    if (MakeProfileAnew(container, enough->profile) && child(L"keep"))
    {
      Say(std::string("FOR INFORMATION: another start of the program ") + (child(L"find") ? "FINDS its key" : "DOES NOT find its key"));
      if (MakeProfileAnew(container, enough->profile))
      {
        const bool isFound = child(L"find");
        Say(std::string("FOR INFORMATION: a profile made anew ") + (isFound ? "KEEPS the key" : "LOSES the key"));
        if (isFound)
          child(L"drop");
      }
      else
      {
        Say("the profile can't be made anew");
      }
    }
  }
  if (hasOuter)
  {
    NCRYPT_KEY_HANDLE outer = 0;
    if (NCryptOpenKey(provider, &outer, outerName.c_str(), 0, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS || DeleteOpened(outer) != ERROR_SUCCESS)
      Say("the trial's outer key could not be deleted");
  }
  if (hasSoftwareOuter)
  {
    NCRYPT_KEY_HANDLE outer = 0;
    if (NCryptOpenKey(software, &outer, outerName.c_str(), 0, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS || DeleteOpened(outer) != ERROR_SUCCESS)
      Say("the trial's outer software key could not be deleted: python TryKeyChip.py --clean --rehearse deletes it");
  }
  if (software != 0)
    NCryptFreeObject(software);
  if (provider != 0)
    NCryptFreeObject(provider);
  FreeSid(container);
  DeleteAppContainerProfile(CONTAINER_NAME);
  return enough != nullptr ? 0 : 1;
}

} // namespace

int wmain(int _argumentCount, wchar_t** _arguments)
{
  const std::vector<std::wstring> arguments(_arguments, _arguments + _argumentCount);
  const bool isChild = arguments.size() == 5;
  if (arguments.size() == 3 && arguments[1] == L"count" && arguments[2].size() < 4000)
    return CountTrial(arguments[2]);
  if (!isChild && arguments.size() != 2)
    return 2;
  const std::wstring& kind = arguments[isChild ? 2 : 1];
  if (kind != L"tpm" && kind != L"software")
    return 2;
  const wchar_t* const provider = kind == L"tpm" ? MS_PLATFORM_CRYPTO_PROVIDER : MS_KEY_STORAGE_PROVIDER;
  if (isChild && arguments[1] == L"countchild")
    return TryCount(arguments[3]) ? 0 : 1;
  if (isChild && arguments[1] == L"child")
    return TryKeys(provider, arguments[3], arguments[4], kind == L"tpm") ? 0 : 1;
  if (isChild && arguments[1] == L"drop")
  {
    NCRYPT_PROV_HANDLE opened = 0;
    if (!Step("opening the key store", NCryptOpenStorageProvider(&opened, provider, 0)))
      return 1;
    Delete(opened, arguments[3]);
    NCryptFreeObject(opened);
    return 0;
  }
  if (isChild)
    return KeepOrFind(provider, arguments[3], arguments[1] == L"keep") ? 0 : 1;
  return Trial(kind, provider);
}
