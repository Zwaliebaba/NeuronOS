// BrokerCore/LogSyncs.cpp
#include "pch.h"
#include "BrokerCore/LogSyncs.h"
#include "BrokerCore/TrustedClock.h"

#include <algorithm>

namespace Neuron::BrokerCore
{

void LogSyncs::Note(const Crypto::Hash256& _device, std::uint64_t _atNanoseconds) noexcept
{
  if (const auto known = m_atNanoseconds.find(_device); known != m_atNanoseconds.end())
  {
    // After the time floor was lowered a reading may lie ahead of now, and such a one shows nothing: the new one counts.
    known->second = _atNanoseconds;
    return;
  }
  if (m_atNanoseconds.size() == LOG_SYNCS_MAX)
  {
    m_atNanoseconds.erase(std::ranges::min_element(m_atNanoseconds, {}, [](const auto& _entry) { return _entry.second; }));
  }
  m_atNanoseconds.emplace(_device, _atNanoseconds);
}

std::vector<Rules::LogSync> LogSyncs::InSeconds() const noexcept
{
  std::vector<Rules::LogSync> syncs;
  syncs.reserve(m_atNanoseconds.size());
  for (const auto& [device, atNanoseconds] : m_atNanoseconds)
  {
    syncs.push_back({.device = device, .atSeconds = atNanoseconds / NANOSECONDS_PER_SECOND});
  }
  return syncs;
}

} // namespace Neuron::BrokerCore
