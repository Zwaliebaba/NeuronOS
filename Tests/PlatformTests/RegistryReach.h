// Tests/PlatformTests/RegistryReach.h
//
// Which keys of the registry a confined process could leave something in (ADR-142): every key's security is held against
// the token of a process that runs, by the function that Windows itself decides with. The suite walks the keys, because
// it may open those that the process can't list, and a key opens by its whole path also where the ones above it don't.
#pragma once

#include "CppUnitTest.h"

#include <windows.h>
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

  /// Holds every key below this one against the token, until the time is over.
  void Walk(HKEY _root, const std::wstring& _path, std::uint64_t _untilMilliseconds)
  {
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
  [[nodiscard]] const std::vector<std::pair<std::wstring, ACCESS_MASK>>& Found() const noexcept
  {
    return m_found;
  }
  [[nodiscard]] std::size_t KeyCount() const noexcept
  {
    return m_keyCount;
  }
  /// Those that the suite itself may not look at. What it can't open says nothing of the process.
  [[nodiscard]] std::size_t UnreadCount() const noexcept
  {
    return m_unreadCount;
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
    for (BOOL isThere = Process32FirstW(snapshot.get(), &entry); isThere != FALSE; isThere = Process32NextW(snapshot.get(), &entry))
    {
      if (entry.th32ParentProcessID == GetCurrentProcessId() && _program == entry.szExeFile)
      {
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID); process != nullptr)
        {
          return Handle(process);
        }
      }
    }
    Assert::Fail(L"the process runs");
    return {};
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
      ++m_unreadCount;
      return;
    }
    if (const auto granted = GrantedOn(key); !granted)
    {
      ++m_unreadCount;
    }
    else if ((*granted & CHANGING_RIGHTS) != 0)
    {
      m_found.emplace_back(_path, *granted);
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
    if (const auto known = m_known.find(descriptor); known != m_known.end())
    {
      return known->second;
    }
    GENERIC_MAPPING mapping{
      .GenericRead = KEY_READ, .GenericWrite = KEY_WRITE, .GenericExecute = KEY_EXECUTE, .GenericAll = KEY_ALL_ACCESS};
    PRIVILEGE_SET privileges{};
    DWORD privilegesSize = sizeof(privileges);
    ACCESS_MASK granted = 0;
    BOOL isGranted = FALSE;
    if (AccessCheck(descriptor.data(), m_token.get(), MAXIMUM_ALLOWED, &mapping, &privileges, &privilegesSize, &granted, &isGranted) ==
        FALSE)
    {
      return std::nullopt;
    }
    const ACCESS_MASK rights = isGranted != FALSE ? granted : 0;
    m_known.emplace(std::move(descriptor), rights);
    return rights;
  }

  Handle m_token;
  std::map<std::vector<std::uint8_t>, ACCESS_MASK> m_known;
  std::vector<std::pair<std::wstring, ACCESS_MASK>> m_found;
  std::size_t m_keyCount = 0;
  std::size_t m_unreadCount = 0;
  bool m_isCutShort = false;
};

} // namespace Neuron::PlatformTests
