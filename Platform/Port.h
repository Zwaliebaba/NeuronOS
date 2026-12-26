// Platform/Port.h
//
// The platform contract: everything NeuronCore's processes need of the operating system underneath, and nothing more
// (Design/Platform.md, "The platform contract"; ADR-025). A port implements it once for one platform, and is the only
// code that touches that platform (AGENTS.md R12). This header names no platform.
//
// One object, made once in a process's main and handed to the code that runs there. Nothing reaches the port through
// a global (AGENTS.md R19). The process is one thread, and calls its port from that thread alone: every call returns at
// once, and whatever takes longer completes later, as an Event from Wait. A port may use threads of its own inside,
// and nothing of them shows.
//
// Every row is here for every process, and confinement decides what a process can use: a call the process was not
// granted fails Denied. The TPM comes with a design of its own.
#pragma once

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Platform/ProcessStart.h"
#include "Platform/SecurityKey.h"
#include "Platform/UdpAddress.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace Neuron::Platform
{

/// The largest message a channel carries, and how much may be sent on one and not yet taken by its other end.
inline constexpr std::size_t CHANNEL_MESSAGE_BYTES_MAX = std::size_t{1} << 20u;
inline constexpr std::size_t CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX = 64;
inline constexpr std::size_t CHANNEL_BYTES_IN_FLIGHT_MAX = std::size_t{4} << 20u;

/// The largest datagram carried, the same over IPv4 and IPv6, and how much may wait to be sent on one socket.
inline constexpr std::size_t UDP_DATAGRAM_BYTES_MAX = 65507;
inline constexpr std::size_t UDP_BYTES_IN_FLIGHT_MAX = std::size_t{1} << 20u;

/// A store is named by 1 to this many ASCII letters and digits, and holds records of at most this size. The last is how
/// much may wait to be written, where each record counts for its bytes and a few more.
inline constexpr std::size_t STORE_NAME_BYTES_MAX = 32;
inline constexpr std::size_t STORE_RECORD_BYTES_MAX = std::size_t{4} << 20u;
inline constexpr std::size_t STORE_BYTES_IN_FLIGHT_MAX = std::size_t{16} << 20u;
/// The records of one store that may be asked for and not yet given. One more is Full, until the next arrives.
inline constexpr std::size_t STORE_READ_COUNT_MAX = 64;
/// The stores one process may have open or be removing at a time. One more is Exhausted.
inline constexpr std::size_t STORE_COUNT_MAX = 16;

/// One line of text, without its end, and how much may wait to be written.
inline constexpr std::size_t CONSOLE_LINE_BYTES_MAX = 4096;
inline constexpr std::size_t CONSOLE_BYTES_IN_FLIGHT_MAX = std::size_t{64} << 10u;

/// The windows a process may have open at a time. One more is Exhausted.
inline constexpr std::size_t WINDOW_COUNT_MAX = 1;
/// A window's title, in UTF-8.
inline constexpr std::size_t WINDOW_TITLE_BYTES_MAX = 256;
/// The longest side of a window and of a frame, the most pixels in one, which is more than 7680 by 4320, and what a pixel
/// takes.
inline constexpr std::uint32_t WINDOW_SIDE_PIXELS_MAX = 16384;
inline constexpr std::uint32_t WINDOW_PIXELS_MAX = std::uint32_t{1} << 25u;
inline constexpr std::size_t PIXEL_BYTES = 4;
/// What a person did at a window that may wait to be taken. Beyond it InputLost says that it was dropped.
inline constexpr std::size_t WINDOW_INPUT_COUNT_MAX = 256;

/// A picture of a whole window, in the caller's memory. Each pixel is four bytes: blue, green, red and one that is not
/// read, with sRGB's values. Rows go from the top down, and pixels from left to right.
/// R8: a public aggregate, so plain fields.
struct Frame
{
  std::span<const std::uint8_t> pixels;
  std::uint32_t widthPixels = 0;
  std::uint32_t heightPixels = 0;
  std::uint64_t rowBytes = 0; // from the start of a row to the start of the next
};

/// R8: a public aggregate, so plain fields.
struct PixelRectangle
{
  std::uint32_t left = 0;
  std::uint32_t top = 0;
  std::uint32_t widthPixels = 0;
  std::uint32_t heightPixels = 0;
};

/// Both ends of a new channel, held by the process that made it until it hands one over.
struct ChannelPair
{
  ChannelId first;
  ChannelId second;
};

/// The platform contract. R2: the concept; the port for a platform is named for it, as WindowsPort.
class Port
{
public:
  virtual ~Port();

  Port(const Port&) = delete;
  Port& operator=(const Port&) = delete;
  Port(Port&&) = delete;
  Port& operator=(Port&&) = delete;

  // ── Waiting ──

  /// The next event, or TimedOut once the monotonic clock reaches the deadline. A deadline already passed still
  /// returns an event that is waiting. Events arrive in the order they happened, as far as one platform can tell.
  [[nodiscard]] virtual Event Wait(std::uint64_t _deadlineNanoseconds) noexcept = 0;

  // ── Time ──

  /// A clock that only moves forward and keeps counting while the machine sleeps: for deadlines, and nothing else.
  /// It starts at an arbitrary point and means nothing across processes or machines.
  [[nodiscard]] virtual std::uint64_t MonotonicNanoseconds() const noexcept = 0;

  /// The wall clock, in nanoseconds since 1970-01-01 00:00 UTC. It can move backwards, and enters replicated logic only
  /// as data (AGENTS.md R21).
  [[nodiscard]] virtual std::int64_t WallClockNanoseconds() const noexcept = 0;

  // ── Randomness ──

  /// Fills the bytes from the platform's own generator, which is the only randomness NeuronCore uses (AGENTS.md R15).
  [[nodiscard]] virtual std::expected<void, PortFault> FillRandom(std::span<std::uint8_t> _bytes) noexcept = 0;

  // ── Memory ──

  /// A region of exactly this size, zero, readable and writable and never executable, which belongs to the caller
  /// until it is released (AGENTS.md R16). The size is the caller's to bound; the port refuses only what the platform
  /// will not give.
  [[nodiscard]] virtual std::expected<RegionId, PortFault> ReserveRegion(std::uint64_t _sizeBytes) noexcept = 0;

  /// The bytes of a region, or none for a number that names no region of this process.
  [[nodiscard]] virtual std::span<std::uint8_t> RegionBytes(RegionId _region) noexcept = 0;

  virtual void ReleaseRegion(RegionId _region) noexcept = 0;

  // ── Start-up ──

  /// The bytes this process was started with. The launcher's are what the person who started it gave, as UTF-8.
  [[nodiscard]] virtual std::span<const std::uint8_t> StartupBytes() const noexcept = 0;

  /// The channels this process was handed when it started, in the order they were handed.
  [[nodiscard]] virtual std::span<const ChannelId> StartupChannels() const noexcept = 0;

  // ── IPC ──

  /// A new channel, both of whose ends this process holds until it hands one to a process it starts.
  [[nodiscard]] virtual std::expected<ChannelPair, PortFault> CreateChannelPair() noexcept = 0;

  /// Sends one message, whole, of at most CHANNEL_MESSAGE_BYTES_MAX. Full if the channel has too much in flight, and
  /// then ChannelWritable says when to try again; Closed if the other end is gone. The bytes are copied.
  [[nodiscard]] virtual std::expected<void, PortFault> Send(ChannelId _channel, std::span<const std::uint8_t> _bytes) noexcept = 0;

  /// Closes an end. Nothing more arrives on it, and what Send already accepted is still sent: the other end sees every
  /// message, and then ChannelClosed.
  virtual void CloseChannel(ChannelId _channel) noexcept = 0;

  /// Hands an end this process holds to a running process it started with receivesChannels, where it arrives as
  /// ChannelHandedIn with the same label, and closes it here. This is how the runtime gets each instance's channel.
  /// Only an end that has not been sent on, nor waited on since it was made, can be handed: Invalid otherwise, and
  /// Invalid for a process that was not started with receivesChannels.
  [[nodiscard]] virtual std::expected<void, PortFault> HandChannel(ChannelId _channel, ProcessId _process,
                                                                   std::uint64_t _label) noexcept = 0;

  // ── Processes ──

  /// Names the installation every process this one starts belongs to: the bytes the person gave the launcher for it,
  /// which only the port reads. Once, before the first StartProcess.
  [[nodiscard]] virtual std::expected<void, PortFault> OpenInstallation(std::span<const std::uint8_t> _installation) noexcept = 0;

  /// Starts a process confined to what the start states, handing it its channels. ProcessEnded says when it ends,
  /// however it ends. A process this one started also ends when this one does. Each channel handed is an end that
  /// has not been sent on, nor waited on since it was made, as for HandChannel; an unknown program is Invalid,
  /// and so is a place that is none or that another process of the program is still in.
  [[nodiscard]] virtual std::expected<ProcessId, PortFault> StartProcess(const ProcessStart& _start) noexcept = 0;

  /// Ends a process this one started, at once and without asking it. ProcessEnded follows.
  virtual void StopProcess(ProcessId _process) noexcept = 0;

  // ── The door ──
  //
  // The one way into an installation from outside it: a channel that this account's programs can find by the installation,
  // and that takes one of them, once (ADR-142). What comes through it is anybody's word.

  /// Makes a door of the installation this process opened, and gives its inner end, which is handed to a process unused.
  /// Whoever has it waits: nothing can be sent on it before somebody came, and nothing says that somebody did but what
  /// they send or that they are gone. The door is there until one program came through it or the end is closed. Denied
  /// where there is something by its name already, whoever made that.
  [[nodiscard]] virtual std::expected<ChannelId, PortFault> OpenDoor() noexcept = 0;

  /// Goes through the door of the installation this process opened, for a program that a person started outside it.
  /// Closed where no door is open or somebody else went through it. Denied where this account may not, or where what is
  /// there is not this account's or is within reach of programs that are trusted less than this one.
  [[nodiscard]] virtual std::expected<ChannelId, PortFault> EnterDoor() noexcept = 0;

  // ── Network ──

  /// A UDP socket bound to the address, over IPv6 and IPv4 at once unless the address is IPv4. Datagrams that arrive
  /// on it come as DatagramArrived.
  [[nodiscard]] virtual std::expected<SocketId, PortFault> OpenUdp(const UdpAddress& _bind) noexcept = 0;

  /// Sends one datagram of at most UDP_DATAGRAM_BYTES_MAX. Full if the socket has too much waiting to be sent, and then
  /// SocketWritable says when to try again. Done means handed to the platform, and promises nothing about delivery: a
  /// socket closed at once may take the datagram with it. The bytes are copied.
  [[nodiscard]] virtual std::expected<void, PortFault> SendDatagram(SocketId _socket, const UdpAddress& _to,
                                                                    std::span<const std::uint8_t> _bytes) noexcept = 0;

  /// Sends one datagram to every machine on the local network that this socket's address is on, at that port number
  /// (ADR-152, "The local network"). A machine hears it only if it has a socket at that port number, and it comes
  /// there as any other DatagramArrived. Which machines a local network holds is the platform's to say, and so is
  /// whether it lets the datagram out: Done promises nothing about who hears it. Over IPv4 only for now, so Failed
  /// on a socket that can't send that. Otherwise as SendDatagram.
  [[nodiscard]] virtual std::expected<void, PortFault> SendToLocalNetwork(SocketId _socket, std::uint16_t _portNumber,
                                                                          std::span<const std::uint8_t> _bytes) noexcept = 0;

  virtual void CloseSocket(SocketId _socket) noexcept = 0;

  // ── Storage ──

  /// Opens one of the installation's byte stores by name, making it empty if there is none. Its records arrive as
  /// RecordRead, then StoreOpened, and only then does it take appends: before that Append and Flush are Invalid. Names
  /// that differ only in case are different stores. A name this process has open already is Invalid; one that another
  /// process has open ends in StoreFailed, and so does one in which a durable record is damaged. A process that was not
  /// granted storage is Denied, and one that belongs to no installation is Invalid.
  [[nodiscard]] virtual std::expected<StoreId, PortFault> OpenStore(std::string_view _name) noexcept = 0;

  /// Appends one record of at most STORE_RECORD_BYTES_MAX, which may be empty. Full if too much is waiting to be
  /// written, and then StoreWritable says when to try again; Closed if the store has failed and StoreFailed is still
  /// to come. An appended record is durable only once StoreDurable has counted it. The bytes are copied. The place is the
  /// one to read the record back by.
  [[nodiscard]] virtual std::expected<RecordPlace, PortFault> Append(StoreId _store, std::span<const std::uint8_t> _bytes) noexcept = 0;

  /// Asks for a record of an open store again, by the place that came with it. RecordRead follows, or RecordRefused. A
  /// record can be read back before it is durable, and reading it says nothing about that. Full if STORE_READ_COUNT_MAX
  /// are being read; Invalid for a place no record of this store can have, and Closed as for Append. A place that is
  /// another store's, or was a record's that a crash took, may give any record or none.
  [[nodiscard]] virtual std::expected<void, PortFault> ReadRecord(StoreId _store, RecordPlace _place) noexcept = 0;

  /// Asks for every record appended so far to be made durable. A StoreDurable that counts them all follows, also when
  /// they already were, or StoreFailed says that they may not be. One StoreDurable may answer several calls.
  [[nodiscard]] virtual std::expected<void, PortFault> Flush(StoreId _store) noexcept = 0;

  /// Closes a store, and nothing more is heard of it. What StoreDurable had not counted may be there when it is opened
  /// again, up to some record and none after it, or may be gone.
  virtual void CloseStore(StoreId _store) noexcept = 0;

  /// Removes a store with every record in it: StoreRemoved follows, or StoreFailed. A store that does not exist is
  /// removed at once. A crash before StoreRemoved leaves the store whole or gone, and if it is gone its space may only be
  /// freed when it is opened or removed again. The name can be used again after StoreRemoved. A name this process has
  /// open is Invalid; one that another process has open ends in StoreFailed. Otherwise the answers are OpenStore's. If the
  /// number is closed first, nothing more is heard of it, and the store is whole or gone.
  [[nodiscard]] virtual std::expected<StoreId, PortFault> RemoveStore(std::string_view _name) noexcept = 0;

  // ── Display and input ──

  /// Opens a window with this title, which is 1 to WINDOW_TITLE_BYTES_MAX of UTF-8 with no control character in it. The
  /// platform chooses its place and size, and draws its frame and title; a program draws everything inside.
  /// WindowChanged follows and then what the person does there, or WindowFailed. A process that was not granted the
  /// display is Denied.
  [[nodiscard]] virtual std::expected<WindowId, PortFault> OpenWindow(std::string_view _title) noexcept = 0;

  /// Shows a frame, whose top left is the window's. The window is black where the frame does not reach. The caller says
  /// which part differs from the last frame it showed, and only that is read, unless the size is another than the last
  /// one's: then the whole frame is. The pixels are copied. Full until FrameShown answers the last frame. Invalid before
  /// WindowChanged came, for a frame of no pixels or beyond the bounds, or for a part outside the frame.
  [[nodiscard]] virtual std::expected<void, PortFault> ShowFrame(WindowId _window, const Frame& _frame,
                                                                 const PixelRectangle& _changed) noexcept = 0;

  /// Closes a window, and nothing more is heard of it.
  virtual void CloseWindow(WindowId _window) noexcept = 0;

  // ── Security keys ──

  /// Asks a security key one thing (ADR-145). The platform asks the person for the PIN and the touch, in a window of its
  /// own. SecurityKeyAnswered follows, whatever comes of it. It may take as long as the person does, so the caller gives up
  /// when it has waited enough. One question at a time: Exhausted while there is one. A process that was not granted
  /// security keys is Denied.
  [[nodiscard]] virtual std::expected<void, PortFault> AskSecurityKey(const SecurityKeyQuestion& _question) noexcept = 0;

  /// Asks the platform to end the question. SecurityKeyAnswered still follows, but the platform may take its time.
  virtual void GiveUpSecurityKey() noexcept = 0;

  // ── Console ──

  /// Writes one line of UTF-8 text, of at most CONSOLE_LINE_BYTES_MAX and with no line break or other control
  /// character in it. Full if too much is waiting to be written, and then ConsoleWritable says when to try again;
  /// Closed if the process has no console or it failed. Output only (Design/ActiveObjects.md).
  [[nodiscard]] virtual std::expected<void, PortFault> WriteLine(std::string_view _text) noexcept = 0;

protected:
  Port() = default;
};

} // namespace Neuron::Platform
