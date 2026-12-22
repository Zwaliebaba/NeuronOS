// Fuzz/IpcFuzz/IpcFuzz.cpp
//
// The fuzz target of the IPC's connection (ADR-044; ADR-022): libFuzzer writes a script of what happens to one end,
// and this checks what the connection promises whatever the other end sends. The other end may be an instance whose
// process has been taken over, and this end is the runtime, which holds the content keys (Design/Platform.md).
//
// A script is steps, each a byte that says which and then its arguments, little-endian: bytes that arrive as they
// are, a well-formed frame made of a few small numbers, so that the script gets past the reader, and everything the
// process itself can ask for. What is promised: a frame that is read is written back as the same bytes; the calls
// handed over and not answered stay inside the window; every call made ends exactly once; and what is sent is a frame
// the reader takes. Anything else stops the process, and libFuzzer keeps the script that did it.
#include "pch.h"
#include "CoreLibrary/ByteReader.h"
#include "Ipc/CallEvent.h"
#include "Ipc/Connection.h"
#include "Ipc/Frame.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::IpcFuzz
{
namespace
{

// Small enough that a script reaches each bound, and large enough for a record of several frames.
constexpr Ipc::Window WINDOW{.callCountMax = 4, .callBytesMax = 200000, .answerBytesMax = 200000};

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

enum class Step : std::uint8_t
{
  ReceiveBytes,
  ReceiveFrame,
  Call,
  Cancel,
  Answer,
  Refuse,
  Send,
  PassTime
};

constexpr std::uint8_t STEP_COUNT = 8;

/// The process around the connection: what it knows it asked for, and what it was handed.
class Script
{
public:
  explicit Script(std::span<const std::uint8_t> _bytes) noexcept
    : m_reader(_bytes)
  {
  }

  void Run()
  {
    while (m_reader.RemainingBytes() > 0)
    {
      RunStep(static_cast<Step>(Number8() % STEP_COUNT));
      TakeEvents();
    }
    m_connection.Close(Ipc::CloseReason::ClosedHere);
    TakeEvents();
    Require(m_made.empty());
    Require(m_isClosed);
  }

private:
  /// A script that ends in the middle of a step goes on in zeros.
  [[nodiscard]] std::uint8_t Number8() noexcept
  {
    std::uint8_t value = 0;
    static_cast<void>(m_reader.ReadU8(value));
    return value;
  }

  [[nodiscard]] std::uint16_t Number16() noexcept
  {
    std::uint16_t value = 0;
    static_cast<void>(m_reader.ReadU16(value));
    return value;
  }

  /// Up to about 260,000, which is past the window.
  [[nodiscard]] std::uint32_t Size() noexcept
  {
    return std::uint32_t{Number16()} * 4u;
  }

  void RunStep(Step _step)
  {
    switch (_step)
    {
    case Step::ReceiveBytes:
    {
      std::span<const std::uint8_t> bytes;
      static_cast<void>(m_reader.ReadBytes(std::min<std::size_t>(Number16(), m_reader.RemainingBytes()), bytes));
      Receive(bytes);
      break;
    }
    case Step::ReceiveFrame:
      ReceiveMadeFrame();
      break;
    case Step::Call:
      MakeCall();
      break;
    case Step::Cancel:
      m_connection.Cancel(Ipc::OutgoingCallId{Number8()});
      break;
    case Step::Answer:
      if (!m_inHand.empty())
      {
        // Refused if it is above the room its caller left, and then the call waits on.
        if (m_connection.Answer(Ipc::IncomingCallId{m_inHand.begin()->first}, std::vector<std::uint8_t>(Size())))
        {
          m_inHand.erase(m_inHand.begin());
        }
      }
      break;
    case Step::Refuse:
      if (!m_inHand.empty())
      {
        Require(m_connection.Refuse(Ipc::IncomingCallId{m_inHand.begin()->first}).has_value());
        m_inHand.erase(m_inHand.begin());
      }
      break;
    case Step::Send:
      SendFrame();
      break;
    case Step::PassTime:
      m_nowNanoseconds += Number8();
      m_connection.PassTime(m_nowNanoseconds);
      break;
    }
  }

  void Receive(std::span<const std::uint8_t> _bytes)
  {
    const std::optional<Ipc::Frame> frame = Ipc::ReadFrame(_bytes);
    if (frame)
    {
      Ipc::WriteFrame(*frame, m_written);
      Require(std::ranges::equal(m_written, _bytes));
    }
    m_connection.Receive(_bytes, m_nowNanoseconds);
  }

  void ReceiveMadeFrame()
  {
    const std::uint8_t kind = Number8();
    const std::uint64_t callNumber = Number8();
    const std::uint32_t recordBytes = Size();
    Ipc::Frame frame;
    switch (kind % 7)
    {
    case 0:
      frame = Ipc::OpenFrame{.window = {.callCountMax = Number8(), .callBytesMax = Size(), .answerBytesMax = Size()}};
      break;
    case 1:
      frame = Ipc::CallFirstFrame{.callNumber = callNumber,
                                  .remainingNanoseconds = Number8(),
                                  .recordBytes = recordBytes,
                                  .answerBytesMax = Size(),
                                  .piece = Piece(Ipc::PieceBytes(recordBytes, Ipc::CALL_FIRST_HEADER_BYTES))};
      m_leftBytes[callNumber] = recordBytes - Ipc::PieceBytes(recordBytes, Ipc::CALL_FIRST_HEADER_BYTES);
      break;
    case 2:
    {
      std::size_t& left = m_leftBytes[callNumber];
      const std::size_t pieceBytes = Ipc::PieceBytes(left, Ipc::MORE_HEADER_BYTES);
      left -= pieceBytes;
      frame = Ipc::CallMoreFrame{.callNumber = callNumber, .piece = Piece(pieceBytes)};
      break;
    }
    case 3:
      frame = Ipc::AnswerFirstFrame{
        .callNumber = callNumber, .recordBytes = recordBytes, .piece = Piece(Ipc::PieceBytes(recordBytes, Ipc::ANSWER_FIRST_HEADER_BYTES))};
      break;
    case 4:
      frame = Ipc::AnswerMoreFrame{.callNumber = callNumber, .piece = Piece(Ipc::PieceBytes(recordBytes, Ipc::MORE_HEADER_BYTES))};
      break;
    case 5:
      frame = Ipc::NotStartedFrame{.callNumber = callNumber};
      break;
    default:
      frame = Ipc::CancelFrame{.callNumber = callNumber};
      break;
    }
    std::vector<std::uint8_t> bytes;
    Ipc::WriteFrame(frame, bytes);
    Receive(bytes);
  }

  [[nodiscard]] std::span<const std::uint8_t> Piece(std::size_t _pieceBytes) const noexcept
  {
    return std::span<const std::uint8_t>(m_zeros).first(_pieceBytes);
  }

  void MakeCall()
  {
    const std::uint32_t recordBytes = Size();
    const std::uint32_t answerBytesMax = Size();
    const std::uint8_t wait = Number8();
    const std::uint64_t deadline = wait == 0 ? Ipc::NO_DEADLINE : m_nowNanoseconds + wait;
    const auto call = m_connection.Call(std::vector<std::uint8_t>(recordBytes), answerBytesMax, deadline);
    if (call)
    {
      Require(m_made.emplace(static_cast<std::uint64_t>(*call), answerBytesMax).second);
    }
  }

  void SendFrame()
  {
    const std::span<const std::uint8_t> frame = m_connection.FrameToSend(m_nowNanoseconds);
    if (!frame.empty())
    {
      Require(Ipc::ReadFrame(frame).has_value());
      m_connection.FrameSent();
    }
  }

  void TakeEvents()
  {
    while (const std::optional<Ipc::CallEvent> event = m_connection.NextEvent())
    {
      Require(!m_isClosed);
      if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        Require(m_inHand.emplace(static_cast<std::uint64_t>(arrived->call), arrived->record.size()).second);
      }
      else if (const auto* cancel = std::get_if<Ipc::CancelAsked>(&*event))
      {
        // Asked once, of a call that arrived; it may have been answered since the event was raised.
        Require(m_canceled.insert(static_cast<std::uint64_t>(cancel->call)).second);
      }
      else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
      {
        const auto found = m_made.find(static_cast<std::uint64_t>(answer->call));
        Require(found != m_made.end() && answer->record.size() <= found->second);
        m_made.erase(found);
      }
      else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
      {
        Require(m_made.erase(static_cast<std::uint64_t>(ended->call)) == 1);
      }
      else if (std::holds_alternative<Ipc::ConnectionClosed>(*event))
      {
        // Every call had ended before this, and nobody is left to answer.
        Require(m_made.empty());
        m_isClosed = true;
        m_inHand.clear();
      }
    }
    Require(m_isClosed == m_connection.IsClosed());
    std::uint64_t inHandBytes = 0;
    for (const auto& [callNumber, recordBytes] : m_inHand)
    {
      inHandBytes += recordBytes;
    }
    Require(m_inHand.size() <= WINDOW.callCountMax && inHandBytes <= WINDOW.callBytesMax);
  }

  CoreLibrary::ByteReader m_reader;
  Ipc::Connection m_connection{WINDOW};
  std::uint64_t m_nowNanoseconds = 0;
  std::map<std::uint64_t, std::uint32_t> m_made;    // the calls made and not ended, with the room for each answer
  std::map<std::uint64_t, std::size_t> m_inHand;    // the calls handed over and not answered, with their sizes
  std::set<std::uint64_t> m_canceled;               // the calls the other end asked to cancel
  std::map<std::uint64_t, std::size_t> m_leftBytes; // what a made call has still to send
  std::vector<std::uint8_t> m_written;
  std::vector<std::uint8_t> m_zeros = std::vector<std::uint8_t>(Ipc::FRAME_BYTES_MAX);
  bool m_isClosed = false;
};

} // namespace
} // namespace Neuron::IpcFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  Neuron::IpcFuzz::Script script(std::span<const std::uint8_t>(_data, _size));
  script.Run();
  return 0;
}
