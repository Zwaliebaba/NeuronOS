// Tools/FixtureCore/JoinedSteps.cpp
#include "pch.h"
#include "Tools/FixtureCore/JoinedSteps.h"
#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SigningKey.h"
#include "Encoding/Change.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/Token.h"
#include "Platform/Event.h"
#include "Tools/FixtureCore/FixtureState.h"
#include "Tools/FixtureCore/InstallationWriter.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::FixtureCore
{

namespace
{

/// What the installation's store holds that either step reads.
struct Held
{
  std::optional<Encoding::DeviceKeys> keys;
  std::vector<Crypto::Hash256> added; // the home devices the log adds, in the order the store holds the events
  std::map<Crypto::Hash256, Encoding::CreateObject> objects;
  std::vector<std::pair<Crypto::Hash256, Encoding::Token>> tokens;
};

void Look(std::span<const std::uint8_t> _record, Held& _held) noexcept
{
  const auto record = Encoding::ReadStoreRecord(_record);
  const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
  if (commit == nullptr)
  {
    return;
  }
  for (const Encoding::StoreEntry& entry : commit->entries)
  {
    if (const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry); kept != nullptr && kept->value)
    {
      if (kept->service == Encoding::KeepingService::Broker && kept->name == Encoding::KEPT_DEVICE_KEYS)
      {
        // Under the lock of a fixture, which the secret everybody knows opens (ADR-144).
        if (auto keys = Encoding::ReadKeptDeviceKeys(*kept->value))
        {
          _held.keys = std::move(*keys);
        }
      }
    }
    else if (const auto* event = std::get_if<Encoding::KeyEventEntry>(&entry))
    {
      const auto read = Encoding::ReadKeyEvent(event->event);
      const auto* added = read ? std::get_if<Encoding::AddDevice>(&read->body) : nullptr;
      if (added != nullptr && added->role == Encoding::DeviceRole::Home)
      {
        _held.added.push_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, event->event));
      }
    }
    else if (const auto* change = std::get_if<Encoding::ChangeEntry>(&entry))
    {
      const auto read = Encoding::ReadChange(change->change);
      if (const auto* created = read ? std::get_if<Encoding::CreateObject>(&read->body) : nullptr)
      {
        _held.objects.insert_or_assign(Crypto::HashOf(Crypto::HashKind::Change, change->change), *created);
      }
    }
    else if (const auto* credential = std::get_if<Encoding::CredentialEntry>(&entry);
             credential != nullptr && credential->kind == Encoding::CredentialKind::Token)
    {
      if (auto token = Encoding::ReadToken(credential->credential))
      {
        _held.tokens.emplace_back(Crypto::HashOf(Crypto::HashKind::Token, credential->credential), std::move(*token));
      }
    }
  }
}

[[nodiscard]] std::expected<Held, FixtureFault> ReadHeld(Platform::Port& _port, std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto store = _port.OpenStore(Encoding::OBJECT_STORE_NAME);
  if (!store)
  {
    return std::unexpected(FixtureFault::StoreNotWritten);
  }
  Held held;
  while (true)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + _timeoutNanoseconds);
    if (const auto* read = std::get_if<Platform::RecordRead>(&event))
    {
      Look(read->bytes, held);
    }
    else if (std::holds_alternative<Platform::StoreOpened>(event))
    {
      _port.CloseStore(*store);
      return held;
    }
    else if (std::holds_alternative<Platform::StoreFailed>(event))
    {
      return std::unexpected(FixtureFault::StoreNotWritten);
    }
    else if (std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::StopAsked>(event))
    {
      _port.CloseStore(*store);
      return std::unexpected(FixtureFault::StoreNotWritten);
    }
  }
}

struct MergeObjectHeld
{
  Crypto::Hash256 name{};
  Crypto::Hash256 app{};
  Crypto::Hash256 task{};
};

/// The fixture's merge object: the one object that merges and that a component runs.
[[nodiscard]] std::optional<MergeObjectHeld> MergeObject(const Held& _held) noexcept
{
  for (const auto& [name, created] : _held.objects)
  {
    if (std::holds_alternative<Encoding::MergeMode>(created.mode) && created.binding && created.owningTask)
    {
      return MergeObjectHeld{.name = name, .app = created.binding->app, .task = *created.owningTask};
    }
  }
  return std::nullopt;
}

} // namespace

std::expected<bool, FixtureFault> RunJoinedStep(Platform::Port& _port, JoinedStep _step, std::span<const std::uint8_t> _mergeComponent,
                                                std::span<const std::uint8_t> _callerComponent, std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto held = ReadHeld(_port, _timeoutNanoseconds);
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
  if (_step == JoinedStep::Grant)
  {
    const auto object = MergeObject(*held);
    const auto newest =
      std::find_if(held->added.rbegin(), held->added.rend(), [&keys](const Crypto::Hash256& _device) { return _device != keys.device; });
    if (!object || newest == held->added.rend() || keys.workingKeys.empty() ||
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
                                    .device = *newest,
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
    auto start = StartCallerAtJoinedDevice(_mergeComponent, _callerComponent, binding->app, object->first, keys.device, token->first);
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
