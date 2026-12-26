// GateCore/DatagramFilter.cpp
#include "pch.h"
#include "GateCore/DatagramFilter.h"

#include <algorithm>
#include <utility>

namespace Neuron::GateCore
{
namespace
{

// The smallest hello, which has a piece of one byte, may be answered with a cookie, and that is no more than it brought.
static_assert(Encoding::COOKIE_DATAGRAM_BYTES <= Encoding::DATAGRAM_HEAD_BYTES + Encoding::COOKIE_BYTES + Encoding::PIECE_PLACE_BYTES + 1);

template <class Kind> [[nodiscard]] constexpr std::size_t KindIndex() noexcept
{
  return Encoding::Datagram(Kind{}).index();
}

[[nodiscard]] Verdict PassOnAlone(Standing _standing, std::span<const std::uint8_t> _bytes) noexcept
{
  PassOn passed{.standing = _standing, .datagrams = {}};
  passed.datagrams.emplace_back(_bytes.begin(), _bytes.end());
  return passed;
}

[[nodiscard]] Verdict PassOnWhole(Standing _standing, std::optional<std::vector<std::vector<std::uint8_t>>> _message) noexcept
{
  if (!_message)
  {
    return Kept{};
  }
  return PassOn{.standing = _standing, .datagrams = std::move(*_message)};
}

} // namespace

DatagramFilter::DatagramFilter(Crypto::SecretBytes<COOKIE_SECRET_BYTES> _secret) noexcept
  : m_cookies(std::move(_secret))
{
}

Verdict DatagramFilter::Judge(const Encoding::PeerAddress& _from, std::span<const std::uint8_t> _bytes,
                              std::uint64_t _nowNanoseconds) noexcept
{
  PassTime(_nowNanoseconds);
  if (_from.portNumber == 0)
  {
    return Dropped{}; // nothing can be sent back there
  }
  const auto datagram = Encoding::ReadDatagram(_bytes);
  if (!datagram)
  {
    return Dropped{};
  }
  const Arrival arrival{.from = _from, .bytes = _bytes, .nowNanoseconds = _nowNanoseconds};
  if (const auto* knock = std::get_if<Encoding::KnockDatagram>(&*datagram))
  {
    return JudgeKind(*knock, arrival);
  }
  if (const auto* cookie = std::get_if<Encoding::CookieDatagram>(&*datagram))
  {
    return JudgeKind(*cookie, arrival);
  }
  if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&*datagram))
  {
    return JudgeKind(*hello, arrival);
  }
  if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&*datagram))
  {
    return JudgeKind(*reply, arrival);
  }
  if (const auto* finish = std::get_if<Encoding::FinishDatagram>(&*datagram))
  {
    return JudgeKind(*finish, arrival);
  }
  if (const auto* sealed = std::get_if<Encoding::SealedDatagram>(&*datagram))
  {
    return JudgeKind(*sealed, arrival);
  }
  if (const auto* seek = std::get_if<Encoding::SeekDatagram>(&*datagram))
  {
    auto here = m_places.OnSeek(*seek, _nowNanoseconds);
    if (here)
    {
      return AnswerWith{.datagram = std::move(*here)};
    }
    return Dropped{};
  }
  if (const auto* here = std::get_if<Encoding::HereDatagram>(&*datagram))
  {
    if (m_places.OnHere(*here, _from, _nowNanoseconds))
    {
      return PlaceFound{.place = here->place};
    }
    return Dropped{};
  }
  return Dropped{};
}

void DatagramFilter::NoteSent(const Encoding::Datagram& _datagram, const Encoding::PeerAddress& _to) noexcept
{
  m_own.NoteSent(_datagram, _to);
}

void DatagramFilter::PassTime(std::uint64_t _nowNanoseconds) noexcept
{
  m_hellos.PassTime(_nowNanoseconds);
  m_awaited.PassTime(_nowNanoseconds);
  m_places.PassTime(_nowNanoseconds);
}

std::uint64_t DatagramFilter::NextDeadlineNanoseconds() const noexcept
{
  return std::min({m_hellos.NextDeadlineNanoseconds(), m_awaited.NextDeadlineNanoseconds(), m_places.NextDeadlineNanoseconds()});
}

Places& DatagramFilter::LocalPlaces() noexcept
{
  return m_places;
}

std::size_t DatagramFilter::HelloBytes() const noexcept
{
  return m_hellos.CountedBytes();
}

std::size_t DatagramFilter::AwaitedBytes() const noexcept
{
  return m_awaited.CountedBytes();
}

Verdict DatagramFilter::JudgeKind(const Encoding::KnockDatagram& _knock, const Arrival& _arrival) noexcept
{
  return GiveCookie(_knock.starterId, _arrival);
}

Verdict DatagramFilter::JudgeKind(const Encoding::CookieDatagram& _cookie, const Arrival& _arrival) noexcept
{
  if (!m_own.IsAt(_cookie.starterId, OwnRole::Starter, _arrival.from))
  {
    return Dropped{};
  }
  return PassOnAlone(Standing::Connection, _arrival.bytes);
}

Verdict DatagramFilter::JudgeKind(const Encoding::HelloDatagram& _hello, const Arrival& _arrival) noexcept
{
  if (!m_cookies.Holds(_hello.cookie, _arrival.from, _hello.starterId, _arrival.nowNanoseconds))
  {
    return GiveCookie(_hello.starterId, _arrival);
  }
  const PieceKey key{.address = _arrival.from,
                     .kind = KindIndex<Encoding::HelloDatagram>(),
                     .id = _hello.starterId,
                     .otherId = 0,
                     .count = _hello.place.count};
  return PassOnWhole(Standing::Shown, m_hellos.Add(key, _hello.place.index, _arrival.bytes, _arrival.nowNanoseconds));
}

Verdict DatagramFilter::JudgeKind(const Encoding::ReplyDatagram& _reply, const Arrival& _arrival) noexcept
{
  if (!m_own.IsAt(_reply.starterId, OwnRole::Starter, _arrival.from))
  {
    return Dropped{};
  }
  const PieceKey key{.address = _arrival.from,
                     .kind = KindIndex<Encoding::ReplyDatagram>(),
                     .id = _reply.starterId,
                     .otherId = _reply.answererId,
                     .count = _reply.place.count};
  return PassOnWhole(Standing::Connection, m_awaited.Add(key, _reply.place.index, _arrival.bytes, _arrival.nowNanoseconds));
}

Verdict DatagramFilter::JudgeKind(const Encoding::FinishDatagram& _finish, const Arrival& _arrival) noexcept
{
  if (!m_own.IsAt(_finish.answererId, OwnRole::Answerer, _arrival.from))
  {
    return Dropped{};
  }
  const PieceKey key{.address = _arrival.from,
                     .kind = KindIndex<Encoding::FinishDatagram>(),
                     .id = _finish.answererId,
                     .otherId = 0,
                     .count = _finish.place.count};
  return PassOnWhole(Standing::Connection, m_awaited.Add(key, _finish.place.index, _arrival.bytes, _arrival.nowNanoseconds));
}

Verdict DatagramFilter::JudgeKind(const Encoding::SealedDatagram& _sealed, const Arrival& _arrival) noexcept
{
  // One that is not known goes on all the same: this gate may have been started after the connection was.
  return PassOnAlone(m_own.Use(_sealed.receiverId) ? Standing::Connection : Standing::Claimed, _arrival.bytes);
}

Verdict DatagramFilter::GiveCookie(Encoding::ConnectionId _starterId, const Arrival& _arrival) const noexcept
{
  auto datagram = Encoding::WriteDatagram(
    Encoding::CookieDatagram{.starterId = _starterId, .cookie = m_cookies.Make(_arrival.from, _starterId, _arrival.nowNanoseconds)});
  if (!datagram)
  {
    return Dropped{};
  }
  return AnswerWith{.datagram = std::move(*datagram)};
}

} // namespace Neuron::GateCore
