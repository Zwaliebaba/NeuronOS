// Platform/Port.cpp
#include "pch.h"

#include "Platform/Port.h"

namespace Neuron::Platform
{

// Defined here so that the contract's headers are compiled and checked with the project, ahead of its first port.
Port::~Port() = default;

static_assert(IsIpv4(Ipv4Address({127, 0, 0, 1}, 1)));
static_assert(!IsIpv4(UdpAddress{}));
static_assert(CHANNEL_MESSAGE_BYTES_MAX <= CHANNEL_BYTES_IN_FLIGHT_MAX);
static_assert(UDP_DATAGRAM_BYTES_MAX <= UDP_BYTES_IN_FLIGHT_MAX);
static_assert(STORE_RECORD_BYTES_MAX <= STORE_BYTES_IN_FLIGHT_MAX);
static_assert(CONSOLE_LINE_BYTES_MAX <= CONSOLE_BYTES_IN_FLIGHT_MAX);

} // namespace Neuron::Platform
