// LauncherCore/LauncherOptions.h
//
// What a person gives the launcher: its command line, which the port hands over as UTF-8 start-up bytes (ADR-025).
//
//   Launcher --installation "C:\NeuronCore\home" --address 127.0.0.1:4100 --peer [::1]:4200 --screen on
//
// The screen is off unless it is turned on: nobody sits at a node or a server, and a process that is never started
// can't be taken over.
//
// Words are divided by spaces. A word that begins with a double quote runs to the next one, and nothing in it has
// another meaning, so a folder's name may end in a backslash.
#pragma once

#include "Encoding/LauncherRecords.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace Neuron::LauncherCore
{

/// R8: a public aggregate, so plain fields.
struct LauncherOptions
{
  std::string installation; // for the port, which alone knows what it means
  Encoding::NetworkAddress ownAddress;
  std::optional<Encoding::NetworkAddress> peerAddress;
  bool hasScreen = false;

  bool operator==(const LauncherOptions&) const = default;
};

/// The options, or what is wrong with them in words for the person.
[[nodiscard]] std::expected<LauncherOptions, std::string_view> ReadLauncherOptions(std::string_view _commandLine) noexcept;

/// An address and a UDP port number as people write them: `192.0.2.1:4100`, or `[2001:db8::1]:4100` (RFC 4291, section
/// 2.2, form 1 and 2). Decimal numbers have no leading zeros, and port number zero is refused.
[[nodiscard]] std::optional<Encoding::NetworkAddress> ReadNetworkAddress(std::string_view _text) noexcept;

} // namespace Neuron::LauncherCore
