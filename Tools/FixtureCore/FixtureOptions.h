// Tools/FixtureCore/FixtureOptions.h
//
// What the fixture tool is asked on its command line:
//
//   Fixture --seed 1 --center <folder> --edge <folder> --merge <component> --central <component>
//           [--caller <component>] [--time <seconds since 1970>] [--center-pin <six letters or more>]
//
// A value in double quotes runs to the next one, and nothing in it has another meaning, as on the launcher's line
// (ADR-056).
#pragma once

#include "Encoding/BackupBook.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/IdentitySteps.h"
#include "Tools/FixtureCore/JoinedSteps.h"
#include "Tools/FixtureCore/StandInScript.h"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace Neuron::FixtureCore
{

/// R8: a public aggregate, so plain fields. The paths are UTF-8.
struct FixtureOptions
{
  FixtureSeed seed = 0;
  std::uint64_t issuedAtSeconds = 0; // zero where none was given: the tool takes its clock's time
  std::string centerFolder;
  std::string edgeFolder;
  std::string mergeComponent;
  std::string centralComponent;
  std::string callerComponent; // empty where none was given
  bool isBothWays = false;     // --both-ways, which takes no value: the central machine starts the caller too
  bool isAlone = false;        // --alone, which takes no value: the center alone, with keys drawn now, and no --edge
  std::string centerPin;       // --center-pin: the center starts locked and opens when this is typed (ADR-144). Six to 64 bytes
  bool isBothHome = false;     // --both-home, which takes no value: for the run with short days (Design/Demonstrator.md)
};

/// The options of `_commandLine`, which is without the program's name, or why they can't be taken.
[[nodiscard]] std::expected<FixtureOptions, std::string_view> ReadFixtureOptions(std::string_view _commandLine) noexcept;

/// The other things the tool is asked, for the two-machine test (Design/Demonstrator.md):
///
///   Fixture --stand-in backup-node|checkpoint-node --installation <folder> --seed <n> --serves <installation folder>
///   Fixture --stand-in center --installation <folder> --seed <n> --backup <address> --checkpoint <address>
///   Fixture --stand-in recover --installation <folder> --seed <n> --backup <address> --checkpoint <address>
///           --identity-name <64 hexadecimal digits>
///   Fixture --changes <folder>
///   Fixture --versions <folder>
///   Fixture --name-of <folder>
///   Fixture --joined grant|start|takeover --installation <folder> --merge <component> --caller <component>
///   Fixture --identity suspend|lift|remove|submit|check --installation <folder> --seed <n>
///
/// A node serves the home device that the installation of --serves, which is another device of the same person, knows
/// last. --versions prints the versions whose content may go after a time, oldest first, and what became of each
/// (VersionList.h). --name-of prints the name of the identity that an installation is a device of. The last acts, as a person at
/// the machine would, on the other device of theirs (IdentitySteps.h).
///
/// An address is the 32 hexadecimal digits of an IPv6 address, or of the IPv6 form of an IPv4 one, a colon and a port
/// number. The script that runs the test writes it so, from what a person typed.
struct StandInOptions
{
  bool isNameAsked = false;         // --name-of
  bool areVersionsAsked = false;    // --versions
  std::optional<StandInRole> role;  // --stand-in
  std::optional<IdentityStep> step; // --identity
  std::optional<JoinedStep> joined; // --joined
  FixtureSeed seed = 0;
  std::string installationFolder;
  std::string servedFolder;    // --serves
  std::string mergeComponent;  // --joined
  std::string callerComponent; // --joined
  std::optional<Crypto::Hash256> identity;
  std::optional<Encoding::PeerAddress> backupAddress;
  std::optional<Encoding::PeerAddress> checkpointAddress;
};

/// Whether `_commandLine` asks one of those.
[[nodiscard]] bool IsStandInCommandLine(std::string_view _commandLine) noexcept;

[[nodiscard]] std::expected<StandInOptions, std::string_view> ReadStandInOptions(std::string_view _commandLine) noexcept;

} // namespace Neuron::FixtureCore
