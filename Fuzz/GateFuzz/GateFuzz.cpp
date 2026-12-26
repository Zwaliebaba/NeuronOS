// Fuzz/GateFuzz/GateFuzz.cpp
//
// The fuzz target of what the network gate does with a datagram (ADR-051; ADR-022): libFuzzer writes a script of what
// arrives and what the broker sends, and this checks what the gate promises whoever the sender is. The gate is the first
// code to read what strangers send (Design/Platform.md, "The network gate").
//
// A script is steps, each a byte that says which and then its arguments, little-endian: bytes that arrive as they are; a
// datagram made of a few small numbers, with the cookie the gate last gave its sender for that connection, so that the
// script gets past the reader and the cookie; one the broker sends; time that passes; and a place the broker waits at or
// asks for (GateCore/Places.h). What is promised: an answer is a cookie, or says that the broker waits at the place that
// was asked for, and is never larger than what arrived; what is dropped or answered leaves nothing behind; what goes to
// the broker is one datagram or the pieces of one message in their order; a cookie, a reply and a finish go there only
// for a connection it has; an address is told to the broker only when it answers what the broker asks for now, once, and
// no more of them than GATE_PLACE_ANSWERS_MAX; and what is held stays inside its bounds. Anything else stops the process,
// and libFuzzer keeps the script that did it.
#include "pch.h"
#include "CoreLibrary/ByteReader.h"
#include "Encoding/BrokerGateCalls.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "GateCore/CookieMaker.h"
#include "GateCore/DatagramFilter.h"
#include "GateCore/Places.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::GateFuzz
{
namespace
{

constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;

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
  ReceiveDatagram,
  Send,
  PassTime,
  Places
};

constexpr std::uint8_t STEP_COUNT = 5;
constexpr std::uint64_t PLACE_NANOSECONDS = Encoding::GATE_PLACE_SECONDS_MAX * SECOND_NANOSECONDS;

/// Which piece this datagram is of how many, when it is a piece of a handshake message.
[[nodiscard]] std::optional<Encoding::PiecePlace> PlaceOf(const Encoding::Datagram& _datagram) noexcept
{
  if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&_datagram))
  {
    return hello->place;
  }
  if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&_datagram))
  {
    return reply->place;
  }
  if (const auto* finish = std::get_if<Encoding::FinishDatagram>(&_datagram))
  {
    return finish->place;
  }
  return std::nullopt;
}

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
      switch (static_cast<Step>(Number8() % STEP_COUNT))
      {
      case Step::ReceiveBytes:
      {
        const Encoding::PeerAddress from = Address();
        std::uint16_t byteCount = 0;
        static_cast<void>(m_reader.ReadU16(byteCount));
        std::span<const std::uint8_t> bytes;
        static_cast<void>(m_reader.ReadBytes(std::min<std::size_t>(byteCount, m_reader.RemainingBytes()), bytes));
        Receive(from, bytes);
        break;
      }
      case Step::ReceiveDatagram:
      {
        const Encoding::PeerAddress from = Address();
        if (const auto datagram = Encoding::WriteDatagram(MakeDatagram(from)))
        {
          Receive(from, *datagram);
        }
        break;
      }
      case Step::Send:
      {
        const Encoding::PeerAddress to = Address();
        const Encoding::Datagram datagram = MakeDatagram(to);
        if (Encoding::WriteDatagram(datagram))
        {
          m_filter.NoteSent(datagram, to);
          NoteSent(datagram);
        }
        break;
      }
      case Step::PassTime:
        m_nowNanoseconds += Number8() * SECOND_NANOSECONDS;
        m_filter.PassTime(m_nowNanoseconds);
        ForgetPlaces();
        AskQuestion();
        Require(m_filter.NextDeadlineNanoseconds() > m_nowNanoseconds);
        break;
      case Step::Places:
      {
        const std::uint8_t what = Number8() % 3;
        const Encoding::PlaceName place = Place(Number8());
        // Never zero, which asks nothing.
        const Encoding::ConnectionId askingId = Number8() % 4 + 1;
        ForgetPlaces();
        if (what == 0)
        {
          m_filter.LocalPlaces().Wait(place, m_nowNanoseconds);
          m_waiting = Standing{.place = place, .askingId = 0, .endsAtNanoseconds = m_nowNanoseconds + PLACE_NANOSECONDS};
        }
        else if (what == 1)
        {
          m_filter.LocalPlaces().Ask(place, 4100, askingId, m_nowNanoseconds);
          m_asking = Standing{.place = place, .askingId = askingId, .endsAtNanoseconds = m_nowNanoseconds + PLACE_NANOSECONDS};
          m_answered.clear();
          AskQuestion();
        }
        else
        {
          m_filter.LocalPlaces().Leave();
          m_waiting.reset();
          m_asking.reset();
        }
        Require(m_filter.LocalPlaces().IsWaiting() == m_waiting.has_value() && m_filter.LocalPlaces().IsAsking() == m_asking.has_value());
        break;
      }
      }
    }
  }

private:
  /// A place the broker waits at or asks for, as this script holds it beside the gate.
  struct Standing
  {
    Encoding::PlaceName place{};
    Encoding::ConnectionId askingId = 0;
    std::uint64_t endsAtNanoseconds = 0;
  };

  /// One of four places.
  [[nodiscard]] static Encoding::PlaceName Place(std::uint8_t _number) noexcept
  {
    Encoding::PlaceName place{};
    place[0] = _number % 4;
    return place;
  }

  /// What has lasted its time is over for the gate too.
  void ForgetPlaces() noexcept
  {
    if (m_waiting && m_waiting->endsAtNanoseconds <= m_nowNanoseconds)
    {
      m_waiting.reset();
    }
    if (m_asking && m_asking->endsAtNanoseconds <= m_nowNanoseconds)
    {
      m_asking.reset();
    }
  }

  /// The question that is due is the one the broker asks, and after it none is due.
  void AskQuestion()
  {
    const auto question = m_filter.LocalPlaces().NextQuestion(m_nowNanoseconds);
    if (question)
    {
      const auto asked = Encoding::ReadDatagram(question->datagram);
      const auto* const seek = asked ? std::get_if<Encoding::SeekDatagram>(&*asked) : nullptr;
      if (seek == nullptr || !m_asking)
      {
        std::abort();
      }
      Require(seek->place == m_asking->place && seek->askingId == m_asking->askingId);
      Require(question->datagram.size() == Encoding::PLACE_DATAGRAM_BYTES);
    }
    Require(!m_filter.LocalPlaces().NextQuestion(m_nowNanoseconds).has_value());
  }

  /// A script that ends in the middle of a step goes on in zeros.
  [[nodiscard]] std::uint8_t Number8() noexcept
  {
    std::uint8_t value = 0;
    static_cast<void>(m_reader.ReadU8(value));
    return value;
  }

  /// One of 256 addresses, one of which has the port number zero, in 64 networks, half of them of IPv4.
  [[nodiscard]] Encoding::PeerAddress Address() noexcept
  {
    const std::uint8_t number = Number8();
    Encoding::PeerAddress address{.ipv6 = {}, .portNumber = static_cast<std::uint16_t>(number)};
    if (number % 2 == 0)
    {
      address.ipv6[10] = 0xFF;
      address.ipv6[11] = 0xFF;
      address.ipv6[15] = number % 64;
    }
    else
    {
      address.ipv6[0] = 0x20;
      address.ipv6[7] = number % 64;
      address.ipv6[15] = number;
    }
    return address;
  }

  /// A datagram of any kind, with small numbers for its connections. Whether it is one that can be written is for the
  /// writer to say. Its bytes view this script's own.
  [[nodiscard]] Encoding::Datagram MakeDatagram(const Encoding::PeerAddress& _other) noexcept
  {
    const std::uint8_t kind = Number8() % 8;
    // So few that the gate remembers them all.
    const Encoding::ConnectionId id = Number8() % 32;
    const Encoding::ConnectionId otherId = Number8() % 32;
    const Encoding::PiecePlace place{.index = Number8(), .count = Number8()};
    const auto piece = [&](std::size_t _fullBytes)
    { return std::span<const std::uint8_t>(m_zeros).first(place.index + 1 == place.count ? 1 : _fullBytes); };
    switch (kind)
    {
    case 0:
      return Encoding::KnockDatagram{.starterId = id};
    case 1:
      return Encoding::CookieDatagram{.starterId = id, .cookie = {}};
    case 2:
      return Encoding::HelloDatagram{
        .starterId = id, .cookie = m_cookies[{_other.portNumber, id}], .place = place, .piece = piece(Encoding::HELLO_PIECE_BYTES)};
    case 3:
      return Encoding::ReplyDatagram{.starterId = id, .answererId = otherId, .place = place, .piece = piece(Encoding::REPLY_PIECE_BYTES)};
    case 4:
      return Encoding::FinishDatagram{.answererId = id, .place = place, .piece = piece(Encoding::FINISH_PIECE_BYTES)};
    case 5:
      return Encoding::SealedDatagram{.receiverId = id, .keyPhase = 0, .number = 0, .sealed = std::span(m_zeros).first(20)};
    case 6:
      return Encoding::SeekDatagram{.askingId = id % 8, .place = Place(static_cast<std::uint8_t>(otherId))};
    default:
      return Encoding::HereDatagram{.askingId = id % 8, .place = Place(static_cast<std::uint8_t>(otherId))};
    }
  }

  void NoteSent(const Encoding::Datagram& _datagram)
  {
    if (const auto* knock = std::get_if<Encoding::KnockDatagram>(&_datagram))
    {
      m_brokersIds.insert(knock->starterId);
    }
    else if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&_datagram))
    {
      m_brokersIds.insert(hello->starterId);
    }
    else if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&_datagram))
    {
      m_brokersIds.insert(reply->answererId);
    }
  }

  [[nodiscard]] std::size_t HeldBytes() const noexcept
  {
    Require(m_filter.HelloBytes() <= GateCore::HELLO_BYTES_MAX && m_filter.AwaitedBytes() <= GateCore::AWAITED_BYTES_MAX);
    return m_filter.HelloBytes() + m_filter.AwaitedBytes();
  }

  void Receive(const Encoding::PeerAddress& _from, std::span<const std::uint8_t> _bytes)
  {
    const std::size_t heldBefore = HeldBytes();
    const GateCore::Verdict verdict = m_filter.Judge(_from, _bytes, m_nowNanoseconds);
    const auto datagram = Encoding::ReadDatagram(_bytes);
    if (const auto* answer = std::get_if<GateCore::AnswerWith>(&verdict))
    {
      Require(datagram.has_value() && answer->datagram.size() <= _bytes.size() && HeldBytes() == heldBefore);
      const auto written = Encoding::ReadDatagram(answer->datagram);
      Require(written.has_value());
      if (const auto* here = std::get_if<Encoding::HereDatagram>(&*written))
      {
        const auto* const seek = datagram ? std::get_if<Encoding::SeekDatagram>(&*datagram) : nullptr;
        if (seek == nullptr || !m_waiting)
        {
          std::abort();
        }
        Require(m_waiting->endsAtNanoseconds > m_nowNanoseconds);
        Require(seek->place == m_waiting->place && here->place == seek->place && here->askingId == seek->askingId);
      }
      else
      {
        Require(std::holds_alternative<Encoding::CookieDatagram>(*written));
        const auto& cookie = std::get<Encoding::CookieDatagram>(*written);
        m_cookies[{_from.portNumber, cookie.starterId}] = cookie.cookie;
      }
    }
    else if (const auto* found = std::get_if<GateCore::PlaceFound>(&verdict))
    {
      const auto* here = datagram ? std::get_if<Encoding::HereDatagram>(&*datagram) : nullptr;
      if (here == nullptr || !m_asking)
      {
        std::abort();
      }
      Require(m_asking->endsAtNanoseconds > m_nowNanoseconds && HeldBytes() == heldBefore);
      Require(here->place == m_asking->place && here->askingId == m_asking->askingId && found->place == m_asking->place);
      Require(_from.portNumber != 0 && std::ranges::find(m_answered, _from) == m_answered.end());
      m_answered.push_back(_from);
      Require(m_answered.size() <= Encoding::GATE_PLACE_ANSWERS_MAX);
    }
    else if (const auto* passed = std::get_if<GateCore::PassOn>(&verdict))
    {
      Require(datagram.has_value() && HeldBytes() <= heldBefore);
      RequireOneMessage(*passed, _bytes);
      RequireKnown(*datagram, passed->standing);
    }
    else if (std::holds_alternative<GateCore::Kept>(verdict))
    {
      Require(datagram.has_value() && PlaceOf(*datagram).has_value());
      RequireKnown(*datagram,
                   std::holds_alternative<Encoding::HelloDatagram>(*datagram) ? GateCore::Standing::Shown : GateCore::Standing::Connection);
    }
    else
    {
      Require(HeldBytes() == heldBefore);
    }
  }

  /// One datagram, or the pieces of one message in their order, and what arrived last among them.
  static void RequireOneMessage(const GateCore::PassOn& _passed, std::span<const std::uint8_t> _bytes)
  {
    Require(std::ranges::any_of(_passed.datagrams, [&](const auto& _each) { return std::ranges::equal(_each, _bytes); }));
    const auto first = Encoding::ReadDatagram(_passed.datagrams.front());
    Require(first.has_value());
    for (std::size_t index = 0; index < _passed.datagrams.size(); ++index)
    {
      const auto each = Encoding::ReadDatagram(_passed.datagrams[index]);
      Require(each.has_value() && each->index() == first->index());
      const auto place = PlaceOf(*each);
      Require(place ? place->index == index && place->count == _passed.datagrams.size() : _passed.datagrams.size() == 1);
    }
  }

  /// A standing says no more than what the datagram shows.
  void RequireKnown(const Encoding::Datagram& _datagram, GateCore::Standing _standing) const
  {
    std::optional<Encoding::ConnectionId> brokersId;
    if (const auto* cookie = std::get_if<Encoding::CookieDatagram>(&_datagram))
    {
      brokersId = cookie->starterId;
    }
    else if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&_datagram))
    {
      brokersId = reply->starterId;
    }
    else if (const auto* finish = std::get_if<Encoding::FinishDatagram>(&_datagram))
    {
      brokersId = finish->answererId;
    }
    else if (const auto* sealed = std::get_if<Encoding::SealedDatagram>(&_datagram))
    {
      Require((_standing == GateCore::Standing::Connection) == m_brokersIds.contains(sealed->receiverId));
      return;
    }
    else
    {
      Require(std::holds_alternative<Encoding::HelloDatagram>(_datagram) && _standing == GateCore::Standing::Shown);
      return;
    }
    Require(_standing == GateCore::Standing::Connection && m_brokersIds.contains(*brokersId));
  }

  CoreLibrary::ByteReader m_reader;
  GateCore::DatagramFilter m_filter{Crypto::SecretBytes<GateCore::COOKIE_SECRET_BYTES>()};
  std::uint64_t m_nowNanoseconds = 0;
  std::map<std::pair<std::uint16_t, Encoding::ConnectionId>, Encoding::Cookie> m_cookies; // the last for each address and connection
  std::set<Encoding::ConnectionId> m_brokersIds;
  std::optional<Standing> m_waiting;
  std::optional<Standing> m_asking;
  std::vector<Encoding::PeerAddress> m_answered; // what the broker was told of, for the asking under way
  std::vector<std::uint8_t> m_zeros = std::vector<std::uint8_t>(Encoding::DATAGRAM_BYTES_MAX);
};

} // namespace
} // namespace Neuron::GateFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  Neuron::GateFuzz::Script script(std::span<const std::uint8_t>(_data, _size));
  script.Run();
  return 0;
}
