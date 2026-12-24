// LauncherCore/LauncherOptions.cpp
#include "pch.h"
#include "LauncherCore/LauncherOptions.h"

#include "CoreLibrary/CommandLine.h"
#include "Encoding/AddressText.h"

#include <utility>

namespace Neuron::LauncherCore
{

using CoreLibrary::SkipSpaces;
using CoreLibrary::TakeWord;

std::optional<Encoding::NetworkAddress> ReadNetworkAddress(std::string_view _text) noexcept
{
  const std::optional<Encoding::PeerAddress> address = Encoding::ReadAddressText(_text);
  return address ? std::optional(Encoding::NetworkAddress{.ipv6 = address->ipv6, .portNumber = address->portNumber}) : std::nullopt;
}

std::expected<LauncherOptions, std::string_view> ReadLauncherOptions(std::string_view _commandLine) noexcept
{
  std::optional<std::string> installation;
  std::optional<Encoding::NetworkAddress> ownAddress;
  std::optional<Encoding::NetworkAddress> peerAddress;
  std::optional<bool> hasScreen;
  for (SkipSpaces(_commandLine); !_commandLine.empty(); SkipSpaces(_commandLine))
  {
    std::string_view option;
    std::string_view value;
    if (!TakeWord(_commandLine, option))
    {
      return std::unexpected("a double quote is not closed, or something follows it at once");
    }
    SkipSpaces(_commandLine);
    if (_commandLine.empty() || option.empty())
    {
      return std::unexpected("each option is followed by its value");
    }
    if (!TakeWord(_commandLine, value))
    {
      return std::unexpected("a double quote is not closed, or something follows it at once");
    }
    if (option == "--installation")
    {
      if (installation || value.empty())
      {
        return std::unexpected("--installation is given once, and names a folder");
      }
      installation = value;
    }
    else if (option == "--address" || option == "--peer")
    {
      auto& address = option == "--peer" ? peerAddress : ownAddress;
      const auto read = ReadNetworkAddress(value);
      if (address || !read)
      {
        return std::unexpected("--address and --peer are given once each, as 192.0.2.1:4100 or [2001:db8::1]:4100");
      }
      address = read;
    }
    else if (option == "--screen")
    {
      if (hasScreen || (value != "on" && value != "off"))
      {
        return std::unexpected("--screen is given once, as on or off");
      }
      hasScreen = value == "on";
    }
    else
    {
      return std::unexpected("there is an option other than --installation, --address, --peer and --screen");
    }
  }
  if (!installation || !ownAddress)
  {
    return std::unexpected("--installation and --address are needed");
  }
  return LauncherOptions{.installation = std::move(*installation),
                         .ownAddress = *ownAddress,
                         .peerAddress = peerAddress,
                         .hasScreen = hasScreen.value_or(false)};
}

} // namespace Neuron::LauncherCore
