// Tools/ShortDayStore/ShortDays.h
//
// How long a day is to the store of the run with short days (Design/Demonstrator.md). Everything else is the product's
// rule: old versions go after 90 days, which take four and a half minutes here.
#pragma once

#include "ObjectStoreCore/DayCount.h"

namespace Neuron::ShortDayStore
{

inline constexpr ObjectStoreCore::DayCountRule SHORT_DAYS{.dayNanoseconds = 3'000'000'000};

} // namespace Neuron::ShortDayStore
