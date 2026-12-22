// BrokerCore/CheckRunner.cpp
#include "pch.h"
#include "BrokerCore/CheckRunner.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"

#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint32_t CREATION_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::CHANGE_BYTES_MAX) + 256;

} // namespace

CheckRunner::CheckRunner(Neighbor& _store, Creations& _creations) noexcept
  : m_store(_store),
    m_creations(_creations)
{
}

void CheckRunner::Run(Check&& _check) noexcept
{
  auto running = std::make_shared<Running>();
  running->check = std::move(_check);
  Attempt(running);
}

void CheckRunner::Attempt(const std::shared_ptr<Running>& _running) noexcept
{
  for (const Crypto::Hash256& object : _running->absent)
  {
    m_creations.AddAbsent(object);
  }
  static_cast<void>(m_creations.TakeMissing());
  const CheckStep step = _running->check(false);
  const std::vector<Crypto::Hash256> missing = m_creations.TakeMissing();
  if (step == CheckStep::NeedsCreations && (missing.empty() || ++_running->roundCount > CHECK_ROUNDS_MAX))
  {
    static_cast<void>(_running->check(true));
    static_cast<void>(m_creations.TakeMissing());
  }
  m_creations.ForgetAbsent();
  if (step == CheckStep::Done || missing.empty() || _running->roundCount > CHECK_ROUNDS_MAX)
  {
    return;
  }
  _running->awaitedCount = missing.size();
  for (const Crypto::Hash256& object : missing)
  {
    auto record = Encoding::WriteBrokerToStore(Encoding::ReadCreation{object});
    m_store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), CREATION_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                 [this, _running, object](CallResult&& _result)
                 {
                   const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                   if (bytes == nullptr)
                   {
                     return; // the store is gone, and with it whoever would be answered
                   }
                   const auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
                   const auto* read = answer && answer->results ? std::get_if<Encoding::CreationRead>(&*answer->results) : nullptr;
                   if (read == nullptr || !m_creations.Add(object, read->change))
                   {
                     _running->absent.insert(object);
                   }
                   if (--_running->awaitedCount == 0)
                   {
                     Attempt(_running);
                   }
                 });
  }
}

} // namespace Neuron::BrokerCore
