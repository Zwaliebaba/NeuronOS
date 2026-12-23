// BrokerCore/StoredKeyEvents.h
//
// Every key event that the store holds, with its signatures, read in parts.
//
// The store hands them over in its own order, a part at a time, and is asked on by a count. It also drops events that
// are spent, and then every later event moves up: whoever asked on by the count alone would miss one and be told that
// it has all. So each part but the first begins with the last event of the part before. Where it does not, something
// was dropped meanwhile, and the reading begins again.
#pragma once

#include "BrokerCore/Neighbor.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Port.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// How often a reading begins again before it gives up.
inline constexpr std::size_t STORED_EVENTS_READINGS_MAX = 4;

using OnStoredKeyEvents = std::function<void(std::optional<std::vector<Encoding::SignedRecord>>&&)>;

/// Reads them all and hands them over once: nothing where the store does not answer, holds more than `_eventsMax`
/// events or `_bytesMax` bytes of them, or kept changing. The port and the store outlive the reading.
void ReadStoredKeyEvents(Platform::Port& _port, Neighbor& _store, std::size_t _eventsMax, std::size_t _bytesMax,
                         OnStoredKeyEvents&& _onRead) noexcept;

} // namespace Neuron::BrokerCore
