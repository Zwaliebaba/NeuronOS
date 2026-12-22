// BrokerCore/CheckRunner.h
//
// Makes a check that may need the creation of an object the broker does not have at hand (ADR-050). The check is made
// whole, and changes nothing before it has an answer. Where a creation was missing it is read from the object store and
// the check is made again.
#pragma once

#include "BrokerCore/Creations.h"
#include "BrokerCore/Neighbor.h"
#include "Crypto/Hash256.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <set>

namespace Neuron::BrokerCore
{

enum class CheckStep : std::uint8_t
{
  Done,
  NeedsCreations
};

/// How many times creations are read for one check: the object, its task, and what a delegation leads through.
inline constexpr std::size_t CHECK_ROUNDS_MAX = 20;

class CheckRunner
{
public:
  /// Told with true that the attempt is the last, a check has to end: what is still missing then is not here.
  using Check = std::function<CheckStep(bool)>;

  /// Both outlive the runner.
  CheckRunner(Neighbor& _store, Creations& _creations) noexcept;

  void Run(Check&& _check) noexcept;

private:
  struct Running
  {
    Check check;
    std::set<Crypto::Hash256> absent;
    std::size_t roundCount = 0;
    std::size_t awaitedCount = 0;
  };

  void Attempt(const std::shared_ptr<Running>& _running) noexcept;

  Neighbor& m_store;
  Creations& m_creations;
};

} // namespace Neuron::BrokerCore
