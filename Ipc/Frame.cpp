// Ipc/Frame.cpp
#include "pch.h"
#include "Ipc/Frame.h"
#include "CoreLibrary/ByteReader.h"
#include "CoreLibrary/ByteWriter.h"

namespace Neuron::Ipc
{

namespace
{

[[nodiscard]] std::span<const std::uint8_t> TakeRest(CoreLibrary::ByteReader& _reader) noexcept
{
  std::span<const std::uint8_t> rest;
  // Asking for exactly what is left can't fail.
  static_cast<void>(_reader.ReadBytes(_reader.RemainingBytes(), rest));
  return rest;
}

/// A call's number, which counts from 1.
[[nodiscard]] bool ReadCallNumber(CoreLibrary::ByteReader& _reader, std::uint64_t& _outNumber) noexcept
{
  return _reader.ReadU64(_outNumber) && _outNumber != 0;
}

[[nodiscard]] std::optional<Frame> ReadOpen(CoreLibrary::ByteReader& _reader) noexcept
{
  std::uint32_t version = 0;
  Window window;
  if (!_reader.ReadU32(version) || version != FRAME_VERSION || !_reader.ReadU32(window.callCountMax) ||
      !_reader.ReadU64(window.callBytesMax) || !_reader.ReadU64(window.answerBytesMax) || _reader.RemainingBytes() != 0)
  {
    return std::nullopt;
  }
  if (window.callCountMax > WINDOW_CALL_COUNT_MAX || window.callBytesMax > WINDOW_BYTES_MAX || window.answerBytesMax > WINDOW_BYTES_MAX)
  {
    return std::nullopt;
  }
  return OpenFrame{.window = window};
}

[[nodiscard]] std::optional<Frame> ReadCallFirst(CoreLibrary::ByteReader& _reader) noexcept
{
  CallFirstFrame frame;
  if (!ReadCallNumber(_reader, frame.callNumber) || !_reader.ReadU64(frame.remainingNanoseconds) || !_reader.ReadU32(frame.recordBytes) ||
      !_reader.ReadU32(frame.answerBytesMax))
  {
    return std::nullopt;
  }
  frame.piece = TakeRest(_reader);
  if (frame.recordBytes > RECORD_BYTES_MAX || frame.answerBytesMax > RECORD_BYTES_MAX ||
      frame.piece.size() != PieceBytes(frame.recordBytes, CALL_FIRST_HEADER_BYTES))
  {
    return std::nullopt;
  }
  return frame;
}

[[nodiscard]] std::optional<Frame> ReadAnswerFirst(CoreLibrary::ByteReader& _reader) noexcept
{
  AnswerFirstFrame frame;
  if (!ReadCallNumber(_reader, frame.callNumber) || !_reader.ReadU32(frame.recordBytes))
  {
    return std::nullopt;
  }
  frame.piece = TakeRest(_reader);
  if (frame.recordBytes > RECORD_BYTES_MAX || frame.piece.size() != PieceBytes(frame.recordBytes, ANSWER_FIRST_HEADER_BYTES))
  {
    return std::nullopt;
  }
  return frame;
}

/// A later piece is never empty: a record that has ended sends no more.
template <typename MoreFrame> [[nodiscard]] std::optional<Frame> ReadMore(CoreLibrary::ByteReader& _reader) noexcept
{
  MoreFrame frame;
  if (!ReadCallNumber(_reader, frame.callNumber) || _reader.RemainingBytes() == 0)
  {
    return std::nullopt;
  }
  frame.piece = TakeRest(_reader);
  return frame;
}

template <typename NumberFrame> [[nodiscard]] std::optional<Frame> ReadNumberOnly(CoreLibrary::ByteReader& _reader) noexcept
{
  NumberFrame frame;
  if (!ReadCallNumber(_reader, frame.callNumber) || _reader.RemainingBytes() != 0)
  {
    return std::nullopt;
  }
  return frame;
}

void WriteHead(CoreLibrary::ByteWriter& _writer, FrameKind _kind, std::uint64_t _callNumber) noexcept
{
  _writer.WriteU32(static_cast<std::uint32_t>(_kind));
  _writer.WriteU64(_callNumber);
}

} // namespace

std::optional<Frame> ReadFrame(std::span<const std::uint8_t> _bytes) noexcept
{
  CoreLibrary::ByteReader reader(_bytes);
  std::uint32_t kind = 0;
  if (_bytes.size() > FRAME_BYTES_MAX || !reader.ReadU32(kind))
  {
    return std::nullopt;
  }
  switch (static_cast<FrameKind>(kind))
  {
  case FrameKind::Open:
    return ReadOpen(reader);
  case FrameKind::CallFirst:
    return ReadCallFirst(reader);
  case FrameKind::CallMore:
    return ReadMore<CallMoreFrame>(reader);
  case FrameKind::AnswerFirst:
    return ReadAnswerFirst(reader);
  case FrameKind::AnswerMore:
    return ReadMore<AnswerMoreFrame>(reader);
  case FrameKind::NotStarted:
    return ReadNumberOnly<NotStartedFrame>(reader);
  case FrameKind::Cancel:
    return ReadNumberOnly<CancelFrame>(reader);
  }
  return std::nullopt;
}

void WriteFrame(const Frame& _frame, std::vector<std::uint8_t>& _outBytes) noexcept
{
  CoreLibrary::ByteWriter writer(FRAME_BYTES_MAX);
  if (const auto* open = std::get_if<OpenFrame>(&_frame))
  {
    writer.WriteU32(static_cast<std::uint32_t>(FrameKind::Open));
    writer.WriteU32(FRAME_VERSION);
    writer.WriteU32(open->window.callCountMax);
    writer.WriteU64(open->window.callBytesMax);
    writer.WriteU64(open->window.answerBytesMax);
  }
  else if (const auto* callFirst = std::get_if<CallFirstFrame>(&_frame))
  {
    WriteHead(writer, FrameKind::CallFirst, callFirst->callNumber);
    writer.WriteU64(callFirst->remainingNanoseconds);
    writer.WriteU32(callFirst->recordBytes);
    writer.WriteU32(callFirst->answerBytesMax);
    writer.WriteBytes(callFirst->piece);
  }
  else if (const auto* callMore = std::get_if<CallMoreFrame>(&_frame))
  {
    WriteHead(writer, FrameKind::CallMore, callMore->callNumber);
    writer.WriteBytes(callMore->piece);
  }
  else if (const auto* answerFirst = std::get_if<AnswerFirstFrame>(&_frame))
  {
    WriteHead(writer, FrameKind::AnswerFirst, answerFirst->callNumber);
    writer.WriteU32(answerFirst->recordBytes);
    writer.WriteBytes(answerFirst->piece);
  }
  else if (const auto* answerMore = std::get_if<AnswerMoreFrame>(&_frame))
  {
    WriteHead(writer, FrameKind::AnswerMore, answerMore->callNumber);
    writer.WriteBytes(answerMore->piece);
  }
  else if (const auto* notStarted = std::get_if<NotStartedFrame>(&_frame))
  {
    WriteHead(writer, FrameKind::NotStarted, notStarted->callNumber);
  }
  else if (const auto* cancel = std::get_if<CancelFrame>(&_frame))
  {
    WriteHead(writer, FrameKind::Cancel, cancel->callNumber);
  }
  _outBytes = writer.TakeBytes();
}

} // namespace Neuron::Ipc
