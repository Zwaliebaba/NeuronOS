// Rules/Admission.h
//
// Whether an item a device signed is admitted (Design/Identity.md, "Held for review" and "When a suspension bites";
// AGENTS.md R25; ADR-032). It is a function of the key-event log and of the item: its signer, its place on its
// signer's chain and the log position it cites. It is not a function of when the item arrived or of a clock.
//
// The caller has checked the signatures. The rules do not: they are given items that a signature covers.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>
#include <span>

namespace Neuron::Rules
{

/// What a device keeps of every item on another device's signing chain: a number and two links. A link is the hash
/// ADR-043 chains and signs, over the device, the number, the link before it and the item's name, and not the hash
/// of the item. The caller derives each entry that way, so that an entry cannot lie about what it follows (ADR-032).
struct ChainItem
{
  std::uint64_t number = 0;
  Crypto::Hash256 hash{};
  /// The link numbered one below. The link numbered 1 names none.
  Crypto::Hash256 previous{};
};

/// One device's chain as far as it is held. Two items with one number are a fork, and a fork holds nothing by itself.
struct DeviceChain
{
  Crypto::Hash256 device{};
  std::span<const ChainItem> items;
};

/// An item that leaves a lasting trace: a change, an epoch's record, the first send of an intent.
struct SignedItem
{
  Crypto::Hash256 device{};
  ChainLink link{};
  /// The key events its signer names as seen (ADR-033). Read for two things: a device that names its own removal, and
  /// an heir, which names the event that made it one (Rules/DecidedOrder.h). The addition of the device is not among
  /// them: `device` names it.
  std::span<const Crypto::Hash256> cites;
  /// The key events that the certificate of the working key it was made under names. Read for the lift a device
  /// resumes after.
  std::span<const Crypto::Hash256> keyCertifiedAt;
};

enum class Admission : std::uint8_t
{
  Admitted,
  /// It is above a cut. It is kept, shown for review and counts for nothing.
  Held,
  /// Its signer is not a device of yours, or names its own removal.
  Refused,
  /// The log or the chain is not held far enough to say. More of either settles it, and never the other way.
  Undecided
};

enum class Below : std::uint8_t
{
  Yes,
  No,
  /// The chain is not held without a gap between the two.
  NotHeld
};

/// Whether `_item` is at or below `_link`: whether the chain leads back to it from that link.
[[nodiscard]] Below IsAtOrBelow(std::span<const ChainItem> _chain, const ChainLink& _item, const ChainLink& _link) noexcept;

/// `_chain` is the signer's chain as far as it is held.
[[nodiscard]] Admission Admit(const JudgedLog& _log, std::span<const ChainItem> _chain, const SignedItem& _item) noexcept;

} // namespace Neuron::Rules
