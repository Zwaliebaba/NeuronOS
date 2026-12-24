// IntakeCore/IntakeProgram.cpp
#include "pch.h"
#include "IntakeCore/IntakeProgram.h"

#include "IntakeCore/PackageCheck.h"

#include <array>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::IntakeCore
{

using AppPackage::DoorOutcome;
using AppPackage::DoorWord;
using AppPackage::TransferState;

IntakeProgram::IntakeProgram(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

Platform::NextTurn IntakeProgram::Start() noexcept
{
  const std::span<const Platform::ChannelId> channels = m_port.StartupChannels();
  if (channels.size() != 2)
  {
    return {.exitStatus = static_cast<std::uint32_t>(IntakeExit::NotStarted)};
  }
  m_door = channels[0];
  m_runtime = channels[1];
  m_deadlineNanoseconds = m_port.MonotonicNanoseconds() + DOOR_OPEN_NANOSECONDS;
  return Next();
}

Platform::NextTurn IntakeProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event))
  {
    return {.exitStatus = static_cast<std::uint32_t>(IntakeExit::Done)};
  }
  if (const auto* message = std::get_if<Platform::MessageArrived>(&_event))
  {
    if (message->channel == m_door && !m_isTold)
    {
      OnPiece(message->bytes);
    }
  }
  else if (const auto* closed = std::get_if<Platform::ChannelClosed>(&_event))
  {
    if (closed->channel == m_runtime)
    {
      m_isRuntimeThere = false;
    }
    else
    {
      LeaveDoor();
      if (!m_isTold)
      {
        Tell(DoorOutcome::NothingWhole, std::nullopt);
      }
    }
  }
  return Next();
}

void IntakeProgram::OnPiece(std::span<const std::uint8_t> _message) noexcept
{
  switch (m_receiver.Take(_message))
  {
  case TransferState::Under:
    return;
  case TransferState::TooLarge:
    Tell(DoorOutcome::Refused, DoorWord::TooLarge);
    return;
  case TransferState::Broken:
    Tell(DoorOutcome::Refused, DoorWord::NotAPackage);
    return;
  case TransferState::Whole:
    break;
  }
  std::vector<std::uint8_t> bytes = m_receiver.TakeBytes();
  const DoorWord word = CheckPackage(bytes);
  Tell(word == DoorWord::Whole ? DoorOutcome::Handed : DoorOutcome::Refused, word);
  if (word == DoorWord::Whole)
  {
    m_sender.emplace(std::move(bytes));
  }
}

void IntakeProgram::Tell(DoorOutcome _outcome, std::optional<DoorWord> _word) noexcept
{
  m_isTold = true;
  m_deadlineNanoseconds = m_port.MonotonicNanoseconds() + WORD_READ_NANOSECONDS;
  if (_word)
  {
    // Whoever left does not hear it.
    [[maybe_unused]] const auto sent = m_port.Send(m_door, std::array{static_cast<std::uint8_t>(*_word)});
  }
  const DoorWord reason = _outcome == DoorOutcome::Refused ? _word.value_or(DoorWord::NotAPackage) : DoorWord::Whole;
  // The channel is empty until now, so it has room, unless the runtime is gone.
  [[maybe_unused]] const auto told = m_port.Send(m_runtime, AppPackage::WriteIntakeReport({.outcome = _outcome, .word = reason}));
}

void IntakeProgram::LeaveDoor() noexcept
{
  m_port.CloseChannel(m_door);
  m_isDoorOpen = false;
}

void IntakeProgram::OnTime() noexcept
{
  if (!m_isTold)
  {
    // A word finds its way only to somebody who is there, so it also tells one who came and never spoke from nobody.
    const bool isSomebodyThere = m_port.Send(m_door, std::array{static_cast<std::uint8_t>(DoorWord::TooLate)}).has_value();
    Tell(isSomebodyThere ? DoorOutcome::NothingWhole : DoorOutcome::NobodyCame, std::nullopt);
    if (isSomebodyThere)
    {
      return;
    }
  }
  LeaveDoor();
}

Platform::NextTurn IntakeProgram::Next() noexcept
{
  if (m_isDoorOpen && m_port.MonotonicNanoseconds() >= m_deadlineNanoseconds)
  {
    OnTime();
  }
  if (m_sender && m_isRuntimeThere && m_sender->Send(m_port, m_runtime) != TransferState::Under)
  {
    m_sender.reset();
  }
  // What was sent on a channel may be lost with this process, so it stays until the runtime has let go of it: that is when
  // the runtime has all it wants, or wants no package any more. Whoever is at the door gets the time to read their word.
  if (!m_isRuntimeThere && (!m_isDoorOpen || !m_isTold))
  {
    return {.exitStatus = static_cast<std::uint32_t>(IntakeExit::Done)};
  }
  return {.deadlineNanoseconds = m_isDoorOpen ? m_deadlineNanoseconds : Platform::WAIT_FOREVER};
}

} // namespace Neuron::IntakeCore
