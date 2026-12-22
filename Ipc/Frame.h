// Ipc/Frame.h
//
// The frames NeuronCore's processes send each other: what one message of a port's channel holds (ADR-044). A call and
// its answer are records, whose bytes Encoding defines and nothing here reads. A record goes in pieces, one to a
// frame, so that a large one neither passes a channel's largest message nor holds up a small one behind it.
//
// Every number is little-endian and nothing is padded (AGENTS.md R21). A frame is read as strictly as if a stranger
// had sent it: an instance's process may have been taken over, and the runtime reads what it sends
// (Design/Platform.md, "Confinement").
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Ipc
{

/// The version of these frames, which the first frame each end sends states. The two ends are of one installation, so
/// there is nothing to agree on: an end of another version is not talked to.
inline constexpr std::uint32_t FRAME_VERSION = 1;

/// The most a frame takes, header included. It is what a port's channel moves without growing a buffer (ADR-025).
inline constexpr std::size_t FRAME_BYTES_MAX = std::size_t{64} << 10u;

/// The largest record, whatever window its receiver states.
inline constexpr std::uint32_t RECORD_BYTES_MAX = std::uint32_t{16} << 20u;

/// The largest window an end may state (AGENTS.md R16).
inline constexpr std::uint32_t WINDOW_CALL_COUNT_MAX = 1024;
inline constexpr std::uint64_t WINDOW_BYTES_MAX = std::uint64_t{64} << 20u;

/// A deadline, or time left, that is none: for a call that waits on nothing outside this machine (AGENTS.md R20).
inline constexpr std::uint64_t NO_DEADLINE = ~std::uint64_t{0};

/// What an end takes on at once for the other: how many calls it has not answered yet, how many bytes their records
/// have together, and how many bytes their answers may have together.
struct Window
{
  std::uint32_t callCountMax = 0;
  std::uint64_t callBytesMax = 0;
  std::uint64_t answerBytesMax = 0;

  friend bool operator==(const Window&, const Window&) = default;
};

/// The number at the head of each frame. Zero is never a kind.
enum class FrameKind : std::uint32_t
{
  Open = 1,
  CallFirst = 2,
  CallMore = 3,
  AnswerFirst = 4,
  AnswerMore = 5,
  NotStarted = 6,
  Cancel = 7
};

/// The first frame from each end, sent once and before any other.
struct OpenFrame
{
  Window window;
};

/// A call begins: the first piece of its record. The time left is counted from when this frame is sent.
struct CallFirstFrame
{
  std::uint64_t callNumber = 0;
  std::uint64_t remainingNanoseconds = 0;
  std::uint32_t recordBytes = 0;
  std::uint32_t answerBytesMax = 0;
  std::span<const std::uint8_t> piece;
};

struct CallMoreFrame
{
  std::uint64_t callNumber = 0;
  std::span<const std::uint8_t> piece;
};

/// An answer begins, to the call of this number that the other end made.
struct AnswerFirstFrame
{
  std::uint64_t callNumber = 0;
  std::uint32_t recordBytes = 0;
  std::span<const std::uint8_t> piece;
};

struct AnswerMoreFrame
{
  std::uint64_t callNumber = 0;
  std::span<const std::uint8_t> piece;
};

/// The answer to a call whose work was never started, and never will be.
struct NotStartedFrame
{
  std::uint64_t callNumber = 0;
};

/// The caller no longer wants the call. The call is still answered.
struct CancelFrame
{
  std::uint64_t callNumber = 0;
};

using Frame = std::variant<OpenFrame, CallFirstFrame, CallMoreFrame, AnswerFirstFrame, AnswerMoreFrame, NotStartedFrame, CancelFrame>;

/// What a frame has before its piece: the kind and the call's number, and in a first one what follows them.
inline constexpr std::size_t CALL_FIRST_HEADER_BYTES = 28;
inline constexpr std::size_t ANSWER_FIRST_HEADER_BYTES = 16;
inline constexpr std::size_t MORE_HEADER_BYTES = 12;

/// The bytes of a record that go in a frame with this header when this many are left. Every frame but a record's last
/// is full, so a record is cut in one way only.
[[nodiscard]] constexpr std::size_t PieceBytes(std::size_t _leftBytes, std::size_t _headerBytes) noexcept
{
  const std::size_t roomBytes = FRAME_BYTES_MAX - _headerBytes;
  return _leftBytes < roomBytes ? _leftBytes : roomBytes;
}

/// The frame these bytes are, whose piece is a view of them; or nothing if they are none. What can be told from one
/// frame alone is checked: its size, its version, its ceilings, and that a first piece is as long as it must be.
[[nodiscard]] std::optional<Frame> ReadFrame(std::span<const std::uint8_t> _bytes) noexcept;

/// The bytes of a frame, in place of what `_outBytes` held.
void WriteFrame(const Frame& _frame, std::vector<std::uint8_t>& _outBytes) noexcept;

} // namespace Neuron::Ipc
