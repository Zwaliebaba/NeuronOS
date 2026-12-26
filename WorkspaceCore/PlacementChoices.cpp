// WorkspaceCore/PlacementChoices.cpp
#include "pch.h"
#include "WorkspaceCore/PlacementChoices.h"

#include "WorkspaceCore/Entries.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace Neuron::WorkspaceCore
{
namespace
{

/// Four numbers of two bytes each, in the order of RankingWeights.
constexpr std::size_t WEIGHTS_BYTES = 8;

[[nodiscard]] Merge::Value KeyOfWeights(std::optional<Encoding::EnergyState> _energyHere) noexcept
{
  return KeyOf(EntryKind::RankingWeights, std::array{_energyHere ? std::to_underlying(*_energyHere) : std::uint8_t{0}});
}

[[nodiscard]] bool AreWeights(const Encoding::RankingWeights& _weights) noexcept
{
  constexpr std::uint16_t MOST = Encoding::RANKING_WEIGHT_MAX;
  return _weights.data <= MOST && _weights.latency <= MOST && _weights.cost <= MOST && _weights.energy <= MOST;
}

[[nodiscard]] std::optional<Encoding::RankingWeights> WeightsIn(Merge::ValueView _value) noexcept
{
  if (_value.size() != WEIGHTS_BYTES)
  {
    return std::nullopt;
  }
  const auto at = [_value](std::size_t _index)
  { return static_cast<std::uint16_t>(std::uint32_t{_value[_index]} | (std::uint32_t{_value[_index + 1]} << 8U)); };
  const Encoding::RankingWeights weights{.data = at(0), .latency = at(2), .cost = at(4), .energy = at(6)};
  return AreWeights(weights) ? std::optional(weights) : std::nullopt;
}

} // namespace

bool SetMachinesObject(Edit& _edit, const Crypto::Hash256& _machines) noexcept
{
  if (_machines == Crypto::Hash256{})
  {
    return false;
  }
  _edit.Put(KeyOf(EntryKind::Machines), {_machines.begin(), _machines.end()});
  return true;
}

std::optional<Crypto::Hash256> MachinesObjectOf(const MergeDocument& _workspace) noexcept
{
  const std::vector<Crypto::Hash256> objects = HashesAt(_workspace, KeyOf(EntryKind::Machines));
  return objects.empty() ? std::nullopt : std::optional(objects.front());
}

bool ChooseMachine(Edit& _edit, const Crypto::Hash256& _object, const Crypto::Hash256& _machine) noexcept
{
  if (_object == Crypto::Hash256{} || _machine == Crypto::Hash256{})
  {
    return false;
  }
  _edit.Put(KeyOf(EntryKind::ChosenMachine, _object), {_machine.begin(), _machine.end()});
  return true;
}

void LeaveToTheRanking(Edit& _edit, const Crypto::Hash256& _object) noexcept
{
  _edit.Remove(KeyOf(EntryKind::ChosenMachine, _object));
}

std::vector<Crypto::Hash256> MachinesChosenFor(const MergeDocument& _workspace, const Crypto::Hash256& _object) noexcept
{
  return HashesAt(_workspace, KeyOf(EntryKind::ChosenMachine, _object));
}

std::optional<Crypto::Hash256> ChosenMachineFor(const MergeDocument& _workspace, const Crypto::Hash256& _object) noexcept
{
  const std::vector<Crypto::Hash256> machines = MachinesChosenFor(_workspace, _object);
  return machines.size() == 1 ? std::optional(machines.front()) : std::nullopt;
}

std::vector<Crypto::Hash256> ObjectsWithAChoice(const MergeDocument& _workspace) noexcept
{
  return HashesOf(_workspace, EntryKind::ChosenMachine);
}

bool SetRankingWeights(Edit& _edit, std::optional<Encoding::EnergyState> _energyHere, const Encoding::RankingWeights& _weights) noexcept
{
  if (!AreWeights(_weights) || (_energyHere && !Encoding::IsEnergyState(std::to_underlying(*_energyHere))))
  {
    return false;
  }
  Merge::Value value;
  for (const std::uint16_t weight : {_weights.data, _weights.latency, _weights.cost, _weights.energy})
  {
    value.push_back(static_cast<std::uint8_t>(weight & 0xFFU));
    value.push_back(static_cast<std::uint8_t>(weight >> 8U));
  }
  _edit.Put(KeyOfWeights(_energyHere), std::move(value));
  return true;
}

void LeaveWeightsToTheDefault(Edit& _edit) noexcept
{
  _edit.Remove(KeyOfWeights(std::nullopt));
}

std::vector<Encoding::RankingWeights> WeightsWritten(const MergeDocument& _workspace) noexcept
{
  std::vector<Encoding::RankingWeights> written;
  for (const Merge::ValueView value : _workspace.ValuesAt(KeyOfWeights(std::nullopt)))
  {
    if (const auto weights = WeightsIn(value); weights && !std::ranges::contains(written, *weights))
    {
      written.push_back(*weights);
    }
  }
  return written;
}

std::optional<Encoding::RankingWeights> RankingWeightsFor(const MergeDocument& _workspace,
                                                          std::optional<Encoding::EnergyState> _energyHere) noexcept
{
  std::vector<Merge::ValueView> values = _workspace.ValuesAt(KeyOfWeights(_energyHere));
  if (values.empty() && _energyHere)
  {
    values = _workspace.ValuesAt(KeyOfWeights(std::nullopt));
  }
  if (values.empty())
  {
    return std::nullopt;
  }
  const auto weights = WeightsIn(values.front());
  for (const Merge::ValueView value : values)
  {
    if (WeightsIn(value) != weights)
    {
      return std::nullopt;
    }
  }
  return weights;
}

} // namespace Neuron::WorkspaceCore
