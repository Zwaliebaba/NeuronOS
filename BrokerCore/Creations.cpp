// BrokerCore/Creations.cpp
#include "pch.h"
#include "BrokerCore/Creations.h"
#include "Crypto/HashKind.h"

#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

const Encoding::CreateObject* Creations::Find(const Crypto::Hash256& _object) noexcept
{
  const auto found = m_creations.find(_object);
  if (found != m_creations.end())
  {
    return &found->second;
  }
  if (!m_absent.contains(_object))
  {
    m_missing.insert(_object);
  }
  return nullptr;
}

std::vector<Crypto::Hash256> Creations::TakeMissing() noexcept
{
  const std::set<Crypto::Hash256> missing = std::exchange(m_missing, {});
  return {missing.begin(), missing.end()};
}

bool Creations::Add(const Crypto::Hash256& _object, std::span<const std::uint8_t> _change) noexcept
{
  if (Crypto::HashOf(Crypto::HashKind::Change, _change) != _object)
  {
    return false;
  }
  auto change = Encoding::ReadChange(_change);
  auto* creation = change ? std::get_if<Encoding::CreateObject>(&change->body) : nullptr;
  if (creation == nullptr)
  {
    return false;
  }
  if (m_creations.size() >= CREATIONS_MAX)
  {
    m_creations.erase(m_creations.begin());
  }
  m_creations[_object] = *creation;
  return true;
}

void Creations::AddAbsent(const Crypto::Hash256& _object) noexcept
{
  m_absent.insert(_object);
}

bool Creations::IsAbsent(const Crypto::Hash256& _object) const noexcept
{
  return m_absent.contains(_object);
}

void Creations::ForgetAbsent() noexcept
{
  m_absent.clear();
}

} // namespace Neuron::BrokerCore
