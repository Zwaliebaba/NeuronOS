// GateCore/CookieMaker.h
//
// The cookie by which a machine shows that it is at the address it claims (ADR-051; Design/Platform.md, "The network
// gate"). The gate sends it there, and only who receives there can give it back. The gate keeps nothing for whom it
// gave one: a cookie is a MAC over the address, the starter's connection ID and the time, and checking it is making it
// again.
#pragma once

#include "Crypto/SecretBytes.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>

namespace Neuron::GateCore
{

inline constexpr std::size_t COOKIE_SECRET_BYTES = 32;

/// The time is counted in periods of this length, and a cookie holds in the period it was made in and the next one: for
/// at least one period and at most two.
inline constexpr std::uint64_t COOKIE_PERIOD_NANOSECONDS = 30'000'000'000;

class CookieMaker
{
public:
  /// `_secret` is made from the port's randomness when the gate starts, and is stored nowhere.
  explicit CookieMaker(Crypto::SecretBytes<COOKIE_SECRET_BYTES> _secret) noexcept;

  [[nodiscard]] Encoding::Cookie Make(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId,
                                      std::uint64_t _nowNanoseconds) const noexcept;

  /// Whether this gate gave this cookie to this address for this connection, and not too long ago.
  [[nodiscard]] bool Holds(const Encoding::Cookie& _cookie, const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId,
                           std::uint64_t _nowNanoseconds) const noexcept;

private:
  [[nodiscard]] Encoding::Cookie CookieOf(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId,
                                          std::uint64_t _period) const noexcept;

  Crypto::SecretBytes<COOKIE_SECRET_BYTES> m_secret;
};

} // namespace Neuron::GateCore
