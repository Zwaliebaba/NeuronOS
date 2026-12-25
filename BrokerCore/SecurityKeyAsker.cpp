// BrokerCore/SecurityKeyAsker.cpp
#include "pch.h"
#include "BrokerCore/SecurityKeyAsker.h"
#include "Platform/Program.h"

#include <algorithm>
#include <array>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

namespace
{

constexpr std::uint64_t LAUNCHER_ANSWER_NANOSECONDS = 5'000'000'000;

} // namespace

SecurityKeyAsker::SecurityKeyAsker(Platform::Port& _port, Neighbor& _launcher) noexcept
  : m_port(_port),
    m_launcher(_launcher)
{
}

SecurityKeyAsker::~SecurityKeyAsker()
{
  *m_alive = false;
}

bool SecurityKeyAsker::Ask(SecurityKeyQuestion&& _question, OnResult&& _onResult) noexcept
{
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
  if (m_asked || !WriteAsk(_question, bytes))
  {
    return false;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  Asked& asked = m_asked.emplace(Asked{.question = std::move(_question),
                                       .onResult = std::move(_onResult),
                                       .patientUntilNanoseconds = now + SECURITY_KEY_PATIENCE_NANOSECONDS,
                                       .deadlineNanoseconds = now + SECURITY_KEY_ANSWER_NANOSECONDS,
                                       .retryAtNanoseconds = {},
                                       .channel = {}});
  CallLauncher(asked);
  return true;
}

void SecurityKeyAsker::GiveUp() noexcept
{
  if (m_asked)
  {
    End(std::unexpected(SecurityKeyFault::GivenUp));
  }
}

bool SecurityKeyAsker::IsAsking() const noexcept
{
  return m_asked.has_value();
}

void SecurityKeyAsker::CallLauncher(Asked& _asked) noexcept
{
  _asked.number = ++m_lastNumber;
  _asked.retryAtNanoseconds.reset();
  auto record = Encoding::WriteLauncherCall(Encoding::AskSecurityKeyProcess{m_lastNumber});
  if (!record)
  {
    _asked.deadlineNanoseconds = 0; // no more numbers: the next turn says so
    return;
  }
  m_launcher.Call(*std::move(record), Encoding::LAUNCHER_ANSWER_BYTES, m_port.MonotonicNanoseconds() + LAUNCHER_ANSWER_NANOSECONDS,
                  [this, alive = m_alive, number = m_lastNumber](CallResult&& _result)
                  {
                    if (*alive)
                    {
                      OnLauncherAnswer(number, _result);
                    }
                  });
}

void SecurityKeyAsker::OnLauncherAnswer(std::uint64_t _number, const CallResult& _result) noexcept
{
  // The answer to a question that was given up says nothing about the one after it.
  if (!m_asked || m_asked->number != _number)
  {
    return;
  }
  const auto* record = std::get_if<std::vector<std::uint8_t>>(&_result);
  const auto answer = record != nullptr ? Encoding::ReadLauncherAnswer(*record).value_or(Encoding::LauncherAnswer::NotStarted)
                                        : Encoding::LauncherAnswer::NotStarted;
  switch (answer)
  {
  case Encoding::LauncherAnswer::Done:
    return;                               // the channel is here, or on its way
  case Encoding::LauncherAnswer::TooMany: // ordinary right after an answer, and after giving up
  case Encoding::LauncherAnswer::TooSoon:
  {
    const std::uint64_t retryAt = m_port.MonotonicNanoseconds() + SECURITY_KEY_RETRY_NANOSECONDS;
    if (retryAt < m_asked->patientUntilNanoseconds)
    {
      m_asked->retryAtNanoseconds = retryAt;
      return;
    }
    End(std::unexpected(SecurityKeyFault::TooSoon));
    return;
  }
  case Encoding::LauncherAnswer::NoScreen:
    End(std::unexpected(SecurityKeyFault::NoScreen));
    return;
  case Encoding::LauncherAnswer::NumberInUse:
  case Encoding::LauncherAnswer::NotStarted:
  case Encoding::LauncherAnswer::NoSuchInstance:
  case Encoding::LauncherAnswer::NoDoor:
  case Encoding::LauncherAnswer::NameTaken:
    break;
  }
  End(std::unexpected(SecurityKeyFault::NotAsked));
}

bool SecurityKeyAsker::TakeChannel(const Platform::ChannelHandedIn& _handed) noexcept
{
  if (_handed.label == 0 || _handed.label > m_lastNumber)
  {
    return false;
  }
  // One that was on its way when its question was given up.
  if (!m_asked || m_asked->number != _handed.label || m_asked->channel)
  {
    m_port.CloseChannel(_handed.channel);
    return true;
  }
  m_asked->channel = _handed.channel;
  // The process counts from here, and it is to end the question itself: then the person sees why Windows's window goes.
  m_asked->deadlineNanoseconds = m_port.MonotonicNanoseconds() + SECURITY_KEY_ANSWER_NANOSECONDS;
  m_asked->retryAtNanoseconds.reset();
  std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
  if (!WriteAsk(m_asked->question, bytes) || !m_port.Send(_handed.channel, bytes))
  {
    End(std::unexpected(SecurityKeyFault::NotAsked));
  }
  return true;
}

void SecurityKeyAsker::Handle(const Platform::Event& _event) noexcept
{
  if (!m_asked || !m_asked->channel)
  {
    return;
  }
  if (const auto* message = std::get_if<Platform::MessageArrived>(&_event); message != nullptr && message->channel == *m_asked->channel)
  {
    // The port wipes the message. The secret is in the result alone.
    End(JudgeAnswer(m_asked->question, message->bytes));
  }
  else if (const auto* closed = std::get_if<Platform::ChannelClosed>(&_event); closed != nullptr && closed->channel == *m_asked->channel)
  {
    End(std::unexpected(SecurityKeyFault::NotAsked));
  }
}

void SecurityKeyAsker::Turn() noexcept
{
  if (!m_asked)
  {
    return;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (m_asked->deadlineNanoseconds <= now)
  {
    End(std::unexpected(m_asked->channel ? SecurityKeyFault::GivenUp : SecurityKeyFault::NotAsked));
  }
  else if (m_asked->retryAtNanoseconds && *m_asked->retryAtNanoseconds <= now)
  {
    CallLauncher(*m_asked);
  }
}

std::uint64_t SecurityKeyAsker::NextWakeNanoseconds() const noexcept
{
  if (!m_asked)
  {
    return Platform::WAIT_FOREVER;
  }
  return std::min(m_asked->deadlineNanoseconds, m_asked->retryAtNanoseconds.value_or(Platform::WAIT_FOREVER));
}

void SecurityKeyAsker::End(SecurityKeyResult&& _result) noexcept
{
  // Whoever is told may ask the next question at once.
  const std::optional<Asked> ended = std::exchange(m_asked, std::nullopt);
  if (!ended)
  {
    return;
  }
  if (ended->channel)
  {
    m_port.CloseChannel(*ended->channel);
  }
  ended->onResult(std::move(_result));
}

} // namespace Neuron::BrokerCore
