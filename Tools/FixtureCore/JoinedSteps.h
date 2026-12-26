// Tools/FixtureCore/JoinedSteps.h
//
// What the fixture tool does so that a machine that joined by a code has something to show (Design/Demonstrator.md, "On
// two machines"). Joining gives it the key events, the app and the objects, and no program to run and no capability to
// run it with: no screen can give either yet. Both steps read what the installation holds and add to it, while it is
// stopped. They work on fixture installations alone, whose keys lie open in the store.
#pragma once

#include "Crypto/Hash256.h"
#include "Platform/Port.h"
#include "Tools/FixtureCore/FixtureFault.h"

#include <cstdint>
#include <expected>
#include <span>

namespace Neuron::FixtureCore
{

enum class JoinedStep : std::uint8_t
{
  /// At the machine that admitted the other: its device decides that the newest other home device may host the app and the
  /// merge object, and gives it a token to invoke the merge object with. The store syncs all three to that device.
  Grant = 1,
  /// At the joined machine, once the three have reached it: its runtime starts the caller, which writes once. Every time
  /// this is done it is another program to the runtime, and so another write.
  StartCaller,
  /// At a machine that came back from a backup, once the lost devices are removed with it as their heir: it decides that
  /// it may itself host the app and both objects, and gives itself the tokens that the lost device gave.
  TakeOver
};

/// It is false while the installation does not hold yet what the step reads: no other device for `Grant`, and no token
/// held by this device for `StartCaller`, and nothing
/// inherited for `TakeOver`. `_callerComponent` is read by `StartCaller` alone.
[[nodiscard]] std::expected<bool, FixtureFault> RunJoinedStep(Platform::Port& _port, JoinedStep _step,
                                                              std::span<const std::uint8_t> _mergeComponent,
                                                              std::span<const std::uint8_t> _callerComponent,
                                                              std::uint64_t _timeoutNanoseconds) noexcept;

} // namespace Neuron::FixtureCore
