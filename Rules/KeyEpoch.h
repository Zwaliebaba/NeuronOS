// Rules/KeyEpoch.h
//
// When a device may go on writing under a key epoch, and when it starts a new one (Design/Objects.md, "Encryption and
// keys"; ADR-032). An epoch's record is itself an item on its signer's chain and is admitted like any other
// (Rules/Admission.h); this is the rule that comes on top.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/KeyEventLog.h"

#include <span>
#include <vector>

namespace Neuron::Rules
{

/// What an epoch's record says, as far as the rule reads it.
struct EpochRecord
{
  /// The position in the key-event log its readers were worked out from: the withdrawals it had seen, by name.
  std::span<const Crypto::Hash256> cites;
  /// The devices its key is wrapped for.
  std::span<const Crypto::Hash256> readers;
  /// The exits from the object's hosting set that its readers were worked out with, each named by its decision.
  std::span<const Crypto::Hash256> hostingExits;
};

/// The rule as Objects.md states it: the position the record cites contains every removal of a device, every removal
/// of a root key and every rotation of the recovery key that counts in `_view`, and the record knows every exit from
/// the hosting set in `_knownHostingExits`.
[[nodiscard]] bool CitesEveryWithdrawal(const JudgedLog& _view, const EpochRecord& _epoch,
                                        std::span<const Crypto::Hash256> _knownHostingExits) noexcept;

/// The position a device whose view is `_view` writes into a new epoch's record: the name of every withdrawal in force,
/// and nothing else (ADR-033). A record with this position cites every withdrawal in that view.
[[nodiscard]] std::vector<Crypto::Hash256> WithdrawalsSeen(const JudgedLog& _view);

/// What that rule is for: every device the key is wrapped for is still a device of yours in `_view`, and not removed.
/// A device whose adding was voided is no removal, and the first rule alone does not see it (ADR-032).
[[nodiscard]] bool EveryReaderStands(const JudgedLog& _view, const EpochRecord& _epoch) noexcept;

/// Whether a device whose view of the log is `_view` may write under the epoch: both of the above. If not, it starts
/// a new epoch at that write.
[[nodiscard]] bool MayWriteUnder(const JudgedLog& _view, const EpochRecord& _epoch,
                                 std::span<const Crypto::Hash256> _knownHostingExits) noexcept;

} // namespace Neuron::Rules
