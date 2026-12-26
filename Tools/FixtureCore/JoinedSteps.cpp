// Tools/FixtureCore/JoinedSteps.cpp
#include "pch.h"
#include "Tools/FixtureCore/JoinedSteps.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SigningKey.h"
#include "Encoding/Change.h"
#include "Encoding/SigningChain.h"
#include "Encoding/Token.h"
#include "Tools/FixtureCore/FixtureState.h"
#include "Tools/FixtureCore/HeldInstallation.h"
#include "Tools/FixtureCore/InstallationWriter.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::FixtureCore
{

namespace
{

struct ObjectHeld
{
  Crypto::Hash256 name{};
  Crypto::Hash256 app{};
  Crypto::Hash256 task{};
};

/// The one object of the fixture that a component runs and that reconciles this way: the merge object by merging, the
/// central one by what one device decides.
template <class Mode> [[nodiscard]] std::optional<ObjectHeld> ActiveObject(const HeldInstallation& _held) noexcept
{
  for (const auto& [name, created] : _held.objects)
  {
    if (std::holds_alternative<Mode>(created.mode) && created.binding && created.owningTask)
    {
      return ObjectHeld{.name = name, .app = created.binding->app, .task = *created.owningTask};
    }
  }
  return std::nullopt;
}

/// The removals that made this device an heir, which is what it cites when it signs (Encoding/SigningChain.h).
[[nodiscard]] Encoding::LogPosition HeirSince(const HeldInstallation& _held, const Crypto::Hash256& _device) noexcept
{
  Encoding::LogPosition position;
  for (const auto& [name, removal] : _held.removals)
  {
    if (removal.heir && removal.heir->device == _device)
    {
      position.push_back(name);
    }
  }
  std::ranges::sort(position);
  return position;
}

} // namespace

std::expected<bool, FixtureFault> RunJoinedStep(Platform::Port& _port, JoinedStep _step, std::span<const std::uint8_t> _mergeComponent,
                                                std::span<const std::uint8_t> _callerComponent, std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto held = ReadHeldInstallation(_port, _timeoutNanoseconds);
  if (!held)
  {
    return std::unexpected(held.error());
  }
  if (!held->keys)
  {
    return false;
  }
  const Encoding::DeviceKeys& keys = *held->keys;
  const std::int64_t clock = _port.WallClockNanoseconds();

  std::vector<std::vector<std::uint8_t>> records;
  if (_step == JoinedStep::Grant || _step == JoinedStep::TakeOver)
  {
    const auto object = ActiveObject<Encoding::MergeMode>(*held);
    const auto central = ActiveObject<Encoding::DecidedByOneDevice>(*held);
    const auto position = HeirSince(*held, keys.device);
    const auto* other = NewestOther(*held, true);
    const bool isTakingOver = _step == JoinedStep::TakeOver;
    if (!object || (isTakingOver ? !central || position.empty() : other == nullptr) || keys.workingKeys.empty() ||
        keys.workingKeys.front().Bytes().size() != sizeof(Crypto::Hash256) || clock <= 0)
    {
      return false;
    }
    Crypto::Hash256 secret{};
    std::ranges::copy(keys.workingKeys.front().Bytes(), secret.begin());
    auto grant = GrantJoinedDevice({.signer = {.device = keys.device, .certificate = keys.certificate},
                                    .workingSecret = secret,
                                    .task = object->task,
                                    .app = object->app,
                                    .mergeObject = object->name,
                                    .centralObject = isTakingOver ? std::optional(central->name) : std::nullopt,
                                    .device = isTakingOver ? keys.device : other->first,
                                    .position = position,
                                    .issuedAtNanoseconds = static_cast<std::uint64_t>(clock)});
    Crypto::SecureWipeObject(secret);
    if (!grant)
    {
      return std::unexpected(grant.error());
    }
    records = std::move(*grant);
  }
  else
  {
    const auto token = std::ranges::find_if(held->tokens,
                                            [&keys](const std::pair<Crypto::Hash256, Encoding::Token>& _token)
                                            {
                                              return _token.second.holder.kind == Encoding::PrincipalKind::Device &&
                                                     _token.second.holder.name == keys.device &&
                                                     _token.second.target.kind == Encoding::TargetKind::Object;
                                            });
    const auto object = token != held->tokens.end() ? held->objects.find(token->second.target.name) : held->objects.end();
    if (object == held->objects.end())
    {
      return false;
    }
    const std::optional<Encoding::ActiveBinding>& binding = object->second.binding;
    if (!binding)
    {
      return false;
    }
    auto start = StartCallerAtJoinedDevice(_mergeComponent, _callerComponent, binding->app, object->first, keys.device, token->first,
                                           static_cast<std::uint64_t>(std::max<std::int64_t>(clock, 0)));
    if (!start)
    {
      return std::unexpected(start.error());
    }
    records.push_back(std::move(*start));
  }
  const auto written = AppendToStore(_port, records, _timeoutNanoseconds);
  if (!written)
  {
    return std::unexpected(written.error());
  }
  return true;
}

} // namespace Neuron::FixtureCore
