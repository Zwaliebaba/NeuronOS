// Platform/ProcessStart.h
//
// What the launcher states when it starts a process: which program, what the process is handed, and what it is
// granted beyond its channels (Design/Platform.md, "Confinement"; ADR-025). The port confines every process it starts
// to exactly this. What each of NeuronCore's processes is granted is the launcher's to decide: the port is mechanism,
// and knows no service by name (AGENTS.md R9, R12).
#pragma once

#include "Platform/Identifiers.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Neuron::Platform
{

/// A program is named by 1 to this many ASCII letters and digits. The port finds it beside its own binary (ADR-025).
inline constexpr std::size_t PROGRAM_NAME_BYTES_MAX = 32;
/// The start-up bytes a process is handed.
inline constexpr std::size_t STARTUP_BYTES_MAX = std::size_t{64} << 10u;
/// The channels a process is handed when it starts.
inline constexpr std::size_t STARTUP_CHANNEL_COUNT_MAX = 8;
/// The places a program has for processes that are kept apart from each other, from 1.
inline constexpr std::uint32_t PROCESS_PLACE_MAX = 256;

/// What a process may reach beyond the channels it is handed. Everything is false unless the launcher says otherwise,
/// and a process granted nothing can compute and use its channels, and nothing more (AGENTS.md R26).
/// R8: a public aggregate, so plain fields.
struct ProcessGrants
{
  bool network = false;          // may open UDP sockets: the network gate, and nothing else
  bool storage = false;          // may open the installation's byte stores: the object store, and nothing else
  bool receivesChannels = false; // may be handed a channel after it started: the runtime and the broker
  bool display = false;          // may open a window, and so see what is typed in it: the screen, and nothing else
  /// May ask a security key. A platform may let no confined process do that, and Windows doesn't: this one is then confined
  /// by nothing but what it gives up (ADR-146). It has none of the other grants, and it is SecurityKey, and nothing else.
  bool securityKeys = false;
};

/// R8: a public aggregate, so plain fields. Every view must outlive the call it is passed to, and no longer.
struct ProcessStart
{
  std::string_view program;                   // the program's name, without any platform's suffix
  std::span<const ChannelId> channels;        // handed over in this order and closed in the caller
  std::span<const std::uint8_t> startupBytes; // handed over as they are; the port reads none of them
  ProcessGrants grants;
  /// For a process granted security keys, and no other: a running process this one started, at whose window the platform
  /// shows its own when it asks the person.
  std::optional<ProcessId> askingAt = std::nullopt;
  /// 0, or the place this process has to itself. Two processes of one program in different places are kept as far apart
  /// as two of different programs. A place is free again once ProcessEnded said that the one in it is gone (ADR-142).
  std::uint32_t place = 0;
};

} // namespace Neuron::Platform
