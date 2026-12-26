// WorkspaceCore/PlacementChoices.h
//
// What you decide about placement, in the workspace (Design/Execution.md, "Placement"; ADR-095): the machine you chose
// for an object, the weights of the ranking, and which object describes your machines.
//
// **None of it moves a constraint.** The machine you chose comes first if it was offered and no constraint rules it
// out, and otherwise the choice does nothing. Every version of the workspace stays, so each choice is on record with
// the device that made it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "WorkspaceCore/MergeDocument.h"

#include <optional>
#include <vector>

namespace Neuron::WorkspaceCore
{

/// False, with nothing added to the edit, when a name is zeros.
[[nodiscard]] bool SetMachinesObject(Edit& _edit, const Crypto::Hash256& _machines) noexcept;
/// The object that describes your machines. Where two devices made one apart it is the lower of the two names, on every
/// device alike, and what only the other says is not read.
[[nodiscard]] std::optional<Crypto::Hash256> MachinesObjectOf(const MergeDocument& _workspace) noexcept;

/// Chooses the machine that the object's work goes to, before the ranking. False, with nothing added to the edit, when
/// either name is zeros.
[[nodiscard]] bool ChooseMachine(Edit& _edit, const Crypto::Hash256& _object, const Crypto::Hash256& _machine) noexcept;
/// Leaves the object to the ranking again.
void LeaveToTheRanking(Edit& _edit, const Crypto::Hash256& _object) noexcept;
/// The machines chosen for the object, in ascending order: none, one, or those that two devices chose apart. Only a
/// single one is a choice that placement can go by, and `ChosenMachineFor` is that one.
[[nodiscard]] std::vector<Crypto::Hash256> MachinesChosenFor(const MergeDocument& _workspace, const Crypto::Hash256& _object) noexcept;
[[nodiscard]] std::optional<Crypto::Hash256> ChosenMachineFor(const MergeDocument& _workspace, const Crypto::Hash256& _object) noexcept;

/// The objects that a machine was chosen for, in ascending order.
[[nodiscard]] std::vector<Crypto::Hash256> ObjectsWithAChoice(const MergeDocument& _workspace) noexcept;

/// Sets the weights for work that is started on a device in this energy state, or, without one, for every state that
/// has none of its own. False, with nothing added to the edit, when a weight is over its ceiling.
[[nodiscard]] bool SetRankingWeights(Edit& _edit, std::optional<Encoding::EnergyState> _energyHere,
                                     const Encoding::RankingWeights& _weights) noexcept;
/// Takes back the weights for every state that has none of its own, so that the scheduler's default counts again.
void LeaveWeightsToTheDefault(Edit& _edit) noexcept;
/// The weights that stand there for every state that has none of its own, each once: several where devices set them apart.
[[nodiscard]] std::vector<Encoding::RankingWeights> WeightsWritten(const MergeDocument& _workspace) noexcept;
/// Your weights for a device in this energy state. None where you set none or two devices set different ones apart, and
/// the scheduler then takes its default.
[[nodiscard]] std::optional<Encoding::RankingWeights> RankingWeightsFor(const MergeDocument& _workspace,
                                                                        std::optional<Encoding::EnergyState> _energyHere) noexcept;

} // namespace Neuron::WorkspaceCore
