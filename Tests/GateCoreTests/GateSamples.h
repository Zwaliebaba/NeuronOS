// Tests/GateCoreTests/GateSamples.h
//
// Addresses and datagrams for this suite's tests.
#pragma once

#include "CppUnitTest.h"

#include "Crypto/SecretBytes.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "GateCore/CookieMaker.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::GateCoreTests
{

using Bytes = std::vector<std::uint8_t>;

inline constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;

/// A machine with an IPv4 address in a network nobody has.
constexpr Encoding::PeerAddress AddressOf(std::uint8_t _machine, std::uint16_t _portNumber = 4000)
{
  return {.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, _machine}, .portNumber = _portNumber};
}

inline Crypto::SecretBytes<GateCore::COOKIE_SECRET_BYTES> SecretOf(std::uint8_t _seed)
{
  Crypto::SecretBytes<GateCore::COOKIE_SECRET_BYTES> secret;
  std::ranges::fill(secret.Fill(), _seed);
  return secret;
}

inline Bytes Written(const Encoding::Datagram& _datagram)
{
  const auto written = Encoding::WriteDatagram(_datagram);
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(written.has_value(), L"the test's own datagram can't be written");
  return *written;
}

inline Bytes Knock(Encoding::ConnectionId _starterId)
{
  return Written(Encoding::KnockDatagram{.starterId = _starterId});
}

/// Piece `_index` of a message whose pieces hold nothing but `_fill`, all of them full but the last.
inline Bytes Hello(Encoding::ConnectionId _starterId, const Encoding::Cookie& _cookie, std::uint8_t _index, std::uint8_t _count = 2,
                   std::uint8_t _fill = 1)
{
  const Bytes piece(_index + 1 == _count ? 1 : Encoding::HELLO_PIECE_BYTES, _fill);
  return Written(Encoding::HelloDatagram{.starterId = _starterId, .cookie = _cookie, .place = {_index, _count}, .piece = piece});
}

inline Bytes Reply(Encoding::ConnectionId _starterId, Encoding::ConnectionId _answererId, std::uint8_t _index, std::uint8_t _count)
{
  const Bytes piece(_index + 1 == _count ? 1 : Encoding::REPLY_PIECE_BYTES, std::uint8_t{2});
  return Written(Encoding::ReplyDatagram{.starterId = _starterId, .answererId = _answererId, .place = {_index, _count}, .piece = piece});
}

inline Bytes Finish(Encoding::ConnectionId _answererId, std::uint8_t _index, std::uint8_t _count)
{
  const Bytes piece(_index + 1 == _count ? 1 : Encoding::FINISH_PIECE_BYTES, std::uint8_t{3});
  return Written(Encoding::FinishDatagram{.answererId = _answererId, .place = {_index, _count}, .piece = piece});
}

inline Bytes Sealed(Encoding::ConnectionId _receiverId, std::uint64_t _number = 0)
{
  const Bytes sealed(40, std::uint8_t{4});
  return Written(Encoding::SealedDatagram{.receiverId = _receiverId, .keyPhase = 0, .number = _number, .sealed = sealed});
}

/// The cookie a datagram brings, which must be one.
inline Encoding::CookieDatagram CookieIn(std::span<const std::uint8_t> _bytes)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto datagram = Encoding::ReadDatagram(_bytes);
  Assert::IsTrue(datagram.has_value(), L"no datagram");
  const auto* cookie = std::get_if<Encoding::CookieDatagram>(&*datagram);
  Assert::IsNotNull(cookie, L"no cookie");
  return *cookie;
}

} // namespace Neuron::GateCoreTests
