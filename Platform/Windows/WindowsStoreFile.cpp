// Platform/Windows/WindowsStoreFile.cpp
#include "pch.h"

#include "Platform/Windows/WindowsStoreFile.h"

#include <algorithm>
#include <utility>

namespace Neuron::Platform
{

namespace
{

// A read around the cache starts and ends on a sector and goes into memory aligned as one. Whole blocks of this size,
// in memory straight from the platform, are aligned for any sector up to 64 KiB, and no disk's is near that.
constexpr std::size_t READ_BLOCK_BYTES = std::size_t{1} << 20u;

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
  // Others may read, which is what lets this file's own second handle in. A second store on it would ask to write.
  const HANDLE file = CreateFileW(_path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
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
  StopReading();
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
    const std::uint64_t blockOffset = _offset - (_offset % READ_BLOCK_BYTES);
    if (m_blockBytes == 0 || m_blockOffset != blockOffset)
    {
      if (const auto read = ReadBlock(blockOffset); !read)
        return read;
    }
    const auto start = static_cast<std::size_t>(_offset - blockOffset);
    if (start >= m_blockBytes)
      return std::unexpected(PortFault::Failed); // the file is shorter than it said it was
    const std::size_t count = std::min(_bytes.size(), m_blockBytes - start);
    std::copy_n(m_block + start, count, _bytes.begin());
    _bytes = _bytes.subspan(count);
    _offset += count;
  }
  return {};
}

std::expected<void, PortFault> WindowsStoreFile::ReadBlock(std::uint64_t _blockOffset) noexcept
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
  m_blockBytes = 0;
  OVERLAPPED at = At(_blockOffset);
  DWORD readBytes = 0;
  if (ReadFile(m_reading, m_block, static_cast<DWORD>(READ_BLOCK_BYTES), &readBytes, &at) == FALSE)
    return LastFault();
  m_blockOffset = _blockOffset;
  m_blockBytes = readBytes;
  return {};
}

std::expected<void, PortFault> WindowsStoreFile::Write(std::uint64_t _offset, std::span<const std::uint8_t> _bytes) noexcept
{
  StopReading();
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
  StopReading();
  FILE_END_OF_FILE_INFO end{};
  end.EndOfFile.QuadPart = static_cast<LONGLONG>(_sizeBytes);
  if (SetFileInformationByHandle(m_file, FileEndOfFileInfo, &end, sizeof(end)) == FALSE)
    return LastFault();
  return {};
}

std::expected<void, PortFault> WindowsStoreFile::Flush() noexcept
{
  StopReading();
  if (FlushFileBuffers(m_file) == FALSE)
    return LastFault();
  return {};
}

void WindowsStoreFile::StopReading() noexcept
{
  // What was read is no longer what is there, and a store is read only once: the block and its handle go.
  if (m_reading != INVALID_HANDLE_VALUE)
    CloseHandle(m_reading);
  m_reading = INVALID_HANDLE_VALUE;
  if (m_block != nullptr)
    VirtualFree(m_block, 0, MEM_RELEASE);
  m_block = nullptr;
  m_blockBytes = 0;
}

} // namespace Neuron::Platform
