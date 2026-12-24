// Encoding/DeviceLockLayouts.h
//
// The numbers of a lock's kind, for the layouts that write one (Encoding/Layout.h): the lock record and the desk where
// a device is unlocked.
#pragma once

#include "Encoding/DeviceLock.h"
#include "Encoding/Layout.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<DeviceLockKind>
{
  static constexpr DeviceLockKind VALUE = DeviceLockKind::StandIn;
};

} // namespace Neuron::Encoding
