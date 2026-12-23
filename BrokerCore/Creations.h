// BrokerCore/Creations.h
//
// What the changes that created objects say, kept while it is of use (ADR-050). An object is named by the hash of the
// change that created it, so what is read here is what was declared, whoever handed it over.
//
// A check asks for the creations it needs and may find that one is not here. It then says so and does nothing else, the
// missing ones are read from the object store, and the check is made again from the start.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Change.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// Creations kept at once (AGENTS.md R16). They are small and never change, so any of them may be dropped and read again.
inline constexpr std::size_t CREATIONS_MAX = 16384;

class Creations
{
public:
  /// What an object was created as, or none: either it is missing here, or the store has said that it holds none. Only
  /// the first is noted for TakeMissing.
  [[nodiscard]] const Encoding::CreateObject* Find(const Crypto::Hash256& _object) noexcept;

  /// The objects that were asked for and are not here, each once. They are forgotten with it.
  [[nodiscard]] std::vector<Crypto::Hash256> TakeMissing() noexcept;

  /// Takes the change that created an object. False when it is not that object's.
  bool Add(const Crypto::Hash256& _object, std::span<const std::uint8_t> _change) noexcept;
  /// The store holds no such object at present. It holds until ForgetAbsent, since sync may bring it.
  void AddAbsent(const Crypto::Hash256& _object) noexcept;
  void ForgetAbsent() noexcept;
  /// Whether the store has said that it holds none.
  [[nodiscard]] bool IsAbsent(const Crypto::Hash256& _object) const noexcept;

private:
  std::map<Crypto::Hash256, Encoding::CreateObject> m_creations;
  std::set<Crypto::Hash256> m_absent;
  std::set<Crypto::Hash256> m_missing;
};

} // namespace Neuron::BrokerCore
