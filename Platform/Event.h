// Platform/Event.h
//
// What a process learns from its port, one event at a time, from Wait (ADR-025). A service never waits inside the
// port (Design/Platform.md, "The platform contract"): a call that cannot finish at once returns, and its completion
// arrives here later. Bytes an event carries are the port's, and stay valid until the next call of Wait.
#pragma once

#include "Platform/Identifiers.h"
#include "Platform/Input.h"
#include "Platform/PortFault.h"
#include "Platform/SecurityKey.h"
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

/// One record of a store. While the store is being opened every record of it arrives, in the order they were appended;
/// after StoreOpened, one for each that ReadRecord asked for, in the order it was asked.
struct RecordRead
{
  StoreId store;
  std::span<const std::uint8_t> bytes;
  RecordPlace place;
};

/// A record that ReadRecord asked for can't be given: Damaged if it is not whole, or Failed if the platform could not
/// read it. The store stays open. A damaged one will not open again once it is closed.
struct RecordRefused
{
  StoreId store;
  RecordPlace place;
  PortFault fault;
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

/// A store that RemoveStore named is gone, and stays gone whatever happens next. Its number names nothing any more.
struct StoreRemoved
{
  StoreId store;
};

/// A store failed, or could not be opened or removed. It is closed, as if this process had crashed, and what is durable
/// is what it was; the store is opened again to go on (Design/Platform.md, "The platform contract"). Damaged is the exception: a record that was
/// durable is not whole, or the store is not one this build can read. Nothing in it was changed, it will not open until a
/// person has replaced or removed it, and trying again is of no use.
struct StoreFailed
{
  StoreId store;
  PortFault fault;
};

/// How a window is now. It is the first thing said of a window, and said again whenever any of it changed. The size is of
/// what can be drawn on, in the display's own pixels, within the bounds of a frame, and 0 at times. The dots per inch say
/// how large the person wants things to be, where 96 is a size of one: they are the platform's number, and may be any.
struct WindowChanged
{
  WindowId window;
  std::uint32_t widthPixels;
  std::uint32_t heightPixels;
  std::uint32_t dotsPerInch;
  bool isVisible; // false while it is minimized: frames are taken, and nobody sees them
  bool hasFocus;  // what is typed goes to it
};

/// The person asked to close the window. It stays until CloseWindow.
struct WindowCloseAsked
{
  WindowId window;
};

/// The frame ShowFrame was given is the window's, and the next one can be given. It does not say that a display has
/// shown it.
struct FrameShown
{
  WindowId window;
};

/// A window could not be opened, or the platform took it away. It is closed.
struct WindowFailed
{
  WindowId window;
  PortFault fault;
};

/// A key went down or came up, or repeats because it is held. The modifiers are those held after it.
struct KeyChanged
{
  WindowId window;
  Key key;
  bool isDown;
  bool isRepeated;
  Modifiers modifiers;
};

/// One character of text the person entered, whichever keys it took: a Unicode scalar value, never a control character.
/// The keys are said as KeyChanged besides, so a program takes text from here and commands from there.
struct TextEntered
{
  WindowId window;
  char32_t character;
};

/// The pointer moved, or a button went down or came up. The place is in pixels from the window's top left, and lies
/// outside the window while a button is held and the pointer has left it.
struct PointerChanged
{
  WindowId window;
  PointerAction action;
  PointerButton button;
  std::int32_t x;
  std::int32_t y;
  Modifiers modifiers;
};

/// The wheel turned, in 120ths of a notch: how far to the right and how far down the person wants to see.
struct WheelTurned
{
  WindowId window;
  std::int32_t right;
  std::int32_t down;
  std::int32_t x;
  std::int32_t y;
  Modifiers modifiers;
};

/// What was held down no longer counts, and will not come up: the window lost the person's attention, or its process did
/// not keep up and input was dropped. Whatever a press began is to be given up and not finished.
struct InputLost
{
  WindowId window;
};

/// The question to a security key has ended. What the key said comes with Answered alone: always its authenticator data, and
/// for a signature the ID of the credential and the signature besides, with the secret where one was asked for.
struct SecurityKeyAnswered
{
  SecurityKeyOutcome outcome;
  std::span<const std::uint8_t> credential{};
  std::span<const std::uint8_t> authenticatorData{};
  std::span<const std::uint8_t> signature{}; // in DER
  std::span<const std::uint8_t> secret{};
};

/// A process this process started has ended, with the low 32 bits of its exit status.
struct ProcessEnded
{
  ProcessId process;
  std::uint32_t exitStatus;
};

using Event = std::variant<TimedOut, StopAsked, MessageArrived, ChannelWritable, ChannelClosed, ChannelHandedIn, ConsoleWritable,
                           DatagramArrived, SocketWritable, RecordRead, StoreOpened, StoreDurable, StoreWritable, StoreFailed, ProcessEnded,
                           RecordRefused, StoreRemoved, WindowChanged, WindowCloseAsked, FrameShown, WindowFailed, KeyChanged, TextEntered,
                           PointerChanged, WheelTurned, InputLost, SecurityKeyAnswered>;

} // namespace Neuron::Platform
