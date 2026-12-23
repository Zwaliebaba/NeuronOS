// BrokerCore/CheckRunner.h
//
// Makes a check that may need the creation of an object the broker does not have at hand (ADR-050), or the writes of an
// object whose order an heir decides (ADR-077). The check is made whole, and changes nothing before it has an answer.
// Where something was missing it is read from the object store and the check is made again.
#pragma once

#include "BrokerCore/Creations.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/Orders.h"
#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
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

  /// All outlive the runner.
  CheckRunner(Neighbor& _store, Creations& _creations, Orders& _orders) noexcept;

  void Run(Check&& _check) noexcept;

private:
  struct Running
  {
    Check check;
    std::set<Crypto::Hash256> absent;
    std::size_t roundCount = 0;
    std::size_t awaitedCount = 0;
    std::uint64_t beganAt = 0; // by the orders' count
  };

  void Attempt(const std::shared_ptr<Running>& _running) noexcept;
  void ReadWrites(const std::shared_ptr<Running>& _running, const Crypto::Hash256& _object, std::uint64_t _start) noexcept;
  void EndOne(const std::shared_ptr<Running>& _running) noexcept;

  Neighbor& m_store;
  Creations& m_creations;
  Orders& m_orders;
};

} // namespace Neuron::BrokerCore
