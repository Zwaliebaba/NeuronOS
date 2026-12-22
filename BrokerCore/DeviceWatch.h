// BrokerCore/DeviceWatch.h
//
// Whether the other devices can be reached, and whoever waits until one can (ADR-050). A device is tried once at a time
// however many wait for it.
#pragma once

#include "BrokerCore/PeerSessions.h"
#include "Crypto/Hash256.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace Neuron::BrokerCore
{

/// The pause between two tries for a device that somebody waits for.
inline constexpr std::uint64_t RETRY_NANOSECONDS = 1'000'000'000;

class DeviceWatch
{
public:
  /// Told once: whether the device was reached before the deadline.
  using OnReached = std::function<void(bool)>;

  /// Both outlive the watch.
  DeviceWatch(Platform::Port& _port, PeerSessions& _sessions) noexcept;

  void Await(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  /// Tries a device once for nobody in particular, so that the next plan knows whether it is there.
  void Look(const Crypto::Hash256& _device) noexcept;

  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Waiting
  {
    std::uint64_t deadlineNanoseconds;
    OnReached onReached;
  };
  struct Watched
  {
    std::vector<Waiting> waiting;
    std::uint64_t nextTryNanoseconds = 0;
    bool isTrying = false;
  };

  void Try(const Crypto::Hash256& _device, Watched& _watched) noexcept;

  Platform::Port& m_port;
  PeerSessions& m_sessions;
  std::map<Crypto::Hash256, Watched> m_devices;
};

} // namespace Neuron::BrokerCore
