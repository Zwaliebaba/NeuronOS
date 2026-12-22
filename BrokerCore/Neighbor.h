// BrokerCore/Neighbor.h
//
// The broker's end of its channel to another service, and the calls it makes there (ADR-050). A call waits here while the
// other end has no room for it, and every one ends in one call of its continuation, in a later turn or in this one.
#pragma once

#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{

/// How a call to a neighbor ended: with an answer's record, or without one.
using CallResult = std::variant<std::vector<std::uint8_t>, Ipc::CallEnd>;
using OnResult = std::function<void(CallResult&&)>;

class Neighbor
{
public:
  Neighbor(Platform::Port& _port, Platform::ChannelId _channel, const Ipc::Window& _window) noexcept;

  /// The other end was replaced by a new process, which this channel leads to. Every call to the old one ends, and
  /// nothing of it is carried over: the new one was asked nothing.
  void Replace(Platform::ChannelId _channel) noexcept;

  /// Makes a call when there is room for it. The deadline is on the monotonic clock, or Ipc::NO_DEADLINE.
  void Call(std::vector<std::uint8_t>&& _record, std::uint32_t _answerBytesMax, std::uint64_t _deadlineNanoseconds,
            OnResult&& _onResult) noexcept;
  /// How many calls wait for room.
  [[nodiscard]] std::size_t WaitingCount() const noexcept;

  /// Answers one of the other end's calls. False when the caller left too little room: it still waits.
  [[nodiscard]] bool Answer(Ipc::IncomingCallId _call, std::vector<std::uint8_t>&& _record) noexcept;
  void Refuse(Ipc::IncomingCallId _call) noexcept;

  void Handle(const Platform::Event& _event) noexcept;
  /// The next call the other end makes, after settling every answer that came before it. None when there is nothing more.
  [[nodiscard]] std::optional<Ipc::CallArrived> NextCall() noexcept;
  /// Makes the calls that wait, as far as there is room, and sends what is to be sent.
  void Send(std::uint64_t _nowNanoseconds) noexcept;

  /// Whether Send has something to do that it had not when it was last called.
  [[nodiscard]] bool IsDue() const noexcept;
  [[nodiscard]] bool IsClosed() const noexcept;
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() noexcept;

private:
  struct WaitingCall
  {
    std::vector<std::uint8_t> record;
    std::uint32_t answerBytesMax;
    std::uint64_t deadlineNanoseconds;
    OnResult onResult;
  };

  void Settle(Ipc::OutgoingCallId _call, CallResult&& _result) noexcept;

  Platform::Port& m_port;
  Ipc::Window m_window;
  std::unique_ptr<Ipc::ChannelLink> m_link;
  std::deque<WaitingCall> m_waiting;
  std::map<Ipc::OutgoingCallId, OnResult> m_made;
  bool m_hasAnswered = false; // since Send was last called
  bool m_isFull = false;      // until the other end says that there is room again
  bool m_isClosed = false;
};

} // namespace Neuron::BrokerCore
