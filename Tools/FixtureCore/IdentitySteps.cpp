// Tools/FixtureCore/IdentitySteps.cpp
#include "pch.h"
#include "Tools/FixtureCore/IdentitySteps.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Tools/FixtureCore/HeldInstallation.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::FixtureCore
{

namespace
{

[[nodiscard]] std::expected<std::vector<std::uint8_t>, FixtureFault> Wrap(const Encoding::IdentityRequest& _request) noexcept
{
  const auto body = Encoding::WriteIdentityRequest(_request);
  auto bytes = body ? Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = *body}) : std::unexpected(body.error());
  if (!bytes)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  return std::move(*bytes);
}

/// The result of the last request that was left, where the broker has done it.
[[nodiscard]] std::optional<Encoding::IdentityResult> LastDone(const OwnerBoxes& _boxes) noexcept
{
  if (_boxes.lastNumber == 0 || _boxes.outbox.doneThrough < _boxes.lastNumber || _boxes.outbox.answers.empty() ||
      _boxes.outbox.answers.back().number != _boxes.lastNumber)
  {
    return std::nullopt;
  }
  const auto answer = Encoding::ReadOwnerAnswer(_boxes.outbox.answers.back().record);
  if (!answer || answer->outcome != PCode::Outcome::Done)
  {
    return std::nullopt;
  }
  auto result = Encoding::ReadIdentityResult(answer->body);
  return result ? std::optional(std::move(*result)) : std::nullopt;
}

} // namespace

std::expected<bool, FixtureFault> RunIdentityStep(Platform::Port& _port, IdentityStep _step, FixtureSeed _seed,
                                                  std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto held = ExchangeOwnerBoxes(_port, {}, _timeoutNanoseconds);
  if (!held)
  {
    return std::unexpected(held.error());
  }
  const auto rootKey = RootKeyName(_seed, FixtureRootKey::One);
  if (!rootKey)
  {
    return std::unexpected(rootKey.error());
  }
  Crypto::Hash256 device{};
  if (_step == IdentityStep::Suspend || _step == IdentityStep::PrepareLift || _step == IdentityStep::PrepareRemove)
  {
    const auto installation = ReadHeldInstallation(_port, _timeoutNanoseconds);
    if (!installation)
    {
      return std::unexpected(installation.error());
    }
    const auto* other = NewestOther(*installation, false);
    if (other == nullptr)
    {
      return false;
    }
    device = other->first;
  }
  std::optional<Encoding::IdentityRequest> request;
  switch (_step)
  {
  case IdentityStep::Suspend:
    request = Encoding::AskSuspend{.device = device};
    break;
  case IdentityStep::PrepareLift:
    request =
      Encoding::AskPrepare{.rootKey = *rootKey, .wish = Encoding::LiftWish{.device = device, .accepted = Encoding::AcceptNothing{}}};
    break;
  case IdentityStep::PrepareRemove:
    request = Encoding::AskPrepare{.rootKey = *rootKey, .wish = Encoding::RemoveWish{.device = device, .isInherited = true, .keeps = {}}};
    break;
  case IdentityStep::Submit:
  {
    const auto last = LastDone(*held);
    const auto* prepared = last ? std::get_if<Encoding::EventPrepared>(&*last) : nullptr;
    if (prepared == nullptr)
    {
      return false;
    }
    const auto event = SignWithRootKey(_seed, FixtureRootKey::One, prepared->event);
    if (!event)
    {
      return std::unexpected(event.error());
    }
    request = Encoding::AskSubmit{*event};
    break;
  }
  case IdentityStep::Check:
  {
    const auto last = LastDone(*held);
    if (!last)
    {
      return false;
    }
    const auto* submitted = std::get_if<Encoding::EventSubmitted>(&*last);
    return submitted == nullptr || (submitted->verdict == Encoding::RecordVerdict::Taken && submitted->counts);
  }
  }
  if (!request)
  {
    return std::unexpected(FixtureFault::NotEncoded);
  }
  const auto record = Wrap(*request);
  if (!record)
  {
    return std::unexpected(record.error());
  }
  const std::vector<std::vector<std::uint8_t>> requests{*record};
  const auto left = ExchangeOwnerBoxes(_port, requests, _timeoutNanoseconds);
  if (!left)
  {
    return std::unexpected(left.error());
  }
  return true;
}

} // namespace Neuron::FixtureCore
