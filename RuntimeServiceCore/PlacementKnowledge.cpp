// RuntimeServiceCore/PlacementKnowledge.cpp
#include "pch.h"
#include "RuntimeServiceCore/PlacementKnowledge.h"

#include "WorkspaceCore/MergeDocument.h"
#include "WorkspaceCore/PlacementChoices.h"

#include <algorithm>
#include <set>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

void AddChoices(std::span<const WorkspaceCore::MergeDocument* const> _workspaces, PlacementKnowledge& _outKnowledge) noexcept
{
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> chosen;
  for (const WorkspaceCore::MergeDocument* workspace : _workspaces)
  {
    for (const Crypto::Hash256& object : WorkspaceCore::ObjectsWithAChoice(*workspace))
    {
      const std::vector<Crypto::Hash256> machines = WorkspaceCore::MachinesChosenFor(*workspace, object);
      chosen[object].insert(machines.begin(), machines.end());
    }
    if (!_outKnowledge.weights)
    {
      _outKnowledge.weights = WorkspaceCore::RankingWeightsFor(*workspace, _outKnowledge.energyHere);
    }
  }
  for (const auto& [object, machines] : chosen)
  {
    if (machines.size() == 1)
    {
      _outKnowledge.chosen.emplace(object, *machines.begin());
    }
  }
}

void PlacementsExplained::Keep(const Crypto::Hash256& _object, PlacementExplained _explained) noexcept
{
  if (!m_entries.contains(_object) && m_entries.size() == OBJECTS_MAX)
  {
    m_entries.erase(std::ranges::min_element(m_entries, {}, [](const auto& _entry) { return _entry.second.number; }));
  }
  m_entries[_object] = {.explained = std::move(_explained), .number = ++m_lastNumber};
}

const PlacementExplained* PlacementsExplained::Find(const Crypto::Hash256& _object) const noexcept
{
  const auto found = m_entries.find(_object);
  return found == m_entries.end() ? nullptr : &found->second.explained;
}

} // namespace Neuron::RuntimeServiceCore
