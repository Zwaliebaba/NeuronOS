// HandIn/Main.cpp
//
// Brings one app's package into an installation whose door you opened (ADR-142). The one thing here that is not in
// AppPackage's program is reading the file (AGENTS.md R13).
#include "pch.h"
#include "AppPackage/HandInProgram.h"
#include "AppPackage/PackageFile.h"
#include "Platform/OpenPort.h"
#include "Platform/Program.h"

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{

// Not one of the program's own statuses.
constexpr int NO_PORT_STATUS = 100;
constexpr std::size_t READ_CHUNK_BYTES = std::size_t{1} << 20u;

[[nodiscard]] std::optional<std::vector<std::uint8_t>> ReadPackageFile(std::string_view _path)
{
  std::FILE* file = nullptr;
  if (_wfopen_s(&file, std::filesystem::path(std::u8string(_path.begin(), _path.end())).c_str(), L"rb") != 0)
  {
    return std::nullopt;
  }
  // A chunk at a time, so that what is allocated follows what was read (AGENTS.md R16).
  std::vector<std::uint8_t> bytes;
  std::size_t readBytes = READ_CHUNK_BYTES;
  while (readBytes == READ_CHUNK_BYTES && bytes.size() <= Neuron::AppPackage::PACKAGE_BYTES_MAX)
  {
    const std::size_t sizeBefore = bytes.size();
    bytes.resize(sizeBefore + READ_CHUNK_BYTES);
    readBytes = std::fread(bytes.data() + sizeBefore, 1, READ_CHUNK_BYTES, file);
    bytes.resize(sizeBefore + readBytes);
  }
  const bool isRead = std::ferror(file) == 0;
  static_cast<void>(std::fclose(file));
  return isRead ? std::optional(std::move(bytes)) : std::nullopt;
}

} // namespace

int main()
{
  const auto port = Neuron::Platform::OpenPort();
  if (!port)
  {
    return NO_PORT_STATUS;
  }
  Neuron::AppPackage::HandInProgram program(**port, ReadPackageFile);
  return static_cast<int>(Neuron::Platform::RunProgram(**port, program));
}
