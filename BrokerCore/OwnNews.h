// BrokerCore/OwnNews.h
//
// What a device does when it learns that it is suspended or removed (ADR-144, "A suspended or removed device").
//
// It locks, once. A removal reaches its log as any key event does. A suspension is told by a device that holds it
// (BrokerCore/NewsCarrier.h) and is taken into the log this broker holds in memory, with the certificate it was signed
// under: the store is not handed it, because a suspension is an item of its signer's chain and comes to a store with
// that chain, which nobody sends a suspended device. So a broker that starts again does not know of it until it is
// told again.
//
// Locking on the news is a moment and not a state: the device can be unlocked after. So the names of the events it
// has locked for are kept (kept value 16), durable before it locks, and the same news does not lock it twice. Where
// the list can't be read or written the device locks all the same: once too often is the safe side. Where it is full
// the oldest name makes way.
//
// A device that nobody unlocked, which opens by itself, has nothing to lock with. It is not shown a suspension it is
// told at all, and goes on as a device that has not heard: what it signs is held by the cut either way, and a device
// that knew of its suspension and could not lock would only stop working. Of a removal, which reaches its log as a
// key event, it says that it was removed and goes on.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/PeerMessages.h"

#include <cstdint>
#include <optional>
#include <set>
#include <vector>

namespace Neuron::BrokerCore
{

/// A suspension that a device of yours sent. One of this device itself is shown to the log in memory, with the
/// certificate it was signed under, and the log checks it as it checks every suspension. Any other is passed over.
void TakeOwnSuspension(ServingParts& _parts, const Encoding::PeerSuspension& _told) noexcept;
/// The same without the store: what the book took of the certificate and did not hold before, which has to be kept.
[[nodiscard]] Encoding::Credentials TakeOwnSuspension(LocalIdentity& _identity, const Encoding::PeerSuspension& _told) noexcept;

class OwnNews
{
public:
  struct Learned
  {
    bool isRemoved = false; // and else suspended
    bool locks = false;     // the broker ends, and starts again locked
  };

  /// The parts outlive this.
  explicit OwnNews(ServingParts& _parts) noexcept;

  OwnNews(const OwnNews&) = delete;
  OwnNews& operator=(const OwnNews&) = delete;

  /// `_wasUnlocked` is whether a person opened this device's lock since the broker started.
  void Turn(bool _wasUnlocked) noexcept;
  /// What the device learned since this was last asked, once.
  [[nodiscard]] std::optional<Learned> TakeLearned() noexcept;

private:
  void Decide(std::vector<Crypto::Hash256>&& _news, bool _isRemoved, std::vector<Crypto::Hash256>&& _lockedFor) noexcept;

  ServingParts& m_parts;
  std::set<Crypto::Hash256> m_known; // the news this run has dealt with
  std::optional<Learned> m_learned;
  std::uint64_t m_revision = 0;
  bool m_hasLooked = false;
  bool m_isBusy = false;
};

} // namespace Neuron::BrokerCore
