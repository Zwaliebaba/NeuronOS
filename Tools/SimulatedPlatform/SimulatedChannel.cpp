// Tools/SimulatedPlatform/SimulatedChannel.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/SimulatedChannel.h"

#include "Platform/Port.h"
#include "Tools/SimulatedPlatform/SimulatedPort.h"

#include <algorithm>
#include <utility>

namespace Neuron::SimulatedPlatform
{

namespace
{

ChannelSide Other(ChannelSide _side) noexcept
{
  return _side == ChannelSide::First ? ChannelSide::Second : ChannelSide::First;
}

} // namespace

SimulatedChannel::SimulatedChannel(Schedule& _schedule, const DelayRange& _delay) noexcept
  : m_schedule(_schedule),
    m_delay(_delay)
{
}

SimulatedChannel::End& SimulatedChannel::EndOf(ChannelSide _side) noexcept
{
  return _side == ChannelSide::First ? m_ends[0] : m_ends[1];
}

const SimulatedChannel::End& SimulatedChannel::EndOf(ChannelSide _side) const noexcept
{
  return _side == ChannelSide::First ? m_ends[0] : m_ends[1];
}

void SimulatedChannel::Give(ChannelSide _side, SimulatedPort& _holder, Platform::ChannelId _id) noexcept
{
  End& end = EndOf(_side);
  end.holder = &_holder;
  end.id = _id;
}

bool SimulatedChannel::Used(ChannelSide _side) const noexcept
{
  const End& end = EndOf(_side);
  return end.sent || end.listening;
}

void SimulatedChannel::Listen(ChannelSide _side) noexcept
{
  End& end = EndOf(_side);
  end.listening = true;
  for (std::size_t index = 0; index < end.arrivedCount; ++index)
    Announce(_side);
  if (end.otherGone)
    AnnounceClosed(_side);
}

std::expected<void, Platform::PortFault> SimulatedChannel::Send(ChannelSide _side, std::span<const std::uint8_t> _bytes) noexcept
{
  End& from = EndOf(_side);
  End& to = EndOf(Other(_side));
  if (_bytes.size() > Platform::CHANNEL_MESSAGE_BYTES_MAX)
    return std::unexpected(Platform::PortFault::Invalid);
  if (from.otherGone || to.holder == nullptr)
    return std::unexpected(Platform::PortFault::Closed);
  if (to.coming.size() >= Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX ||
      to.comingBytes + _bytes.size() > Platform::CHANNEL_BYTES_IN_FLIGHT_MAX)
  {
    from.toldFull = true;
    return std::unexpected(Platform::PortFault::Full);
  }
  from.sent = true;
  if (to.closed)
    return {}; // the news that it closed is still on its way, and this is lost
  to.lastArrivalNanoseconds = m_schedule.Later(m_delay, to.lastArrivalNanoseconds);
  const Schedule::Ticket arrival = m_schedule.At(to.lastArrivalNanoseconds,
                                                 [channel = weak_from_this().lock(), side = Other(_side)]() noexcept
                                                 {
                                                   End& end = channel->EndOf(side);
                                                   ++end.arrivedCount;
                                                   if (end.listening)
                                                     channel->Announce(side);
                                                 });
  to.coming.push_back({{_bytes.begin(), _bytes.end()}, arrival});
  to.comingBytes += _bytes.size();
  return {};
}

void SimulatedChannel::Close(ChannelSide _side) noexcept
{
  End& end = EndOf(_side);
  if (end.closed)
    return;
  end.closed = true;
  for (const Message& message : end.coming)
    m_schedule.Cancel(message.arrival);
  end.coming.clear();
  end.comingBytes = 0;
  end.arrivedCount = 0;

  End& other = EndOf(Other(_side));
  if (other.closed)
    return;
  other.lastArrivalNanoseconds = m_schedule.Later(m_delay, other.lastArrivalNanoseconds);
  m_schedule.At(other.lastArrivalNanoseconds,
                [channel = weak_from_this().lock(), side = Other(_side)]() noexcept
                {
                  End& told = channel->EndOf(side);
                  told.otherGone = true;
                  told.toldFull = false;
                  if (told.listening)
                    channel->AnnounceClosed(side);
                });
}

void SimulatedChannel::LoseUnarrived(ChannelSide _side) noexcept
{
  End& to = EndOf(Other(_side));
  const std::size_t unarrivedCount = to.coming.size() - to.arrivedCount;
  const auto keptCount = static_cast<std::size_t>(m_schedule.Decisions().Pick(unarrivedCount + 1));
  while (to.coming.size() > to.arrivedCount + keptCount)
  {
    m_schedule.Cancel(to.coming.back().arrival);
    to.comingBytes -= to.coming.back().bytes.size();
    to.coming.pop_back();
  }
}

bool SimulatedChannel::HasHolder(ChannelSide _side) const noexcept
{
  return EndOf(_side).holder != nullptr;
}

bool SimulatedChannel::IsClosed(ChannelSide _side) const noexcept
{
  return EndOf(_side).closed;
}

bool SimulatedChannel::HasUnarrived(ChannelSide _side) const noexcept
{
  const End& to = EndOf(Other(_side));
  return to.coming.size() > to.arrivedCount;
}

void SimulatedChannel::Announce(ChannelSide _side) noexcept
{
  EndOf(_side).holder->Arrive([channel = weak_from_this().lock(), _side]() noexcept { return channel->Take(_side); });
}

void SimulatedChannel::AnnounceClosed(ChannelSide _side) noexcept
{
  EndOf(_side).holder->Arrive(
    [channel = weak_from_this().lock(), _side]() noexcept -> std::optional<Platform::Event>
    {
      const End& end = channel->EndOf(_side);
      if (end.closed)
        return std::nullopt;
      return Platform::ChannelClosed{end.id};
    });
}

std::optional<Platform::Event> SimulatedChannel::Take(ChannelSide _side) noexcept
{
  End& end = EndOf(_side);
  if (end.closed)
    return std::nullopt;
  std::vector<std::uint8_t> bytes = std::move(end.coming.front().bytes);
  end.coming.pop_front();
  end.comingBytes -= bytes.size();
  --end.arrivedCount;

  End& sender = EndOf(Other(_side));
  if (sender.toldFull && end.coming.size() < Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX &&
      end.comingBytes + Platform::CHANNEL_MESSAGE_BYTES_MAX <= Platform::CHANNEL_BYTES_IN_FLIGHT_MAX)
  {
    sender.toldFull = false;
    sender.holder->Arrive(
      [channel = weak_from_this().lock(), side = Other(_side)]() noexcept -> std::optional<Platform::Event>
      {
        const End& writable = channel->EndOf(side);
        if (writable.closed || writable.otherGone)
          return std::nullopt;
        return Platform::ChannelWritable{writable.id};
      });
  }
  return Platform::MessageArrived{end.id, end.holder->Hold(std::move(bytes))};
}

} // namespace Neuron::SimulatedPlatform
