// Tools/FixtureCore/FixtureOptions.cpp
#include "pch.h"
#include "Tools/FixtureCore/FixtureOptions.h"

#include "Encoding/LockDesk.h"

#include <array>
#include <cstddef>
#include <optional>

namespace Neuron::FixtureCore
{

namespace
{

/// A decimal number that fits 64 bits.
[[nodiscard]] std::optional<std::uint64_t> ReadNumber(std::string_view _text) noexcept
{
  if (_text.empty())
  {
    return std::nullopt;
  }
  std::uint64_t number = 0;
  for (const char character : _text)
  {
    if (character < '0' || character > '9')
    {
      return std::nullopt;
    }
    const auto digit = static_cast<std::uint64_t>(character - '0');
    if (number > (UINT64_MAX - digit) / 10)
    {
      return std::nullopt;
    }
    number = number * 10 + digit;
  }
  return number;
}

/// Takes the next word out of the front of the command line. False if a quote is not closed, or runs into what follows.
[[nodiscard]] bool TakeWord(std::string_view& _line, std::string_view& _outWord) noexcept
{
  if (_line.front() == '"')
  {
    const std::size_t end = _line.find('"', 1);
    if (end == std::string_view::npos || (end + 1 < _line.size() && _line[end + 1] != ' '))
    {
      return false;
    }
    _outWord = _line.substr(1, end - 1);
    _line.remove_prefix(end + 1);
    return true;
  }
  _outWord = _line.substr(0, _line.find(' '));
  _line.remove_prefix(_outWord.size());
  return true;
}

void SkipSpaces(std::string_view& _line) noexcept
{
  while (!_line.empty() && _line.front() == ' ')
  {
    _line.remove_prefix(1);
  }
}

} // namespace

std::expected<FixtureOptions, std::string_view> ReadFixtureOptions(std::string_view _commandLine) noexcept
{
  FixtureOptions options;
  std::optional<std::uint64_t> seed;
  std::optional<std::uint64_t> issuedAt;
  for (SkipSpaces(_commandLine); !_commandLine.empty(); SkipSpaces(_commandLine))
  {
    std::string_view option;
    std::string_view value;
    if (!TakeWord(_commandLine, option))
    {
      return std::unexpected("a double quote is not closed, or something follows it at once");
    }
    if (option == "--alone")
    {
      if (options.isAlone)
      {
        return std::unexpected("there is an option that is unknown, or given twice");
      }
      options.isAlone = true;
      continue;
    }
    if (option == "--both-ways" || option == "--both-home")
    {
      bool& isGiven = option == "--both-ways" ? options.isBothWays : options.isBothHome;
      if (isGiven)
      {
        return std::unexpected("there is an option that is unknown, or given twice");
      }
      isGiven = true;
      continue;
    }
    SkipSpaces(_commandLine);
    if (_commandLine.empty() || !TakeWord(_commandLine, value) || value.empty())
    {
      return std::unexpected("each option is followed by its value");
    }
    if (option == "--seed" || option == "--time")
    {
      std::optional<std::uint64_t>& number = option == "--seed" ? seed : issuedAt;
      const auto read = ReadNumber(value);
      if (number || !read || (option == "--time" && *read == 0))
      {
        return std::unexpected("--seed and --time are each given once, as a number; a time is never 0");
      }
      number = read;
      continue;
    }
    std::string* const path = option == "--center"       ? &options.centerFolder
                              : option == "--edge"       ? &options.edgeFolder
                              : option == "--merge"      ? &options.mergeComponent
                              : option == "--central"    ? &options.centralComponent
                              : option == "--caller"     ? &options.callerComponent
                              : option == "--center-pin" ? &options.centerPin
                                                         : nullptr;
    if (path == nullptr || !path->empty())
    {
      return std::unexpected("there is an option that is unknown, or given twice");
    }
    *path = value;
  }
  if (options.isAlone && !options.edgeFolder.empty())
  {
    return std::unexpected("--alone makes the center alone, and takes no --edge");
  }
  if (!seed || options.centerFolder.empty() || (options.edgeFolder.empty() && !options.isAlone) || options.mergeComponent.empty() ||
      options.centralComponent.empty())
  {
    return std::unexpected("--seed, --center, --edge (or --alone), --merge and --central are needed");
  }
  if (!options.isAlone && options.centerFolder == options.edgeFolder)
  {
    return std::unexpected("--center and --edge are two folders");
  }
  if (options.isAlone && options.isBothHome)
  {
    return std::unexpected("--both-home is about two machines, and --alone makes one");
  }
  if (options.isBothWays && options.callerComponent.empty())
  {
    return std::unexpected("--both-ways needs --caller");
  }
  if (!options.centerPin.empty() &&
      (options.centerPin.size() < Encoding::LOCK_TYPED_BYTES_MIN || options.centerPin.size() > Encoding::LOCK_TYPED_BYTES_MAX))
  {
    return std::unexpected("--center-pin is six to 64 letters");
  }
  options.seed = *seed;
  options.issuedAtSeconds = issuedAt.value_or(0);
  return options;
}

namespace
{

/// Two lower-case hexadecimal digits for each byte, and nothing else.
template <std::size_t ByteCount>
[[nodiscard]] std::optional<std::array<std::uint8_t, ByteCount>> ReadHexBytes(std::string_view _text) noexcept
{
  if (_text.size() != 2 * ByteCount)
  {
    return std::nullopt;
  }
  std::array<std::uint8_t, ByteCount> bytes{};
  for (std::size_t index = 0; index != _text.size(); ++index)
  {
    const char digit = _text[index];
    const int value = digit >= '0' && digit <= '9' ? digit - '0' : digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 : -1;
    if (value < 0)
    {
      return std::nullopt;
    }
    bytes[index / 2] = static_cast<std::uint8_t>(bytes[index / 2] * 16 + value);
  }
  return bytes;
}

[[nodiscard]] std::optional<Encoding::PeerAddress> ReadHexAddress(std::string_view _text) noexcept
{
  constexpr std::size_t DIGIT_COUNT = 32;
  if (_text.size() < DIGIT_COUNT + 2 || _text[DIGIT_COUNT] != ':')
  {
    return std::nullopt;
  }
  Encoding::PeerAddress address;
  const auto ipv6 = ReadHexBytes<DIGIT_COUNT / 2>(_text.substr(0, DIGIT_COUNT));
  const auto number = ReadNumber(_text.substr(DIGIT_COUNT + 1));
  if (!ipv6 || !number || *number == 0 || *number > 0xFFFF)
  {
    return std::nullopt;
  }
  address.ipv6 = *ipv6;
  address.portNumber = static_cast<std::uint16_t>(*number);
  return address;
}

[[nodiscard]] std::optional<StandInRole> ReadRole(std::string_view _text) noexcept
{
  if (_text == "backup-node")
  {
    return StandInRole::BackupNode;
  }
  if (_text == "checkpoint-node")
  {
    return StandInRole::CheckpointNode;
  }
  if (_text == "center")
  {
    return StandInRole::Center;
  }
  return _text == "recover" ? std::optional(StandInRole::Recover) : std::nullopt;
}

[[nodiscard]] std::optional<IdentityStep> ReadStep(std::string_view _text) noexcept
{
  if (_text == "suspend")
  {
    return IdentityStep::Suspend;
  }
  if (_text == "lift")
  {
    return IdentityStep::PrepareLift;
  }
  if (_text == "remove")
  {
    return IdentityStep::PrepareRemove;
  }
  if (_text == "submit")
  {
    return IdentityStep::Submit;
  }
  return _text == "check" ? std::optional(IdentityStep::Check) : std::nullopt;
}

[[nodiscard]] std::optional<JoinedStep> ReadJoinedStep(std::string_view _text) noexcept
{
  if (_text == "grant")
  {
    return JoinedStep::Grant;
  }
  if (_text == "takeover")
  {
    return JoinedStep::TakeOver;
  }
  return _text == "start" ? std::optional(JoinedStep::StartCaller) : std::nullopt;
}

} // namespace

bool IsStandInCommandLine(std::string_view _commandLine) noexcept
{
  SkipSpaces(_commandLine);
  return _commandLine.starts_with("--stand-in ") || _commandLine.starts_with("--changes ") || _commandLine.starts_with("--versions ") ||
         _commandLine.starts_with("--name-of ") || _commandLine.starts_with("--identity ") || _commandLine.starts_with("--joined ");
}

std::expected<StandInOptions, std::string_view> ReadStandInOptions(std::string_view _commandLine) noexcept
{
  StandInOptions options;
  std::optional<std::uint64_t> seed;
  bool isListing = false;
  for (SkipSpaces(_commandLine); !_commandLine.empty(); SkipSpaces(_commandLine))
  {
    std::string_view option;
    std::string_view value;
    if (!TakeWord(_commandLine, option))
    {
      return std::unexpected("a double quote is not closed, or something follows it at once");
    }
    SkipSpaces(_commandLine);
    if (_commandLine.empty() || !TakeWord(_commandLine, value) || value.empty())
    {
      return std::unexpected("each option is followed by its value");
    }
    if (option == "--seed")
    {
      const bool isGiven = seed.has_value();
      seed = ReadNumber(value);
      if (isGiven || !seed)
      {
        return std::unexpected("--seed is given once, as a number");
      }
    }
    else if (option == "--identity-name")
    {
      const bool isGiven = options.identity.has_value();
      options.identity = ReadHexBytes<sizeof(Crypto::Hash256)>(value);
      if (isGiven || !options.identity)
      {
        return std::unexpected("--identity-name is given once, as 64 hexadecimal digits");
      }
    }
    else if (option == "--stand-in")
    {
      const bool isGiven = options.role.has_value();
      options.role = ReadRole(value);
      if (isGiven || !options.role)
      {
        return std::unexpected("--stand-in is given once: backup-node, checkpoint-node, center or recover");
      }
    }
    else if (option == "--joined")
    {
      const bool isGiven = options.joined.has_value();
      options.joined = ReadJoinedStep(value);
      if (isGiven || !options.joined)
      {
        return std::unexpected("--joined is given once: grant, start or takeover");
      }
    }
    else if (option == "--identity")
    {
      const bool isGiven = options.step.has_value();
      options.step = ReadStep(value);
      if (isGiven || !options.step)
      {
        return std::unexpected("--identity is given once: suspend, lift, remove, submit or check");
      }
    }
    else if (option == "--backup" || option == "--checkpoint")
    {
      auto& address = option == "--backup" ? options.backupAddress : options.checkpointAddress;
      const bool isGiven = address.has_value();
      address = ReadHexAddress(value);
      if (isGiven || !address)
      {
        return std::unexpected("--backup and --checkpoint are each given once, as 32 hexadecimal digits, a colon and a port");
      }
    }
    else
    {
      isListing = isListing || option == "--changes";
      options.isNameAsked = options.isNameAsked || option == "--name-of";
      options.areVersionsAsked = options.areVersionsAsked || option == "--versions";
      const bool isFolder = option == "--installation" || option == "--changes" || option == "--versions" || option == "--name-of";
      std::string* const path = isFolder               ? &options.installationFolder
                                : option == "--serves" ? &options.servedFolder
                                : option == "--merge"  ? &options.mergeComponent
                                : option == "--caller" ? &options.callerComponent
                                                       : nullptr;
      if (path == nullptr || !path->empty())
      {
        return std::unexpected("there is an option that is unknown, or given twice");
      }
      *path = value;
    }
  }
  const int asked = int{isListing} + int{options.isNameAsked} + int{options.areVersionsAsked} + int{options.role.has_value()} +
                    int{options.step.has_value()} + int{options.joined.has_value()};
  if (asked != 1 || options.installationFolder.empty())
  {
    return std::unexpected("one of --changes, --versions, --name-of, --stand-in, --identity and --joined is given, with its folder");
  }
  if (options.joined && (options.mergeComponent.empty() || options.callerComponent.empty()))
  {
    return std::unexpected("--joined needs --installation, --merge and --caller");
  }
  if ((options.role || options.step) && !seed)
  {
    return std::unexpected("--stand-in and --identity need --installation and --seed");
  }
  const bool isNode = options.role == StandInRole::BackupNode || options.role == StandInRole::CheckpointNode;
  if (options.role && !isNode && (!options.backupAddress || !options.checkpointAddress))
  {
    return std::unexpected("this role needs --backup and --checkpoint");
  }
  if (isNode && options.servedFolder.empty())
  {
    return std::unexpected("a node needs --serves");
  }
  if (options.role == StandInRole::Recover && !options.identity)
  {
    return std::unexpected("--stand-in recover needs --identity-name");
  }
  options.seed = seed.value_or(0);
  return options;
}

} // namespace Neuron::FixtureCore
