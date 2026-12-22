// Rules/DecidedOrder.h
//
// The status of a write to an object that one device decides, and to one that a single device writes
// (Design/Objects.md, "The deciding device is fixed"; ADR-032). The deciding device puts every write in order, and
// each place in the order is an item on its signing chain that names the entry before it.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/Admission.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Rules
{

/// The most entries JudgeOrder takes at once (AGENTS.md R16).
inline constexpr std::size_t ORDER_ENTRY_CEILING = 65536;

/// One place in an object's order.
struct OrderEntry
{
  Crypto::Hash256 id{};
  /// The entry it follows. All zero for the first.
  Crypto::Hash256 follows{};
  /// The deciding device's item that put it there.
  SignedItem item{};
};

enum class EntryStanding : std::uint8_t
{
  InOrder,
  /// Above a cut or above the heir's start, decided by an heir that does not stand, one of two entries that follow
  /// the same entry, or put in order after an entry that is held.
  Held,
  /// Its signer was not the device that decides, or was not a device of yours.
  Refused,
  /// The log, a chain or the entry it follows is not held.
  Undecided
};

struct OrderJudgment
{
  /// One per entry, in the order they were given.
  std::vector<EntryStanding> standings;
  /// The last entry in order, where there is one.
  bool hasHead = false;
  Crypto::Hash256 head{};
  /// Two entries that would each be in order follow the same entry. Neither is, until a cut names one branch.
  bool isForked = false;
};

/// The device that decides now: the first one, or the heir that stands at the end of the removals. `_outIsFrozen` is
/// set when the last device in that line is removed and no heir stands for it.
[[nodiscard]] Crypto::Hash256 DecidingDevice(const JudgedLog& _log, const Crypto::Hash256& _firstDecider, bool& _outIsFrozen) noexcept;

/// `_firstDecider` is the device the object named when it was created. `_chains` are the signing chains as far as
/// they are held; a device with no chain there has none held.
[[nodiscard]] OrderJudgment JudgeOrder(const JudgedLog& _log, const Crypto::Hash256& _firstDecider, std::span<const DeviceChain> _chains,
                                       std::span<const OrderEntry> _entries) noexcept;

} // namespace Neuron::Rules
