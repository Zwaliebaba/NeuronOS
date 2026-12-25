// LauncherCore/InstallationPlan.h
//
// Which processes an installation has, what each may reach, and which of them share a channel (ADR-056). This is the
// table of Design/Platform.md, "What NeuronCore is on a machine", as the launcher carries it out: a process gets what
// its row here says and nothing else.
#pragma once

#include "Encoding/LauncherRecords.h"
#include "Platform/ProcessStart.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace Neuron::LauncherCore
{

using Encoding::InstallationProcess;

/// R8: a public aggregate, so plain fields.
struct ServicePlan
{
  InstallationProcess service;
  std::string_view program;
  std::string_view spokenName; // for a line a person reads
  Platform::ProcessGrants grants;
  /// Whether it is replaced while the others run on when it ends. Otherwise all are started again together (ADR-057).
  bool isReplacedAlone = false;
  /// Whether it is started only where a person sits at the machine and said so (ADR-106).
  bool isForAPerson = false;
};

inline constexpr std::size_t SERVICE_COUNT = 6;

/// A channel between two services. The launcher has one to each service too, which is not listed.
struct PlannedChannel
{
  InstallationProcess first;
  InstallationProcess second;
};

inline constexpr std::array<PlannedChannel, 6> SERVICE_CHANNELS{{
  {InstallationProcess::Gate, InstallationProcess::Broker},
  {InstallationProcess::Broker, InstallationProcess::ObjectStore},
  {InstallationProcess::Broker, InstallationProcess::RuntimeService},
  {InstallationProcess::ObjectStore, InstallationProcess::RuntimeService},
  {InstallationProcess::RuntimeService, InstallationProcess::Placement},
  {InstallationProcess::RuntimeService, InstallationProcess::Screen},
}};

/// R8: a public aggregate, so plain fields.
struct InstallationPlan
{
  /// In the order they are started. They are asked to stop the other way round, one after the other, so that a service
  /// can still use the ones before it.
  std::array<ServicePlan, SERVICE_COUNT> services;
  /// An instance is granted nothing.
  std::string_view instanceProgram;
  /// The process that asks a security key is granted that alone (ADR-146).
  std::string_view securityKeyProgram;
  /// Nor is what reads a package that somebody brings, which has the door besides (ADR-142).
  std::string_view intakeProgram;
};

/// What an installation is. A test may put its own programs in place of these.
inline constexpr InstallationPlan NEURONCORE_PLAN{
  .services{{
    {.service = InstallationProcess::ObjectStore,
     .program = "ObjectStore",
     .spokenName = "the object store",
     .grants = {.network = false, .storage = true, .receivesChannels = false}},
    {.service = InstallationProcess::Gate,
     .program = "Gate",
     .spokenName = "the network gate",
     .grants = {.network = true, .storage = false, .receivesChannels = false},
     .isReplacedAlone = true},
    // It holds the keys, and takes a later channel for one reason: a gate that was replaced (owner's decision, ADR-057).
    {.service = InstallationProcess::Broker,
     .program = "Broker",
     .spokenName = "the identity broker",
     .grants = {.network = false, .storage = false, .receivesChannels = true}},
    {.service = InstallationProcess::Placement,
     .program = "Placement",
     .spokenName = "the placement scheduler",
     .grants = {},
     .isReplacedAlone = true},
    {.service = InstallationProcess::RuntimeService,
     .program = "RuntimeService",
     .spokenName = "the runtime",
     .grants = {.network = false, .storage = false, .receivesChannels = true}},
    // The only one that has a window. It holds what is shown and what was pressed, and no key and no object.
    {.service = InstallationProcess::Screen,
     .program = "Screen",
     .spokenName = "the screen",
     .grants = {.network = false, .storage = false, .receivesChannels = false, .display = true},
     .isReplacedAlone = true,
     .isForAPerson = true},
  }},
  .instanceProgram = "Instance",
  .securityKeyProgram = "SecurityKey",
  .intakeProgram = "Intake",
};

/// The other end of a planned channel, or Launcher if `_service` has neither end of it.
[[nodiscard]] constexpr InstallationProcess OtherEnd(const PlannedChannel& _channel, InstallationProcess _service) noexcept
{
  if (_channel.first == _service)
  {
    return _channel.second;
  }
  return _channel.second == _service ? _channel.first : InstallationProcess::Launcher;
}

[[nodiscard]] constexpr bool AreJoined(InstallationProcess _one, InstallationProcess _other) noexcept
{
  return std::ranges::any_of(SERVICE_CHANNELS, [&](const PlannedChannel& _channel) { return OtherEnd(_channel, _one) == _other; });
}

/// Whether every service that is replaced alone shares its channels only with services that take a new channel after they
/// started. If one did not, the new process could never be reached by it.
[[nodiscard]] constexpr bool CanBeCarriedOut(const InstallationPlan& _plan) noexcept
{
  return std::ranges::all_of(_plan.services,
                             [&_plan](const ServicePlan& _service)
                             {
                               return !_service.isReplacedAlone ||
                                      std::ranges::all_of(
                                        _plan.services, [&_service](const ServicePlan& _other)
                                        { return _other.grants.receivesChannels || !AreJoined(_service.service, _other.service); });
                             });
}

static_assert(CanBeCarriedOut(NEURONCORE_PLAN));

} // namespace Neuron::LauncherCore
