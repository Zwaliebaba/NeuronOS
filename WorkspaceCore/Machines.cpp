// WorkspaceCore/Machines.cpp
#include "pch.h"
#include "WorkspaceCore/Machines.h"

#include <algorithm>
#include <array>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::WorkspaceCore
{
namespace
{

using Crypto::Hash256;

/// The first byte of a key, which the machine's name follows. The numbers are part of what is stored and never change.
enum class MachineEntry : std::uint8_t
{
  Hardware = 1, // and then the kind
  Memory = 2,
  Region = 3,
  Latency = 4, // from the machine named first to the one named after it
  Cost = 5,
  Energy = 6
};

/// The kinds of hardware that this build can say a component requires. One it doesn't know stays in the object unread.
constexpr std::array HARDWARE_KINDS{Encoding::HardwareKind::Gpu};

[[nodiscard]] Merge::Value KeyFor(MachineEntry _entry, const Hash256& _machine, std::span<const std::uint8_t> _rest = {}) noexcept
{
  Merge::Value key{std::to_underlying(_entry)};
  key.insert(key.end(), _machine.begin(), _machine.end());
  key.insert(key.end(), _rest.begin(), _rest.end());
  return key;
}

[[nodiscard]] Merge::Value ValueOf(std::uint64_t _number) noexcept
{
  Merge::Value value(sizeof(_number));
  for (std::uint8_t& byte : value)
  {
    byte = static_cast<std::uint8_t>(_number & 0xFFU);
    _number >>= 8U;
  }
  return value;
}

[[nodiscard]] std::optional<std::uint64_t> NumberIn(Merge::ValueView _value) noexcept
{
  if (_value.size() != sizeof(std::uint64_t))
  {
    return std::nullopt;
  }
  std::uint64_t number = 0;
  for (std::size_t index = _value.size(); index != 0; --index)
  {
    number = (number << 8U) | _value[index - 1];
  }
  return number;
}

[[nodiscard]] bool Put(Edit& _edit, MachineEntry _entry, const Hash256& _machine, Merge::Value _value) noexcept
{
  if (_machine == Hash256{})
  {
    return false;
  }
  _edit.Put(KeyFor(_entry, _machine), std::move(_value));
  return true;
}

/// What the key shows where every device that wrote it wrote the same, and nothing otherwise.
[[nodiscard]] std::optional<Merge::ValueView> AgreedValue(const MergeDocument& _machines, const Merge::Value& _key) noexcept
{
  const std::vector<Merge::ValueView> values = _machines.ValuesAt(_key);
  if (values.empty() ||
      !std::ranges::all_of(values, [&values](Merge::ValueView _value) { return std::ranges::equal(_value, values.front()); }))
  {
    return std::nullopt;
  }
  return values.front();
}

[[nodiscard]] std::optional<std::uint64_t> AgreedNumber(const MergeDocument& _machines, const Merge::Value& _key) noexcept
{
  const auto value = AgreedValue(_machines, _key);
  return value ? NumberIn(*value) : std::nullopt;
}

} // namespace

bool SetHardware(Edit& _edit, const Hash256& _machine, Encoding::HardwareKind _kind, bool _isThere) noexcept
{
  if (_machine == Hash256{} || !std::ranges::contains(HARDWARE_KINDS, _kind))
  {
    return false;
  }
  // Absent is written out too: a removed key would lose to a device that wrote "there" while apart.
  _edit.Put(KeyFor(MachineEntry::Hardware, _machine, std::array{std::to_underlying(_kind)}), {static_cast<std::uint8_t>(_isThere ? 1 : 0)});
  return true;
}

bool SetMemory(Edit& _edit, const Hash256& _machine, std::uint64_t _memoryBytes) noexcept
{
  return Put(_edit, MachineEntry::Memory, _machine, ValueOf(_memoryBytes));
}

bool SetRegion(Edit& _edit, const Hash256& _machine, const Encoding::RegionName& _region) noexcept
{
  return Encoding::IsRegionName(_region) && Put(_edit, MachineEntry::Region, _machine, _region);
}

bool SetLatency(Edit& _edit, const Hash256& _from, const Hash256& _to, std::uint64_t _latencyMicroseconds) noexcept
{
  if (_from == Hash256{} || _to == Hash256{} || _from == _to)
  {
    return false;
  }
  _edit.Put(KeyFor(MachineEntry::Latency, _from, _to), ValueOf(_latencyMicroseconds));
  return true;
}

bool SetCost(Edit& _edit, const Hash256& _machine, std::uint64_t _costMicrocentsPerHour) noexcept
{
  return Put(_edit, MachineEntry::Cost, _machine, ValueOf(_costMicrocentsPerHour));
}

bool SetEnergy(Edit& _edit, const Hash256& _machine, Encoding::EnergyState _energy) noexcept
{
  return Encoding::IsEnergyState(std::to_underlying(_energy)) && Put(_edit, MachineEntry::Energy, _machine, {std::to_underlying(_energy)});
}

Encoding::MachineMeasurements MeasurementsOf(const MergeDocument& _machines, const Hash256& _from, const Hash256& _machine) noexcept
{
  Encoding::MachineMeasurements measured;
  for (const Encoding::HardwareKind kind : HARDWARE_KINDS)
  {
    const auto isThere = AgreedValue(_machines, KeyFor(MachineEntry::Hardware, _machine, std::array{std::to_underlying(kind)}));
    if (isThere && isThere->size() == 1 && isThere->front() == 1)
    {
      measured.hardware.push_back(kind);
    }
  }
  measured.memoryBytes = AgreedNumber(_machines, KeyFor(MachineEntry::Memory, _machine));
  if (const auto region = AgreedValue(_machines, KeyFor(MachineEntry::Region, _machine)); region && Encoding::IsRegionName(*region))
  {
    measured.region.emplace(region->begin(), region->end());
  }
  measured.latencyMicroseconds = AgreedNumber(_machines, KeyFor(MachineEntry::Latency, _from, _machine));
  measured.costMicrocentsPerHour = AgreedNumber(_machines, KeyFor(MachineEntry::Cost, _machine));
  if (const auto energy = AgreedValue(_machines, KeyFor(MachineEntry::Energy, _machine));
      energy && energy->size() == 1 && Encoding::IsEnergyState(energy->front()))
  {
    measured.energy = static_cast<Encoding::EnergyState>(energy->front());
  }
  return measured;
}

WrittenOfMachine WrittenOf(const MergeDocument& _machines, const Hash256& _machine) noexcept
{
  WrittenOfMachine written;
  const auto add = [](auto& _values, auto&& _value)
  {
    if (!std::ranges::contains(_values, _value))
    {
      _values.push_back(std::forward<decltype(_value)>(_value));
    }
  };
  for (const Merge::ValueView region : _machines.ValuesAt(KeyFor(MachineEntry::Region, _machine)))
  {
    if (Encoding::IsRegionName(region))
    {
      add(written.regions, Encoding::RegionName(region.begin(), region.end()));
    }
  }
  for (const Merge::ValueView cost : _machines.ValuesAt(KeyFor(MachineEntry::Cost, _machine)))
  {
    if (const auto number = NumberIn(cost))
    {
      add(written.costsMicrocentsPerHour, *number);
    }
  }
  for (const Merge::ValueView energy : _machines.ValuesAt(KeyFor(MachineEntry::Energy, _machine)))
  {
    if (energy.size() == 1 && Encoding::IsEnergyState(energy.front()))
    {
      add(written.energies, static_cast<Encoding::EnergyState>(energy.front()));
    }
  }
  return written;
}

bool IsLatencyWorthWriting(std::optional<std::uint64_t> _writtenMicroseconds, std::uint64_t _measuredMicroseconds) noexcept
{
  if (!_writtenMicroseconds)
  {
    return true;
  }
  constexpr std::uint64_t ALIKE_MICROSECONDS = 2000;
  const auto [lower, higher] =
    std::minmax(std::max(*_writtenMicroseconds, ALIKE_MICROSECONDS), std::max(_measuredMicroseconds, ALIKE_MICROSECONDS));
  return higher != lower && higher / 2 >= lower;
}

} // namespace Neuron::WorkspaceCore
