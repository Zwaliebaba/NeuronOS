// BrokerCore/DeviceWatch.cpp
#include "pch.h"
#include "BrokerCore/DeviceWatch.h"
#include "Platform/Program.h"
#include "Session/Endpoint.h"

#include <algorithm>
#include <utility>

namespace Neuron::BrokerCore
{

DeviceWatch::DeviceWatch(Platform::Port& _port, PeerSessions& _sessions) noexcept
  : m_port(_port),
    m_sessions(_sessions)
{
}

void DeviceWatch::Await(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  m_devices[_device].waiting.push_back({_deadlineNanoseconds, std::move(_onReached)});
}

void DeviceWatch::Look(const Crypto::Hash256& _device) noexcept
{
  Watched& watched = m_devices[_device];
  if (!watched.isTrying && watched.nextTryNanoseconds <= m_port.MonotonicNanoseconds())
  {
    Try(_device, watched);
  }
}

void DeviceWatch::Try(const Crypto::Hash256& _device, Watched& _watched) noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  _watched.nextTryNanoseconds = now + RETRY_NANOSECONDS;
  _watched.isTrying = m_sessions.Reach(_device, now + Session::REACH_NANOSECONDS,
                                       [this, _device](bool _isReached)
                                       {
                                         Watched& watched = m_devices[_device];
                                         watched.isTrying = false;
                                         watched.nextTryNanoseconds = m_port.MonotonicNanoseconds() + RETRY_NANOSECONDS;
                                         if (_isReached)
                                         {
                                           for (Waiting& waiting : std::exchange(watched.waiting, {}))
                                           {
                                             waiting.onReached(true);
                                           }
                                         }
                                       });
}

void DeviceWatch::Turn() noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  std::vector<Waiting> late;
  for (auto& [device, watched] : m_devices)
  {
    std::erase_if(watched.waiting,
                  [now, &late](Waiting& _waiting)
                  {
                    if (_waiting.deadlineNanoseconds > now)
                    {
                      return false;
                    }
                    late.push_back(std::move(_waiting));
                    return true;
                  });
    if (!watched.waiting.empty() && !watched.isTrying && watched.nextTryNanoseconds <= now)
    {
      Try(device, watched);
    }
  }
  for (Waiting& waiting : late)
  {
    waiting.onReached(false);
  }
}

std::uint64_t DeviceWatch::NextWakeNanoseconds() const noexcept
{
  std::uint64_t next = Platform::WAIT_FOREVER;
  for (const auto& [device, watched] : m_devices)
  {
    for (const Waiting& waiting : watched.waiting)
    {
      next = std::min(next, waiting.deadlineNanoseconds);
    }
    if (!watched.waiting.empty() && !watched.isTrying)
    {
      next = std::min(next, watched.nextTryNanoseconds);
    }
  }
  return next;
}

} // namespace Neuron::BrokerCore
