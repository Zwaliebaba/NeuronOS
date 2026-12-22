// Tools/Fixture/Main.cpp
//
// The fixture tool: it makes the starting state of the two installations of the first stage (ADR-066). This is the one
// place of it that reads a file of the caller's choosing; what goes into the state is in FixtureCore.
//
// It ends with 0 when both installations were written, 1 when it was asked wrongly or a file or a store could not be
// read or written, and 2 when a component was refused. EVERY KEY IT WRITES IS PUBLIC: it comes from --seed.
#include "pch.h"
#include "Platform/OpenPort.h"
#include "Tools/FixtureCore/FixtureOptions.h"
#include "Tools/FixtureCore/FixtureState.h"
#include "Tools/FixtureCore/InstallationWriter.h"

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

using Neuron::FixtureCore::FixtureFault;

constexpr int EXIT_DONE = 0;
constexpr int EXIT_NOT_RUN = 1;
constexpr int EXIT_REFUSED = 2;

constexpr std::size_t READ_CHUNK_BYTES = 65536;
constexpr std::size_t COMPONENT_FILE_BYTES_MAX = std::size_t{15} * 1024 * 1024; // below what one item may be
constexpr std::uint64_t STORE_TIMEOUT_NANOSECONDS = 30'000'000'000;

constexpr std::string_view MARKER_NAME = "FIXTURE-KEYS.txt";
constexpr std::string_view MARKER_TEXT = "This installation was made by NeuronCore's fixture tool. Its private keys come from a small\n"
                                         "number and protect nothing. Put nothing real into it.\n";

void Say(std::string_view _what, std::string_view _subject = {})
{
  std::fprintf(stderr, "Fixture: %.*s %.*s\n", static_cast<int>(_what.size()), _what.data(), static_cast<int>(_subject.size()),
               _subject.data());
}

[[nodiscard]] std::filesystem::path PathOf(std::string_view _utf8)
{
  return std::filesystem::path(std::u8string(_utf8.begin(), _utf8.end()));
}

[[nodiscard]] std::FILE* OpenFile(const std::filesystem::path& _path, const wchar_t* _mode) noexcept
{
  std::FILE* file = nullptr;
  return _wfopen_s(&file, _path.c_str(), _mode) == 0 ? file : nullptr;
}

/// Reads a whole file of at most COMPONENT_FILE_BYTES_MAX, a chunk at a time (AGENTS.md R16).
[[nodiscard]] std::optional<std::vector<std::uint8_t>> ReadFile(std::string_view _path)
{
  std::FILE* file = OpenFile(PathOf(_path), L"rb");
  if (file == nullptr)
  {
    Say("can't open", _path);
    return std::nullopt;
  }
  std::vector<std::uint8_t> bytes;
  bool isWhole = false;
  while (bytes.size() <= COMPONENT_FILE_BYTES_MAX)
  {
    const std::size_t sizeBefore = bytes.size();
    bytes.resize(sizeBefore + READ_CHUNK_BYTES);
    const std::size_t readBytes = std::fread(bytes.data() + sizeBefore, 1, READ_CHUNK_BYTES, file);
    bytes.resize(sizeBefore + readBytes);
    if (readBytes < READ_CHUNK_BYTES)
    {
      isWhole = std::ferror(file) == 0;
      break;
    }
  }
  (void)std::fclose(file);
  if (!isWhole || bytes.size() > COMPONENT_FILE_BYTES_MAX)
  {
    Say("can't read, or too large:", _path);
    return std::nullopt;
  }
  return bytes;
}

/// Makes the folder and writes one installation into it, on a port of its own: a port opens one installation.
[[nodiscard]] bool WriteInstallation(std::string_view _folder, std::span<const std::vector<std::uint8_t>> _records)
{
  std::error_code error;
  std::filesystem::create_directories(PathOf(_folder), error);
  if (error)
  {
    Say("can't make the folder", _folder);
    return false;
  }
  const auto port = Neuron::Platform::OpenPort();
  const std::span<const std::uint8_t> installation{
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a path's characters read as the bytes they are
    reinterpret_cast<const std::uint8_t*>(_folder.data()), _folder.size()};
  if (!port || !(*port)->OpenInstallation(installation))
  {
    Say("can't open the installation", _folder);
    return false;
  }
  const auto written = Neuron::FixtureCore::WriteStore(**port, _records, STORE_TIMEOUT_NANOSECONDS);
  if (!written)
  {
    Say(written.error() == FixtureFault::StoreNotEmpty ? "the object store holds records already in"
                                                       : "can't write the object store of",
        _folder);
    return false;
  }
  std::FILE* marker = OpenFile(PathOf(_folder) / MARKER_NAME, L"wb");
  const bool isWritten = marker != nullptr && std::fwrite(MARKER_TEXT.data(), 1, MARKER_TEXT.size(), marker) == MARKER_TEXT.size();
  if (marker == nullptr || std::fclose(marker) != 0 || !isWritten)
  {
    Say("can't write the marker file in", _folder);
    return false;
  }
  return true;
}

} // namespace

int main()
{
  std::string commandLine;
  std::uint64_t clockSeconds = 0;
  {
    const auto port = Neuron::Platform::OpenPort();
    if (!port)
    {
      Say("can't open the port");
      return EXIT_NOT_RUN;
    }
    const std::span<const std::uint8_t> startup = (*port)->StartupBytes();
    commandLine.assign(startup.begin(), startup.end());
    const std::int64_t wallClock = (*port)->WallClockNanoseconds();
    clockSeconds = wallClock > 0 ? static_cast<std::uint64_t>(wallClock) / 1'000'000'000u : 0;
  }

  const auto options = Neuron::FixtureCore::ReadFixtureOptions(commandLine);
  if (!options)
  {
    Say(options.error());
    Say("usage: Fixture --seed <n> --center <folder> --edge <folder> --merge <component> --central <component>"
        " [--caller <component>] [--time <seconds>]");
    return EXIT_NOT_RUN;
  }
  const auto mergeComponent = ReadFile(options->mergeComponent);
  const auto centralComponent = ReadFile(options->centralComponent);
  const auto callerComponent = options->callerComponent.empty() ? std::optional(std::vector<std::uint8_t>{})
                                                                : ReadFile(options->callerComponent);
  if (!mergeComponent || !centralComponent || !callerComponent)
  {
    return EXIT_NOT_RUN;
  }

  const std::uint64_t issuedAtSeconds = options->issuedAtSeconds != 0 ? options->issuedAtSeconds : clockSeconds;
  const auto state = Neuron::FixtureCore::BuildFixture({.seed = options->seed,
                                                        .issuedAtSeconds = issuedAtSeconds,
                                                        .mergeComponent = *mergeComponent,
                                                        .centralComponent = *centralComponent,
                                                        .callerComponent = *callerComponent});
  if (!state)
  {
    const bool isComponent = state.error() == FixtureFault::ComponentRefused;
    Say(isComponent ? "a component is not one, or does not export exactly one interface" : "the time can't be written in a record");
    return isComponent ? EXIT_REFUSED : EXIT_NOT_RUN;
  }
  if (!WriteInstallation(options->centerFolder, state->centerRecords) || !WriteInstallation(options->edgeFolder, state->edgeRecords))
  {
    return EXIT_NOT_RUN;
  }
  std::printf("Fixture: wrote both installations, seed %llu, time %llu. THE KEYS ARE PUBLIC: for tests only.\n",
              static_cast<unsigned long long>(options->seed), static_cast<unsigned long long>(issuedAtSeconds));
  return EXIT_DONE;
}
