// Platform/Event.h
//
// What a process learns from its port, one event at a time, from Wait (ADR-025). A service never waits inside the
// port (Design/Platform.md, "The platform contract"): a call that cannot finish at once returns, and its completion
// arrives here later. Bytes an event carries are the port's, and stay valid until the next call of Wait.
#pragma once

#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Platform/UdpAddress.h"

#include <cstdint>
#include <span>
#include <variant>

namespace Neuron::Platform
{

/// The deadline passed with nothing else to report.
struct TimedOut
{
};

/// The platform asked this process to stop: the console was closed, the person interrupted it, the machine is
/// shutting down. The process is to end by itself, soon: one that does not is ended all the same, on Windows after
/// about five seconds unless it was only interrupted.
struct StopAsked
{
};

/// One whole message, as its sender sent it.
struct MessageArrived
{
  ChannelId channel;
  std::span<const std::uint8_t> bytes;
};

/// A channel that answered Full has room again.
struct ChannelWritable
{
  ChannelId channel;
};

/// The other end closed, or its process ended. Nothing more arrives on the channel, and it is to be closed.
struct ChannelClosed
{
  ChannelId channel;
};

/// A channel the launcher handed to this process after it started, with the number the launcher chose to say which
/// it is. Only a process granted receivesChannels sees one.
struct ChannelHandedIn
{
  ChannelId channel;
  std::uint64_t label;
};

/// The console that answered Full has room again.
struct ConsoleWritable
{
};

/// One whole datagram. A datagram longer than UDP_DATAGRAM_BYTES_MAX is dropped by the port, never cut short.
struct DatagramArrived
{
  SocketId socket;
  UdpAddress from;
  std::span<const std::uint8_t> bytes;
};

/// A socket that answered Full has room again for a datagram of any size.
struct SocketWritable
{
  SocketId socket;
};

/// One record of a store being opened, in the order it was appended.
struct RecordRead
{
  StoreId store;
  std::span<const std::uint8_t> bytes;
};

/// A store has been read to its end, every record of it has arrived as RecordRead, and it takes appends. Every one of
/// those records is durable, whether or not it was before: until this event, one that was read may still be lost. If
/// the store's end was torn by a crash, that much was cut off and is gone.
struct StoreOpened
{
  StoreId store;
  std::uint64_t recordCount;
  std::uint64_t cutBytes;
};

/// The records of a store up to this count are durable: whole after a crash, and never absent.
struct StoreDurable
{
  StoreId store;
  std::uint64_t recordCount;
};

/// A store that answered Full has room again.
struct StoreWritable
{
  StoreId store;
};

/// A store failed, or could not be opened. It is closed, as if this process had crashed, and what is durable is what it was; the store is
/// opened again to go on (Design/Platform.md, "The platform contract").
struct StoreFailed
{
  StoreId store;
  PortFault fault;
};

/// A process this process started has ended, with the low 32 bits of its exit status.
struct ProcessEnded
{
  ProcessId process;
  std::uint32_t exitStatus;
};

using Event =
  std::variant<TimedOut, StopAsked, MessageArrived, ChannelWritable, ChannelClosed, ChannelHandedIn, ConsoleWritable, DatagramArrived,
               SocketWritable, RecordRead, StoreOpened, StoreDurable, StoreWritable, StoreFailed, ProcessEnded>;

} // namespace Neuron::Platform
