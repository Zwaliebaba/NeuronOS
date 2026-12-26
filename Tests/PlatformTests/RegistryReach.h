// Tests/PlatformTests/RegistryReach.h
//
// Which keys of the registry a confined process could leave something in (ADR-142): every key's security is held against
// the token of a process that runs, by the function that Windows itself decides with. The suite walks the keys, because
// it may open those that the process can't list, and a key opens by its whole path also where the ones above it don't.
#pragma once

#include "CppUnitTest.h"

#include <windows.h>
#include <sddl.h>
#include <tlhelp32.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::PlatformTests
{

/// To set a value, to make a key below, to delete it, and to change who may do so.
inline constexpr ACCESS_MASK CHANGING_RIGHTS = KEY_SET_VALUE | KEY_CREATE_SUB_KEY | DELETE | WRITE_DAC | WRITE_OWNER;

struct ReachedKey
{
  std::wstring path; // as the kernel names it
  ACCESS_MASK rights = 0;
  std::wstring list; // who else may do what there
};

class RegistryReach
{
public:
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;

  /// The token of the one process of this program that the suite started and that runs now.
  explicit RegistryReach(std::wstring_view _program)
  {
    const Handle process = ChildNamed(_program);
    HANDLE token = nullptr;
    Assert::IsTrue(OpenProcessToken(process.get(), TOKEN_QUERY | TOKEN_DUPLICATE, &token) != FALSE, L"the process's token");
    const Handle own(token);
    HANDLE asked = nullptr; // AccessCheck takes only a token that a thread could act with
    Assert::IsTrue(DuplicateToken(own.get(), SecurityIdentification, &asked) != FALSE, L"a copy of the token");
    m_token.reset(asked);
    DWORD isConfined = 0;
    DWORD size = 0;
    Assert::IsTrue(GetTokenInformation(own.get(), TokenIsAppContainer, &isConfined, sizeof(isConfined), &size) != FALSE && isConfined != 0,
                   L"the process is confined");
  }

  /// Holds every key below this one against the token, until the time is over. `_name` is what the kernel calls the root.
  void Walk(HKEY _root, std::wstring_view _name, const std::wstring& _path, std::uint64_t _untilMilliseconds)
  {
    m_rootName = _name;
    std::vector<std::wstring> toVisit{_path};
    while (!toVisit.empty())
    {
      if (GetTickCount64() > _untilMilliseconds)
      {
        m_isCutShort = true;
        return;
      }
      const std::wstring path = std::move(toVisit.back());
      toVisit.pop_back();
      Visit(_root, path, toVisit);
    }
  }

  /// The keys it could change, with the rights it has there.
  [[nodiscard]] const std::vector<ReachedKey>& Found() const noexcept
  {
    return m_found;
  }
  [[nodiscard]] std::size_t KeyCount() const noexcept
  {
    return m_keyCount;
  }
  /// Those that the suite itself may not look at. What it can't open says nothing of the process.
  [[nodiscard]] const std::vector<std::wstring>& Unread() const noexcept
  {
    return m_unread;
  }
  /// Those that could be looked at but not listed: what lies below them stays unseen.
  [[nodiscard]] std::size_t UnlistedCount() const noexcept
  {
    return m_unlistedCount;
  }
  [[nodiscard]] bool IsCutShort() const noexcept
  {
    return m_isCutShort;
  }

private:
  struct CloseIt
  {
    void operator()(HANDLE _handle) const noexcept
    {
      CloseHandle(_handle);
    }
  };
  using Handle = std::unique_ptr<void, CloseIt>;

  static Handle ChildNamed(std::wstring_view _program)
  {
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    Handle found;
    for (BOOL isThere = Process32FirstW(snapshot.get(), &entry); isThere != FALSE && found == nullptr;
         isThere = Process32NextW(snapshot.get(), &entry))
    {
      if (entry.th32ParentProcessID == GetCurrentProcessId() && _program == entry.szExeFile)
      {
        found.reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
      }
    }
    Assert::IsTrue(found != nullptr, L"the process runs");
    return found;
  }

  void Visit(HKEY _root, const std::wstring& _path, std::vector<std::wstring>& _outBelow)
  {
    ++m_keyCount;
    HKEY key = nullptr;
    // A key that is a link is looked at itself, or the walk could go round for ever.
    LSTATUS opened =
      RegOpenKeyExW(_root, _path.c_str(), REG_OPTION_OPEN_LINK, READ_CONTROL | KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &key);
    const bool canList = opened == ERROR_SUCCESS;
    if (!canList)
    {
      opened = RegOpenKeyExW(_root, _path.c_str(), REG_OPTION_OPEN_LINK, READ_CONTROL | KEY_WOW64_64KEY, &key);
    }
    if (opened != ERROR_SUCCESS)
    {
      m_unread.push_back(PathOf(_path));
      return;
    }
    m_unlistedCount += canList ? 0u : 1u;
    if (const auto granted = GrantedOn(key); !granted)
    {
      m_unread.push_back(PathOf(_path));
    }
    else if ((*granted & CHANGING_RIGHTS) != 0)
    {
      m_found.push_back({.path = PathOf(_path), .rights = *granted, .list = ListOf(key)});
    }
    std::wstring name(256, L'\0');
    for (DWORD index = 0; canList; ++index)
    {
      auto length = static_cast<DWORD>(name.size());
      if (RegEnumKeyExW(key, index, name.data(), &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
      {
        break;
      }
      _outBelow.push_back((_path.empty() ? std::wstring() : _path + L"\\") + name.substr(0, length));
    }
    RegCloseKey(key);
  }

  [[nodiscard]] std::wstring PathOf(const std::wstring& _path) const
  {
    return _path.empty() ? m_rootName : m_rootName + L"\\" + _path;
  }

  static std::wstring ListOf(HKEY _key)
  {
    constexpr SECURITY_INFORMATION SHOWN = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION;
    DWORD size = 0;
    static_cast<void>(RegGetKeySecurity(_key, SHOWN, nullptr, &size));
    std::vector<std::uint8_t> descriptor(size);
    LPWSTR text = nullptr;
    if (size == 0 || RegGetKeySecurity(_key, SHOWN, descriptor.data(), &size) != ERROR_SUCCESS ||
        ConvertSecurityDescriptorToStringSecurityDescriptorW(descriptor.data(), SDDL_REVISION_1, SHOWN, &text, nullptr) == FALSE)
    {
      return L"unread";
    }
    std::wstring list(text);
    LocalFree(text);
    return list;
  }

  /// All that the token gets on a key. Most keys share a few descriptors, so each is asked about once.
  std::optional<ACCESS_MASK> GrantedOn(HKEY _key)
  {
    // The label counts too: Windows compares it before the list.
    constexpr SECURITY_INFORMATION ALL =
      OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION;
    DWORD size = 0;
    if (RegGetKeySecurity(_key, ALL, nullptr, &size) != ERROR_INSUFFICIENT_BUFFER)
    {
      return std::nullopt;
    }
    std::vector<std::uint8_t> descriptor(size);
    if (RegGetKeySecurity(_key, ALL, descriptor.data(), &size) != ERROR_SUCCESS)
    {
      return std::nullopt;
    }
    constexpr GENERIC_MAPPING OF_A_KEY{
      .GenericRead = KEY_READ, .GenericWrite = KEY_WRITE, .GenericExecute = KEY_EXECUTE, .GenericAll = KEY_ALL_ACCESS};
    return Granted(std::move(descriptor), OF_A_KEY);
  }

public:
  /// All that the token gets by this descriptor. One of these is asked about keys or about files, never both.
  std::optional<ACCESS_MASK> Granted(std::vector<std::uint8_t> _descriptor, GENERIC_MAPPING _mapping)
  {
    if (const auto known = m_known.find(_descriptor); known != m_known.end())
    {
      return known->second;
    }
    PRIVILEGE_SET privileges{};
    DWORD privilegesSize = sizeof(privileges);
    ACCESS_MASK granted = 0;
    BOOL isGranted = FALSE;
    if (AccessCheck(_descriptor.data(), m_token.get(), MAXIMUM_ALLOWED, &_mapping, &privileges, &privilegesSize, &granted, &isGranted) ==
        FALSE)
    {
      return std::nullopt;
    }
    const ACCESS_MASK rights = isGranted != FALSE ? granted : 0;
    m_known.emplace(std::move(_descriptor), rights);
    return rights;
  }

private:
  Handle m_token;
  std::map<std::vector<std::uint8_t>, ACCESS_MASK> m_known;
  std::vector<ReachedKey> m_found;
  std::wstring m_rootName;
  std::vector<std::wstring> m_unread;
  std::size_t m_keyCount = 0;
  std::size_t m_unlistedCount = 0;
  bool m_isCutShort = false;
};

} // namespace Neuron::PlatformTests
