// ObjectStoreCore/DeciderDays.cpp
#include "pch.h"
#include "ObjectStoreCore/DeciderDays.h"

#include <cstddef>
#include <optional>
#include <variant>

namespace Neuron::ObjectStoreCore
{

std::vector<Sync::Stood> StoodOnDecider(const StoreIndex& _index, const HeldObject& _object, const Crypto::Hash256& _self,
                                        std::uint64_t _periodDays)
{
  std::vector<Sync::Stood> stood(_object.writes.size(), Sync::Stood::NotKnown);
  const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&_object.creation.mode);
  if (decided == nullptr || decided->device != _self || !_object.creation.isEachVersionWhole || _index.IsCacheStore())
  {
    return stood;
  }
  // A day and the place in this device's chain of the write it was noted for. The chain says which of two writes this
  // device signed first, whatever order they came here in.
  struct Written
  {
    std::uint64_t day = 0;
    std::uint64_t number = 0;
  };
  struct Days
  {
    bool isOwn = false;
    bool isKept = false;           // noted as having stood long here
    std::uint64_t number = 0;      // its place in this device's chain
    std::optional<Written> since;  // the day it was written on
    std::optional<Written> before; // that of the nearest write before it, along this device's own writes
  };
  // Down the writes: what came before each.
  std::vector<Days> days(_object.writes.size());
  std::optional<Written> before;
  for (std::size_t place = 0; place != _object.writes.size(); ++place)
  {
    const HeldChange* change = _index.FindChange(_object.writes[place]);
    const HeldVersionNotes* noted = _index.FindVersionNotes(_object.writes[place]);
    Days& here = days[place];
    here.isOwn = change != nullptr && change->device == _self;
    here.isKept = noted != nullptr && noted->hasStoodLong;
    here.number = change == nullptr ? 0 : change->number;
    if (here.isOwn && noted != nullptr && noted->writtenDay)
    {
      here.since = Written{.day = *noted->writtenDay, .number = here.number};
    }
    here.before = before;
    before = !here.isOwn ? std::nullopt : here.since ? here.since : before;
  }
  // And up from the last one, with the earliest day on which a later write of this device's own was written. A write
  // of another device ends the stretch: nothing below it is answered by a day from above it.
  std::optional<Written> later;
  for (std::size_t place = _object.writes.size(); place != 0; --place)
  {
    const Days& here = days[place - 1];
    if (here.isOwn && !_object.heads.contains(_object.writes[place - 1]))
    {
      // It was signed after the write its first day is taken from and before the one that was the value on the later
      // day, so it was the value between those two days and on no other.
      const std::optional<Written> from = here.since ? here.since : here.before;
      const bool isBetween = from && later && from->number <= here.number && here.number < later->number && later->day >= from->day;
      if (here.isKept)
      {
        stood[place - 1] = Sync::Stood::Long;
      }
      else if (isBetween && later->day - from->day < _periodDays)
      {
        stood[place - 1] = Sync::Stood::NotLong;
      }
    }
    if (!here.isOwn)
    {
      later.reset();
    }
    else if (here.since && (!later || here.since->day <= later->day))
    {
      later = here.since;
    }
  }
  return stood;
}

} // namespace Neuron::ObjectStoreCore
