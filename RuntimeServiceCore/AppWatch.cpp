// RuntimeServiceCore/AppWatch.cpp
//
// What the runtime does for Apps/Nc/NcWatch.h: a program waits until an object is written or becomes synced (ADR-061).
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "RuntimeServiceCore/CallParts.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The place of the operation in the interface, which is part of its hash.
constexpr std::uint32_t WATCH_NEXT = 0;

} // namespace

void RuntimeCore::WatchCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (request.operation != WATCH_NEXT || request.values.size() != 8)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  // The wait has an end, or it would never be answered where nothing changes (AGENTS.md R20).
  if (_serving.callOut->deadlineNanoseconds == Ipc::NO_DEADLINE)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  RefreshWatch(_serving);
}

void RuntimeCore::RefreshWatch(Serving& _serving) noexcept
{
  const WatchBinding* const watch = _serving.callOut ? std::get_if<WatchBinding>(&_serving.handles[_serving.callOut->binding]) : nullptr;
  if (watch == nullptr)
  {
    return;
  }
  if (_serving.isWatchReading)
  {
    _serving.isWatchStale = true;
    return;
  }
  _serving.isWatchReading = true;
  _serving.isWatchStale = false;
  if (_serving.program && _serving.program->holder.kind == Encoding::PrincipalKind::Agent)
  {
    // What an agent reads is counted before it learns anything, and one that was stopped learns nothing more (ADR-091).
    AskFor(_serving, Neighbor::Broker,
           Encoding::WriteRuntimeToBroker(Encoding::ReadAsAgent{.agent = _serving.program->holder.name, .object = watch->object}),
           What::WatchAllowed);
    return;
  }
  ReadWatched(_serving, *watch);
}

void RuntimeCore::ReadWatched(Serving& _serving, const WatchBinding& _watch) noexcept
{
  AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(Encoding::ReadObject{.object = _watch.object}), What::WatchObject);
}

void RuntimeCore::OnWatchAnswer(Serving& _serving, What _what, std::span<const std::uint8_t> _record) noexcept
{
  switch (_what)
  {
  case What::WatchAllowed:
  {
    const auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    const WatchBinding* const watch = _serving.callOut ? std::get_if<WatchBinding>(&_serving.handles[_serving.callOut->binding]) : nullptr;
    if (watch == nullptr)
    {
      _serving.isWatchReading = false;
      return;
    }
    if (DoneResultsOf<Encoding::ReadAllowed>(answer) == std::nullopt)
    {
      _serving.isWatchReading = false;
      AnswerCallOut(_serving, answer && PCode::EffectOf(answer->outcome) == PCode::Effect::None ? answer->outcome : PCode::Outcome::Busy,
                    answer ? DetailForApp(answer->detail) : 0);
      return;
    }
    ReadWatched(_serving, *watch);
    return;
  }
  case What::WatchObject:
  {
    const auto read = DoneResultsOf<Encoding::ObjectRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
    const WatchBinding* const watch = _serving.callOut ? std::get_if<WatchBinding>(&_serving.handles[_serving.callOut->binding]) : nullptr;
    if (read == std::nullopt || watch == nullptr)
    {
      _serving.isWatchReading = false; // nothing is known to have changed, and the wait goes on
      return;
    }
    _serving.watchChangeCount = read->changeCount;
    AskFor(_serving, Neighbor::Broker, Encoding::WriteRuntimeToBroker(Encoding::FindHosts{.object = watch->object}), What::WatchHosts);
    return;
  }
  case What::WatchHosts:
  {
    const auto found = DoneResultsOf<Encoding::HostsFound>(Encoding::ReadRuntimeToBrokerAnswer(_record));
    const WatchBinding* const watch = _serving.callOut ? std::get_if<WatchBinding>(&_serving.handles[_serving.callOut->binding]) : nullptr;
    if (found == std::nullopt || watch == nullptr)
    {
      _serving.isWatchReading = false;
      return;
    }
    // The store counts a device as lacking a change until that device's own store said it holds it, this one included
    // (ADR-111). What is asked is whether the other home devices have what is here: a cache device says that it knows of a
    // change, and not that it has its content (ADR-117).
    Encoding::ReadSyncState read{.object = watch->object, .devices = {}};
    for (const Encoding::HostCandidate& host : found->hosts)
    {
      if (!host.isThisDevice && host.role == Encoding::DeviceRole::Home)
      {
        read.devices.push_back(host.device);
      }
    }
    if (read.devices.empty())
    {
      OnWatchRead(_serving, false);
      return;
    }
    AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(read), What::WatchSync);
    return;
  }
  case What::WatchSync:
  {
    const auto read = DoneResultsOf<Encoding::SyncStateRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
    if (read == std::nullopt)
    {
      _serving.isWatchReading = false;
      return;
    }
    // A device lacks a change until its own store said that it holds it, so this is never *synced* too early.
    OnWatchRead(_serving, std::ranges::any_of(read->missingCounts, [](std::uint64_t _count) { return _count != 0; }));
    return;
  }
  default:
    return;
  }
}

void RuntimeCore::OnWatchRead(Serving& _serving, bool _isNotYetSynced) noexcept
{
  _serving.isWatchReading = false;
  if (!_serving.callOut)
  {
    return;
  }
  WatchBinding* const watch = std::get_if<WatchBinding>(&_serving.handles[_serving.callOut->binding]);
  if (watch == nullptr)
  {
    return;
  }
  const std::uint32_t pendingCount = KeptCountOf(watch->object);
  if (watch->version == 0 || watch->changeCount != _serving.watchChangeCount || watch->isNotYetSynced != _isNotYetSynced ||
      watch->pendingCount != pendingCount)
  {
    // The version counts what the program could be told, and not the object's writes: it has no meaning elsewhere.
    ++watch->version;
    watch->changeCount = _serving.watchChangeCount;
    watch->isNotYetSynced = _isNotYetSynced;
    watch->pendingCount = pendingCount;
  }
  if (watch->version > U64At(_serving.callOut->request.values, 0))
  {
    std::vector<std::uint8_t> values;
    AppendU64(values, watch->version);
    AppendU32(values, watch->isNotYetSynced ? 1 : 0);
    AppendU32(values, watch->pendingCount);
    AnswerCallOut(_serving, PCode::Outcome::Done, 0, std::move(values));
    return;
  }
  if (_serving.isWatchStale)
  {
    RefreshWatch(_serving);
  }
}

std::uint32_t RuntimeCore::KeptCountOf(const Crypto::Hash256& _object) const noexcept
{
  // An intent is owed until its object has been told what became of it.
  return static_cast<std::uint32_t>(
    std::ranges::count_if(m_kept, [&_object](const auto& _entry) { return _entry.second.record.object == _object; }));
}

void RuntimeCore::WakeWatchers(const Crypto::Hash256& _object) noexcept
{
  for (auto& [id, serving] : m_servings)
  {
    const WatchBinding* const watch = serving.callOut ? std::get_if<WatchBinding>(&serving.handles[serving.callOut->binding]) : nullptr;
    if (watch != nullptr && watch->object == _object)
    {
      RefreshWatch(serving);
    }
  }
}

void RuntimeCore::WakeWatchersOfKept() noexcept
{
  for (auto& [id, serving] : m_servings)
  {
    const WatchBinding* const watch = serving.callOut ? std::get_if<WatchBinding>(&serving.handles[serving.callOut->binding]) : nullptr;
    if (watch != nullptr && watch->version != 0 && !serving.isWatchReading && watch->pendingCount != KeptCountOf(watch->object))
    {
      RefreshWatch(serving);
    }
  }
}

} // namespace Neuron::RuntimeServiceCore
