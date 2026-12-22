// BrokerCore/Neighbor.cpp
#include "pch.h"
#include "BrokerCore/Neighbor.h"

#include <algorithm>
#include <utility>

namespace Neuron::BrokerCore
{

Neighbor::Neighbor(Platform::Port& _port, Platform::ChannelId _channel, const Ipc::Window& _window) noexcept
  : m_port(_port),
    m_window(_window),
    m_link(std::make_unique<Ipc::ChannelLink>(_port, _channel, _window))
{
}

void Neighbor::Replace(Platform::ChannelId _channel) noexcept
{
  // The old link closes its channel as it goes. The new process may be here before the old one's end is heard of.
  m_link = std::make_unique<Ipc::ChannelLink>(m_port, _channel, m_window);
  m_isFull = false;
  m_isClosed = false;
  m_hasAnswered = false;
  // A continuation may make further calls. Those are for the new process.
  for (WaitingCall& call : std::exchange(m_waiting, {}))
  {
    call.onResult(Ipc::CallEnd::NotSent);
  }
  for (auto& [number, onResult] : std::exchange(m_made, {}))
  {
    onResult(Ipc::CallEnd::Lost);
  }
}

void Neighbor::Call(std::vector<std::uint8_t>&& _record, std::uint32_t _answerBytesMax, std::uint64_t _deadlineNanoseconds,
                    OnResult&& _onResult) noexcept
{
  m_waiting.push_back({std::move(_record), _answerBytesMax, _deadlineNanoseconds, std::move(_onResult)});
}

std::size_t Neighbor::WaitingCount() const noexcept
{
  return m_waiting.size();
}

bool Neighbor::Answer(Ipc::IncomingCallId _call, std::vector<std::uint8_t>&& _record) noexcept
{
  m_hasAnswered = true;
  const auto answered = m_link->Calls().Answer(_call, std::move(_record));
  // A call that is gone, or a channel that is, has nobody left to answer.
  return answered || answered.error() != Ipc::CallFault::TooLarge;
}

void Neighbor::Refuse(Ipc::IncomingCallId _call) noexcept
{
  m_hasAnswered = true;
  static_cast<void>(m_link->Calls().Refuse(_call).has_value());
}

void Neighbor::Handle(const Platform::Event& _event) noexcept
{
  m_link->Handle(_event);
}

void Neighbor::Settle(Ipc::OutgoingCallId _call, CallResult&& _result) noexcept
{
  auto made = m_made.extract(_call);
  if (!made.empty())
  {
    made.mapped()(std::move(_result));
  }
}

std::optional<Ipc::CallArrived> Neighbor::NextCall() noexcept
{
  while (auto event = m_link->Calls().NextEvent())
  {
    if (auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
    {
      return std::move(*arrived);
    }
    if (auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
    {
      Settle(answer->call, std::move(answer->record));
    }
    else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
    {
      Settle(ended->call, ended->end);
    }
    else if (std::holds_alternative<Ipc::ConnectionClosed>(*event))
    {
      m_isClosed = true;
    }
    else if (std::holds_alternative<Ipc::RoomAgain>(*event))
    {
      m_isFull = false;
    }
    // A cancel changes nothing here: what a call asks is either short or can no longer be taken back.
  }
  return std::nullopt;
}

void Neighbor::Send(std::uint64_t _nowNanoseconds) noexcept
{
  m_hasAnswered = false;
  // A continuation may make further calls, so each one is taken out before it is told.
  std::vector<WaitingCall> late;
  for (auto call = m_waiting.begin(); call != m_waiting.end();)
  {
    if (call->deadlineNanoseconds <= _nowNanoseconds)
    {
      late.push_back(std::move(*call));
      call = m_waiting.erase(call);
    }
    else
    {
      ++call;
    }
  }
  while (!m_waiting.empty() && !m_isFull)
  {
    WaitingCall& next = m_waiting.front();
    const auto made = m_link->Calls().Call(next.record, next.answerBytesMax, next.deadlineNanoseconds);
    if (!made && made.error() == Ipc::CallFault::Full)
    {
      m_isFull = true;
      break;
    }
    if (made)
    {
      m_made[*made] = std::move(next.onResult);
    }
    else
    {
      late.push_back(std::move(next));
    }
    m_waiting.pop_front();
  }
  for (WaitingCall& call : late)
  {
    call.onResult(Ipc::CallEnd::NotSent);
  }
  m_link->SendWaiting();
}

bool Neighbor::IsDue() const noexcept
{
  return !m_isClosed && (m_hasAnswered || (!m_waiting.empty() && !m_isFull));
}

bool Neighbor::IsClosed() const noexcept
{
  return m_isClosed;
}

std::uint64_t Neighbor::NextDeadlineNanoseconds() noexcept
{
  // The connection was closed and never opened again here, so nothing of it is due.
  std::uint64_t next = m_isClosed ? Ipc::NO_DEADLINE : m_link->Calls().NextDeadlineNanoseconds();
  for (const WaitingCall& call : m_waiting)
  {
    next = std::min(next, call.deadlineNanoseconds);
  }
  return next;
}

} // namespace Neuron::BrokerCore
