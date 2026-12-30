// Tools/FixtureCore/HeldInstallation.cpp
#include "pch.h"
#include "Tools/FixtureCore/HeldInstallation.h"
#include "Crypto/HashKind.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/StoreRecord.h"
#include "Platform/Event.h"

#include <algorithm>
#include <span>
#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

void Look(std::span<const std::uint8_t> _record, HeldInstallation& _held) noexcept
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
      const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, event->event);
      if (const auto* added = read ? std::get_if<Encoding::AddDevice>(&read->body) : nullptr)
      {
        _held.devices.emplace_back(name, *added);
      }
      else if (const auto* removed = read ? std::get_if<Encoding::RemoveDevice>(&read->body) : nullptr)
      {
        _held.removals.emplace_back(name, *removed);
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

} // namespace

std::expected<void, FixtureFault> ReadRecords(Platform::Port& _port, const std::function<void(std::span<const std::uint8_t>)>& _look,
                                              std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto store = _port.OpenStore(Encoding::OBJECT_STORE_NAME);
  if (!store)
  {
    return std::unexpected(FixtureFault::StoreNotWritten);
  }
  while (true)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + _timeoutNanoseconds);
    if (const auto* read = std::get_if<Platform::RecordRead>(&event))
    {
      _look(read->bytes);
    }
    else if (std::holds_alternative<Platform::StoreOpened>(event))
    {
      _port.CloseStore(*store);
      return {};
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

std::expected<HeldInstallation, FixtureFault> ReadHeldInstallation(Platform::Port& _port, std::uint64_t _timeoutNanoseconds) noexcept
{
  HeldInstallation held;
  const auto read = ReadRecords(_port, [&held](std::span<const std::uint8_t> _record) { Look(_record, held); }, _timeoutNanoseconds);
  if (!read)
  {
    return std::unexpected(read.error());
  }
  return held;
}

const std::pair<Crypto::Hash256, Encoding::AddDevice>* NewestOther(const HeldInstallation& _held, bool _isHome) noexcept
{
  const auto newest = std::find_if(_held.devices.rbegin(), _held.devices.rend(),
                                   [&](const std::pair<Crypto::Hash256, Encoding::AddDevice>& _device)
                                   {
                                     const bool isRemoved = std::ranges::any_of(
                                       _held.removals, [&_device](const std::pair<Crypto::Hash256, Encoding::RemoveDevice>& _removal)
                                       { return _removal.second.device == _device.first; });
                                     return !isRemoved && (!_held.keys || _held.keys->device != _device.first) &&
                                            (!_isHome || _device.second.role == Encoding::DeviceRole::Home);
                                   });
  return newest != _held.devices.rend() ? &*newest : nullptr;
}

} // namespace Neuron::FixtureCore
