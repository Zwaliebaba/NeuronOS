// WorkspaceCore/WrittenDown.h
//
// What you typed back from the paper that brings you back after a total loss (ADR-131): your identity, and each storage
// node by the name of its keys, so that a node that was installed anew is asked about again.
//
// **It is a reminder and nothing rests on it.** Any device of yours can write it, also one in other hands, and what that
// takes away is a warning.
#pragma once

#include "Crypto/Hash256.h"
#include "WorkspaceCore/MergeDocument.h"

#include <vector>

namespace Neuron::WorkspaceCore
{

/// False, with nothing added to the edit, when the name is zeros.
[[nodiscard]] bool MarkWrittenDown(Edit& _edit, const Crypto::Hash256& _thing) noexcept;
/// In ascending order.
[[nodiscard]] std::vector<Crypto::Hash256> WrittenDownIn(const MergeDocument& _workspace) noexcept;

} // namespace Neuron::WorkspaceCore
