// Tools/FixtureCore/InstallationWriter.cpp
#include "pch.h"
#include "Tools/FixtureCore/InstallationWriter.h"
#include "Encoding/StoreRecord.h"
#include "Platform/Event.h"

#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

/// Appends from `_next` on for as long as the port takes them. False when the store is no longer to be written.
[[nodiscard]] bool AppendMore(Platform::Port& _port, Platform::StoreId _store, std::span<const std::vector<std::uint8_t>> _records,
                              std::size_t& _next) noexcept
{
  while (_next < _records.size())
  {
    const auto appended = _port.Append(_store, _records[_next]);
    if (!appended)
    {
      return appended.error() == Platform::PortFault::Full;
    }
    ++_next;
  }
  return _port.Flush(_store).has_value();
}

[[nodiscard]] std::expected<void, FixtureFault> Put(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _records,
                                                    bool _isToBeEmpty, std::uint64_t _timeoutNanoseconds) noexcept
{
  const auto store = _port.OpenStore(Encoding::OBJECT_STORE_NAME);
  if (!store)
  {
    return std::unexpected(FixtureFault::StoreNotWritten);
  }
  const auto fail = [&](FixtureFault _fault) noexcept
  {
    _port.CloseStore(*store);
    return std::unexpected(_fault);
  };

  std::size_t next = 0;
  std::uint64_t held = 0;
  while (true)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + _timeoutNanoseconds);
    if (const auto* opened = std::get_if<Platform::StoreOpened>(&event))
    {
      held = opened->recordCount;
      if (_isToBeEmpty && held != 0)
      {
        return fail(FixtureFault::StoreNotEmpty);
      }
      if (!AppendMore(_port, *store, _records, next))
      {
        return fail(FixtureFault::StoreNotWritten);
      }
    }
    else if (std::holds_alternative<Platform::StoreWritable>(event))
    {
      if (!AppendMore(_port, *store, _records, next))
      {
        return fail(FixtureFault::StoreNotWritten);
      }
    }
    else if (const auto* durable = std::get_if<Platform::StoreDurable>(&event))
    {
      if (next == _records.size() && durable->recordCount >= held + _records.size())
      {
        _port.CloseStore(*store);
        return {};
      }
    }
    else if (std::holds_alternative<Platform::StoreFailed>(event))
    {
      // A store that failed is closed already.
      return std::unexpected(FixtureFault::StoreNotWritten);
    }
    else if (std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::StopAsked>(event))
    {
      return fail(FixtureFault::StoreNotWritten);
    }
    // A record that is read says that the store is not empty, which StoreOpened counts.
  }
}

} // namespace

std::expected<void, FixtureFault> WriteStore(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _records,
                                             std::uint64_t _timeoutNanoseconds) noexcept
{
  return Put(_port, _records, true, _timeoutNanoseconds);
}

std::expected<void, FixtureFault> AppendToStore(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _records,
                                                std::uint64_t _timeoutNanoseconds) noexcept
{
  return Put(_port, _records, false, _timeoutNanoseconds);
}

} // namespace Neuron::FixtureCore
