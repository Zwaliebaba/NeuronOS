// Platform/Identifiers.h
//
// The numbers by which a process names what its port gave it (ADR-025). Each is the port's own number, private to the
// process that holds it: never a platform's handle value, and never given twice in one process's life, so a number
// kept after its thing was closed names nothing rather than something else. A call that names a number this port did
// not give, or one already closed, fails Invalid.
#pragma once

#include <cstdint>

namespace Neuron::Platform
{

enum class ChannelId : std::uint32_t
{
};

enum class ProcessId : std::uint32_t
{
};

enum class RegionId : std::uint32_t
{
};

enum class SocketId : std::uint32_t
{
};

enum class StoreId : std::uint32_t
{
};

enum class WindowId : std::uint32_t
{
};

/// Where a record is in its store, for reading it back. It stays the record's for as long as the store exists, also when
/// the store is opened again, and says nothing about any other store. Its value means nothing above the port.
enum class RecordPlace : std::uint64_t
{
};

} // namespace Neuron::Platform
