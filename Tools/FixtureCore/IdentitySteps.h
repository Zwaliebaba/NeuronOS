// Tools/FixtureCore/IdentitySteps.h
//
// What a person does to another device of theirs, as the fixture tool leaves it for a stopped installation's identity
// broker (Encoding/OwnerRequest.h, the boxes of ADR-076): suspend it, lift the suspension, remove it. The product's own
// programs carry it out when the installation starts. Where a root key has to sign, the fixture's software root key
// signs, WHICH IS NO SECRET. The two-machine test is what uses it (Design/Demonstrator.md, "Suspend and remove").
#pragma once

#include "Crypto/Hash256.h"
#include "Platform/Port.h"
#include "Tools/FixtureCore/FixtureFault.h"
#include "Tools/FixtureCore/FixtureKeys.h"

#include <cstdint>
#include <expected>

namespace Neuron::FixtureCore
{

enum class IdentityStep : std::uint8_t
{
  Suspend = 1,   // by the machine's own device
  PrepareLift,   // the event that lifts every suspension and accepts nothing signed meanwhile, for the root key to sign
  PrepareRemove, // the event that removes the device, with this one as its heir
  Submit,        // signs what was prepared last with root key one and leaves it to be taken
  Check          // whether what was left last has been carried out, and was done
};

/// Carries out one step on an installation that is opened on the port and is stopped. It is false for a step whose
/// input the broker has not given yet: `Submit` with nothing prepared, `Check` while the broker has not done what was
/// asked or has refused it.
[[nodiscard]] std::expected<bool, FixtureFault> RunIdentityStep(Platform::Port& _port, IdentityStep _step, FixtureSeed _seed,
                                                                const Crypto::Hash256& _device,
                                                                std::uint64_t _timeoutNanoseconds) noexcept;

} // namespace Neuron::FixtureCore
