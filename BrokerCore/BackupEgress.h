// BrokerCore/BackupEgress.h
//
// Whether something may leave this device for a storage node (ADR-082, "The third place bytes leave your devices";
// Design/Execution.md, "Egress"). One function says yes or no, and BrokerCore/Backup.cpp asks it for every request
// before it hands the request to a session: nothing else in the broker sends a node anything.
//
// It goes by what is sent and to whom, and not by a task's sensitivity. A backup holds every task; what protects it is
// that a node can read none of it. So: only to a node the person named; to the backup node only items that are what the
// object store holds as ciphertext or as records a device signed, key events, and questions about those; to the
// checkpoint node only heads, and of the key events only what says which root keys stand.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/Keys.h"

#include <cstdint>
#include <span>

namespace Neuron::BrokerCore
{

/// The rules' layer of a key event (Rules/KeyEventLog.h). One that does not read counts as the devices'.
[[nodiscard]] std::uint8_t LayerOfKeyEvent(const Encoding::SignedRecord& _event) noexcept;

/// Whether a checkpoint node is sent this event: the inception, a switch or a replacement of root keys, or the
/// accepted algorithms. Nothing that names a device.
[[nodiscard]] bool IsForCheckpoint(const Encoding::SignedRecord& _event) noexcept;

/// The one check. `_wholeItem` is the item a NodePut carries a piece of, whole, and is not looked at for anything else.
[[nodiscard]] bool MayLeaveForBackup(const Encoding::BackupBook& _book, const Crypto::Hash256& _node, const Encoding::NodeRequest& _request,
                                     std::span<const std::uint8_t> _wholeItem) noexcept;

/// Whether a request may leave for a node that a recovery reads (ADR-083). It carries nothing of yours but names, the
/// proof that the identity number is known (ADR-131) and the permission a root key signed: showing those, reading the
/// key events, listing, and reading an item back.
[[nodiscard]] bool MayLeaveForRestore(const Encoding::NodeRequest& _request) noexcept;

} // namespace Neuron::BrokerCore
