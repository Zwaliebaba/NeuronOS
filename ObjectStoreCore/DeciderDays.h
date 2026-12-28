// ObjectStoreCore/DeciderDays.h
//
// What the device that decides an object knows of how long versions of it stood (ADR-130). Its answer to other devices,
// what it lets go itself and what the commit judge takes from it all go by this one function.
#pragma once

#include "Crypto/Hash256.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Sync/SyncMessage.h"

#include <cstdint>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// For each write of an object, in their order, whether it stood for the period on this device, `_self`, as far as
/// that is known here. It goes only by days that were noted when the store took a write from this device's own broker
/// (HeldVersionNotes::writtenDay). A day that a look noted, or one for a write that came by sync, is later than the day
/// it happened: also for this device's own writes, where it came back from a backup or was set up anew. A version that
/// is kept for having stood long, which the head this store first found is, stood long. Everything else is not known, a
/// head too, and every version where this device is not the object's decider.
///
/// A version that has no such day was the value no earlier than the day of the nearest write before it, and no later
/// than the earliest day of a write after it. Where less than the period lies between those two it did not stand
/// long. That holds only along writes that are all this device's own, and never says that one stood long. One pass down
/// the writes and one up.
[[nodiscard]] std::vector<Sync::Stood> StoodOnDecider(const StoreIndex& _index, const HeldObject& _object, const Crypto::Hash256& _self,
                                                      std::uint64_t _periodDays);

} // namespace Neuron::ObjectStoreCore
