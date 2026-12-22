// Encoding/SessionContent.cpp
#include "pch.h"
#include "Encoding/SessionContent.h"
#include "Encoding/Layout.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{
namespace
{

inline constexpr std::size_t SESSION_GREETING_BYTES_MAX = 2 + Crypto::HASH256_BYTES;

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ArrivedDatagrams>& _arrived) noexcept
{
  _archive.List(_arrived.ranges, 1, ARRIVED_RANGES_MAX,
                [&_archive](auto& _range)
                {
                  _archive.U64(_range.first);
                  _archive.U64(_range.last);
                  _archive.Require(_range.first <= _range.last, EncodingFault::NotInOrder);
                });
  for (std::size_t index = 1; index < _arrived.ranges.size(); ++index)
  {
    // Two ranges that touch would be one, spelled in two ways.
    const std::uint64_t previousLast = _arrived.ranges[index - 1].last;
    const std::uint64_t first = _arrived.ranges[index].first;
    _archive.Require(first > previousLast && first - previousLast > 1, EncodingFault::NotInOrder);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MessageName>& _message) noexcept
{
  _archive.Flag(_message.isAnswer);
  _archive.U64(_message.number);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MessagePiece>& _piece) noexcept
{
  Describe(_archive, _piece.message);
  _archive.U32(_piece.index);
  _archive.U32(_piece.count);
  _archive.Require(_piece.count >= 1 && _piece.count <= MESSAGE_PIECES_MAX && _piece.index < _piece.count, EncodingFault::CountOutOfRange);
  const bool isLast = _piece.index + 1 == _piece.count;
  _archive.Bytes(_piece.bytes, isLast ? 1 : MESSAGE_PIECE_BYTES, MESSAGE_PIECE_BYTES);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Withdrawal>& _withdrawal) noexcept
{
  Describe(_archive, _withdrawal.message);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SessionGreeting>& _greeting) noexcept
{
  DescribeName(_archive, _greeting.device);
}

template <class Archive> void DescribeItems(Archive& _archive, typename Archive::template Field<SessionContent>& _content) noexcept
{
  _archive.List(_content.items, 1, SEALED_CONTENT_BYTES_MAX, [&_archive](auto& _item) { DescribeChoice(_archive, _item); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionContent(const SessionContent& _content) noexcept
{
  LayoutWriter writer(SEALED_CONTENT_BYTES_MAX);
  DescribeItems(writer, _content);
  return writer.Finish();
}

std::expected<SessionContent, EncodingFault> ReadSessionContent(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > SEALED_CONTENT_BYTES_MAX)
  {
    return std::unexpected(EncodingFault::TooLarge);
  }
  LayoutReader reader(_bytes);
  SessionContent content;
  DescribeItems(reader, content);
  const EncodingFault fault = reader.Finish();
  if (fault != EncodingFault::None)
  {
    return std::unexpected(fault);
  }
  return content;
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionGreeting(const SessionGreeting& _greeting) noexcept
{
  return WriteRecord(_greeting, SESSION_GREETING_VERSION, SESSION_GREETING_BYTES_MAX);
}

std::expected<SessionGreeting, EncodingFault> ReadSessionGreeting(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SessionGreeting>(_bytes, SESSION_GREETING_VERSION, SESSION_GREETING_BYTES_MAX);
}

} // namespace Neuron::Encoding
