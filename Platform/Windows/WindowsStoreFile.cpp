// Platform/Windows/WindowsStoreFile.cpp
#include "pch.h"

#include "Platform/Windows/WindowsStoreFile.h"

#include <algorithm>
#include <utility>

namespace Neuron::Platform
{

namespace
{

// A read around the cache starts and ends on a sector and goes into memory aligned as one. Whole steps, in memory
// straight from the platform, are aligned for any sector up to 64 KiB, and no disk's is near that. A read that goes on
// where the last ended is a store being read through, and takes a whole block. Any other is of one record, and takes a
// step.
constexpr std::size_t READ_BLOCK_BYTES = std::size_t{1} << 20u;
constexpr std::size_t READ_STEP_BYTES = std::size_t{64} << 10u;
// What a damaged sector is looked for by. It is the largest sector of a disk in common use.
constexpr std::size_t READ_SECTOR_BYTES = 4096;

PortFault FaultOfFile(DWORD _error) noexcept
{
  switch (_error)
  {
  case ERROR_ACCESS_DENIED:
    return PortFault::Denied;
  case ERROR_DISK_FULL:
  case ERROR_HANDLE_DISK_FULL:
  case ERROR_DISK_QUOTA_EXCEEDED:
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY:
  case ERROR_NOT_ENOUGH_QUOTA:
  case ERROR_NO_SYSTEM_RESOURCES:
  case ERROR_TOO_MANY_OPEN_FILES:
    return PortFault::Exhausted;
  // The disk or the file system says that what it holds is not what was put there.
  case ERROR_CRC:
  case ERROR_SECTOR_NOT_FOUND:
  case ERROR_FILE_CORRUPT:
  case ERROR_DISK_CORRUPT:
    return PortFault::Damaged;
  default:
    return PortFault::Failed;
  }
}

std::unexpected<PortFault> LastFault() noexcept
{
  return std::unexpected(FaultOfFile(GetLastError()));
}

/// Where a read or write starts. The handles are not overlapped: the call returns when it is done.
OVERLAPPED At(std::uint64_t _offset) noexcept
{
  OVERLAPPED at{};
  at.Offset = static_cast<DWORD>(_offset);
  at.OffsetHigh = static_cast<DWORD>(_offset >> 32u);
  return at;
}

} // namespace

std::expected<std::unique_ptr<WindowsStoreFile>, PortFault> WindowsStoreFile::Open(const std::wstring& _path) noexcept
{
  return OpenAs(_path, OPEN_ALWAYS);
}

std::expected<std::unique_ptr<WindowsStoreFile>, PortFault> WindowsStoreFile::OpenPresent(const std::wstring& _path) noexcept
{
  auto file = OpenAs(_path, OPEN_EXISTING);
  if (!file && GetLastError() == ERROR_FILE_NOT_FOUND)
    return nullptr;
  return file;
}

std::expected<std::unique_ptr<WindowsStoreFile>, PortFault> WindowsStoreFile::OpenAs(const std::wstring& _path, DWORD _disposition) noexcept
{
  // Others may read, which is what lets this file's own second handle in. A second store on it would ask to write.
  const HANDLE file = CreateFileW(_path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, _disposition,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return LastFault();
  return std::make_unique<WindowsStoreFile>(_path, file);
}

WindowsStoreFile::WindowsStoreFile(std::wstring _path, HANDLE _file) noexcept
  : m_path(std::move(_path)),
    m_file(_file)
{
}

WindowsStoreFile::~WindowsStoreFile()
{
  if (m_reading != INVALID_HANDLE_VALUE)
    CloseHandle(m_reading);
  if (m_block != nullptr)
    VirtualFree(m_block, 0, MEM_RELEASE);
  CloseHandle(m_file);
}

std::expected<std::uint64_t, PortFault> WindowsStoreFile::SizeBytes() noexcept
{
  LARGE_INTEGER size{};
  if (GetFileSizeEx(m_file, &size) == FALSE)
    return LastFault();
  return static_cast<std::uint64_t>(size.QuadPart);
}

std::expected<void, PortFault> WindowsStoreFile::Read(std::uint64_t _offset, std::span<std::uint8_t> _bytes) noexcept
{
  while (!_bytes.empty())
  {
    if (_offset < m_blockOffset || _offset >= m_blockOffset + m_blockBytes)
    {
      if (const auto read = ReadBlock(_offset); !read)
        return read;
      if (_offset >= m_blockOffset + m_blockBytes)
        return std::unexpected(PortFault::Failed); // the file is shorter than it said it was
    }
    const auto start = static_cast<std::size_t>(_offset - m_blockOffset);
    const std::size_t count = std::min(_bytes.size(), m_blockBytes - start);
    std::copy_n(m_block + start, count, _bytes.begin());
    _bytes = _bytes.subspan(count);
    _offset += count;
  }
  return {};
}

std::expected<void, PortFault> WindowsStoreFile::ReadBlock(std::uint64_t _offset) noexcept
{
  if (m_reading == INVALID_HANDLE_VALUE)
  {
    m_reading = CreateFileW(m_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_NO_BUFFERING, nullptr);
    if (m_reading == INVALID_HANDLE_VALUE)
      return LastFault();
  }
  if (m_block == nullptr)
  {
    m_block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, READ_BLOCK_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (m_block == nullptr)
      return std::unexpected(PortFault::Exhausted);
  }
  std::uint64_t start = _offset - (_offset % READ_STEP_BYTES);
  const bool isNext = m_blockBytes != 0 && start == m_blockOffset + m_blockBytes;
  std::size_t wantedBytes = isNext ? READ_BLOCK_BYTES : READ_STEP_BYTES;
  m_blockBytes = 0;
  for (;;)
  {
    OVERLAPPED at = At(start);
    DWORD readBytes = 0;
    if (ReadFile(m_reading, m_block, static_cast<DWORD>(wantedBytes), &readBytes, &at) != FALSE)
    {
      m_blockOffset = start;
      m_blockBytes = readBytes;
      return {};
    }
    const PortFault fault = FaultOfFile(GetLastError());
    if (fault != PortFault::Damaged || wantedBytes == READ_SECTOR_BYTES)
      return std::unexpected(fault);
    // Some sector here is damaged. It is only this read's business if it is the one asked for.
    wantedBytes = READ_SECTOR_BYTES;
    start = _offset - (_offset % READ_SECTOR_BYTES);
  }
}

std::expected<void, PortFault> WindowsStoreFile::Write(std::uint64_t _offset, std::span<const std::uint8_t> _bytes) noexcept
{
  m_blockBytes = 0;
  OVERLAPPED at = At(_offset);
  DWORD written = 0;
  if (WriteFile(m_file, _bytes.data(), static_cast<DWORD>(_bytes.size()), &written, &at) == FALSE)
    return LastFault();
  if (written != _bytes.size())
    return std::unexpected(PortFault::Failed);
  return {};
}

std::expected<void, PortFault> WindowsStoreFile::Cut(std::uint64_t _sizeBytes) noexcept
{
  m_blockBytes = 0;
  FILE_END_OF_FILE_INFO end{};
  end.EndOfFile.QuadPart = static_cast<LONGLONG>(_sizeBytes);
  if (SetFileInformationByHandle(m_file, FileEndOfFileInfo, &end, sizeof(end)) == FALSE)
    return LastFault();
  return {};
}

std::expected<void, PortFault> WindowsStoreFile::Flush() noexcept
{
  if (FlushFileBuffers(m_file) == FALSE)
    return LastFault();
  return {};
}

} // namespace Neuron::Platform
