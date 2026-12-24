// RuntimeServiceCore/PlacementKnowledge.h
//
// What this device's workspace says about where work runs (Design/Execution.md, "Placement"; ADR-094, ADR-095): the
// description of your machines, the machine you chose for an object, and your weights. Whoever reads the workspace
// gathers it, and the runtime takes it along when it has machines ranked.
//
// Nothing waits for it. Until it was read, machines are ranked without it, and the explanation says so.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimePlacementCalls.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::WorkspaceCore
{
class MergeDocument;
}

namespace Neuron::RuntimeServiceCore
{

/// How much of something the workspace holds is known here. Only what was read whole is used.
enum class KnowledgeState : std::uint8_t
{
  NotReadYet = 1, // and never on a node, which reads no workspace of yours
  None = 2,       // there is none
  NotWhole = 3,   // a part of it can't be read, or is not on this device
  Read = 4
};

/// R8: a public aggregate, so plain fields.
struct PlacementKnowledge
{
  KnowledgeState choices = KnowledgeState::NotReadYet; // the chosen machines and the weights
  KnowledgeState machines = KnowledgeState::NotReadYet;
  std::map<Crypto::Hash256, Encoding::MachineMeasurements> measured; // by machine, each seen from this device
  std::map<Crypto::Hash256, Crypto::Hash256> chosen;                 // the machine of an object, where there is exactly one
  std::optional<Encoding::RankingWeights> weights;
  std::optional<Encoding::EnergyState> energyHere;

  bool operator==(const PlacementKnowledge&) const = default;
};

/// Takes the choices and the weights from every workspace there is, of which none is null, the one that is written to
/// first. Two that chose apart for an object chose nothing, as two devices in one workspace do. Call it after
/// `energyHere` is known, which the weights go by.
void AddChoices(std::span<const WorkspaceCore::MergeDocument* const> _workspaces, PlacementKnowledge& _outKnowledge) noexcept;

/// Why an object's work went where it did, or nowhere (AGENTS.md, "every placement explains itself").
/// R8: a public aggregate, so plain fields.
struct PlacementExplained
{
  Encoding::HostsRanked ranked; // without a machine in `hosts` none fits, and `leftOut` says why
  KnowledgeState choices = KnowledgeState::NotReadYet;
  KnowledgeState machines = KnowledgeState::NotReadYet;
  bool areNeedsKnown = false; // of its component, from the manifest of its app. Where they are not, none ruled a machine out

  bool operator==(const PlacementExplained&) const = default;
};

/// The last placement of each object, of as many objects as it has room for.
class PlacementsExplained
{
public:
  static constexpr std::size_t OBJECTS_MAX = 1024;

  void Keep(const Crypto::Hash256& _object, PlacementExplained _explained) noexcept;
  [[nodiscard]] const PlacementExplained* Find(const Crypto::Hash256& _object) const noexcept;

private:
  struct Entry
  {
    PlacementExplained explained;
    std::uint64_t number = 0; // the later, the higher
  };
  std::map<Crypto::Hash256, Entry> m_entries;
  std::uint64_t m_lastNumber = 0;
};

} // namespace Neuron::RuntimeServiceCore
