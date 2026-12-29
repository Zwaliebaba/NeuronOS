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
#include "Tools/FixtureCore/HeldInstallation.h"
#include "Tools/FixtureCore/IdentitySteps.h"
#include "Tools/FixtureCore/InstallationWriter.h"
#include "Tools/FixtureCore/JoinedSteps.h"
#include "Tools/FixtureCore/StandInScript.h"
#include "Tools/FixtureCore/VersionList.h"

#include <cstddef>
#include <cstdio>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

void Say(std::string_view _what, std::string_view _subject = {})
{
  std::fprintf(stderr, "Fixture: %.*s %.*s\n", static_cast<int>(_what.size()), _what.data(), static_cast<int>(_subject.size()),
               _subject.data());
}

/// The path is a narrow string as the C library reads one, so a component's path is ASCII. Null when it can't be opened.
[[nodiscard]] std::FILE* OpenFile(const std::string& _path) noexcept
{
  std::FILE* file = nullptr;
  return fopen_s(&file, _path.c_str(), "rb") == 0 ? file : nullptr;
}

/// Reads a whole file of at most COMPONENT_FILE_BYTES_MAX, a chunk at a time (AGENTS.md R16).
[[nodiscard]] std::optional<std::vector<std::uint8_t>> ReadFile(std::string_view _path)
{
  std::FILE* file = OpenFile(std::string(_path));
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

/// Writes one installation, on a port of its own: a port opens one installation. The folder has to be there, as it has
/// to be for the launcher (ADR-056).
[[nodiscard]] bool WriteInstallation(std::string_view _folder, std::span<const std::vector<std::uint8_t>> _records)
{
  const auto port = Neuron::Platform::OpenPort();
  const std::span<const std::uint8_t> installation{
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a path's characters read as the bytes they are
    reinterpret_cast<const std::uint8_t*>(_folder.data()), _folder.size()};
  if (!port || !(*port)->OpenInstallation(installation))
  {
    Say("can't open the installation, whose folder has to exist:", _folder);
    return false;
  }
  const auto written = Neuron::FixtureCore::WriteStore(**port, _records, STORE_TIMEOUT_NANOSECONDS);
  if (!written)
  {
    Say(written.error() == FixtureFault::StoreNotEmpty ? "the object store holds records already in" : "can't write the object store of",
        _folder);
    return false;
  }
  return true;
}

[[nodiscard]] std::span<const std::uint8_t> BytesOf(const std::string& _path) noexcept
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a path's characters read as the bytes they are
  return {reinterpret_cast<const std::uint8_t*>(_path.data()), _path.size()};
}

void PrintHex(const Neuron::Crypto::Hash256& _name)
{
  for (const std::uint8_t byte : _name)
  {
    std::printf("%02x", byte);
  }
}

void PrintName(const Neuron::Crypto::Hash256& _name)
{
  PrintHex(_name);
  std::printf("\n");
}

/// A line for each version: its name, whether its content is here or gone, and whether it stood long. Then what went.
void PrintVersions(const Neuron::FixtureCore::VersionList& _list)
{
  for (const Neuron::FixtureCore::ListedVersion& version : _list.versions)
  {
    PrintHex(version.name);
    std::printf(" %s %s\n", version.isGivenUp ? "gone" : "here", version.hasStoodLong ? "long" : "brief");
  }
  std::printf("chunks gone %zu\n", _list.droppedChunkCount);
}

/// How a step ended that says whether the installation held what it reads.
[[nodiscard]] int EndOfStep(const std::expected<bool, FixtureFault>& _isDone, std::string_view _folder, std::string_view _notYet)
{
  if (!_isDone)
  {
    Say("can't use the object store of", _folder);
    return EXIT_NOT_RUN;
  }
  if (!*_isDone)
  {
    std::printf("Fixture: %.*s.\n", static_cast<int>(_notYet.size()), _notYet.data());
    return EXIT_REFUSED;
  }
  std::printf("Fixture: done. THE KEYS ARE PUBLIC: for tests only.\n");
  return EXIT_DONE;
}

/// A port with the installation in a folder open on it, or null once it has said why not.
[[nodiscard]] std::unique_ptr<Neuron::Platform::Port> OpenAt(const std::string& _folder)
{
  auto port = Neuron::Platform::OpenPort();
  if (!port || !(*port)->OpenInstallation(BytesOf(_folder)))
  {
    Say("can't open the installation, whose folder has to exist:", _folder);
    return nullptr;
  }
  return std::move(*port);
}

/// What the installation in a folder holds, read on a port of its own.
[[nodiscard]] std::optional<Neuron::FixtureCore::HeldInstallation> ReadHeld(const std::string& _folder)
{
  const auto port = OpenAt(_folder);
  if (!port)
  {
    return std::nullopt;
  }
  auto held = Neuron::FixtureCore::ReadHeldInstallation(*port, STORE_TIMEOUT_NANOSECONDS);
  if (!held || !held->keys)
  {
    Say("there is no device in", _folder);
    return std::nullopt;
  }
  return std::move(*held);
}

/// A node's script names the device it serves, which another installation knows. That one is read first: a process has
/// one port at a time, and a port one installation.
[[nodiscard]] int LeaveScript(Neuron::FixtureCore::StandInRole _role, const Neuron::FixtureCore::StandInOptions& _options)
{
  Neuron::FixtureCore::StandInInput input{.role = _role,
                                          .seed = _options.seed,
                                          .identity = _options.identity.value_or(Neuron::Crypto::Hash256{}),
                                          .served = {},
                                          .backupAddress = _options.backupAddress,
                                          .checkpointAddress = _options.checkpointAddress};
  if (!_options.servedFolder.empty())
  {
    const auto held = ReadHeld(_options.servedFolder);
    if (!held || !held->keys)
    {
      return EXIT_NOT_RUN;
    }
    const auto* served = Neuron::FixtureCore::NewestOther(*held, true);
    if (served == nullptr)
    {
      Say("no other device is known in", _options.servedFolder);
      return EXIT_REFUSED;
    }
    input.identity = held->keys->identity;
    input.served = served->second.signingKeys;
  }
  const auto port = OpenAt(_options.installationFolder);
  if (!port)
  {
    return EXIT_NOT_RUN;
  }
  const auto script = Neuron::FixtureCore::MakeStandInScript(input);
  if (!script || !Neuron::FixtureCore::LeaveStandInScript(*port, *script, STORE_TIMEOUT_NANOSECONDS))
  {
    Say("can't leave the script in", _options.installationFolder);
    return EXIT_NOT_RUN;
  }
  std::printf("Fixture: left the stand-in its questions. THE KEYS ARE PUBLIC: for tests only.\n");
  return EXIT_DONE;
}

/// What the two-machine test asks of a stopped installation (FixtureOptions.h, StandInOptions; Design/Demonstrator.md).
[[nodiscard]] int RunForStandIn(const Neuron::FixtureCore::StandInOptions& _options)
{
  if (_options.isNameAsked)
  {
    const auto held = ReadHeld(_options.installationFolder);
    if (!held || !held->keys)
    {
      return EXIT_NOT_RUN;
    }
    PrintName(held->keys->identity);
    return EXIT_DONE;
  }
  if (_options.role)
  {
    return LeaveScript(*_options.role, _options);
  }
  const auto port = OpenAt(_options.installationFolder);
  if (!port)
  {
    return EXIT_NOT_RUN;
  }
  if (_options.step)
  {
    return EndOfStep(Neuron::FixtureCore::RunIdentityStep(*port, *_options.step, _options.seed, STORE_TIMEOUT_NANOSECONDS),
                     _options.installationFolder, "the identity broker has not done what was asked of it");
  }
  if (_options.joined)
  {
    const auto merge = ReadFile(_options.mergeComponent);
    const auto caller = ReadFile(_options.callerComponent);
    if (!merge || !caller)
    {
      return EXIT_NOT_RUN;
    }
    return EndOfStep(Neuron::FixtureCore::RunJoinedStep(*port, *_options.joined, *merge, *caller, STORE_TIMEOUT_NANOSECONDS),
                     _options.installationFolder, "the installation does not hold yet what this step reads");
  }
  if (_options.areVersionsAsked)
  {
    const auto list = Neuron::FixtureCore::ReadVersionList(*port, STORE_TIMEOUT_NANOSECONDS);
    if (!list)
    {
      Say("can't read the object store of", _options.installationFolder);
      return EXIT_NOT_RUN;
    }
    PrintVersions(*list);
    return EXIT_DONE;
  }
  const auto names = Neuron::FixtureCore::ReadChangeNames(*port, STORE_TIMEOUT_NANOSECONDS);
  if (!names)
  {
    Say("can't read the object store of", _options.installationFolder);
    return EXIT_NOT_RUN;
  }
  for (const Neuron::Crypto::Hash256& name : *names)
  {
    PrintName(name);
  }
  return EXIT_DONE;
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

  if (Neuron::FixtureCore::IsStandInCommandLine(commandLine))
  {
    const auto standIn = Neuron::FixtureCore::ReadStandInOptions(commandLine);
    if (!standIn)
    {
      Say(standIn.error());
      return EXIT_NOT_RUN;
    }
    return RunForStandIn(*standIn);
  }

  const auto options = Neuron::FixtureCore::ReadFixtureOptions(commandLine);
  if (!options)
  {
    Say(options.error());
    Say("usage: Fixture --seed <n> --center <folder> --edge <folder> --merge <component> --central <component>"
        " [--caller <component> [--both-ways]] [--both-home] [--time <seconds>]"
        " [--center-pin <six letters or more>]");
    return EXIT_NOT_RUN;
  }
  const auto mergeComponent = ReadFile(options->mergeComponent);
  const auto centralComponent = ReadFile(options->centralComponent);
  const auto callerComponent =
    options->callerComponent.empty() ? std::optional(std::vector<std::uint8_t>{}) : ReadFile(options->callerComponent);
  if (!mergeComponent || !centralComponent || !callerComponent)
  {
    return EXIT_NOT_RUN;
  }

  const std::uint64_t issuedAtSeconds = options->issuedAtSeconds != 0 ? options->issuedAtSeconds : clockSeconds;
  // The center alone has keys of its own, drawn now: the machine that joins it draws its own too.
  std::optional<Neuron::FixtureCore::FixtureSeed> centerOnlySeed;
  if (options->isAlone)
  {
    const auto port = Neuron::Platform::OpenPort();
    Neuron::FixtureCore::FixtureSeed drawn = 0;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a number filled byte by byte
    if (!port || !(*port)->FillRandom({reinterpret_cast<std::uint8_t*>(&drawn), sizeof(drawn)}))
    {
      Say("can't draw the center's keys");
      return EXIT_NOT_RUN;
    }
    centerOnlySeed = drawn;
  }
  const auto state = Neuron::FixtureCore::BuildFixture({.seed = options->seed,
                                                        .issuedAtSeconds = issuedAtSeconds,
                                                        .mergeComponent = *mergeComponent,
                                                        .centralComponent = *centralComponent,
                                                        .callerComponent = *callerComponent,
                                                        .helperComponents = {},
                                                        .isEdgeHome = options->isBothHome,
                                                        .isBothWays = options->isBothWays,
                                                        .isCentralWhole = options->isBothHome,
                                                        .centerOnlySeed = centerOnlySeed,
                                                        .centerLockTyped = options->centerPin});
  if (!state)
  {
    const bool isComponent = state.error() == FixtureFault::ComponentRefused;
    Say(isComponent ? "a component is not one, or does not export exactly one interface of its own"
                    : "the time can't be written in a record");
    return isComponent ? EXIT_REFUSED : EXIT_NOT_RUN;
  }
  if (!WriteInstallation(options->centerFolder, state->centerRecords) ||
      (!options->isAlone && !WriteInstallation(options->edgeFolder, state->edgeRecords)))
  {
    return EXIT_NOT_RUN;
  }
  std::printf("Fixture: wrote the installation(s), seed %llu, time %llu. THE KEYS ARE PUBLIC: for tests only.\n",
              static_cast<unsigned long long>(options->seed), static_cast<unsigned long long>(issuedAtSeconds));
  return EXIT_DONE;
}
