// Session/HandshakeBudget.h
//
// How many handshakes strangers may have this end begin. One costs it more than a millisecond, and who asks for it shows only
// at the end. So there is a rate for each sender and one for all of them together, and sessions that are there go on
// meanwhile. A machine this end knows by its exact address is held to neither, and has a rate of its own: else strangers,
// or one neighbor in its network, could use them up and keep it out.
#pragma once

#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Neuron::Session
{

inline constexpr std::uint64_t HANDSHAKE_INTERVAL_PER_SENDER_NANOSECONDS = 250'000'000;
inline constexpr std::uint64_t HANDSHAKES_AT_ONCE_PER_SENDER = 8;
/// At these rates strangers take less than a tenth of one processor.
inline constexpr std::uint64_t HANDSHAKE_INTERVAL_NANOSECONDS = 20'000'000;
inline constexpr std::uint64_t HANDSHAKES_AT_ONCE = 64;

/// Whether two addresses count as one sender: an IPv4 address, or the first half of an IPv6 one.
[[nodiscard]] bool IsSameSender(const Encoding::PeerAddress& _one, const Encoding::PeerAddress& _other) noexcept;

class HandshakeBudget
{
public:
  /// Whether one more may begin now for this sender, and then it counts. A known one counts by its address and port, and any
  /// other by IsSameSender.
  [[nodiscard]] bool Take(const Encoding::PeerAddress& _sender, bool _isKnown, std::uint64_t _nowNanoseconds) noexcept;

private:
  struct Sender
  {
    Encoding::PeerAddress address;
    bool isKnown = false;
    std::uint64_t paidUntilNanoseconds = 0;
  };

  std::uint64_t m_paidUntilNanoseconds = 0;
  std::vector<Sender> m_senders; // that are not even yet. The rate of all of them bounds how many strangers are here.
};

} // namespace Neuron::Session
