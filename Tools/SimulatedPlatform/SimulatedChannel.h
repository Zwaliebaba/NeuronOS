// Tools/SimulatedPlatform/SimulatedChannel.h
//
// One channel, between two ends that may each move from process to process until its holder uses it (ADR-025, ADR-045).
// A message takes a while to arrive, and messages arrive in the order they were sent. When a process ends, what it had
// sent and had not yet arrived is lost from some message on: a port that closes takes with it what the platform had
// not yet accepted.
#pragma once

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Tools/SimulatedPlatform/Schedule.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::SimulatedPlatform
{

class SimulatedPort;

/// Which of a channel's two ends.
enum class ChannelSide : std::uint8_t
{
  First,
  Second
};

class SimulatedChannel : public std::enable_shared_from_this<SimulatedChannel>
{
public:
  SimulatedChannel(Schedule& _schedule, const DelayRange& _delay) noexcept;

  /// The end is this process's now, under this number, and has not been used by it.
  void Give(ChannelSide _side, SimulatedPort& _holder, Platform::ChannelId _id) noexcept;

  /// Whether the end's holder has sent on it, or waited since it got it: it then stays where it is.
  [[nodiscard]] bool Used(ChannelSide _side) const noexcept;

  /// The holder waits: from now on it hears what arrives, and first what already has.
  void Listen(ChannelSide _side) noexcept;

  [[nodiscard]] std::expected<void, Platform::PortFault> Send(ChannelSide _side, std::span<const std::uint8_t> _bytes) noexcept;

  /// Closes an end. What it sent still arrives at the other, and then that it closed.
  void Close(ChannelSide _side) noexcept;

  /// The process that sent from this end is gone, and some of what it sent goes with it: none, or all after some message.
  void LoseUnarrived(ChannelSide _side) noexcept;

  /// Whether a process has this end, or had it. A door's outer end has nobody until somebody comes through.
  [[nodiscard]] bool HasHolder(ChannelSide _side) const noexcept;

  [[nodiscard]] bool IsClosed(ChannelSide _side) const noexcept;

  /// Whether something sent from this end has not arrived.
  [[nodiscard]] bool HasUnarrived(ChannelSide _side) const noexcept;

private:
  struct Message
  {
    std::vector<std::uint8_t> bytes;
    Schedule::Ticket arrival;
  };

  /// One end, and what is on its way to it or waits there to be taken.
  struct End
  {
    SimulatedPort* holder = nullptr;
    Platform::ChannelId id{};
    bool sent = false;
    bool listening = false; // its holder has waited since it got it
    bool closed = false;
    bool otherGone = false; // the other end's closing has arrived
    bool toldFull = false;
    std::deque<Message> coming;
    std::size_t comingBytes = 0;
    std::size_t arrivedCount = 0; // of coming, from the front
    std::uint64_t lastArrivalNanoseconds = 0;
  };

  [[nodiscard]] End& EndOf(ChannelSide _side) noexcept;
  [[nodiscard]] const End& EndOf(ChannelSide _side) const noexcept;
  void Announce(ChannelSide _side) noexcept;
  void AnnounceClosed(ChannelSide _side) noexcept;
  [[nodiscard]] std::optional<Platform::Event> Take(ChannelSide _side) noexcept;

  Schedule& m_schedule;
  DelayRange m_delay;
  std::array<End, 2> m_ends{};
};

} // namespace Neuron::SimulatedPlatform
