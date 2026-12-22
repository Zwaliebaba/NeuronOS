// Session/HandshakeBudget.cpp
#include "pch.h"
#include "Session/HandshakeBudget.h"

#include <algorithm>
#include <array>
#include <span>

namespace Neuron::Session
{
namespace
{

/// Each handshake pays for one interval. Whoever has paid for `_atOnce` of them ahead has to wait.
[[nodiscard]] bool HasRoom(std::uint64_t _paidUntilNanoseconds, std::uint64_t _intervalNanoseconds, std::uint64_t _atOnce,
                           std::uint64_t _nowNanoseconds) noexcept
{
  return _paidUntilNanoseconds <= _nowNanoseconds + _intervalNanoseconds * (_atOnce - 1);
}

} // namespace

bool IsSameSender(const Encoding::PeerAddress& _one, const Encoding::PeerAddress& _other) noexcept
{
  static constexpr std::array<std::uint8_t, 12> IPV4_PREFIX{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
  const bool isIpv4 = std::ranges::equal(std::span(_one.ipv6).first<IPV4_PREFIX.size()>(), IPV4_PREFIX);
  const std::size_t byteCount = isIpv4 ? _one.ipv6.size() : _one.ipv6.size() / 2;
  return std::ranges::equal(std::span(_one.ipv6).first(byteCount), std::span(_other.ipv6).first(byteCount));
}

bool HandshakeBudget::Take(const Encoding::PeerAddress& _sender, bool _isKnown, std::uint64_t _nowNanoseconds) noexcept
{
  std::erase_if(m_senders, [_nowNanoseconds](const Sender& _entry) { return _entry.paidUntilNanoseconds <= _nowNanoseconds; });
  auto sender = std::ranges::find_if(
    m_senders, [&_sender, _isKnown](const Sender& _entry)
    { return _entry.isKnown == _isKnown && (_isKnown ? _entry.address == _sender : IsSameSender(_entry.address, _sender)); });
  const bool isSenderFull = sender != m_senders.end() && !HasRoom(sender->paidUntilNanoseconds, HANDSHAKE_INTERVAL_PER_SENDER_NANOSECONDS,
                                                                  HANDSHAKES_AT_ONCE_PER_SENDER, _nowNanoseconds);
  if (isSenderFull || (!_isKnown && !HasRoom(m_paidUntilNanoseconds, HANDSHAKE_INTERVAL_NANOSECONDS, HANDSHAKES_AT_ONCE, _nowNanoseconds)))
  {
    return false;
  }
  if (sender == m_senders.end())
  {
    sender = m_senders.insert(m_senders.end(), Sender{.address = _sender, .isKnown = _isKnown, .paidUntilNanoseconds = _nowNanoseconds});
  }
  sender->paidUntilNanoseconds += HANDSHAKE_INTERVAL_PER_SENDER_NANOSECONDS;
  if (!_isKnown)
  {
    m_paidUntilNanoseconds = std::max(m_paidUntilNanoseconds, _nowNanoseconds) + HANDSHAKE_INTERVAL_NANOSECONDS;
  }
  return true;
}

} // namespace Neuron::Session
