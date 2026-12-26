// BrokerCore/Committer.cpp
#include "pch.h"
#include "BrokerCore/Committer.h"

#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

/// A refusal carries the served intent that was known, with its reply of up to KEPT_BYTES_MAX.
constexpr std::uint32_t COMMITTED_ANSWER_BYTES_MAX = std::uint32_t{2} * 1024 * 1024;

} // namespace

Committer::Committer(Neighbor& _store, const Crypto::Hash256& _device, const Signer* _signer, ChainBook& _chains) noexcept
  : m_store(_store),
    m_device(_device),
    m_signer(_signer),
    m_chains(_chains),
    m_end(_chains.EndOf(_device))
{
}

void Committer::Commit(Build&& _build, OnCommitted&& _onCommitted) noexcept
{
  if (m_hasEnded)
  {
    _onCommitted({.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .refusal = {}});
    return;
  }
  m_waiting.push_back({std::move(_build), std::move(_onCommitted)});
}

bool Committer::IsDue() const noexcept
{
  return !m_isUnderWay && !m_isLost && !m_waiting.empty();
}

bool Committer::IsLost() const noexcept
{
  return m_isLost;
}

void Committer::GiveUp() noexcept
{
  m_isLost = true;
}

void Committer::End() noexcept
{
  m_hasEnded = true;
  // Each may ask for another commit, which is answered at once from now on.
  std::deque<Waiting> waiting = std::exchange(m_waiting, {});
  for (const Waiting& commit : waiting)
  {
    commit.onCommitted({.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .refusal = {}});
  }
}

void Committer::Turn() noexcept
{
  while (IsDue())
  {
    const Waiting next = std::move(m_waiting.front());
    m_waiting.pop_front();
    const Encoding::ChainPlace place{.number = m_end.number + 1, .previous = m_end.hash};
    std::optional<CommitPlan> plan = next.build(place);
    if (!plan)
    {
      continue;
    }
    std::optional<Encoding::ItemLink> link;
    if (plan->item && m_signer == nullptr)
    {
      // A locked device has no key that signs for a place on its chain.
      next.onCommitted(
        {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked), .refusal = {}});
      continue;
    }
    if (plan->item)
    {
      link = Encoding::ItemLink{.number = place.number, .hash = Encoding::LinkOf(m_device, place, plan->item->kind, plan->item->name)};
    }
    auto record = Encoding::WriteBrokerToStore(Encoding::CommitEntries{std::move(plan->entries)});
    if (!record)
    {
      next.onCommitted({.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(PCode::Detail::TooLarge), .refusal = {}});
      continue;
    }
    m_isUnderWay = true;
    // Without a deadline: an answer that came too late would leave the end of the chain unknown.
    m_store.Call(std::move(*record), COMMITTED_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                 [this, link, onCommitted = next.onCommitted](CallResult&& _result) { Settle(std::move(_result), link, onCommitted); });
  }
}

void Committer::Settle(CallResult&& _result, const std::optional<Encoding::ItemLink>& _link, const OnCommitted& _onCommitted) noexcept
{
  m_isUnderWay = false;
  const auto* record = std::get_if<std::vector<std::uint8_t>>(&_result);
  if (record == nullptr)
  {
    const auto* end = std::get_if<Ipc::CallEnd>(&_result);
    if (end != nullptr && *end == Ipc::CallEnd::NotStarted)
    {
      _onCommitted({.outcome = PCode::Outcome::Busy, .detail = 0, .refusal = {}});
      return;
    }
    m_isLost = true;
    return;
  }
  auto answer = Encoding::ReadBrokerToStoreAnswer(*record);
  const bool isOurs = answer && Encoding::AnswersRequest(*answer, Encoding::BrokerToStore{Encoding::CommitEntries{}});
  if (!isOurs || PCode::EffectOf(answer->outcome) == PCode::Effect::Unknown ||
      answer->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::ChainMoved))
  {
    m_isLost = true;
    return;
  }
  if (PCode::EffectOf(answer->outcome) == PCode::Effect::Done && _link && m_signer != nullptr)
  {
    m_end = *_link;
    m_chains.Append(m_device, m_signer->Name().certificate, *_link);
  }
  CommitEnd end{.outcome = answer->outcome, .detail = answer->detail, .refusal = {}};
  if (auto* committed = answer->results ? std::get_if<Encoding::EntriesCommitted>(&*answer->results) : nullptr)
  {
    end.refusal = std::move(committed->refusal);
  }
  _onCommitted(std::move(end));
}

} // namespace Neuron::BrokerCore
