// Platform/Windows/WindowsPort.cpp
//
// The platform contract on Windows (ADR-025): waiting, the clocks, randomness, memory, channels, the start-up, processes
// and their confinement, UDP (ADR-037; one socket is in UdpSocket.cpp), byte stores, the window, the console and the request to stop.
#include "pch.h"

#include "Platform/Windows/WindowsPort.h"

#include "Platform/OpenPort.h"
#include "Platform/Windows/ExclusiveLock.h"

#include <aclapi.h>
#include <bcrypt.h>
#include <combaseapi.h>
#include <realtimeapiset.h>
#include <sddl.h>
#include <userenv.h>
#include <werapi.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>
#include <vector>

// The platform's libraries are named here, in the port, and in no project file (AGENTS.md R12). Microsoft documents
// QueryInterruptTimePrecise in mincore.lib, and in no other import library.
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "mincore.lib")

namespace Neuron::Platform
{

namespace
{

/// What a completion the port posts to itself is about.
enum class CompletionKey : ULONG_PTR
{
  Stop = 1,
  ConsoleWritable = 2,
  Channel = 3,       // a channel's read or write finished: the platform's own completion
  ChannelBroken = 4, // a channel's read could not even start: posted by the port, for the end's read
  ProcessEnded = 5,  // a process this one started has ended: posted by the platform's wait, with its number
  Store = 6,         // a store has an event: posted by its thread, with its number
  StoreEnded = 7,    // a store that was closed has let go of its file: posted by its thread, with its number
  Socket = 8,        // a socket's receive or send finished: the platform's own completion
  Window = 9,        // a window has an event: posted by either thread, with its number
  WindowEnded = 10,  // a window's thread has ended: posted by it, with the window's number
  SecurityKey = 11   // the question to a security key has ended: posted by its thread
};

constexpr std::uint64_t NANOSECONDS_PER_INTERRUPT_UNIT = 100;
constexpr std::uint64_t NANOSECONDS_PER_MILLISECOND = 1'000'000;
// From 1601-01-01, where a FILETIME counts from, to 1970-01-01, in a FILETIME's units of 100 ns.
constexpr std::int64_t FILETIME_UNITS_TO_1970 = 116'444'736'000'000'000;
constexpr std::size_t CONSOLE_LINE_END_BYTES = 2;

// What an end reads a message into at first. A longer message grows it, up to CHANNEL_MESSAGE_BYTES_MAX, for as long as
// that message is being read, so an end holds the ceiling only while a message that large is arriving.
constexpr std::size_t CHANNEL_READ_BYTES = std::size_t{64} << 10u;
// What the platform buffers in each direction of a pipe, on top of what the sending port holds. Advisory: the platform
// may round it.
constexpr DWORD PIPE_BUFFER_BYTES = DWORD{64} << 10u;
constexpr std::size_t PIPE_NAME_RANDOM_BYTES = 16;
constexpr std::uint64_t CHANNEL_DRAIN_NANOSECONDS_MAX = 10'000'000'000;
constexpr DWORD CHANNEL_DRAIN_POLL_MILLISECONDS = 100;
constexpr std::wstring_view PIPE_NAME_PREFIX = L"\\\\.\\pipe\\NeuronCore-";
// A door's name is this and the hash of the installation's whole path, so that whoever names the same folder finds it.
constexpr std::wstring_view DOOR_NAME_PREFIX = L"\\\\.\\pipe\\NeuronCoreDoor-";
// What whoever comes through a door needs and no more: to read, to write, to choose how it reads, and to see whose the
// pipe is. GENERIC_WRITE would hold FILE_APPEND_DATA as well, which on a pipe is the right to make another instance.
constexpr ACCESS_MASK DOOR_ACCESS =
  FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | READ_CONTROL | SYNCHRONIZE;

// The installation is named by a folder's path, as UTF-8, of at most this many bytes.
constexpr std::size_t INSTALLATION_BYTES_MAX = 1024;
// The start-up record: its version, whether the process receives channels and whether it may ask a security key, how many
// channels it was handed, how many start-up bytes follow, how many bytes name the store directory, and the platform's
// number of the process at whose window a security key is asked, each a little-endian u32; then each channel's handle
// value, as a u32; then the start-up bytes; then the store directory's path as UTF-8, empty for a process not granted
// storage. Windows keeps a handle's value in 32 bits so that two processes of different widths can share it, so a u32
// holds every one.
constexpr std::uint32_t STARTUP_RECORD_VERSION = 3;
constexpr std::size_t STARTUP_RECORD_HEADER_BYTES = 24;
constexpr std::size_t STORE_DIRECTORY_BYTES_MAX = 4096;
constexpr std::size_t STARTUP_RECORD_BYTES_MAX =
  STARTUP_RECORD_HEADER_BYTES + (4 * STARTUP_CHANNEL_COUNT_MAX) + STARTUP_BYTES_MAX + STORE_DIRECTORY_BYTES_MAX;
constexpr std::uint32_t STARTUP_RECEIVES_CHANNELS = 1;
constexpr std::uint32_t STARTUP_ASKS_SECURITY_KEYS = 2;
// A channel handed in later: its handle value as a u32, a zero u32, and the label as a u64, little-endian.
constexpr std::size_t HANDED_CHANNEL_BYTES = 16;
// A child reads its record before anything else, and the launcher has written it before the child runs: this long is
// a launcher that is broken.
constexpr DWORD STARTUP_READ_MILLISECONDS = 10'000;
// The variable through which a child learns its start-up pipe's handle. A process without it was started by a person.
constexpr const wchar_t* STARTUP_VARIABLE = L"NEURONCORE_STARTUP";
constexpr std::wstring_view CONTAINER_NAME_PREFIX = L"NeuronCore.";
// Where Windows keeps registry keys for each AppContainer that has a profile, as SetNamedSecurityInfo names them: one by its
// name and one by its SID. Each has a key below it for AppContainers that this one makes, with a list of its own.
constexpr std::wstring_view PROFILE_KEYS =
  L"CURRENT_USER\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppContainer\\Storage\\";
constexpr std::wstring_view PROFILE_NAME_KEYS =
  L"CURRENT_USER\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppContainer\\Mappings\\";
constexpr std::wstring_view PROFILE_CHILDREN = L"\\Children";
constexpr std::wstring_view PROGRAM_SUFFIX = L".exe";
// What every process of a program that has places holds, followed by the program's name: the program's executable admits
// this one capability, and nothing else does (ADR-142).
constexpr std::wstring_view PROGRAM_CAPABILITY_PREFIX = L"neuronCore";
// What a process ended by StopProcess exits with.
constexpr UINT STOP_EXIT_STATUS = 1;
// A program's own access to its executable: what loading and running it needs, and nothing more.
constexpr ACCESS_MASK PROGRAM_ACCESS = FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;

// Where an installation keeps its byte stores, and what a process granted storage may do there: list the folder, make
// a file in it, and read and write the files. It may not delete one, nor change who may reach it.
constexpr std::wstring_view STORE_DIRECTORY = L"\\Stores";
constexpr ACCESS_MASK STORE_ACCESS = FILE_GENERIC_READ | FILE_GENERIC_WRITE;

// The windows that may be closed and not yet gone. Closing one takes no time worth the name, so more than a few means
// that they no longer go.
constexpr std::size_t CLOSING_WINDOW_COUNT_MAX = 8;
// What a process with a window may not do with the platform besides: read or write the clipboard, which would be a way
// around the egress check, change how the person has set the machine, switch desktops, end the session, or reach other
// programs by the names they share (ADR-122).
constexpr DWORD DISPLAY_LIMITS = JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_WRITECLIPBOARD |
                                 JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
                                 JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_EXITWINDOWS;

// What a process outside an AppContainer gives up as it starts: input methods and hooks, code made at run time, and
// libraries from another machine, from where low integrity can write, or from a folder before Windows's own (ADR-146).
constexpr DWORD64 UNCONFINED_MITIGATIONS = PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON |
                                           PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
                                           PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
                                           PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON |
                                           PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON;

// The request to stop arrives on a thread of the platform's, which reaches the open port only through these. They are
// written by Open and by the destructor, and read by the handler, always under g_stopLock.
SRWLOCK g_stopLock = SRWLOCK_INIT;
HANDLE g_stopPort = nullptr;
bool g_portOpen = false;

// Whether StopHandler is registered. Only Open uses it, and only while it holds g_portOpen.
bool g_stopHandled = false;

BOOL WINAPI StopHandler(DWORD _controlType) noexcept
{
  {
    const ExclusiveLock lock(g_stopLock);
    if (g_stopPort == nullptr)
      return FALSE;
    PostQueuedCompletionStatus(g_stopPort, 0, static_cast<ULONG_PTR>(CompletionKey::Stop), nullptr);
  }
  // After an interrupt the process goes on. After a closed console, a logoff or a shutdown, Windows ends it as soon as
  // this returns, so this does not return: the process ends by itself when its program has stopped, or Windows ends it
  // when the time it allows has passed.
  if (_controlType != CTRL_C_EVENT && _controlType != CTRL_BREAK_EVENT)
    Sleep(INFINITE);
  return TRUE;
}

/// A line a person can be shown: valid UTF-8, with no control character in it.
[[nodiscard]] bool IsLine(std::string_view _text) noexcept
{
  for (const char character : _text)
  {
    const auto byte = static_cast<unsigned char>(character);
    if (byte < 0x20 || byte == 0x7F)
      return false;
  }
  if (_text.empty())
    return true;
  return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, _text.data(), static_cast<int>(_text.size()), nullptr, 0) > 0;
}

/// Security for something this process makes: the access asked for, for the account this process runs as, and
/// nothing for anyone else. A pipe's name is used once, at once, by the process that made it, and this keeps anyone
/// else from reaching it first. A process this process starts is kept from its own AppContainer, which its siblings
/// share.
class OwnerOnlySecurity
{
public:
  OwnerOnlySecurity() noexcept = default;
  OwnerOnlySecurity(const OwnerOnlySecurity&) = delete;
  OwnerOnlySecurity& operator=(const OwnerOnlySecurity&) = delete;
  OwnerOnlySecurity(OwnerOnlySecurity&&) = delete;
  OwnerOnlySecurity& operator=(OwnerOnlySecurity&&) = delete;
  ~OwnerOnlySecurity() = default;

  /// One entry, for this process's account: _inheritance says whether a folder's children inherit it.
  [[nodiscard]] bool Build(ACCESS_MASK _access, BYTE _inheritance = 0) noexcept
  {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE)
      return false;
    DWORD lengthBytes = 0;
    const BOOL read = GetTokenInformation(token, TokenUser, &m_user, sizeof(m_user), &lengthBytes);
    CloseHandle(token);
    if (read == FALSE)
      return false;

    if (InitializeAcl(&m_acl.acl, sizeof(m_acl), ACL_REVISION) == FALSE ||
        AddAccessAllowedAceEx(&m_acl.acl, ACL_REVISION, _inheritance, _access, m_user.token.User.Sid) == FALSE ||
        InitializeSecurityDescriptor(&m_descriptor, SECURITY_DESCRIPTOR_REVISION) == FALSE ||
        SetSecurityDescriptorDacl(&m_descriptor, TRUE, &m_acl.acl, FALSE) == FALSE)
      return false;
    m_attributes = SECURITY_ATTRIBUTES{sizeof(SECURITY_ATTRIBUTES), &m_descriptor, FALSE};
    return true;
  }

  /// For what other programs can find by its name. It belongs to this account also where the process was started as
  /// administrator, and nothing of lower integrity than an ordinary program may even read it: Windows bars only writing
  /// by default.
  [[nodiscard]] bool BuildForDoor(ACCESS_MASK _access) noexcept
  {
    DWORD labelBytes = static_cast<DWORD>(m_medium.size());
    return Build(_access) && CreateWellKnownSid(WinMediumLabelSid, nullptr, m_medium.data(), &labelBytes) != FALSE &&
           InitializeAcl(&m_label.acl, sizeof(m_label), ACL_REVISION) != FALSE &&
           AddMandatoryAce(&m_label.acl, ACL_REVISION, 0, SYSTEM_MANDATORY_LABEL_NO_WRITE_UP | SYSTEM_MANDATORY_LABEL_NO_READ_UP,
                           m_medium.data()) != FALSE &&
           SetSecurityDescriptorOwner(&m_descriptor, m_user.token.User.Sid, FALSE) != FALSE &&
           SetSecurityDescriptorSacl(&m_descriptor, TRUE, &m_label.acl, FALSE) != FALSE;
  }

  [[nodiscard]] SECURITY_ATTRIBUTES* Attributes() noexcept
  {
    return &m_attributes;
  }
  [[nodiscard]] PACL Dacl() noexcept
  {
    return &m_acl.acl;
  }
  [[nodiscard]] PSID Account() noexcept
  {
    return m_user.token.User.Sid;
  }

private:
  // Room for what each holds, laid out as the platform reads it: a token's user and its SID, and an ACL with one entry.
  struct User
  {
    TOKEN_USER token;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  };
  struct OneEntryAcl
  {
    ACL acl;
    ACCESS_ALLOWED_ACE entry;
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> sid;
  };

  User m_user{};
  OneEntryAcl m_acl{};
  OneEntryAcl m_label{};
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> m_medium{};
  SECURITY_DESCRIPTOR m_descriptor{};
  SECURITY_ATTRIBUTES m_attributes{};
};

/// What a platform's error says, as the contract says it.
PortFault FaultOf(DWORD _error) noexcept
{
  switch (_error)
  {
  case ERROR_ACCESS_DENIED:
    return PortFault::Denied;
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY:
  case ERROR_NOT_ENOUGH_QUOTA:
  case ERROR_NO_SYSTEM_RESOURCES:
    return PortFault::Exhausted;
  default:
    return PortFault::Failed;
  }
}

std::wstring Hex(std::uint64_t _value, int _digits)
{
  constexpr std::wstring_view DIGITS = L"0123456789abcdef";
  std::wstring text(static_cast<std::size_t>(_digits), L'0');
  for (int digit = _digits - 1; digit >= 0; --digit)
  {
    text[static_cast<std::size_t>(digit)] = DIGITS[_value & 0x0Fu];
    _value >>= 4u;
  }
  return text;
}

void PutU32(std::vector<std::uint8_t>& _bytes, std::uint32_t _value)
{
  for (unsigned shift = 0; shift < 32; shift += 8)
    _bytes.push_back(static_cast<std::uint8_t>(_value >> shift));
}

void PutU64(std::vector<std::uint8_t>& _bytes, std::uint64_t _value)
{
  PutU32(_bytes, static_cast<std::uint32_t>(_value));
  PutU32(_bytes, static_cast<std::uint32_t>(_value >> 32u));
}

std::uint32_t GetU32(std::span<const std::uint8_t> _bytes, std::size_t _offset) noexcept
{
  std::uint32_t value = 0;
  for (unsigned index = 0; index < 4; ++index)
    value |= static_cast<std::uint32_t>(_bytes[_offset + index]) << (8u * index);
  return value;
}

std::uint64_t GetU64(std::span<const std::uint8_t> _bytes, std::size_t _offset) noexcept
{
  return GetU32(_bytes, _offset) | (static_cast<std::uint64_t>(GetU32(_bytes, _offset + 4)) << 32u);
}

/// 1 to _bytesMax ASCII letters and digits, so that the name of a program or a store never says anything to a path.
bool IsName(std::string_view _name, std::size_t _bytesMax) noexcept
{
  return !_name.empty() && _name.size() <= _bytesMax &&
         std::ranges::all_of(_name,
                             [](char _character)
                             {
                               return (_character >= 'A' && _character <= 'Z') || (_character >= 'a' && _character <= 'z') ||
                                      (_character >= '0' && _character <= '9');
                             });
}

/// UTF-8 as UTF-16, or nothing if it is not UTF-8.
std::optional<std::wstring> Widen(std::string_view _text)
{
  if (_text.empty())
    return std::wstring();
  const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, _text.data(), static_cast<int>(_text.size()), nullptr, 0);
  if (units <= 0)
    return std::nullopt;
  std::wstring wide(static_cast<std::size_t>(units), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, _text.data(), static_cast<int>(_text.size()), wide.data(), units);
  return wide;
}

std::string Narrow(std::wstring_view _text)
{
  if (_text.empty())
    return {};
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, _text.data(), static_cast<int>(_text.size()), nullptr, 0, nullptr, nullptr);
  std::string narrow(static_cast<std::size_t>(std::max(bytes, 0)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, _text.data(), static_cast<int>(_text.size()), narrow.data(), bytes, nullptr, nullptr);
  return narrow;
}

/// The whole path of a folder, from the platform's own root and with every link followed, so that it means the same
/// to a process with another working directory and may be as long as it is.
std::optional<std::wstring> WholePath(const std::wstring& _folder)
{
  const HANDLE folder = CreateFileW(_folder.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (folder == INVALID_HANDLE_VALUE)
    return std::nullopt;
  std::wstring path(MAX_PATH, L'\0');
  DWORD length = GetFinalPathNameByHandleW(folder, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED);
  if (length > path.size())
  {
    path.resize(length);
    length = GetFinalPathNameByHandleW(folder, path.data(), static_cast<DWORD>(path.size()), FILE_NAME_NORMALIZED);
  }
  CloseHandle(folder);
  if (length == 0 || length >= path.size())
    return std::nullopt;
  path.resize(length);
  if (path.back() == L'\\')
    path.pop_back(); // a disk's root, which alone ends in one
  return path;
}

/// The file of a store: a prefix, because Windows keeps some names, such as NUL, for devices whatever follows them; and
/// each capital as an underscore and its small letter, because Windows takes two names that differ only in case for one.
std::wstring StoreFileName(std::string_view _name)
{
  std::wstring file = L"\\store-";
  for (const char character : _name)
  {
    const bool isCapital = character >= 'A' && character <= 'Z';
    if (isCapital)
      file.push_back(L'_');
    file.push_back(static_cast<wchar_t>(isCapital ? character - 'A' + 'a' : character));
  }
  return file + L".ncstore";
}

/// An installation's name for the AppContainers of its programs, and for its door: 64-bit FNV-1a of the bytes it was named by. It keeps
/// two installations' programs apart, and is not a defence against anyone: whoever could choose a colliding name already
/// runs as the account both belong to.
std::uint64_t InstallationTag(std::span<const std::uint8_t> _installation) noexcept
{
  std::uint64_t tag = 0xcbf2'9ce4'8422'2325u;
  for (const std::uint8_t byte : _installation)
  {
    tag ^= byte;
    tag *= 0x0000'0100'0000'01b3u;
  }
  return tag;
}

/// The folder of the binary this port is linked into: the launcher's executable, or a test suite's DLL. Programs are
/// found there (ADR-025).
std::optional<std::wstring> ProgramDirectory()
{
  HMODULE module = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&g_portOpen), &module) == FALSE)
    return std::nullopt;
  std::wstring path(MAX_PATH, L'\0');
  for (;;)
  {
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0)
      return std::nullopt;
    if (length < path.size())
    {
      path.resize(length);
      break;
    }
    if (path.size() >= 32'768)
      return std::nullopt;
    path.resize(path.size() * 2);
  }
  const std::size_t separator = path.find_last_of(L'\\');
  if (separator == std::wstring::npos)
    return std::nullopt;
  path.resize(separator + 1);
  return path;
}

/// Gives an AppContainer, or every process with a capability, read and execute on a program's executable, unless an entry
/// already does. The program cannot load its own image without it, and nobody else gains anything (ADR-025).
bool GrantProgram(std::wstring& _path, PSID _holder) noexcept
{
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (GetNamedSecurityInfoW(_path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor) !=
      ERROR_SUCCESS)
    return false;
  bool granted = false;
  for (DWORD index = 0; dacl != nullptr && index < dacl->AceCount && !granted; ++index)
  {
    void* entry = nullptr;
    if (GetAce(dacl, index, &entry) == FALSE || static_cast<const ACE_HEADER*>(entry)->AceType != ACCESS_ALLOWED_ACE_TYPE)
      continue;
    auto* const allowed = static_cast<ACCESS_ALLOWED_ACE*>(entry);
    granted = EqualSid(&allowed->SidStart, _holder) != FALSE && (allowed->Mask & PROGRAM_ACCESS) == PROGRAM_ACCESS;
  }
  bool written = granted;
  if (!granted)
  {
    EXPLICIT_ACCESS_W access{};
    access.grfAccessPermissions = PROGRAM_ACCESS;
    access.grfAccessMode = GRANT_ACCESS;
    access.grfInheritance = NO_INHERITANCE;
    access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    access.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
    access.Trustee.ptstrName = static_cast<LPWSTR>(_holder);
    PACL updated = nullptr;
    if (SetEntriesInAclW(1, &access, dacl, &updated) == ERROR_SUCCESS)
    {
      written =
        SetNamedSecurityInfoW(_path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, updated, nullptr) == ERROR_SUCCESS;
      LocalFree(updated);
    }
  }
  LocalFree(descriptor);
  return written;
}

/// What a token says of one thing, or nothing if it doesn't.
std::vector<std::uint8_t> Told(HANDLE _token, TOKEN_INFORMATION_CLASS _what)
{
  DWORD sizeBytes = 0;
  static_cast<void>(GetTokenInformation(_token, _what, nullptr, 0, &sizeBytes));
  std::vector<std::uint8_t> bytes(sizeBytes);
  if (sizeBytes == 0 || GetTokenInformation(_token, _what, bytes.data(), sizeBytes, &sizeBytes) == FALSE)
    return {};
  return bytes;
}

/// Gives a program's AppContainer the store directory and what is in it, or takes it away (ADR-035). An entry is the
/// program's and not one process's, so a program that was once granted storage has to lose it when it is started
/// without. An entry that is already as it should be is left alone, because writing one visits every store's file.
bool SetStoreAccess(std::wstring& _directory, PSID _container, bool _isGranted)
{
  // What the process writes must also admit the account by its own name (ADR-147), and a folder may have admitted it only as
  // one of a group.
  std::vector<std::uint8_t> user;
  HANDLE token = nullptr;
  if (_isGranted && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != FALSE)
  {
    user = Told(token, TokenUser);
    CloseHandle(token);
  }
  if (_isGranted && user.empty())
    return false;
  const PSID account = user.empty() ? nullptr : reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid;

  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (GetNamedSecurityInfoW(_directory.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor) !=
      ERROR_SUCCESS)
    return false;
  bool isAnyPresent = false;
  bool isPresent = false;
  bool isAccountPresent = false;
  for (DWORD index = 0; dacl != nullptr && index < dacl->AceCount; ++index)
  {
    void* entry = nullptr;
    if (GetAce(dacl, index, &entry) == FALSE || static_cast<const ACE_HEADER*>(entry)->AceType != ACCESS_ALLOWED_ACE_TYPE)
      continue;
    const PSID named = &static_cast<ACCESS_ALLOWED_ACE*>(entry)->SidStart;
    const bool isContainers = EqualSid(named, _container) != FALSE;
    isAnyPresent = isAnyPresent || isContainers;
    // Only an entry like the port's own counts: another may allow less, or not reach the files below.
    constexpr BYTE FOR_ALL_BELOW = CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE;
    constexpr BYTE NOT_LIKE_IT = INHERITED_ACE | INHERIT_ONLY_ACE | NO_PROPAGATE_INHERIT_ACE;
    const BYTE flags = static_cast<const ACE_HEADER*>(entry)->AceFlags;
    if ((static_cast<const ACCESS_ALLOWED_ACE*>(entry)->Mask & STORE_ACCESS) != STORE_ACCESS || (flags & FOR_ALL_BELOW) != FOR_ALL_BELOW ||
        (flags & NOT_LIKE_IT) != 0)
      continue;
    isPresent = isPresent || isContainers;
    isAccountPresent = isAccountPresent || (account != nullptr && EqualSid(named, account) != FALSE);
  }
  bool isDone = _isGranted ? isPresent && isAccountPresent : !isAnyPresent;
  if (!isDone)
  {
    std::array<EXPLICIT_ACCESS_W, 2> access{};
    for (EXPLICIT_ACCESS_W& one : access)
    {
      one.grfAccessPermissions = STORE_ACCESS;
      one.grfAccessMode = _isGranted ? GRANT_ACCESS : REVOKE_ACCESS;
      one.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
      one.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    }
    access[0].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
    access[0].Trustee.ptstrName = static_cast<LPWSTR>(_container);
    access[1].Trustee.TrusteeType = TRUSTEE_IS_USER;
    access[1].Trustee.ptstrName = static_cast<LPWSTR>(account);
    PACL updated = nullptr;
    if (SetEntriesInAclW(_isGranted ? 2u : 1u, access.data(), dacl, &updated) == ERROR_SUCCESS)
    {
      isDone = SetNamedSecurityInfoW(_directory.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, updated, nullptr) ==
               ERROR_SUCCESS;
      LocalFree(updated);
    }
  }
  LocalFree(descriptor);
  return isDone;
}

/// The functions of userenv.dll and combase.dll that only a launcher calls, found when it starts a process. Linking
/// them would load both, and what they load, into every confined process this port is in, which needs none of it
/// (ADR-025). The libraries stay loaded while this lives.
class ProfileFunctions
{
public:
  using Create = decltype(&CreateAppContainerProfile);
  using Remove = decltype(&DeleteAppContainerProfile);
  using Derive = decltype(&DeriveAppContainerSidFromAppContainerName);
  using Folder = decltype(&GetAppContainerFolderPath);
  using Free = decltype(&CoTaskMemFree);

  ProfileFunctions() noexcept
  {
    m_userenv = LoadLibraryExW(L"userenv.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    m_combase = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (m_userenv == nullptr || m_combase == nullptr)
      return;
    create = reinterpret_cast<Create>(GetProcAddress(m_userenv, "CreateAppContainerProfile"));
    remove = reinterpret_cast<Remove>(GetProcAddress(m_userenv, "DeleteAppContainerProfile"));
    derive = reinterpret_cast<Derive>(GetProcAddress(m_userenv, "DeriveAppContainerSidFromAppContainerName"));
    folder = reinterpret_cast<Folder>(GetProcAddress(m_userenv, "GetAppContainerFolderPath"));
    free = reinterpret_cast<Free>(GetProcAddress(m_combase, "CoTaskMemFree"));
  }
  ProfileFunctions(const ProfileFunctions&) = delete;
  ProfileFunctions& operator=(const ProfileFunctions&) = delete;
  ProfileFunctions(ProfileFunctions&&) = delete;
  ProfileFunctions& operator=(ProfileFunctions&&) = delete;
  ~ProfileFunctions()
  {
    if (m_combase != nullptr)
      FreeLibrary(m_combase);
    if (m_userenv != nullptr)
      FreeLibrary(m_userenv);
  }

  [[nodiscard]] bool Found() const noexcept
  {
    return create != nullptr && remove != nullptr && derive != nullptr && folder != nullptr && free != nullptr;
  }

  Create create = nullptr;
  Remove remove = nullptr;
  Derive derive = nullptr;
  Folder folder = nullptr;
  Free free = nullptr;

private:
  HMODULE m_userenv = nullptr;
  HMODULE m_combase = nullptr;
};

/// Takes the AppContainer's access away from its profile's folder, which Windows grants it: otherwise every process of
/// the program would hold a folder it could write to and find again (ADR-025, AGENTS.md R26). The folder and the
/// package folder above it are left to this account alone.
bool CloseProfileFolder(const ProfileFunctions& _functions, PSID _container) noexcept
{
  LPWSTR sidText = nullptr;
  if (ConvertSidToStringSidW(_container, &sidText) == FALSE)
    return false;
  PWSTR found = nullptr;
  const HRESULT located = _functions.folder(sidText, &found);
  LocalFree(sidText);
  if (FAILED(located))
    return false;
  std::wstring folder(found);
  _functions.free(found);

  OwnerOnlySecurity security;
  if (!security.Build(GENERIC_ALL, CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE))
    return false;
  const std::size_t separator = folder.find_last_of(L'\\');
  std::wstring package = separator == std::wstring::npos ? folder : folder.substr(0, separator);
  for (std::wstring* const path : {&package, &folder})
  {
    const DWORD set = SetNamedSecurityInfoW(path->data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                            nullptr, nullptr, security.Dacl(), nullptr);
    if (set != ERROR_SUCCESS)
      return false;
  }
  return true;
}

/// A key of a profile, as the functions for security name it.
struct ProfileKey
{
  std::wstring path;
  bool mayBeMissing = false;
};

/// The keys that Windows lets the AppContainer write to when it makes the profile. The two for AppContainers of its own may
/// be missing, because the AppContainer can't make one: it can't write to the keys they are in.
std::array<ProfileKey, 3> ProfileKeysOf(const std::wstring& _containerName, std::wstring_view _container)
{
  const std::wstring own = std::wstring(PROFILE_KEYS) + _containerName;
  std::wstring named(PROFILE_NAME_KEYS);
  named += _container;
  named += PROFILE_CHILDREN;
  return {ProfileKey{.path = own}, ProfileKey{.path = own + std::wstring(PROFILE_CHILDREN), .mayBeMissing = true},
          ProfileKey{.path = std::move(named), .mayBeMissing = true}};
}

/// Whether CloseProfileKeys closed this key before: its list is protected and has the one entry.
bool IsProfileKeyClosed(const ProfileKey& _key) noexcept
{
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  const DWORD read =
    GetNamedSecurityInfoW(_key.path.c_str(), SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor);
  if (read != ERROR_SUCCESS)
    return read == ERROR_FILE_NOT_FOUND && _key.mayBeMissing;
  SECURITY_DESCRIPTOR_CONTROL control = 0;
  DWORD revision = 0;
  const bool isClosed = GetSecurityDescriptorControl(descriptor, &control, &revision) != FALSE && (control & SE_DACL_PROTECTED) != 0 &&
                        dacl != nullptr && dacl->AceCount == 1;
  LocalFree(descriptor);
  return isClosed;
}

/// Whether nothing of a profile that was deleted is left. A key that a broken program made there can have a list that shuts
/// the account out too, and may then outlive the profile; one that can't be looked at is one that is there.
bool IsProfileKeyGone(const ProfileKey& _key) noexcept
{
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  const DWORD read =
    GetNamedSecurityInfoW(_key.path.c_str(), SE_REGISTRY_KEY, OWNER_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr, &descriptor);
  if (read == ERROR_SUCCESS)
    LocalFree(descriptor);
  return read == ERROR_FILE_NOT_FOUND;
}

/// Takes the AppContainer's access away from its profile's registry keys as well, which Windows also grants it, for the same
/// reason. GetAppContainerRegistryLocation is refused inside these processes, but a key opens by its path to whoever asks
/// the kernel for it (ADR-025). Where Windows keeps them is not documented, so where the profile's own is not found it may
/// lie open somewhere else, and that is a failure.
bool CloseProfileKeys(std::span<ProfileKey> _keys) noexcept
{
  OwnerOnlySecurity security;
  if (!security.Build(KEY_ALL_ACCESS, CONTAINER_INHERIT_ACE))
    return false;
  for (ProfileKey& key : _keys)
  {
    const DWORD set =
      SetNamedSecurityInfoW(key.path.data(), SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                            nullptr, security.Dacl(), nullptr);
    if (set != ERROR_SUCCESS && !(set == ERROR_FILE_NOT_FOUND && key.mayBeMissing))
      return false;
  }
  return true;
}

/// The capabilities a process holds: none, unless it was granted the network or has a place (ADR-037, ADR-142).
class Capabilities
{
public:
  Capabilities() noexcept = default;
  Capabilities(const Capabilities&) = delete;
  Capabilities& operator=(const Capabilities&) = delete;
  Capabilities(Capabilities&&) = delete;
  Capabilities& operator=(Capabilities&&) = delete;
  ~Capabilities()
  {
    for (const Derived& derived : m_derived)
    {
      for (DWORD index = 0; index < derived.groupCount; ++index)
        LocalFree(derived.groups[index]);
      for (DWORD index = 0; index < derived.namedCount; ++index)
        LocalFree(derived.named[index]);
      LocalFree(static_cast<void*>(derived.groups));
      LocalFree(static_cast<void*>(derived.named));
    }
  }

  /// To talk UDP to the internet and to a private network, and to read what the registry gives every less privileged
  /// AppContainer with that capability, without which the platform's socket library does not start.
  [[nodiscard]] bool AddNetwork() noexcept
  {
    DWORD internetBytes = static_cast<DWORD>(m_internet.size());
    DWORD privateBytes = static_cast<DWORD>(m_private.size());
    if (CreateWellKnownSid(WinCapabilityInternetClientServerSid, nullptr, m_internet.data(), &internetBytes) == FALSE ||
        CreateWellKnownSid(WinCapabilityPrivateNetworkClientServerSid, nullptr, m_private.data(), &privateBytes) == FALSE)
      return false;
    m_held.push_back({m_internet.data(), SE_GROUP_ENABLED});
    m_held.push_back({m_private.data(), SE_GROUP_ENABLED});
    return AddNamed(L"registryRead") != nullptr;
  }

  /// The capability's SID, which lives as long as this does, or null.
  [[nodiscard]] PSID AddNamed(const std::wstring& _name) noexcept
  {
    // Found when a launcher needs it, as the profile functions are.
    const HMODULE kernelBase = GetModuleHandleW(L"kernelbase.dll");
    if (kernelBase == nullptr)
      return nullptr;
    const auto derive =
      reinterpret_cast<decltype(&DeriveCapabilitySidsFromName)>(GetProcAddress(kernelBase, "DeriveCapabilitySidsFromName"));
    Derived derived{};
    if (derive == nullptr || derive(_name.c_str(), &derived.groups, &derived.groupCount, &derived.named, &derived.namedCount) == FALSE)
      return nullptr;
    m_derived.push_back(derived);
    if (derived.namedCount == 0)
      return nullptr;
    m_held.push_back({derived.named[0], SE_GROUP_ENABLED});
    return derived.named[0];
  }

  [[nodiscard]] SID_AND_ATTRIBUTES* Data() noexcept
  {
    return m_held.empty() ? nullptr : m_held.data();
  }
  [[nodiscard]] DWORD Count() const noexcept
  {
    return static_cast<DWORD>(m_held.size());
  }

private:
  struct Derived
  {
    PSID* groups = nullptr;
    PSID* named = nullptr;
    DWORD groupCount = 0;
    DWORD namedCount = 0;
  };

  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> m_internet{};
  std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> m_private{};
  std::vector<Derived> m_derived;
  std::vector<SID_AND_ATTRIBUTES> m_held;
};

/// The two ends of a new pipe: the first made it, and the second opened it at once. Neither is inheritable, and
/// neither is tied to a completion port yet.
std::expected<std::pair<HANDLE, HANDLE>, PortFault> CreatePipePair() noexcept
{
  // One pipe under a name no one can guess, which only this account may open, made as the first and only instance of
  // that name. This process opens it at once, which takes the one instance, so nothing else can, and the name is never
  // used again: from here on both ends are handles (ADR-025).
  std::array<std::uint8_t, PIPE_NAME_RANDOM_BYTES> random{};
  if (BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
    return std::unexpected(PortFault::Failed);
  std::wstring name(PIPE_NAME_PREFIX);
  for (const std::uint8_t byte : random)
    name += Hex(byte, 2);
  OwnerOnlySecurity security;
  if (!security.Build(GENERIC_READ | GENERIC_WRITE))
    return std::unexpected(PortFault::Failed);

  const HANDLE first = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                        PIPE_BUFFER_BYTES, PIPE_BUFFER_BYTES, 0, security.Attributes());
  if (first == INVALID_HANDLE_VALUE)
    return std::unexpected(PortFault::Exhausted);
  // Identification only: the end that made the pipe may learn who opened it, and may not act as them.
  const HANDLE second = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
  if (second == INVALID_HANDLE_VALUE)
  {
    CloseHandle(first);
    return std::unexpected(PortFault::Failed);
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (SetNamedPipeHandleState(second, &mode, nullptr, nullptr) == FALSE)
  {
    CloseHandle(second);
    CloseHandle(first);
    return std::unexpected(PortFault::Failed);
  }
  return std::pair{first, second};
}

/// The name of an installation's door, by its folder's whole path.
std::wstring DoorName(const std::wstring& _installationPath)
{
  return std::wstring(DOOR_NAME_PREFIX) +
         Hex(InstallationTag({reinterpret_cast<const std::uint8_t*>(_installationPath.data()), _installationPath.size() * sizeof(wchar_t)}),
             16);
}

/// Whether a pipe this process opened by its name is this account's, and closed to programs that are trusted less than an
/// ordinary one, which could have made it to be sent what was meant for NeuronCore.
bool IsOwnDoor(HANDLE _pipe) noexcept
{
  OwnerOnlySecurity own;
  std::array<std::uint32_t, 256> room{};
  auto* const descriptor = static_cast<PSECURITY_DESCRIPTOR>(room.data());
  DWORD neededBytes = 0;
  if (!own.Build(0) || GetKernelObjectSecurity(_pipe, OWNER_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION, descriptor, sizeof(room),
                                               &neededBytes) == FALSE)
    return false;
  PSID owner = nullptr;
  BOOL isDefaulted = FALSE;
  if (GetSecurityDescriptorOwner(descriptor, &owner, &isDefaulted) == FALSE || owner == nullptr || EqualSid(owner, own.Account()) == FALSE)
    return false;

  // Without a label it is as an ordinary program's.
  BOOL isPresent = FALSE;
  PACL labels = nullptr;
  if (GetSecurityDescriptorSacl(descriptor, &isPresent, &labels, &isDefaulted) == FALSE)
    return false;
  for (DWORD index = 0; isPresent != FALSE && labels != nullptr && index < labels->AceCount; ++index)
  {
    void* entry = nullptr;
    if (GetAce(labels, index, &entry) == FALSE)
      return false;
    if (static_cast<const ACE_HEADER*>(entry)->AceType != SYSTEM_MANDATORY_LABEL_ACE_TYPE)
      continue;
    PSID const label = &static_cast<SYSTEM_MANDATORY_LABEL_ACE*>(entry)->SidStart;
    if (*GetSidSubAuthority(label, *GetSidSubAuthorityCount(label) - 1u) < SECURITY_MANDATORY_MEDIUM_RID)
      return false;
  }
  return true;
}

/// What follows the program's name on this process's command line, as UTF-8: what the person who started it gave.
std::expected<std::vector<std::uint8_t>, PortFault> CommandLineArguments()
{
  std::wstring_view line = GetCommandLineW();
  // The program's name is the first word, or everything up to the next quote if it starts with one; it has no escapes.
  std::size_t index = 0;
  if (!line.empty() && line.front() == L'"')
  {
    const std::size_t closing = line.find(L'"', 1);
    index = closing == std::wstring_view::npos ? line.size() : closing + 1;
  }
  else
  {
    while (index < line.size() && line[index] != L' ' && line[index] != L'\t')
      ++index;
  }
  while (index < line.size() && (line[index] == L' ' || line[index] == L'\t'))
    ++index;
  line.remove_prefix(index);
  if (line.empty())
    return std::vector<std::uint8_t>{};
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
  if (bytes <= 0 || static_cast<std::size_t>(bytes) > STARTUP_BYTES_MAX)
    return std::unexpected(PortFault::Invalid);
  std::vector<std::uint8_t> utf8(static_cast<std::size_t>(bytes));
  WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), reinterpret_cast<char*>(utf8.data()), bytes, nullptr,
                      nullptr);
  return utf8;
}

/// A SID the platform made, freed with it.
class UniqueSid
{
public:
  UniqueSid() noexcept = default;
  UniqueSid(const UniqueSid&) = delete;
  UniqueSid& operator=(const UniqueSid&) = delete;
  UniqueSid(UniqueSid&&) = delete;
  UniqueSid& operator=(UniqueSid&&) = delete;
  ~UniqueSid()
  {
    if (m_sid != nullptr)
      FreeSid(m_sid);
  }

  [[nodiscard]] PSID* Out() noexcept
  {
    return &m_sid;
  }
  [[nodiscard]] PSID Get() const noexcept
  {
    return m_sid;
  }

private:
  PSID m_sid = nullptr;
};

/// A list of a new process's attributes, in storage of its own.
class AttributeList
{
public:
  explicit AttributeList(DWORD _count)
  {
    SIZE_T sizeBytes = 0;
    InitializeProcThreadAttributeList(nullptr, _count, 0, &sizeBytes);
    m_storage.resize(sizeBytes);
    m_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_storage.data());
    if (InitializeProcThreadAttributeList(m_list, _count, 0, &sizeBytes) == FALSE)
      m_list = nullptr;
  }
  AttributeList(const AttributeList&) = delete;
  AttributeList& operator=(const AttributeList&) = delete;
  AttributeList(AttributeList&&) = delete;
  AttributeList& operator=(AttributeList&&) = delete;
  ~AttributeList()
  {
    if (m_list != nullptr)
      DeleteProcThreadAttributeList(m_list);
  }

  [[nodiscard]] bool Set(DWORD_PTR _attribute, void* _value, SIZE_T _sizeBytes) noexcept
  {
    return m_list != nullptr && UpdateProcThreadAttribute(m_list, 0, _attribute, _value, _sizeBytes, nullptr, nullptr) != FALSE;
  }
  [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST Get() const noexcept
  {
    return m_list;
  }

private:
  std::vector<std::uint8_t> m_storage;
  LPPROC_THREAD_ATTRIBUTE_LIST m_list = nullptr;
};

/// The AppContainer of a program, made if it isn't there, and closed to what runs in it. Who may read its
/// executable is the AppContainer, or for a place a capability that all places of the program hold.
std::expected<void, PortFault> PrepareContainer(const std::wstring& _name, const std::wstring& _program, std::wstring& _path,
                                                const ProcessStart& _start, UniqueSid& _container, Capabilities& _held) noexcept
{
  const ProfileFunctions profiles;
  if (!profiles.Found())
    return std::unexpected(PortFault::Failed);
  LPWSTR containerText = nullptr;
  if (FAILED(profiles.derive(_name.c_str(), _container.Out())) || ConvertSidToStringSidW(_container.Get(), &containerText) == FALSE)
    return std::unexpected(PortFault::Failed);
  std::array<ProfileKey, 3> profileKeys = ProfileKeysOf(_name, containerText);
  LocalFree(containerText);
  // Windows starts a process in an AppContainer only once the AppContainer has a profile, which is made the first time
  // and found by its name after that. One whose keys the port has not closed was open to what ran in it, which may have left
  // a key with a list of its own there: it is deleted and made anew, once, as is one whose key is gone.
  const auto make = [&profiles, &_name]
  {
    UniqueSid same;
    return profiles.create(_name.c_str(), _name.c_str(), L"NeuronCore", nullptr, 0, same.Out());
  };
  HRESULT made = make();
  if (made == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
  {
    if (std::ranges::all_of(profileKeys, IsProfileKeyClosed))
    {
      made = S_OK;
    }
    else
    {
      static_cast<void>(profiles.remove(_name.c_str()));
      if (!std::ranges::all_of(profileKeys, IsProfileKeyGone))
        return std::unexpected(PortFault::Failed);
      made = make();
    }
  }
  if (FAILED(made))
    return std::unexpected(PortFault::Failed);
  // The executable's list has one entry for all places of a program: an entry for each would fill the list, which Windows
  // holds to 64 KiB, after a few installations.
  if (_start.grants.network && !_held.AddNetwork())
    return std::unexpected(PortFault::Failed);
  const PSID reader = _start.place == 0 ? _container.Get() : _held.AddNamed(std::wstring(PROGRAM_CAPABILITY_PREFIX) + _program);
  if (reader == nullptr || !CloseProfileFolder(profiles, _container.Get()) || !CloseProfileKeys(profileKeys) ||
      !GrantProgram(_path, reader))
    return std::unexpected(PortFault::Failed);
  return {};
}

/// This process's own token with less in it: no privileges, no administrator, and the integrity of a person's ordinary
/// programs, whatever the launcher was started with (ADR-146). A confined process's is held to three names for writing as
/// well (ADR-147).
class LoweredToken
{
public:
  LoweredToken() noexcept = default;
  LoweredToken(const LoweredToken&) = delete;
  LoweredToken& operator=(const LoweredToken&) = delete;
  LoweredToken(LoweredToken&&) = delete;
  LoweredToken& operator=(LoweredToken&&) = delete;
  ~LoweredToken()
  {
    if (m_token != nullptr)
      CloseHandle(m_token);
  }

  /// For the process that asks a security key, which is in no AppContainer.
  [[nodiscard]] bool Build() noexcept
  {
    return BuildFrom(0, {});
  }

  /// For a process in an AppContainer. What it writes to must also admit this account, this logon or Everyone by name, so
  /// that a list which admits the PC's users and every AppContainer lets it read and no more.
  [[nodiscard]] bool BuildConfined()
  {
    HANDLE own = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &own) == FALSE)
      return false;
    const std::vector<std::uint8_t> user = Told(own, TokenUser);
    const std::vector<std::uint8_t> groups = Told(own, TokenGroups);
    CloseHandle(own);
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> everyone{};
    auto everyoneBytes = static_cast<DWORD>(everyone.size());
    if (user.empty() || groups.empty() || CreateWellKnownSid(WinWorldSid, nullptr, everyone.data(), &everyoneBytes) == FALSE)
      return false;
    std::vector<SID_AND_ATTRIBUTES> writers{{reinterpret_cast<const TOKEN_USER*>(user.data())->User.Sid, 0}, {everyone.data(), 0}};
    const auto* const held = reinterpret_cast<const TOKEN_GROUPS*>(groups.data());
    for (const SID_AND_ATTRIBUTES& group : std::span(&held->Groups[0], held->GroupCount))
    {
      if ((group.Attributes & SE_GROUP_LOGON_ID) == SE_GROUP_LOGON_ID)
        writers.push_back({group.Sid, 0});
    }
    return BuildFrom(WRITE_RESTRICTED, writers) && IsHeldTo(writers);
  }
  [[nodiscard]] HANDLE Get() const noexcept
  {
    return m_token;
  }

private:
  static constexpr DWORD OWN_ACCESS = TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT;

  /// Whether the made token has each of the names. Windows leaves out those that the launcher's own isn't held to, if that
  /// is held to any.
  [[nodiscard]] bool IsHeldTo(std::span<const SID_AND_ATTRIBUTES> _writers) const
  {
    const std::vector<std::uint8_t> told = Told(m_token, TokenRestrictedSids);
    if (told.empty())
      return false;
    const auto* const held = reinterpret_cast<const TOKEN_GROUPS*>(told.data());
    std::size_t foundCount = 0;
    for (const SID_AND_ATTRIBUTES& writer : _writers)
    {
      for (const SID_AND_ATTRIBUTES& name : std::span(&held->Groups[0], held->GroupCount))
      {
        if (EqualSid(name.Sid, writer.Sid) != FALSE)
        {
          ++foundCount;
          break;
        }
      }
    }
    return foundCount == _writers.size();
  }

  [[nodiscard]] bool BuildFrom(DWORD _flags, std::span<SID_AND_ATTRIBUTES> _writers) noexcept
  {
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> administrators{};
    std::array<std::uint8_t, SECURITY_MAX_SID_SIZE> medium{};
    auto administratorsBytes = static_cast<DWORD>(administrators.size());
    auto mediumBytes = static_cast<DWORD>(medium.size());
    HANDLE own = nullptr;
    if (CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators.data(), &administratorsBytes) == FALSE ||
        CreateWellKnownSid(WinMediumLabelSid, nullptr, medium.data(), &mediumBytes) == FALSE ||
        OpenProcessToken(GetCurrentProcess(), OWN_ACCESS, &own) == FALSE)
      return false;
    SID_AND_ATTRIBUTES denied{administrators.data(), 0};
    // As a LUA token it loses the other groups of administrators too, and what it makes is the person's and not theirs.
    const BOOL made = CreateRestrictedToken(own, DISABLE_MAX_PRIVILEGE | LUA_TOKEN | _flags, 1, &denied, 0, nullptr,
                                            static_cast<DWORD>(_writers.size()), _writers.data(), &m_token);
    CloseHandle(own);
    TOKEN_MANDATORY_LABEL label{{medium.data(), SE_GROUP_INTEGRITY}};
    return made != FALSE && SetTokenInformation(m_token, TokenIntegrityLevel, &label, sizeof(label) + mediumBytes) != FALSE;
  }

  HANDLE m_token = nullptr;
};

} // namespace

std::expected<std::unique_ptr<Port>, PortFault> OpenPort() noexcept
{
  auto opened = WindowsPort::Open();
  if (!opened)
    return std::unexpected(opened.error());
  return std::unique_ptr<Port>(std::move(*opened));
}

std::expected<std::unique_ptr<WindowsPort>, PortFault> WindowsPort::Open() noexcept
{
  {
    const ExclusiveLock lock(g_stopLock);
    if (g_portOpen)
      return std::unexpected(PortFault::Invalid);
    g_portOpen = true;
  }
  auto closeOnFailure = [](PortFault _fault) noexcept
  {
    const ExclusiveLock lock(g_stopLock);
    g_portOpen = false;
    return std::unexpected(_fault);
  };

  const HANDLE completionPort = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
  if (completionPort == nullptr)
    return closeOnFailure(PortFault::Exhausted);

  auto port = std::make_unique<WindowsPort>(completionPort, GetStdHandle(STD_OUTPUT_HANDLE));
  port->m_consoleThread = CreateThread(nullptr, 0, &WindowsPort::ConsoleWriterMain, port.get(), 0, nullptr);
  if (port->m_consoleThread == nullptr)
  {
    port.reset();
    return closeOnFailure(PortFault::Exhausted);
  }

  if (auto started = port->ReadStartup(); !started)
  {
    port.reset();
    return std::unexpected(started.error());
  }

  {
    const ExclusiveLock lock(g_stopLock);
    g_stopPort = completionPort;
  }
  // Registered once and never removed: while the handler waits, a call to remove it could wait for it in turn, and the
  // program would never end. With no port open it leaves the event to the next handler.
  if (!g_stopHandled)
    g_stopHandled = SetConsoleCtrlHandler(&StopHandler, TRUE) != FALSE;
  return port;
}

WindowsPort::WindowsPort(HANDLE _completionPort, HANDLE _consoleOutput) noexcept
  : m_completionPort(_completionPort),
    m_consoleOutput(_consoleOutput)
{
  DWORD mode = 0;
  if (m_consoleOutput == nullptr || m_consoleOutput == INVALID_HANDLE_VALUE)
    m_consoleClosed = true;
  else
    m_consoleIsConsole = GetConsoleMode(m_consoleOutput, &mode) != FALSE;
}

WindowsPort::~WindowsPort()
{
  {
    const ExclusiveLock lock(g_stopLock);
    if (g_stopPort == m_completionPort)
      g_stopPort = nullptr;
  }

  // The writer writes what is queued and then ends, so the last lines a process writes are not lost.
  if (m_consoleThread != nullptr)
  {
    {
      const ExclusiveLock lock(m_consoleLock);
      m_consoleStopping = true;
    }
    WakeConditionVariable(&m_consoleWake);
    WaitForSingleObject(m_consoleThread, INFINITE);
    CloseHandle(m_consoleThread);
  }

  EndProcesses();
  m_securityKey.reset();
  m_window.reset();
  m_closingWindows.clear();
  EndStores();
  Drain();
  if (m_socketsStarted)
    WSACleanup();
  for (const auto& [number, region] : m_regions)
    VirtualFree(region.base, 0, MEM_RELEASE);
  CloseHandle(m_completionPort);

  const ExclusiveLock lock(g_stopLock);
  g_portOpen = false;
}

// ── Waiting ──

Event WindowsPort::Wait(std::uint64_t _deadlineNanoseconds) noexcept
{
  ResumeDelivered();
  ResumeSockets();
  if (const auto store = m_stores.find(std::exchange(m_deliveredStore, 0)); store != m_stores.end())
    store->second->Resume();
  if (std::exchange(m_isSecurityKeyDelivered, false))
    m_securityKey.reset();
  StartFreshReads();
  for (;;)
  {
    const std::uint64_t now = MonotonicNanoseconds();
    DWORD timeoutMilliseconds = 0;
    if (_deadlineNanoseconds > now)
    {
      // Rounded up, so that a wait never ends before its deadline; GetQueuedCompletionStatus counts whole milliseconds.
      const std::uint64_t remaining = _deadlineNanoseconds - now;
      const std::uint64_t milliseconds = (remaining + NANOSECONDS_PER_MILLISECOND - 1) / NANOSECONDS_PER_MILLISECOND;
      timeoutMilliseconds = static_cast<DWORD>(std::min<std::uint64_t>(milliseconds, INFINITE - 1));
    }

    DWORD transferred = 0;
    ULONG_PTR key = 0;
    OVERLAPPED* overlapped = nullptr;
    const BOOL dequeued = GetQueuedCompletionStatus(m_completionPort, &transferred, &key, &overlapped, timeoutMilliseconds);
    const DWORD error = dequeued != FALSE ? ERROR_SUCCESS : GetLastError();
    if (overlapped != nullptr && static_cast<CompletionKey>(key) == CompletionKey::Socket)
    {
      if (auto event = OnSocketCompleted(*overlapped, transferred, error))
        return *event;
      continue;
    }
    if (overlapped != nullptr)
    {
      // A completion of an operation, successful or not: a channel's, as a socket's are handled above.
      auto& operation = static_cast<ChannelOperation&>(*overlapped);
      const DWORD outcome = static_cast<CompletionKey>(key) == CompletionKey::ChannelBroken ? ERROR_BROKEN_PIPE : error;
      if (auto event = OnChannelCompleted(operation, transferred, outcome))
        return *event;
      continue;
    }
    if (dequeued != FALSE)
    {
      switch (static_cast<CompletionKey>(key))
      {
      case CompletionKey::Stop:
        return StopAsked{};
      case CompletionKey::ConsoleWritable:
        return ConsoleWritable{};
      case CompletionKey::ProcessEnded:
        if (auto event = OnProcessEnded(transferred))
          return *event;
        break;
      case CompletionKey::Store:
        if (auto event = OnStore(transferred))
          return *event;
        break;
      case CompletionKey::StoreEnded:
        std::erase_if(m_closingStores,
                      [&](const std::unique_ptr<WindowsStore>& _store) { return static_cast<std::uint32_t>(_store->Id()) == transferred; });
        break;
      case CompletionKey::Window:
        if (auto event = OnWindow(transferred))
          return *event;
        break;
      case CompletionKey::WindowEnded:
        std::erase_if(m_closingWindows, [&](const std::unique_ptr<WindowsWindow>& _window)
                      { return static_cast<std::uint32_t>(_window->Id()) == transferred; });
        break;
      case CompletionKey::SecurityKey:
        // One question at a time, and it is kept until it has said this.
        m_isSecurityKeyDelivered = true;
        return m_securityKey->Answer();
      case CompletionKey::Channel:
      case CompletionKey::ChannelBroken:
      case CompletionKey::Socket:
        break;
      }
      continue;
    }
    if (error != WAIT_TIMEOUT)
      std::abort(); // a port that cannot wait can do nothing at all
    if (MonotonicNanoseconds() >= _deadlineNanoseconds)
      return TimedOut{};
  }
}

// ── Time ──

std::uint64_t WindowsPort::MonotonicNanoseconds() const noexcept
{
  ULONGLONG interruptTime = 0;
  QueryInterruptTimePrecise(&interruptTime);
  return static_cast<std::uint64_t>(interruptTime) * NANOSECONDS_PER_INTERRUPT_UNIT;
}

std::int64_t WindowsPort::WallClockNanoseconds() const noexcept
{
  FILETIME now{};
  GetSystemTimePreciseAsFileTime(&now);
  const std::uint64_t units = (static_cast<std::uint64_t>(now.dwHighDateTime) << 32u) | now.dwLowDateTime;
  return (static_cast<std::int64_t>(units) - FILETIME_UNITS_TO_1970) * static_cast<std::int64_t>(NANOSECONDS_PER_INTERRUPT_UNIT);
}

// ── Randomness ──

std::expected<void, PortFault> WindowsPort::FillRandom(std::span<std::uint8_t> _bytes) noexcept
{
  while (!_bytes.empty())
  {
    const std::size_t chunk = std::min<std::size_t>(_bytes.size(), std::numeric_limits<ULONG>::max());
    const NTSTATUS status = BCryptGenRandom(nullptr, _bytes.data(), static_cast<ULONG>(chunk), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0)
      return std::unexpected(PortFault::Failed);
    _bytes = _bytes.subspan(chunk);
  }
  return {};
}

// ── Memory ──

std::expected<RegionId, PortFault> WindowsPort::ReserveRegion(std::uint64_t _sizeBytes) noexcept
{
  if (_sizeBytes == 0)
    return std::unexpected(PortFault::Invalid);
  if (m_lastRegion == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);
  void* base = VirtualAlloc(nullptr, static_cast<SIZE_T>(_sizeBytes), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (base == nullptr)
    return std::unexpected(PortFault::Exhausted);
  ++m_lastRegion;
  m_regions.emplace(m_lastRegion, Region{base, _sizeBytes});
  return RegionId{m_lastRegion};
}

std::span<std::uint8_t> WindowsPort::RegionBytes(RegionId _region) noexcept
{
  const auto found = m_regions.find(static_cast<std::uint32_t>(_region));
  if (found == m_regions.end())
    return {};
  return {static_cast<std::uint8_t*>(found->second.base), static_cast<std::size_t>(found->second.sizeBytes)};
}

void WindowsPort::ReleaseRegion(RegionId _region) noexcept
{
  const auto found = m_regions.find(static_cast<std::uint32_t>(_region));
  if (found == m_regions.end())
    return;
  VirtualFree(found->second.base, 0, MEM_RELEASE);
  m_regions.erase(found);
}

// ── Start-up ──

std::span<const std::uint8_t> WindowsPort::StartupBytes() const noexcept
{
  return m_startupBytes;
}

std::span<const ChannelId> WindowsPort::StartupChannels() const noexcept
{
  return m_startupChannels;
}

// ── IPC ──

std::expected<ChannelPair, PortFault> WindowsPort::CreateChannelPair() noexcept
{
  if (m_lastChannel > std::numeric_limits<std::uint32_t>::max() - 2)
    return std::unexpected(PortFault::Exhausted);
  const auto pipes = CreatePipePair();
  if (!pipes)
    return std::unexpected(pipes.error());
  const ChannelEnd* first = AddEnd(pipes->first, EndRole::Channel);
  const ChannelEnd* second = AddEnd(pipes->second, EndRole::Channel);
  return ChannelPair{first->id, second->id};
}

std::expected<void, PortFault> WindowsPort::Send(ChannelId _channel, std::span<const std::uint8_t> _bytes) noexcept
{
  const auto found = m_channels.find(static_cast<std::uint32_t>(_channel));
  if (found == m_channels.end() || found->second->role != EndRole::Channel || _bytes.size() > CHANNEL_MESSAGE_BYTES_MAX)
    return std::unexpected(PortFault::Invalid);
  if (found->second->connecting)
    return std::unexpected(PortFault::Closed);
  return Queue(*found->second, _bytes);
}

void WindowsPort::CloseChannel(ChannelId _channel) noexcept
{
  const auto found = m_channels.find(static_cast<std::uint32_t>(_channel));
  if (found == m_channels.end() || found->second->role != EndRole::Channel)
    return;
  CloseEnd(found->first);
}

std::expected<void, PortFault> WindowsPort::HandChannel(ChannelId _channel, ProcessId _process, std::uint64_t _label) noexcept
{
  // Only an end this process has not used can go: one it has read from or written to is tied to its completion port,
  // and something it read would be lost to the process it goes to.
  const auto found = m_channels.find(static_cast<std::uint32_t>(_channel));
  const auto process = m_processes.find(static_cast<std::uint32_t>(_process));
  if (found == m_channels.end() || process == m_processes.end() || process->second->startupEnd == 0)
    return std::unexpected(PortFault::Invalid);
  ChannelEnd& end = *found->second;
  if (end.role != EndRole::Channel || end.readStarted || end.sent)
    return std::unexpected(PortFault::Invalid);
  const auto startup = m_channels.find(process->second->startupEnd);
  if (startup == m_channels.end())
    return std::unexpected(PortFault::Closed);

  HANDLE remote = nullptr;
  if (DuplicateHandle(GetCurrentProcess(), end.pipe, process->second->process, &remote, 0, FALSE, DUPLICATE_SAME_ACCESS) == FALSE)
    return std::unexpected(FaultOf(GetLastError()));
  std::vector<std::uint8_t> message;
  PutU32(message, HandleToULong(remote));
  PutU32(message, 0);
  PutU64(message, _label);
  if (const auto queued = Queue(*startup->second, message); !queued)
  {
    // The handle is the other process's now, and it was never told: it is closed there, from here.
    DuplicateHandle(process->second->process, remote, nullptr, nullptr, 0, FALSE, DUPLICATE_CLOSE_SOURCE);
    return std::unexpected(queued.error() == PortFault::Full ? PortFault::Exhausted : queued.error());
  }
  CloseHandle(end.pipe);
  m_channels.erase(found);
  return {};
}

// ── Processes ──

std::expected<void, PortFault> WindowsPort::OpenInstallation(std::span<const std::uint8_t> _installation) noexcept
{
  if (m_installationOpen || _installation.empty() || _installation.size() > INSTALLATION_BYTES_MAX)
    return std::unexpected(PortFault::Invalid);
  const std::string_view text(reinterpret_cast<const char*>(_installation.data()), _installation.size());
  const auto path = Widen(text);
  if (!path || std::ranges::any_of(*path, [](wchar_t _unit) { return _unit < L' '; }))
    return std::unexpected(PortFault::Invalid);
  const DWORD attributes = GetFileAttributesW(path->c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
    return std::unexpected(PortFault::Invalid);
  auto whole = WholePath(*path);
  if (!whole)
    return std::unexpected(PortFault::Failed);
  m_installationPath = std::move(*whole);
  m_installationTag = InstallationTag(_installation);
  m_installationOpen = true;
  return {};
}

std::expected<ProcessId, PortFault> WindowsPort::StartProcess(const ProcessStart& _start) noexcept
{
  if (!m_installationOpen || !IsName(_start.program, PROGRAM_NAME_BYTES_MAX) || _start.channels.size() > STARTUP_CHANNEL_COUNT_MAX ||
      _start.startupBytes.size() > STARTUP_BYTES_MAX || _start.place > PROCESS_PLACE_MAX)
    return std::unexpected(PortFault::Invalid);
  // A record is kept until the end of its process has been told, and Windows says that a process has ended only once
  // everything it held is closed.
  if (_start.place != 0 &&
      std::ranges::any_of(m_processes, [&_start](const auto& _process)
                          { return _process.second->place == _start.place && _process.second->program == _start.program; }))
    return std::unexpected(PortFault::Invalid);
  if (m_lastProcess == std::numeric_limits<std::uint32_t>::max() || m_lastChannel == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);

  // One that asks a security key is told at whose window, and is granted nothing else.
  const bool asksSecurityKeys = _start.grants.securityKeys;
  const ProcessGrants& grants = _start.grants;
  HANDLE askingAt = nullptr;
  if (_start.askingAt)
  {
    const auto shown = m_processes.find(static_cast<std::uint32_t>(*_start.askingAt));
    askingAt = shown == m_processes.end() ? nullptr : shown->second->process;
  }
  if (asksSecurityKeys != _start.askingAt.has_value() || asksSecurityKeys != (askingAt != nullptr) ||
      (asksSecurityKeys && (grants.network || grants.storage || grants.receivesChannels || grants.display)))
    return std::unexpected(PortFault::Invalid);

  // Every channel handed over is an end of this process that it has not used, named once.
  std::vector<std::uint32_t> handed;
  for (const ChannelId channel : _start.channels)
  {
    const auto number = static_cast<std::uint32_t>(channel);
    const auto found = m_channels.find(number);
    if (found == m_channels.end() || found->second->role != EndRole::Channel || found->second->readStarted || found->second->sent ||
        std::ranges::find(handed, number) != handed.end())
      return std::unexpected(PortFault::Invalid);
    handed.push_back(number);
  }

  const auto directory = ProgramDirectory();
  if (!directory)
    return std::unexpected(PortFault::Failed);
  const std::wstring program(_start.program.begin(), _start.program.end());
  std::wstring path = *directory + program + std::wstring(PROGRAM_SUFFIX);
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
    return std::unexpected(PortFault::Invalid);

  // The process's AppContainer: one for each program of each installation, and one more for each place (ADR-025, ADR-142).
  // Windows takes a name of 64 characters, and the longest program in the last place has as many.
  std::wstring containerName = std::wstring(CONTAINER_NAME_PREFIX) + Hex(m_installationTag, 16) + L"." + program;
  if (_start.place != 0)
    containerName += L"." + std::to_wstring(_start.place);
  UniqueSid container;
  Capabilities held;
  if (!asksSecurityKeys)
  {
    if (const auto ready = PrepareContainer(containerName, program, path, _start, container, held); !ready)
      return std::unexpected(ready.error());
  }

  // The installation's stores are reached by a program started with the storage grant, and by no other.
  std::string storeDirectory;
  if (_start.grants.storage)
  {
    if (const auto found = FindStoreDirectory(); !found)
      return std::unexpected(found.error());
    storeDirectory = Narrow(m_storeDirectory);
    if (storeDirectory.size() > STORE_DIRECTORY_BYTES_MAX)
      return std::unexpected(PortFault::Failed);
  }
  std::wstring stores = m_installationPath + std::wstring(STORE_DIRECTORY);
  if (!asksSecurityKeys && GetFileAttributesW(stores.c_str()) != INVALID_FILE_ATTRIBUTES &&
      !SetStoreAccess(stores, container.Get(), _start.grants.storage))
    return std::unexpected(PortFault::Failed);

  // The start-up pipe: the launcher keeps the first end, and the process is handed the second.
  const auto startupPipes = CreatePipePair();
  if (!startupPipes)
    return std::unexpected(startupPipes.error());
  ChannelEnd* const startup = AddEnd(startupPipes->first, EndRole::StartupToChild);

  // The job: the process ends when the launcher's handle to it closes, and it may have no other process in it.
  const HANDLE job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags =
    JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
  limits.BasicLimitInformation.ActiveProcessLimit = 1;
  JOBOBJECT_BASIC_UI_RESTRICTIONS displayLimits{DISPLAY_LIMITS};
  if (job == nullptr || SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) == FALSE ||
      SetInformationJobObject(job, JobObjectBasicUIRestrictions, &displayLimits, sizeof(displayLimits)) == FALSE)
  {
    const DWORD error = GetLastError();
    if (job != nullptr)
      CloseHandle(job);
    CloseHandle(startupPipes->second);
    CloseEnd(static_cast<std::uint32_t>(startup->id));
    return std::unexpected(FaultOf(error));
  }

  // Exactly the handles the process is handed are inherited: inheritable copies of them, listed, and nothing else.
  std::vector<HANDLE> inherited;
  const auto inherit = [&](HANDLE _handle) -> HANDLE
  {
    HANDLE copy = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), _handle, GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS) == FALSE)
      return nullptr;
    inherited.push_back(copy);
    return copy;
  };
  const HANDLE childStartup = inherit(startupPipes->second);
  std::vector<std::uint8_t> record;
  PutU32(record, STARTUP_RECORD_VERSION);
  PutU32(record, (grants.receivesChannels ? STARTUP_RECEIVES_CHANNELS : 0u) | (asksSecurityKeys ? STARTUP_ASKS_SECURITY_KEYS : 0u));
  PutU32(record, static_cast<std::uint32_t>(handed.size()));
  PutU32(record, static_cast<std::uint32_t>(_start.startupBytes.size()));
  PutU32(record, static_cast<std::uint32_t>(storeDirectory.size()));
  PutU32(record, asksSecurityKeys ? GetProcessId(askingAt) : 0u);
  bool inheritedAll = childStartup != nullptr;
  for (const std::uint32_t number : handed)
  {
    const HANDLE copy = inherit(m_channels.at(number)->pipe);
    inheritedAll = inheritedAll && copy != nullptr;
    PutU32(record, HandleToULong(copy));
  }
  record.insert(record.end(), _start.startupBytes.begin(), _start.startupBytes.end());
  record.insert(record.end(), storeDirectory.begin(), storeDirectory.end());
  // The launcher's console output, if it has one, is every confined process's (ADR-025).
  const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
  const HANDLE childOutput = output == nullptr || output == INVALID_HANDLE_VALUE || asksSecurityKeys ? nullptr : inherit(output);

  // The environment, sorted by name as Windows keeps one: where the start-up pipe is; where Windows is, which parts of
  // the platform's own code look for; and the folders Windows moves into the AppContainer's profile, which it fails
  // to start the process without.
  std::wstring environment;
  const auto copyVariable = [&environment](const wchar_t* _name)
  {
    std::array<wchar_t, MAX_PATH> value{};
    const DWORD length = GetEnvironmentVariableW(_name, value.data(), static_cast<DWORD>(value.size()));
    if (length > 0 && length < value.size())
    {
      environment += std::wstring(_name) + L"=";
      environment.append(value.data(), length);
      environment.push_back(L'\0');
    }
  };
  copyVariable(L"LOCALAPPDATA");
  environment += std::wstring(STARTUP_VARIABLE) + L"=" + Hex(childStartup == nullptr ? 0u : HandleToULong(childStartup), 8);
  environment.push_back(L'\0');
  copyVariable(L"SystemRoot");
  copyVariable(L"TEMP");
  copyVariable(L"TMP");
  environment.push_back(L'\0');
  std::array<wchar_t, MAX_PATH> systemDirectory{};
  const UINT systemLength = GetSystemDirectoryW(systemDirectory.data(), static_cast<UINT>(systemDirectory.size()));

  // Confinement: a less privileged AppContainer, its job, no child process of its own, and only the handles listed.
  // A place's one capability opens the program's executable and nothing else.
  SECURITY_CAPABILITIES capabilities{container.Get(), held.Data(), held.Count(), 0};
  DWORD lessPrivileged = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
  DWORD childPolicy = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
  // Without the display, none of what windows, keys and the pointer are made of in Windows's kernel. With it, no code of
  // other programs that Windows would load into whatever has a window.
  DWORD64 mitigations = _start.grants.display ? PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON
                                              : PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON;
  // Windows lets no process in an AppContainer ask a security key. So this one isn't in one, and gives up what it can
  // (ADR-146). One that is in an AppContainer is held to fewer names for writing beside it (ADR-147).
  LoweredToken lowered;
  if (asksSecurityKeys)
    mitigations = UNCONFINED_MITIGATIONS;
  HANDLE jobs = job;
  AttributeList processAttributes(6);
  OwnerOnlySecurity processSecurity;
  OwnerOnlySecurity threadSecurity;
  const bool prepared =
    inheritedAll && systemLength > 0 && systemLength < systemDirectory.size() &&
    (asksSecurityKeys
       ? lowered.Build()
       : lowered.BuildConfined() &&
           processAttributes.Set(PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities)) &&
           processAttributes.Set(PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY, &lessPrivileged, sizeof(lessPrivileged))) &&
    processAttributes.Set(PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, &childPolicy, sizeof(childPolicy)) &&
    processAttributes.Set(PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigations, sizeof(mitigations)) &&
    processAttributes.Set(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, static_cast<void*>(inherited.data()), inherited.size() * sizeof(HANDLE)) &&
    processAttributes.Set(PROC_THREAD_ATTRIBUTE_JOB_LIST, static_cast<void*>(&jobs), sizeof(jobs)) && processSecurity.Build(GENERIC_ALL) &&
    threadSecurity.Build(GENERIC_ALL);

  STARTUPINFOEXW startupInfo{};
  startupInfo.StartupInfo.cb = sizeof(startupInfo);
  startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startupInfo.StartupInfo.hStdOutput = childOutput;
  startupInfo.StartupInfo.hStdError = childOutput;
  startupInfo.lpAttributeList = processAttributes.Get();
  std::wstring commandLine = L"\"" + path + L"\"";
  PROCESS_INFORMATION created{};
  // Detached, so that it has no console of its own: a console's host is a process Windows starts in the program's job,
  // which allows it neither a second process nor a child (ADR-025).
  constexpr DWORD CREATION = EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | DETACHED_PROCESS;
  BOOL started = FALSE;
  if (prepared)
    started =
      CreateProcessAsUserW(lowered.Get(), path.c_str(), commandLine.data(), processSecurity.Attributes(), threadSecurity.Attributes(), TRUE,
                           CREATION, environment.data(), systemDirectory.data(), &startupInfo.StartupInfo, &created);
  const DWORD startError = started ? ERROR_SUCCESS : GetLastError();
  for (const HANDLE copy : inherited)
    CloseHandle(copy);
  CloseHandle(startupPipes->second);
  if (!started)
  {
    CloseHandle(job);
    CloseEnd(static_cast<std::uint32_t>(startup->id));
    return std::unexpected(prepared ? FaultOf(startError) : PortFault::Failed);
  }

  auto process = std::make_unique<ProcessRecord>();
  process->id = ProcessId{m_lastProcess + 1};
  process->completionPort = m_completionPort;
  process->process = created.hProcess;
  process->job = job;
  process->program = _start.program;
  process->place = _start.place;
  const bool isHeld = !asksSecurityKeys || DuplicateHandle(GetCurrentProcess(), askingAt, GetCurrentProcess(), &process->askingAt, 0, FALSE,
                                                           DUPLICATE_SAME_ACCESS) != FALSE;
  if (isHeld && Queue(*startup, record).has_value() &&
      RegisterWaitForSingleObject(&process->wait, created.hProcess, &WindowsPort::ProcessEndedCallback, process.get(), INFINITE,
                                  WT_EXECUTEONLYONCE) != FALSE &&
      ResumeThread(created.hThread) != static_cast<DWORD>(-1))
  {
    CloseHandle(created.hThread);
    ++m_lastProcess;
    // The ends it was handed are its now, and closed here; it was never read from or written to here.
    for (const std::uint32_t number : handed)
    {
      CloseHandle(m_channels.at(number)->pipe);
      m_channels.erase(number);
    }
    if (_start.grants.receivesChannels)
      process->startupEnd = static_cast<std::uint32_t>(startup->id);
    else
      CloseEnd(static_cast<std::uint32_t>(startup->id)); // once the record is written
    const ProcessId id = process->id;
    m_processes.emplace(static_cast<std::uint32_t>(id), std::move(process));
    return id;
  }

  const DWORD error = GetLastError();
  if (process->wait != nullptr)
    UnregisterWaitEx(process->wait, INVALID_HANDLE_VALUE);
  if (process->askingAt != nullptr)
    CloseHandle(process->askingAt);
  TerminateJobObject(job, STOP_EXIT_STATUS);
  CloseHandle(created.hThread);
  CloseHandle(created.hProcess);
  CloseHandle(job);
  CloseEnd(static_cast<std::uint32_t>(startup->id));
  return std::unexpected(FaultOf(error));
}

void WindowsPort::StopProcess(ProcessId _process) noexcept
{
  const auto found = m_processes.find(static_cast<std::uint32_t>(_process));
  if (found != m_processes.end())
    TerminateJobObject(found->second->job, STOP_EXIT_STATUS);
}

// ── The door ──

std::expected<ChannelId, PortFault> WindowsPort::OpenDoor() noexcept
{
  if (!m_installationOpen)
    return std::unexpected(PortFault::Invalid);
  if (m_lastChannel == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);
  OwnerOnlySecurity security;
  if (!security.BuildForDoor(DOOR_ACCESS))
    return std::unexpected(PortFault::Failed);
  const HANDLE pipe =
    CreateNamedPipeW(DoorName(m_installationPath).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                     PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, PIPE_BUFFER_BYTES,
                     PIPE_BUFFER_BYTES, 0, security.Attributes());
  if (pipe == INVALID_HANDLE_VALUE)
  {
    const DWORD error = GetLastError();
    return std::unexpected(error == ERROR_PIPE_BUSY ? PortFault::Denied : FaultOf(error));
  }
  return AddEnd(pipe, EndRole::Channel)->id;
}

std::expected<ChannelId, PortFault> WindowsPort::EnterDoor() noexcept
{
  if (!m_installationOpen)
    return std::unexpected(PortFault::Invalid);
  if (m_lastChannel == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);
  // Whoever reads at the other end may be anybody by now: it learns nothing of who came, and can't act as them.
  const HANDLE pipe = CreateFileW(DoorName(m_installationPath).c_str(), DOOR_ACCESS, 0, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr);
  if (pipe == INVALID_HANDLE_VALUE)
  {
    const DWORD error = GetLastError();
    return std::unexpected(error == ERROR_FILE_NOT_FOUND || error == ERROR_PIPE_BUSY ? PortFault::Closed : FaultOf(error));
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (!IsOwnDoor(pipe) || SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) == FALSE)
  {
    CloseHandle(pipe);
    return std::unexpected(PortFault::Denied);
  }
  return AddEnd(pipe, EndRole::Channel)->id;
}

// ── Network ──

std::expected<SocketId, PortFault> WindowsPort::OpenUdp(const UdpAddress& _bind) noexcept
{
  if (m_lastSocket == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);
  if (const auto started = StartSockets(); !started)
    return std::unexpected(started.error());
  auto socket = UdpSocket::Open(SocketId{m_lastSocket + 1}, _bind, m_completionPort, static_cast<ULONG_PTR>(CompletionKey::Socket));
  if (!socket)
    return std::unexpected(socket.error());
  ++m_lastSocket;
  m_sockets.emplace(m_lastSocket, std::move(*socket));
  return SocketId{m_lastSocket};
}

std::expected<void, PortFault> WindowsPort::SendDatagram(SocketId _socket, const UdpAddress& _to,
                                                         std::span<const std::uint8_t> _bytes) noexcept
{
  const auto found = m_sockets.find(static_cast<std::uint32_t>(_socket));
  if (found == m_sockets.end())
    return std::unexpected(PortFault::Invalid);
  return found->second->Send(_to, _bytes);
}

std::expected<void, PortFault> WindowsPort::SendToLocalNetwork(SocketId _socket, std::uint16_t _portNumber,
                                                               std::span<const std::uint8_t> _bytes) noexcept
{
  const auto found = m_sockets.find(static_cast<std::uint32_t>(_socket));
  if (found == m_sockets.end())
    return std::unexpected(PortFault::Invalid);
  // IPv4's limited broadcast: every machine on the link, and no router passes it on. A socket for both kinds of
  // address sends it IPv4-mapped. The socket was allowed to when it was opened (UdpSocket.cpp, Configure).
  return found->second->Send(Ipv4Address({255, 255, 255, 255}, _portNumber), _bytes);
}

void WindowsPort::CloseSocket(SocketId _socket) noexcept
{
  const auto found = m_sockets.find(static_cast<std::uint32_t>(_socket));
  if (found == m_sockets.end())
    return;
  // It is kept until the next Wait at least, so that a datagram's bytes stay as they were until then.
  found->second->Close();
  m_closingSockets.push_back(std::move(found->second));
  m_sockets.erase(found);
}

std::expected<void, PortFault> WindowsPort::StartSockets() noexcept
{
  if (m_socketsStarted)
    return {};
  WSADATA data{};
  // In an AppContainer that was not granted the network, the platform's socket library does not start: confinement
  // doing its job. A process a person started has no such excuse.
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
    return std::unexpected(m_startedByPort ? PortFault::Denied : PortFault::Failed);
  m_socketsStarted = true;
  return {};
}

void WindowsPort::ResumeSockets() noexcept
{
  std::erase_if(m_closingSockets, [](const std::unique_ptr<UdpSocket>& _socket) { return _socket->Idle(); });
  for (const auto& [number, socket] : m_sockets)
    socket->PostReceives();
}

UdpSocket* WindowsPort::SocketOfOperation(const OVERLAPPED& _overlapped) noexcept
{
  for (const auto& [number, socket] : m_sockets)
    if (socket->Owns(_overlapped))
      return socket.get();
  for (const auto& socket : m_closingSockets)
    if (socket->Owns(_overlapped))
      return socket.get();
  return nullptr;
}

std::optional<Event> WindowsPort::OnSocketCompleted(OVERLAPPED& _overlapped, DWORD _transferredBytes, DWORD _error) noexcept
{
  UdpSocket* const socket = SocketOfOperation(_overlapped);
  if (socket == nullptr)
    return std::nullopt;
  return socket->OnCompleted(_overlapped, _transferredBytes, _error);
}

// ── Storage ──

std::expected<StoreId, PortFault> WindowsPort::OpenStore(std::string_view _name) noexcept
{
  return StartStore(StoreTask::Open, _name);
}

std::expected<StoreId, PortFault> WindowsPort::RemoveStore(std::string_view _name) noexcept
{
  return StartStore(StoreTask::Remove, _name);
}

std::expected<StoreId, PortFault> WindowsPort::StartStore(StoreTask _task, std::string_view _name) noexcept
{
  if (!IsName(_name, STORE_NAME_BYTES_MAX))
    return std::unexpected(PortFault::Invalid);
  if (const auto found = FindStoreDirectory(); !found)
    return std::unexpected(found.error());
  std::wstring path = m_storeDirectory + StoreFileName(_name);
  if (std::ranges::any_of(m_stores, [&](const auto& _entry) { return _entry.second->Path() == path; }))
    return std::unexpected(PortFault::Invalid);
  // A closed store counts until it has let go of its file: it still holds what it was writing.
  if (m_stores.size() + m_closingStores.size() >= STORE_COUNT_MAX || m_lastStore == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);

  const WindowsStore* before = nullptr;
  for (const auto& closing : m_closingStores)
  {
    if (closing->Path() == path)
      before = closing.get(); // the last of them, which itself waits for any before it
  }
  const StoreAnnouncement announcement{m_completionPort, static_cast<ULONG_PTR>(CompletionKey::Store),
                                       static_cast<ULONG_PTR>(CompletionKey::StoreEnded)};
  auto store = WindowsStore::Start(StoreId{m_lastStore + 1}, _task, std::move(path), announcement, before);
  if (!store)
    return std::unexpected(store.error());
  ++m_lastStore;
  m_stores.emplace(m_lastStore, std::move(*store));
  return StoreId{m_lastStore};
}

std::expected<RecordPlace, PortFault> WindowsPort::Append(StoreId _store, std::span<const std::uint8_t> _bytes) noexcept
{
  const auto found = m_stores.find(static_cast<std::uint32_t>(_store));
  if (found == m_stores.end())
    return std::unexpected(PortFault::Invalid);
  return found->second->Append(_bytes);
}

std::expected<void, PortFault> WindowsPort::ReadRecord(StoreId _store, RecordPlace _place) noexcept
{
  const auto found = m_stores.find(static_cast<std::uint32_t>(_store));
  if (found == m_stores.end())
    return std::unexpected(PortFault::Invalid);
  return found->second->ReadRecord(_place);
}

std::expected<void, PortFault> WindowsPort::Flush(StoreId _store) noexcept
{
  const auto found = m_stores.find(static_cast<std::uint32_t>(_store));
  if (found == m_stores.end())
    return std::unexpected(PortFault::Invalid);
  return found->second->Flush();
}

void WindowsPort::CloseStore(StoreId _store) noexcept
{
  const auto found = m_stores.find(static_cast<std::uint32_t>(_store));
  if (found == m_stores.end())
    return;
  m_closingStores.push_back(std::move(found->second));
  m_stores.erase(found);
  m_closingStores.back()->Close();
}

/// Learns where the stores are, the first time it is needed, and makes the folder if the installation has none yet.
std::expected<void, PortFault> WindowsPort::FindStoreDirectory() noexcept
{
  if (!m_storeDirectory.empty())
    return {};
  if (m_startedByPort)
    return std::unexpected(PortFault::Denied);
  if (!m_installationOpen)
    return std::unexpected(PortFault::Invalid);
  std::wstring directory = m_installationPath + std::wstring(STORE_DIRECTORY);
  if (CreateDirectoryW(directory.c_str(), nullptr) == FALSE && GetLastError() != ERROR_ALREADY_EXISTS)
    return std::unexpected(FaultOf(GetLastError()));
  m_storeDirectory = std::move(directory);
  return {};
}

std::optional<Event> WindowsPort::OnStore(std::uint32_t _store) noexcept
{
  const auto found = m_stores.find(_store);
  if (found == m_stores.end())
    return std::nullopt; // closed since
  auto event = found->second->Next();
  if (event && (std::holds_alternative<RecordRead>(*event) || std::holds_alternative<RecordRefused>(*event)))
    m_deliveredStore = _store;
  else if (event && (std::holds_alternative<StoreFailed>(*event) || std::holds_alternative<StoreRemoved>(*event)))
    m_stores.erase(found);
  return event;
}

void WindowsPort::EndStores() noexcept
{
  // All are told before any is waited for. What was appended is written, and not flushed: nobody is left to be told.
  for (const auto& [number, store] : m_stores)
    store->Close();
  m_stores.clear();
  m_closingStores.clear();
}

// ── Display and input ──

std::expected<WindowId, PortFault> WindowsPort::OpenWindow(std::string_view _title) noexcept
{
  PROCESS_MITIGATION_SYSTEM_CALL_DISABLE_POLICY policy{};
  if (GetProcessMitigationPolicy(GetCurrentProcess(), ProcessSystemCallDisablePolicy, &policy, sizeof(policy)) == FALSE)
    return std::unexpected(PortFault::Failed);
  if (policy.DisallowWin32kSystemCalls != 0)
    return std::unexpected(PortFault::Denied);
  if (_title.empty() || _title.size() > WINDOW_TITLE_BYTES_MAX || !IsLine(_title))
    return std::unexpected(PortFault::Invalid);
  if (m_window != nullptr || m_closingWindows.size() >= CLOSING_WINDOW_COUNT_MAX ||
      m_lastWindow == std::numeric_limits<std::uint32_t>::max())
    return std::unexpected(PortFault::Exhausted);
  if (m_user == nullptr)
    m_user = UserFunctions::Load();
  auto title = Widen(_title);
  if (m_user == nullptr || !title)
    return std::unexpected(PortFault::Failed);

  const WindowAnnouncement announcement{m_completionPort, static_cast<ULONG_PTR>(CompletionKey::Window),
                                        static_cast<ULONG_PTR>(CompletionKey::WindowEnded)};
  auto window = WindowsWindow::Start(WindowId{m_lastWindow + 1}, std::move(*title), *m_user, announcement);
  if (!window)
    return std::unexpected(window.error());
  ++m_lastWindow;
  m_window = std::move(*window);
  return m_window->Id();
}

std::expected<void, PortFault> WindowsPort::ShowFrame(WindowId _window, const Frame& _frame, const PixelRectangle& _changed) noexcept
{
  if (m_window == nullptr || m_window->Id() != _window)
    return std::unexpected(PortFault::Invalid);
  return m_window->ShowFrame(_frame, _changed);
}

void WindowsPort::CloseWindow(WindowId _window) noexcept
{
  if (m_window == nullptr || m_window->Id() != _window)
    return;
  m_window->Close();
  m_closingWindows.push_back(std::move(m_window));
}

std::optional<Event> WindowsPort::OnWindow(std::uint32_t _window) noexcept
{
  if (m_window == nullptr || static_cast<std::uint32_t>(m_window->Id()) != _window)
    return std::nullopt; // closed since
  auto event = m_window->Next();
  if (event && std::holds_alternative<WindowFailed>(*event))
    m_closingWindows.push_back(std::move(m_window));
  return event;
}

// ── Security keys ──

std::expected<void, PortFault> WindowsPort::AskSecurityKey(const SecurityKeyQuestion& _question) noexcept
{
  if (!m_asksSecurityKeys)
    return std::unexpected(PortFault::Denied);
  if (!IsSecurityKeyQuestion(_question))
    return std::unexpected(PortFault::Invalid);
  if (m_securityKey != nullptr)
    return std::unexpected(PortFault::Exhausted);
  auto asked = WindowsSecurityKey::Ask(_question, m_askingAt, m_completionPort, static_cast<ULONG_PTR>(CompletionKey::SecurityKey));
  if (!asked)
    return std::unexpected(asked.error());
  m_securityKey = std::move(*asked);
  return {};
}

void WindowsPort::GiveUpSecurityKey() noexcept
{
  if (m_securityKey != nullptr)
    m_securityKey->GiveUp();
}

// ── IPC, inside the port ──

std::optional<Event> WindowsPort::OnChannelCompleted(ChannelOperation& _operation, DWORD _transferredBytes, DWORD _error) noexcept
{
  ChannelEnd& end = *_operation.end;
  if (_operation.kind == OperationKind::Read)
    return OnReadCompleted(end, _transferredBytes, _error);
  return OnWriteCompleted(end, _error);
}

std::optional<Event> WindowsPort::OnReadCompleted(ChannelEnd& _end, DWORD _transferredBytes, DWORD _error) noexcept
{
  _end.reading = false;
  const bool wasConnecting = std::exchange(_end.connecting, false);
  if (_end.closing)
  {
    FinishIfDone(_end);
    return std::nullopt;
  }

  if (wasConnecting && _error == ERROR_SUCCESS)
  {
    PostRead(_end);
    return std::nullopt;
  }
  if (_error == ERROR_SUCCESS)
  {
    _end.receivedBytes += _transferredBytes;
    if (_end.role == EndRole::StartupFromLauncher)
    {
      auto event = OnHandedIn(std::span<const std::uint8_t>(_end.received.data(), _end.receivedBytes));
      ForgetReceived(_end);
      PostRead(_end);
      return event;
    }
    m_deliveredChannel = static_cast<std::uint32_t>(_end.id);
    return MessageArrived{_end.id, std::span<const std::uint8_t>(_end.received.data(), _end.receivedBytes)};
  }

  const std::size_t ceilingBytes = _end.role == EndRole::Channel ? CHANNEL_MESSAGE_BYTES_MAX : HANDED_CHANNEL_BYTES;
  if (_error == ERROR_MORE_DATA)
  {
    // The message is longer than what the read had room for. The rest is read after it, once the buffer is long
    // enough, unless the whole is over the ceiling: a sender's port never sends that, so whatever sent it is not a
    // port keeping the contract, and the channel is treated as closed (AGENTS.md R16).
    _end.receivedBytes += _transferredBytes;
    DWORD leftBytes = 0;
    if (PeekNamedPipe(_end.pipe, nullptr, 0, nullptr, nullptr, &leftBytes) != FALSE && leftBytes != 0 &&
        _end.receivedBytes + leftBytes <= ceilingBytes)
    {
      _end.received.resize(_end.receivedBytes + leftBytes);
      PostRead(_end);
      return std::nullopt;
    }
  }

  // The other end closed, its process ended, or the pipe broke: nothing more arrives, and nothing more is sent.
  _end.peerGone = true;
  LoseWrites(_end);
  if (_end.role != EndRole::Channel)
    return std::nullopt; // a start-up pipe's end is the port's own: its process learns of it by ProcessEnded
  return ChannelClosed{_end.id};
}

std::optional<Event> WindowsPort::OnWriteCompleted(ChannelEnd& _end, DWORD _error) noexcept
{
  _end.writing = false;
  if (_error != ERROR_SUCCESS)
  {
    // The read finds the same broken pipe and says ChannelClosed; a read already stopped is ended so that it does.
    _end.peerGone = true;
    LoseWrites(_end);
    if (_end.reading)
      CancelIoEx(_end.pipe, &_end.read);
    if (_end.closing)
      FinishIfDone(_end);
    return std::nullopt;
  }

  _end.outgoingBytes -= _end.outgoing.front().size();
  _end.outgoing.pop_front();
  if (!_end.outgoing.empty())
    PostWrite(_end);
  if (_end.closing)
  {
    FinishIfDone(_end);
    return std::nullopt;
  }
  if (_end.role == EndRole::Channel && _end.toldFull && !_end.peerGone && _end.outgoing.size() < CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX &&
      _end.outgoingBytes + CHANNEL_MESSAGE_BYTES_MAX <= CHANNEL_BYTES_IN_FLIGHT_MAX)
  {
    _end.toldFull = false;
    return ChannelWritable{_end.id};
  }
  return std::nullopt;
}

WindowsPort::ChannelEnd* WindowsPort::AddEnd(HANDLE _pipe, EndRole _role) noexcept
{
  if (m_lastChannel == std::numeric_limits<std::uint32_t>::max())
    return nullptr;
  auto end = std::make_unique<ChannelEnd>();
  end->id = ChannelId{++m_lastChannel};
  end->role = _role;
  end->pipe = _pipe;
  end->read.end = end.get();
  end->read.kind = OperationKind::Read;
  end->write.end = end.get();
  end->write.kind = OperationKind::Write;
  if (_role != EndRole::StartupToChild)
  {
    end->received.resize(CHANNEL_READ_BYTES);
    m_freshChannels.push_back(m_lastChannel);
  }
  ChannelEnd* const added = end.get();
  m_channels.emplace(m_lastChannel, std::move(end));
  return added;
}

bool WindowsPort::Associate(ChannelEnd& _end) noexcept
{
  // A pipe is tied to one completion port for good, which is why an end is tied only once this process uses it.
  if (!_end.associated)
    _end.associated = CreateIoCompletionPort(_end.pipe, m_completionPort, static_cast<ULONG_PTR>(CompletionKey::Channel), 0) != nullptr;
  return _end.associated;
}

std::expected<void, PortFault> WindowsPort::Queue(ChannelEnd& _end, std::span<const std::uint8_t> _bytes) noexcept
{
  if (_end.peerGone)
    return std::unexpected(PortFault::Closed);
  if (_end.outgoing.size() >= CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX || _end.outgoingBytes + _bytes.size() > CHANNEL_BYTES_IN_FLIGHT_MAX)
  {
    _end.toldFull = true;
    return std::unexpected(PortFault::Full);
  }
  _end.outgoing.emplace_back(_bytes.begin(), _bytes.end());
  _end.outgoingBytes += _bytes.size();
  _end.sent = true;
  if (!_end.writing)
    PostWrite(_end);
  return {};
}

void WindowsPort::CloseEnd(std::uint32_t _channel) noexcept
{
  const auto found = m_channels.find(_channel);
  if (found == m_channels.end())
    return;
  std::unique_ptr<ChannelEnd> end = std::move(found->second);
  m_channels.erase(found);
  if (m_deliveredChannel == _channel)
    m_deliveredChannel = 0;

  // Nothing more arrives, and what was already accepted is still sent: the end stays until it is.
  end->closing = true;
  if (end->reading)
    CancelIoEx(end->pipe, &end->read);
  ChannelEnd& closing = *end;
  m_closingChannels.push_back(std::move(end));
  FinishIfDone(closing);
}

void WindowsPort::StartFreshReads() noexcept
{
  for (const std::uint32_t number : m_freshChannels)
  {
    const auto found = m_channels.find(number);
    if (found != m_channels.end() && !found->second->readStarted)
      PostRead(*found->second);
  }
  m_freshChannels.clear();
}

std::optional<Event> WindowsPort::OnHandedIn(std::span<const std::uint8_t> _message) noexcept
{
  // The launcher put the handle into this process before it said so; what it says is trusted as the record is.
  if (_message.size() != HANDED_CHANNEL_BYTES)
    return std::nullopt;
  const HANDLE pipe = ULongToHandle(GetU32(_message, 0));
  if (GetFileType(pipe) != FILE_TYPE_PIPE)
    return std::nullopt;
  const ChannelEnd* end = AddEnd(pipe, EndRole::Channel);
  if (end == nullptr)
  {
    CloseHandle(pipe);
    return std::nullopt;
  }
  return ChannelHandedIn{end->id, GetU64(_message, 8)};
}

std::optional<Event> WindowsPort::OnProcessEnded(std::uint32_t _process) noexcept
{
  const auto found = m_processes.find(_process);
  if (found == m_processes.end())
    return std::nullopt;
  ProcessRecord& process = *found->second;
  // The wait has fired, so this returns at once; it is what lets the record go.
  UnregisterWaitEx(process.wait, INVALID_HANDLE_VALUE);
  DWORD status = 0;
  GetExitCodeProcess(process.process, &status);
  CloseHandle(process.process);
  CloseHandle(process.job);
  if (process.askingAt != nullptr)
    CloseHandle(process.askingAt);
  if (process.startupEnd != 0)
    CloseEnd(process.startupEnd);
  const ProcessId id = process.id;
  m_processes.erase(found);
  return ProcessEnded{id, static_cast<std::uint32_t>(status)};
}

void CALLBACK WindowsPort::ProcessEndedCallback(void* _record, BOOLEAN /*_timedOut*/) noexcept
{
  // On a thread of the platform's: the record outlives this, because the port unregisters the wait before freeing it.
  const auto* process = static_cast<const ProcessRecord*>(_record);
  PostQueuedCompletionStatus(process->completionPort, static_cast<DWORD>(process->id), static_cast<ULONG_PTR>(CompletionKey::ProcessEnded),
                             nullptr);
}

void WindowsPort::EndProcesses() noexcept
{
  // Every process this one started ends with it: closing its job ends it (ADR-025).
  for (const auto& [number, process] : m_processes)
  {
    if (process->wait != nullptr)
      UnregisterWaitEx(process->wait, INVALID_HANDLE_VALUE);
    CloseHandle(process->job);
    CloseHandle(process->process);
    if (process->askingAt != nullptr)
      CloseHandle(process->askingAt);
  }
  m_processes.clear();
}

std::expected<void, PortFault> WindowsPort::ReadStartup() noexcept
{
  std::array<wchar_t, 16> value{};
  const DWORD length = GetEnvironmentVariableW(STARTUP_VARIABLE, value.data(), static_cast<DWORD>(value.size()));
  if (length == 0 || length >= value.size())
  {
    // Started by a person, not by a port: the start-up bytes are what the person gave.
    auto arguments = CommandLineArguments();
    if (!arguments)
      return std::unexpected(arguments.error());
    m_startupBytes = std::move(*arguments);
    return {};
  }
  m_startedByPort = true;
  // Read once: a port opened again in this process is started by nothing.
  SetEnvironmentVariableW(STARTUP_VARIABLE, nullptr);
  std::uint32_t number = 0;
  for (DWORD index = 0; index < length; ++index)
  {
    const wchar_t digit = value[index];
    const bool decimal = digit >= L'0' && digit <= L'9';
    if (!decimal && !(digit >= L'a' && digit <= L'f'))
      return std::unexpected(PortFault::Failed);
    number = (number << 4u) | static_cast<std::uint32_t>(decimal ? digit - L'0' : digit - L'a' + 10);
  }
  const HANDLE pipe = ULongToHandle(number);
  if (GetFileType(pipe) != FILE_TYPE_PIPE)
    return std::unexpected(PortFault::Failed);

  // The record is the first message, written before this process ran. It is read here, before the pipe is tied to the
  // completion port, so that it is there before the process's own code runs.
  std::vector<std::uint8_t> record(STARTUP_RECORD_BYTES_MAX);
  OVERLAPPED overlapped{};
  overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  DWORD readBytes = 0;
  bool read = false;
  if (overlapped.hEvent != nullptr && (ReadFile(pipe, record.data(), static_cast<DWORD>(record.size()), nullptr, &overlapped) != FALSE ||
                                       GetLastError() == ERROR_IO_PENDING))
  {
    if (WaitForSingleObject(overlapped.hEvent, STARTUP_READ_MILLISECONDS) != WAIT_OBJECT_0)
      CancelIoEx(pipe, &overlapped);
    read = GetOverlappedResult(pipe, &overlapped, &readBytes, TRUE) != FALSE;
  }
  if (overlapped.hEvent != nullptr)
    CloseHandle(overlapped.hEvent);
  record.resize(read ? readBytes : 0);
  const std::span<const std::uint8_t> bytes(record);
  const std::uint32_t channelCount = bytes.size() >= STARTUP_RECORD_HEADER_BYTES ? GetU32(bytes, 8) : 0;
  const std::uint32_t startupBytes = bytes.size() >= STARTUP_RECORD_HEADER_BYTES ? GetU32(bytes, 12) : 0;
  const std::uint32_t storeDirectoryBytes = bytes.size() >= STARTUP_RECORD_HEADER_BYTES ? GetU32(bytes, 16) : 0;
  if (bytes.size() < STARTUP_RECORD_HEADER_BYTES || GetU32(bytes, 0) != STARTUP_RECORD_VERSION ||
      channelCount > STARTUP_CHANNEL_COUNT_MAX || startupBytes > STARTUP_BYTES_MAX || storeDirectoryBytes > STORE_DIRECTORY_BYTES_MAX ||
      bytes.size() != STARTUP_RECORD_HEADER_BYTES + (std::size_t{4} * channelCount) + startupBytes + storeDirectoryBytes)
  {
    CloseHandle(pipe);
    return std::unexpected(PortFault::Failed);
  }
  for (std::uint32_t index = 0; index < channelCount; ++index)
  {
    const HANDLE channel = ULongToHandle(GetU32(bytes, STARTUP_RECORD_HEADER_BYTES + (std::size_t{4} * index)));
    const ChannelEnd* end = GetFileType(channel) == FILE_TYPE_PIPE ? AddEnd(channel, EndRole::Channel) : nullptr;
    if (end == nullptr)
    {
      CloseHandle(pipe);
      return std::unexpected(PortFault::Failed);
    }
    m_startupChannels.push_back(end->id);
  }
  const auto startup = bytes.subspan(STARTUP_RECORD_HEADER_BYTES + (std::size_t{4} * channelCount));
  m_startupBytes.assign(startup.begin(), startup.begin() + startupBytes);
  const auto storeDirectory = startup.subspan(startupBytes);
  if (auto directory = Widen({reinterpret_cast<const char*>(storeDirectory.data()), storeDirectory.size()}))
    m_storeDirectory = std::move(*directory);
  if ((GetU32(bytes, 4) & STARTUP_ASKS_SECURITY_KEYS) != 0)
  {
    m_asksSecurityKeys = true;
    m_askingAt = GetU32(bytes, 20);
    // This process may come to hold a secret, so nothing is reported of an ordinary fault. A fast fail, such as an abort,
    // is reported all the same, and then without the heap, where every copy of the secret is.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    static_cast<void>(WerSetFlags(WER_FAULT_REPORTING_FLAG_NOHEAP));
  }
  if ((GetU32(bytes, 4) & STARTUP_RECEIVES_CHANNELS) != 0)
  {
    if (AddEnd(pipe, EndRole::StartupFromLauncher) == nullptr)
      CloseHandle(pipe);
  }
  else
  {
    CloseHandle(pipe);
  }
  return {};
}

void WindowsPort::ForgetReceived(ChannelEnd& _end) noexcept
{
  // After a large message the end goes back to holding what an ordinary one needs.
  if (_end.received.size() != CHANNEL_READ_BYTES)
    _end.received = WipedBytes(CHANNEL_READ_BYTES);
  else
    SecureZeroMemory(_end.received.data(), _end.receivedBytes);
  _end.receivedBytes = 0;
}

void WindowsPort::PostRead(ChannelEnd& _end) noexcept
{
  _end.readStarted = true;
  _end.reading = true;
  const auto roomBytes = static_cast<DWORD>(_end.received.size() - _end.receivedBytes);
  // Twice at most: somebody may come through a door between the read that finds nobody and the wait for them.
  for (int attempt = 0; attempt < 2 && Associate(_end); ++attempt)
  {
    static_cast<OVERLAPPED&>(_end.read) = OVERLAPPED{};
    if (ReadFile(_end.pipe, _end.received.data() + _end.receivedBytes, roomBytes, nullptr, &_end.read) != FALSE)
      return;
    DWORD error = GetLastError();
    if (error == ERROR_IO_PENDING || error == ERROR_MORE_DATA)
      return; // a completion follows, as it does for a read that finished at once
    if (error != ERROR_PIPE_LISTENING || _end.peerGone)
      break;
    static_cast<OVERLAPPED&>(_end.read) = OVERLAPPED{};
    error = ConnectNamedPipe(_end.pipe, &_end.read) != FALSE ? ERROR_IO_PENDING : GetLastError();
    if (error == ERROR_IO_PENDING)
    {
      _end.connecting = true;
      return;
    }
    // They are there, or were and left what they sent.
    if (error != ERROR_PIPE_CONNECTED && error != ERROR_NO_DATA)
      break;
  }
  // A read that failed at once has no completion. The port posts one, so that the end learns it the one way it learns
  // everything about its reads.
  if (PostQueuedCompletionStatus(m_completionPort, 0, static_cast<ULONG_PTR>(CompletionKey::ChannelBroken), &_end.read) == FALSE)
    std::abort(); // a port that cannot post to its own queue can keep none of its promises
}

void WindowsPort::PostWrite(ChannelEnd& _end) noexcept
{
  const WipedBytes& message = _end.outgoing.front();
  static_cast<OVERLAPPED&>(_end.write) = OVERLAPPED{};
  _end.writing = true;
  if (Associate(_end) && (WriteFile(_end.pipe, message.data(), static_cast<DWORD>(message.size()), nullptr, &_end.write) != FALSE ||
                          GetLastError() == ERROR_IO_PENDING))
    return; // a completion follows
  _end.writing = false;
  _end.peerGone = true;
  LoseWrites(_end);
  if (_end.reading)
    CancelIoEx(_end.pipe, &_end.read);
}

void WindowsPort::ResumeDelivered() noexcept
{
  if (m_deliveredChannel == 0)
    return;
  const auto found = m_channels.find(m_deliveredChannel);
  m_deliveredChannel = 0;
  if (found == m_channels.end())
    return;
  ChannelEnd& end = *found->second;
  ForgetReceived(end);
  if (!end.peerGone)
  {
    PostRead(end);
    return;
  }
  // A write found the other end gone after this end's last read: the read path says ChannelClosed, as it always does.
  end.reading = true;
  if (PostQueuedCompletionStatus(m_completionPort, 0, static_cast<ULONG_PTR>(CompletionKey::ChannelBroken), &end.read) == FALSE)
    std::abort();
}

void WindowsPort::LoseWrites(ChannelEnd& _end) noexcept
{
  // The message being written stays until its completion arrives, because the platform still reads from it.
  while (_end.outgoing.size() > (_end.writing ? 1u : 0u))
  {
    _end.outgoingBytes -= _end.outgoing.back().size();
    _end.outgoing.pop_back();
  }
  _end.toldFull = false;
}

void WindowsPort::FinishIfDone(ChannelEnd& _end) noexcept
{
  if (_end.reading || _end.writing || (!_end.outgoing.empty() && !_end.peerGone))
    return;
  CloseHandle(_end.pipe);
  const auto found =
    std::ranges::find_if(m_closingChannels, [&](const std::unique_ptr<ChannelEnd>& _closing) { return _closing.get() == &_end; });
  if (found != m_closingChannels.end())
    m_closingChannels.erase(found);
}

void WindowsPort::Drain() noexcept
{
  // Every operation still in flight is canceled, and its completion waited for, before any end is freed: until it
  // arrives, the platform may still write into the end.
  const auto busy = [this]() noexcept
  {
    const auto inFlight = [](const ChannelEnd& _end) { return _end.reading || _end.writing; };
    return std::ranges::any_of(m_channels, [&](const auto& _entry) { return inFlight(*_entry.second); }) ||
           std::ranges::any_of(m_closingChannels, [&](const auto& _end) { return inFlight(*_end); }) ||
           std::ranges::any_of(m_sockets, [](const auto& _entry) { return !_entry.second->Idle(); }) ||
           std::ranges::any_of(m_closingSockets, [](const auto& _socket) { return !_socket->Idle(); });
  };
  for (const auto& [number, end] : m_channels)
    CancelIoEx(end->pipe, nullptr);
  for (const auto& end : m_closingChannels)
    CancelIoEx(end->pipe, nullptr);
  for (const auto& [number, socket] : m_sockets)
    socket->Close();
  const std::uint64_t deadline = MonotonicNanoseconds() + CHANNEL_DRAIN_NANOSECONDS_MAX;
  while (busy())
  {
    DWORD transferred = 0;
    ULONG_PTR key = 0;
    OVERLAPPED* overlapped = nullptr;
    GetQueuedCompletionStatus(m_completionPort, &transferred, &key, &overlapped, CHANNEL_DRAIN_POLL_MILLISECONDS);
    if (overlapped == nullptr)
    {
      // A canceled pipe operation completes at once. One that never does would be written into after it was freed,
      // and a hang would hide that, so the process ends instead.
      if (MonotonicNanoseconds() > deadline)
        std::abort();
      continue;
    }
    if (static_cast<CompletionKey>(key) == CompletionKey::Socket)
    {
      if (UdpSocket* const socket = SocketOfOperation(*overlapped); socket != nullptr)
        socket->Retire(*overlapped);
      continue;
    }
    auto& operation = static_cast<ChannelOperation&>(*overlapped);
    (operation.kind == OperationKind::Read ? operation.end->reading : operation.end->writing) = false;
  }
  for (const auto& [number, end] : m_channels)
    CloseHandle(end->pipe);
  for (const auto& end : m_closingChannels)
    CloseHandle(end->pipe);
  m_channels.clear();
  m_closingChannels.clear();
  m_sockets.clear();
  m_closingSockets.clear();
}

// ── Console ──

std::expected<void, PortFault> WindowsPort::WriteLine(std::string_view _text) noexcept
{
  if (_text.size() > CONSOLE_LINE_BYTES_MAX || !IsLine(_text))
    return std::unexpected(PortFault::Invalid);
  {
    const ExclusiveLock lock(m_consoleLock);
    if (m_consoleClosed)
      return std::unexpected(PortFault::Closed);
    if (m_consoleBytes + _text.size() + CONSOLE_LINE_END_BYTES > CONSOLE_BYTES_IN_FLIGHT_MAX)
    {
      m_consoleToldFull = true;
      return std::unexpected(PortFault::Full);
    }
    m_consoleLines.emplace_back(_text);
    m_consoleBytes += _text.size() + CONSOLE_LINE_END_BYTES;
  }
  WakeConditionVariable(&m_consoleWake);
  return {};
}

DWORD WINAPI WindowsPort::ConsoleWriterMain(void* _self) noexcept
{
  static_cast<WindowsPort*>(_self)->RunConsoleWriter();
  return 0;
}

void WindowsPort::RunConsoleWriter() noexcept
{
  AcquireSRWLockExclusive(&m_consoleLock);
  for (;;)
  {
    while (m_consoleLines.empty() && !m_consoleStopping)
      SleepConditionVariableSRW(&m_consoleWake, &m_consoleLock, INFINITE, 0);
    if (m_consoleLines.empty())
      break;

    std::string line = std::move(m_consoleLines.front());
    m_consoleLines.pop_front();
    ReleaseSRWLockExclusive(&m_consoleLock);
    const bool written = WriteToConsole(line);
    AcquireSRWLockExclusive(&m_consoleLock);

    m_consoleBytes -= line.size() + CONSOLE_LINE_END_BYTES;
    if (!written)
    {
      // A console that failed once is gone: what is queued is dropped, and every later line is told Closed.
      m_consoleClosed = true;
      m_consoleLines.clear();
      m_consoleBytes = 0;
    }
    if (m_consoleToldFull && m_consoleBytes + CONSOLE_LINE_BYTES_MAX + CONSOLE_LINE_END_BYTES <= CONSOLE_BYTES_IN_FLIGHT_MAX)
    {
      m_consoleToldFull = false;
      PostQueuedCompletionStatus(m_completionPort, 0, static_cast<ULONG_PTR>(CompletionKey::ConsoleWritable), nullptr);
    }
  }
  ReleaseSRWLockExclusive(&m_consoleLock);
}

bool WindowsPort::WriteToConsole(const std::string& _line) noexcept
{
  if (m_consoleIsConsole)
  {
    // A console shows what it is given in UTF-16 whatever its code page, so nothing about it has to be changed.
    const int units = _line.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, _line.data(), static_cast<int>(_line.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(units), L'\0');
    if (units > 0)
      MultiByteToWideChar(CP_UTF8, 0, _line.data(), static_cast<int>(_line.size()), wide.data(), units);
    wide += L"\r\n";
    DWORD written = 0;
    return WriteConsoleW(m_consoleOutput, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr) != FALSE;
  }
  const std::string bytes = _line + "\r\n";
  DWORD written = 0;
  return WriteFile(m_consoleOutput, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != FALSE && written == bytes.size();
}

} // namespace Neuron::Platform
