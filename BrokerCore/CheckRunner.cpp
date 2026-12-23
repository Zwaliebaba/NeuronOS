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
// A part of the store's answer (ObjectStoreCore/StoreAnswers.h), which one change may pass, and what stands around it.
constexpr std::uint32_t WRITES_ANSWER_BYTES_MAX =
  (std::uint32_t{1} << 20u) + static_cast<std::uint32_t>(Encoding::CHANGE_BYTES_MAX) + 65536;

} // namespace

CheckRunner::CheckRunner(Neighbor& _store, Creations& _creations, Orders& _orders) noexcept
  : m_store(_store),
    m_creations(_creations),
    m_orders(_orders)
{
}

void CheckRunner::Run(Check&& _check) noexcept
{
  auto running = std::make_shared<Running>();
  running->check = std::move(_check);
  running->beganAt = m_orders.BeginCheck();
  Attempt(running);
}

void CheckRunner::Attempt(const std::shared_ptr<Running>& _running) noexcept
{
  for (const Crypto::Hash256& object : _running->absent)
  {
    m_creations.AddAbsent(object);
  }
  static_cast<void>(m_creations.TakeMissing());
  static_cast<void>(m_orders.TakeMissing());
  m_orders.BeginPass();
  m_orders.SetCheck(_running->beganAt);
  const CheckStep step = _running->check(false);
  m_orders.SetCheck(0);
  const std::vector<Crypto::Hash256> missing = m_creations.TakeMissing();
  const std::vector<std::pair<Crypto::Hash256, std::uint64_t>> missingOrders = m_orders.TakeMissing();
  const bool isNothingMissing = missing.empty() && missingOrders.empty();
  if (step == CheckStep::NeedsCreations && (isNothingMissing || ++_running->roundCount > CHECK_ROUNDS_MAX))
  {
    // With whatever is here, however old.
    static_cast<void>(_running->check(true));
    static_cast<void>(m_creations.TakeMissing());
    static_cast<void>(m_orders.TakeMissing());
  }
  m_creations.ForgetAbsent();
  if (step == CheckStep::Done || isNothingMissing || _running->roundCount > CHECK_ROUNDS_MAX)
  {
    return;
  }
  _running->awaitedCount = missing.size() + missingOrders.size();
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
                   EndOne(_running);
                 });
  }
  for (const auto& [object, start] : missingOrders)
  {
    ReadWrites(_running, object, start);
  }
}

void CheckRunner::ReadWrites(const std::shared_ptr<Running>& _running, const Crypto::Hash256& _object, std::uint64_t _start) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::ReadWrites{.object = _object, .start = _start});
  m_store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), WRITES_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
               [this, _running, _object, _start](CallResult&& _result)
               {
                 const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                 if (bytes == nullptr)
                 {
                   return;
                 }
                 const auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
                 const auto* read = answer && answer->results ? std::get_if<Encoding::WritesRead>(&*answer->results) : nullptr;
                 if (read == nullptr)
                 {
                   m_orders.TakeNone(_object);
                 }
                 else if (const auto next = m_orders.Take(_object, _start, *read))
                 {
                   ReadWrites(_running, _object, *next);
                   return;
                 }
                 EndOne(_running);
               });
}

void CheckRunner::EndOne(const std::shared_ptr<Running>& _running) noexcept
{
  if (--_running->awaitedCount == 0)
  {
    Attempt(_running);
  }
}

} // namespace Neuron::BrokerCore
