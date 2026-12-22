// GateCore/CookieMaker.cpp
#include "pch.h"
#include "GateCore/CookieMaker.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/Hkdf.h"

#include <algorithm>
#include <array>
#include <span>
#include <utility>

namespace Neuron::GateCore
{

CookieMaker::CookieMaker(Crypto::SecretBytes<COOKIE_SECRET_BYTES> _secret) noexcept
  : m_secret(std::move(_secret))
{
}

Encoding::Cookie CookieMaker::Make(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId,
                                   std::uint64_t _nowNanoseconds) const noexcept
{
  return CookieOf(_address, _starterId, _nowNanoseconds / COOKIE_PERIOD_NANOSECONDS);
}

bool CookieMaker::Holds(const Encoding::Cookie& _cookie, const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId,
                        std::uint64_t _nowNanoseconds) const noexcept
{
  const std::uint64_t period = _nowNanoseconds / COOKIE_PERIOD_NANOSECONDS;
  if (Crypto::ConstantTimeEqual(_cookie, CookieOf(_address, _starterId, period)))
  {
    return true;
  }
  return period > 0 && Crypto::ConstantTimeEqual(_cookie, CookieOf(_address, _starterId, period - 1));
}

Encoding::Cookie CookieMaker::CookieOf(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId,
                                       std::uint64_t _period) const noexcept
{
  // Every field has one size, so the bytes can be divided one way only.
  std::array<std::uint8_t, Encoding::PEER_ADDRESS_BYTES + 2 + 8 + 8> message{};
  std::ranges::copy(_address.ipv6, message.begin());
  CoreLibrary::StoreLe16(message.data() + Encoding::PEER_ADDRESS_BYTES, _address.portNumber);
  CoreLibrary::StoreLe64(message.data() + Encoding::PEER_ADDRESS_BYTES + 2, _starterId);
  CoreLibrary::StoreLe64(message.data() + Encoding::PEER_ADDRESS_BYTES + 10, _period);

  // RFC 2104 section 5: the leading half of a MAC is a MAC.
  static_assert(Encoding::COOKIE_BYTES * 2 == Crypto::HMAC_BYTES);
  const std::array<std::span<const std::uint8_t>, 1> pieces{message};
  std::array<std::uint8_t, Crypto::HMAC_BYTES> mac{};
  Crypto::HmacBlake2b(m_secret.View(), pieces, mac);
  Encoding::Cookie cookie{};
  std::copy_n(mac.begin(), cookie.size(), cookie.begin());
  return cookie;
}

} // namespace Neuron::GateCore
