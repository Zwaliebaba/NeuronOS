// BrokerCore/NewsCarrier.h
//
// A device that is suspended or removed is told (ADR-144, "A suspended or removed device").
//
// Nobody makes a session with such a device, so the news would never reach it: it goes on under the keys it has, and
// whoever holds it goes on with it. So when it comes here, under its working key or locked under its standing key, it
// is a peer of a kind of its own. This end sends it the event and what that rests on, takes nothing from it, and ends
// the session. A removal is a key event and goes as key events do. A suspension is signed by a device, so it goes with
// the certificate of the working key that signed it, after the key events both rest on.
//
// The device is never dialed. What it does with the news is its own to decide, and this end is not told: a device
// that locks on it stays a device that can be unlocked.
//
// A device that comes again is told again, further apart each time, and one that comes sooner has its session ended
// with nothing said. What was told is kept in memory only.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Crypto/Hash256.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

inline constexpr std::uint64_t NEWS_FIRST_WAIT_NANOSECONDS = std::uint64_t{60} * 1'000'000'000;
inline constexpr std::uint64_t NEWS_LAST_WAIT_NANOSECONDS = std::uint64_t{60} * 60 * 1'000'000'000;

/// What one device is sent, in this order.
struct NewsMessages
{
  std::deque<Encoding::PeerKeyEvents> events;      // what the news rests on, and the removal itself
  std::vector<Encoding::SignedRecord> suspensions; // each needs the certificate its event names
  std::vector<Crypto::Hash256> certificates;       // the names of those, one for each suspension

  bool operator==(const NewsMessages&) const = default;
};

/// The messages for the events `_news` out of all the events of a store, in the store's order. A name the store does not
/// hold gives nothing.
[[nodiscard]] NewsMessages NewsMessagesOf(std::span<const Encoding::SignedRecord> _log, std::span<const Crypto::Hash256> _news) noexcept;

class NewsCarrier
{
public:
  /// The parts outlive this.
  explicit NewsCarrier(ServingParts& _parts) noexcept;

  NewsCarrier(const NewsCarrier&) = delete;
  NewsCarrier& operator=(const NewsCarrier&) = delete;

  void Turn() noexcept;

private:
  struct Awaited
  {
    std::uint64_t notBeforeNanoseconds = 0;
    std::uint64_t waitNanoseconds = NEWS_FIRST_WAIT_NANOSECONDS;
    bool isBusy = false;
  };
  struct Telling;
  void Find() noexcept;
  void Read(const Crypto::Hash256& _device) noexcept;
  void ReadCertificates(std::shared_ptr<Telling> _telling, std::uint64_t _start) noexcept;
  void Send(std::shared_ptr<Telling> _telling) noexcept;
  void End(const Crypto::Hash256& _device) noexcept;

  ServingParts& m_parts;
  std::map<Crypto::Hash256, Awaited> m_devices;
  std::uint64_t m_revision = 0;
  bool m_hasLooked = false;
};

} // namespace Neuron::BrokerCore
