// Platform/Windows/WindowsStoreFile.h
//
// A store's file on Windows (ADR-035). It is opened twice. Writes go through the platform's cache and straight on to
// the disk (FILE_FLAG_WRITE_THROUGH), so that a write the disk refused fails here, in the call that made it, and not
// later in the platform's own time where no call would learn of it. Reads go around the cache
// (FILE_FLAG_NO_BUFFERING), so that a store is recovered from what the disk holds and not from what a cache still
// remembers of a write that failed.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include "Platform/PortFault.h"
#include "Platform/StoreFile.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

namespace Neuron::Platform
{

class WindowsStoreFile final : public StoreFile
{
public:
  /// Opens the file, making it empty if there is none, and keeps every other process from writing to it. Failed if
  /// another has it open.
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsStoreFile>, PortFault> Open(const std::wstring& _path) noexcept;
  /// The same, or nothing if there is no such file.
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsStoreFile>, PortFault> OpenPresent(const std::wstring& _path) noexcept;

  WindowsStoreFile(std::wstring _path, HANDLE _file) noexcept;
  ~WindowsStoreFile() override;

  WindowsStoreFile(const WindowsStoreFile&) = delete;
  WindowsStoreFile& operator=(const WindowsStoreFile&) = delete;
  WindowsStoreFile(WindowsStoreFile&&) = delete;
  WindowsStoreFile& operator=(WindowsStoreFile&&) = delete;

  [[nodiscard]] std::expected<std::uint64_t, PortFault> SizeBytes() noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Read(std::uint64_t _offset, std::span<std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Write(std::uint64_t _offset, std::span<const std::uint8_t> _bytes) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Cut(std::uint64_t _sizeBytes) noexcept override;
  [[nodiscard]] std::expected<void, PortFault> Flush() noexcept override;

private:
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsStoreFile>, PortFault> OpenAs(const std::wstring& _path,
                                                                                          DWORD _disposition) noexcept;
  [[nodiscard]] std::expected<void, PortFault> ReadBlock(std::uint64_t _offset) noexcept;

  std::wstring m_path;
  HANDLE m_file;
  // Once anything has been read: a second handle that goes around the cache, and the block read last, which is forgotten
  // when anything is written.
  HANDLE m_reading = INVALID_HANDLE_VALUE;
  std::uint8_t* m_block = nullptr;
  std::uint64_t m_blockOffset = 0;
  std::size_t m_blockBytes = 0;
};

} // namespace Neuron::Platform
