// BrokerCore/Orders.cpp
#include "pch.h"
#include "BrokerCore/Orders.h"

#include "Crypto/HashKind.h"

#include <algorithm>
#include <span>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

namespace
{

/// What a write follows, with each write that was passed over replaced by what that one followed. The creation is
/// all zero.
[[nodiscard]] std::vector<Crypto::Hash256> Resolve(const HeldOrder& _order, const Crypto::Hash256& _object,
                                                   std::span<const Crypto::Hash256> _follows) noexcept
{
  std::vector<Crypto::Hash256> resolved;
  for (const Crypto::Hash256& followed : _follows)
  {
    const auto passed = _order.passedOver.find(followed);
    if (passed != _order.passedOver.end())
    {
      // Already resolved when it was passed over: a write comes after what it follows.
      resolved.insert(resolved.end(), passed->second.follows.begin(), passed->second.follows.end());
    }
    else
    {
      resolved.push_back(followed == _object ? Crypto::Hash256{} : followed);
    }
  }
  std::ranges::sort(resolved);
  const auto repeated = std::ranges::unique(resolved);
  resolved.erase(repeated.begin(), repeated.end());
  return resolved;
}

} // namespace

void Orders::SetLine(LineOf _lineOf) noexcept
{
  m_lineOf = std::move(_lineOf);
}

void Orders::Forget() noexcept
{
  for (auto& [object, order] : m_orders)
  {
    const std::optional<Crypto::Hash256> stated = order.statedHead;
    order = HeldOrder{};
    order.statedHead = stated;
  }
  m_writeCount = 0;
}

HeldOrder* Orders::Find(const Crypto::Hash256& _object) noexcept
{
  const auto found = m_orders.find(_object);
  if (found != m_orders.end() && found->second.readAt > m_checkBeganAt)
  {
    return &found->second;
  }
  if (m_checkBeganAt == 0)
  {
    return found == m_orders.end() ? nullptr : &found->second;
  }
  m_missing[_object] = found == m_orders.end() ? 0 : found->second.readCount;
  return nullptr;
}

std::vector<std::pair<Crypto::Hash256, std::uint64_t>> Orders::TakeMissing() noexcept
{
  std::vector<std::pair<Crypto::Hash256, std::uint64_t>> missing(m_missing.begin(), m_missing.end());
  m_missing.clear();
  return missing;
}

void Orders::MakeRoom(const Crypto::Hash256& _object) noexcept
{
  if (m_writeCount < ORDER_WRITES_MAX)
  {
    return;
  }
  for (auto order = m_orders.begin(); order != m_orders.end();)
  {
    if (order->first == _object)
    {
      ++order;
      continue;
    }
    m_writeCount -= order->second.writes.size();
    order = m_orders.erase(order);
  }
}

std::optional<std::uint64_t> Orders::Take(const Crypto::Hash256& _object, std::uint64_t _start, const Encoding::WritesRead& _read) noexcept
{
  HeldOrder& order = m_orders[_object];
  if (_start != order.readCount || _read.count < order.readCount)
  {
    // Not what follows what is here. All of it is read again, unless that is what this was.
    m_writeCount -= order.writes.size();
    const std::optional<Crypto::Hash256> stated = order.statedHead;
    order = HeldOrder{};
    order.statedHead = stated;
    if (_start != 0)
    {
      return 0;
    }
  }
  const std::vector<LineMember> line = m_lineOf ? m_lineOf(_object) : std::vector<LineMember>{};
  for (const std::vector<std::uint8_t>& bytes : _read.changes)
  {
    ++order.readCount;
    const auto change = Encoding::ReadChange(bytes);
    const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
    if (write == nullptr || write->object != _object)
    {
      continue; // not a write of this object: the store does not hold such a thing as one
    }
    std::vector<Crypto::Hash256> follows = Resolve(order, _object, write->follows);
    const auto member = std::ranges::find(line, change->signer.device, &LineMember::device);
    if (!line.empty() && (member == line.end() || change->place.number > member->countsThrough))
    {
      // No decision: any device of yours can sign such a write, and it must neither fill the order nor take a place in
      // it. What follows it is put after what it followed.
      if (order.passedOver.size() < ORDER_PASSED_OVER_MAX && follows.size() <= Encoding::FOLLOWED_CHANGES_MAX)
      {
        order.passedOver.emplace(Crypto::HashOf(Crypto::HashKind::Change, bytes),
                                 HeldOrder::PassedOver{.follows = std::move(follows), .isOfLine = member != line.end()});
      }
      continue;
    }
    if (order.writes.size() >= Rules::ORDER_ENTRY_CEILING)
    {
      order.isTooLong = true;
      continue;
    }
    MakeRoom(_object);
    OrderWrite& kept = order.writes.emplace_back();
    ++m_writeCount;
    kept.name = Crypto::HashOf(Crypto::HashKind::Change, bytes);
    if (follows.size() == 1)
    {
      kept.follows = follows.front();
    }
    kept.signer = change->signer;
    kept.place = change->place;
    kept.position = change->position;
  }
  order.judgedInPass = 0;
  // A store that says there is more and gives none would be asked for ever.
  if (!_read.isLast && !_read.changes.empty())
  {
    return order.readCount;
  }
  order.readAt = ++m_now;
  return std::nullopt;
}

void Orders::TakeNone(const Crypto::Hash256& _object) noexcept
{
  HeldOrder& order = m_orders[_object];
  m_writeCount -= order.writes.size();
  order = HeldOrder{};
  order.readAt = ++m_now;
}

std::uint64_t Orders::BeginCheck() noexcept
{
  return ++m_now;
}

void Orders::SetCheck(std::uint64_t _beganAt) noexcept
{
  m_checkBeganAt = _beganAt;
}

void Orders::BeginPass() noexcept
{
  ++m_pass;
}

std::uint64_t Orders::Pass() const noexcept
{
  return m_pass;
}

void Orders::Outdate(const Crypto::Hash256& _object) noexcept
{
  if (const auto found = m_orders.find(_object); found != m_orders.end())
  {
    found->second.readAt = 0;
  }
}

} // namespace Neuron::BrokerCore
