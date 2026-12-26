// Encoding/Datagram.cpp
#include "pch.h"
#include "Encoding/Datagram.h"
#include "Encoding/Layout.h"
#include "CoreLibrary/LittleEndian.h"

namespace Neuron::Encoding
{
namespace
{

// A gate that answers an address nobody has shown to be real sends a cookie, and never more than it was sent.
static_assert(COOKIE_DATAGRAM_BYTES <= DATAGRAM_HEAD_BYTES + COOKIE_BYTES + PIECE_PLACE_BYTES + 1);
static_assert(COOKIE_DATAGRAM_BYTES <= DATAGRAM_BYTES_MAX);
static_assert(PLACE_DATAGRAM_BYTES <= DATAGRAM_BYTES_MAX);

template <class Archive> void DescribeId(Archive& _archive, typename Archive::template Field<ConnectionId>& _id) noexcept
{
  _archive.U64(_id);
  _archive.Require(_id != 0, EncodingFault::NameMissing);
}

template <class Archive>
void DescribePiece(Archive& _archive, typename Archive::template Field<PiecePlace>& _place,
                   typename Archive::template Field<std::span<const std::uint8_t>>& _piece, std::uint8_t _maxCount,
                   std::size_t _fullBytes) noexcept
{
  _archive.U8(_place.index);
  _archive.U8(_place.count);
  _archive.Require(_place.count >= 1 && _place.count <= _maxCount && _place.index < _place.count, EncodingFault::CountOutOfRange);
  const bool isLast = _place.index + 1 == _place.count;
  _archive.Rest(_piece, isLast ? 1 : _fullBytes, _fullBytes);
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KnockDatagram>& _knock) noexcept
{
  DescribeId(_archive, _knock.starterId);
  for (std::size_t index = 0; index < KNOCK_PADDING_BYTES; ++index)
  {
    std::uint8_t padding = 0;
    _archive.U8(padding);
    _archive.Require(padding == 0, EncodingFault::UnknownNumber);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CookieDatagram>& _cookie) noexcept
{
  DescribeId(_archive, _cookie.starterId);
  _archive.Hash(_cookie.cookie);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HelloDatagram>& _hello) noexcept
{
  DescribeId(_archive, _hello.starterId);
  _archive.Hash(_hello.cookie);
  DescribePiece(_archive, _hello.place, _hello.piece, HELLO_PIECES_MAX, HELLO_PIECE_BYTES);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReplyDatagram>& _reply) noexcept
{
  DescribeId(_archive, _reply.starterId);
  DescribeId(_archive, _reply.answererId);
  DescribePiece(_archive, _reply.place, _reply.piece, REPLY_PIECES_MAX, REPLY_PIECE_BYTES);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FinishDatagram>& _finish) noexcept
{
  DescribeId(_archive, _finish.answererId);
  DescribePiece(_archive, _finish.place, _finish.piece, FINISH_PIECES_MAX, FINISH_PIECE_BYTES);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SealedDatagram>& _sealed) noexcept
{
  DescribeId(_archive, _sealed.receiverId);
  _archive.U8(_sealed.keyPhase);
  _archive.U64(_sealed.number);
  _archive.Rest(_sealed.sealed, Crypto::AEAD_TAG_BYTES + 1, Crypto::AEAD_TAG_BYTES + SEALED_CONTENT_BYTES_MAX);
}

template <class Archive> void DescribePlace(Archive& _archive, typename Archive::template Field<PlaceName>& _place) noexcept
{
  for (auto& octet : _place)
  {
    _archive.U8(octet);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SeekDatagram>& _seek) noexcept
{
  DescribeId(_archive, _seek.askingId);
  DescribePlace(_archive, _seek.place);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HereDatagram>& _here) noexcept
{
  DescribeId(_archive, _here.askingId);
  DescribePlace(_archive, _here.place);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Datagram>& _datagram) noexcept
{
  DescribeChoice(_archive, _datagram);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDatagram(const Datagram& _datagram) noexcept
{
  return WriteRecord(_datagram, DATAGRAM_VERSION, DATAGRAM_BYTES_MAX);
}

std::expected<Datagram, EncodingFault> ReadDatagram(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Datagram>(_bytes, DATAGRAM_VERSION, DATAGRAM_BYTES_MAX);
}

std::array<std::uint8_t, SEALED_HEADER_BYTES> SealedHeader(const SealedDatagram& _datagram) noexcept
{
  static constexpr std::uint8_t SEALED_KIND = 6;
  static_assert(std::is_same_v<std::variant_alternative_t<SEALED_KIND - 1, Datagram>, SealedDatagram>);

  std::array<std::uint8_t, SEALED_HEADER_BYTES> header{};
  CoreLibrary::StoreLe16(header.data(), DATAGRAM_VERSION);
  header[2] = SEALED_KIND;
  CoreLibrary::StoreLe64(header.data() + 3, _datagram.receiverId);
  header[DATAGRAM_HEAD_BYTES] = _datagram.keyPhase;
  CoreLibrary::StoreLe64(header.data() + DATAGRAM_HEAD_BYTES + 1, _datagram.number);
  return header;
}

} // namespace Neuron::Encoding
