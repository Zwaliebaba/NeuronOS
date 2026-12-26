// WorkspaceCore/WrittenDown.h
//
// What you typed back from the paper that brings you back after a total loss (ADR-131): your identity, and each storage
// node by the name of its keys, with the address that is on the paper. A node that was installed anew or that moved is
// asked about again.
//
// **It is a reminder and nothing rests on it.** Any device of yours can write it, also one in other hands, and what that
// takes away is a warning.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/PeerAddress.h"
#include "WorkspaceCore/MergeDocument.h"

#include <optional>
#include <vector>

namespace Neuron::WorkspaceCore
{

struct WrittenDown
{
  Crypto::Hash256 thing{};
  std::optional<Encoding::PeerAddress> address; // of a node; an identity has none

  bool operator==(const WrittenDown&) const = default;
};

/// False, with nothing added to the edit, when the name is zeros. The address takes the place of an earlier one.
[[nodiscard]] bool MarkWrittenDown(Edit& _edit, const WrittenDown& _written) noexcept;
/// In ascending order of the names. A node whose address was typed back on two devices apart is there once for each.
[[nodiscard]] std::vector<WrittenDown> WrittenDownIn(const MergeDocument& _workspace) noexcept;

} // namespace Neuron::WorkspaceCore
