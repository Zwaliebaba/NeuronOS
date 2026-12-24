// SecurityKeyCore/SecurityKeyProgram.cpp
#include "pch.h"
#include "SecurityKeyCore/SecurityKeyProgram.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SecurityKeyQuestion.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace Neuron::SecurityKeyCore
{

namespace
{

using Encoding::SecurityKeyAskKind;
using Platform::NextTurn;
using Platform::SecurityKeyTask;

// The port bounds what the record has room for.
static_assert(Platform::SECURITY_KEY_CREDENTIAL_COUNT_MAX == Encoding::SECURITY_KEY_CREDENTIALS_MAX);
static_assert(Platform::SECURITY_KEY_ID_BYTES_MAX == Crypto::CREDENTIAL_ID_BYTES_MAX);
static_assert(Platform::SECURITY_KEY_DATA_BYTES_MAX == Crypto::AUTHENTICATOR_DATA_BYTES_MAX);
static_assert(Platform::SECURITY_KEY_SIGNATURE_BYTES_MAX == Encoding::SECURITY_KEY_DER_BYTES_MAX);
static_assert(Platform::SECURITY_KEY_NUMBER_BYTES == Encoding::SECURITY_KEY_SECRET_BYTES);
static_assert(Platform::SECURITY_KEY_NUMBER_BYTES == Crypto::HASH256_BYTES);

/// The day of a wall clock's time in UTC, such as 2026-12-24. A clock before 1970 is taken as wrong, and gives its first day.
std::string DayOf(std::int64_t _wallClockNanoseconds) noexcept
{
  constexpr std::int64_t DAY_NANOSECONDS = 86'400'000'000'000;
  constexpr std::array<int, 12> MONTH_DAYS{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const auto isLeap = [](int _year) { return _year % 4 == 0 && (_year % 100 != 0 || _year % 400 == 0); };
  int days = static_cast<int>(std::max<std::int64_t>(_wallClockNanoseconds, 0) / DAY_NANOSECONDS);
  int year = 1970;
  for (int yearDays = 365; days >= yearDays; yearDays = isLeap(year) ? 366 : 365)
  {
    days -= yearDays;
    ++year;
  }
  int month = 1;
  for (const int plainDays : MONTH_DAYS)
  {
    const int monthDays = plainDays + (month == 2 && isLeap(year) ? 1 : 0);
    if (days < monthDays)
    {
      break;
    }
    days -= monthDays;
    ++month;
  }
  const auto twoDigits = [](int _number) { return std::string(_number < 10 ? "0" : "") + std::to_string(_number); };
  return std::to_string(year) + "-" + twoDigits(month) + "-" + twoDigits(days + 1);
}

/// What the platform may show the person of a new credential. The one that signs stays on the key, where the person may find
/// it in a list beside others like it, and could delete it. So it says what it is and when it was made.
std::string TitleOf(Crypto::SecurityKeyPurpose _purpose, std::int64_t _wallClockNanoseconds) noexcept
{
  switch (_purpose)
  {
  case Crypto::SecurityKeyPurpose::Signing:
    return "NeuronCore root key, " + DayOf(_wallClockNanoseconds) + ", do not delete";
  case Crypto::SecurityKeyPurpose::RecoverySecret:
    return "NeuronCore, for recovery";
  case Crypto::SecurityKeyPurpose::UnlockingSecret:
    return "NeuronCore, for unlocking";
  }
  return {};
}

Encoding::SecurityKeyOutcome OutcomeOf(Platform::SecurityKeyOutcome _outcome) noexcept
{
  switch (_outcome)
  {
  case Platform::SecurityKeyOutcome::Answered:
    return Encoding::SecurityKeyOutcome::Answered;
  case Platform::SecurityKeyOutcome::GivenUp:
    return Encoding::SecurityKeyOutcome::GivenUp;
  case Platform::SecurityKeyOutcome::AlreadyHeld:
    return Encoding::SecurityKeyOutcome::AlreadyHeld;
  case Platform::SecurityKeyOutcome::NotASecurityKey:
    return Encoding::SecurityKeyOutcome::NotASecurityKey;
  case Platform::SecurityKeyOutcome::PlatformTooOld:
    return Encoding::SecurityKeyOutcome::WindowsTooOld;
  case Platform::SecurityKeyOutcome::KeyFull:
    return Encoding::SecurityKeyOutcome::KeyFull;
  case Platform::SecurityKeyOutcome::Refused:
    break;
  }
  return Encoding::SecurityKeyOutcome::Refused;
}

NextTurn End(std::uint32_t _exitStatus) noexcept
{
  return {.exitStatus = _exitStatus};
}

} // namespace

SecurityKeyProgram::SecurityKeyProgram(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

NextTurn SecurityKeyProgram::Start() noexcept
{
  if (m_port.StartupChannels().size() != 1 || !m_port.StartupBytes().empty())
  {
    return End(Encoding::STATUS_SECURITY_KEY_BAD_START);
  }
  m_broker = m_port.StartupChannels().front();
  m_deadlineNanoseconds = m_port.MonotonicNanoseconds() + LIFE_NANOSECONDS;
  return Turn();
}

NextTurn SecurityKeyProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (const auto* message = std::get_if<Platform::MessageArrived>(&_event))
  {
    return OnAsk(message->bytes);
  }
  if (const auto* answered = std::get_if<Platform::SecurityKeyAnswered>(&_event))
  {
    return OnAnswer(*answered);
  }
  if (std::holds_alternative<Platform::ChannelClosed>(_event))
  {
    m_broker.reset();
    return GiveUp();
  }
  if (std::holds_alternative<Platform::StopAsked>(_event) || std::holds_alternative<Platform::TimedOut>(_event))
  {
    return GiveUp();
  }
  return Turn();
}

NextTurn SecurityKeyProgram::OnAsk(std::span<const std::uint8_t> _record) noexcept
{
  const auto ask = Encoding::ReadSecurityKeyAsk(_record);
  // The port gives up on a question that is out when this process ends.
  if (m_stage != Stage::AwaitingAsk || !ask)
  {
    return End(Encoding::STATUS_SECURITY_KEY_BROKEN_CONTRACT);
  }
  if (!Ask(*ask))
  {
    return Send({.outcome = Encoding::SecurityKeyOutcome::Refused});
  }
  m_stage = Stage::AwaitingKey;
  return Turn();
}

bool SecurityKeyProgram::Ask(const Encoding::SecurityKeyAsk& _ask) noexcept
{
  Platform::SecurityKeyQuestion question{};
  std::vector<std::uint8_t> clientData;
  switch (_ask.kind)
  {
  case SecurityKeyAskKind::MakeCredential:
    question.task = SecurityKeyTask::MakeCredential;
    question.number = _ask.subject;
    question.isDiscoverable = _ask.purpose == Crypto::SecurityKeyPurpose::Signing;
    clientData = Crypto::MakingClientData(_ask.purpose, _ask.subject);
    break;
  case SecurityKeyAskKind::Sign:
    question.task = SecurityKeyTask::Sign;
    clientData = Crypto::SigningClientData(_ask.subject);
    break;
  case SecurityKeyAskKind::GiveSecret:
    question.task = SecurityKeyTask::GiveSecret;
    question.number = _ask.subject;
    clientData = Crypto::SecretClientData(_ask.purpose, _ask.subject, _ask.fresh);
    break;
  }
  question.name = Crypto::NameOf(_ask.purpose);
  const std::string title = TitleOf(_ask.purpose, m_port.WallClockNanoseconds());
  question.title = title;
  question.clientData = clientData;
  question.credentials = std::span(_ask.credentials).first(_ask.credentialCount);
  question.isPinRequired = _ask.isPinRequired;
  return m_port.AskSecurityKey(question).has_value();
}

NextTurn SecurityKeyProgram::OnAnswer(const Platform::SecurityKeyAnswered& _answered) noexcept
{
  if (!m_broker)
  {
    return End(m_exitStatus); // nobody is left to be told
  }
  Encoding::SecurityKeyAnswer answer{.outcome = OutcomeOf(_answered.outcome)};
  if (answer.outcome == Encoding::SecurityKeyOutcome::Answered)
  {
    answer.credential = _answered.credential;
    answer.authenticatorData = _answered.authenticatorData;
    answer.signatureInDer = _answered.signature;
    answer.secret = _answered.secret;
  }
  return Send(answer);
}

NextTurn SecurityKeyProgram::Send(const Encoding::SecurityKeyAnswer& _answer) noexcept
{
  // On the heap, which the platform leaves out when it reports a fault.
  const auto record = std::make_unique<std::array<std::uint8_t, Encoding::SECURITY_KEY_ANSWER_BYTES>>();
  Encoding::SecurityKeyOutcome told = _answer.outcome;
  if (!Encoding::WriteSecurityKeyAnswer(_answer, *record))
  {
    // More than a key can say. The outcome alone always fits.
    told = Encoding::SecurityKeyOutcome::Refused;
    static_cast<void>(Encoding::WriteSecurityKeyAnswer({.outcome = told}, *record));
  }
  const bool isSent = m_broker && m_port.Send(*m_broker, *record).has_value();
  Crypto::SecureWipeObject(*record);
  // A key that holds a credential already was there, and touched, as much as one that answered.
  if (isSent && (told == Encoding::SecurityKeyOutcome::Answered || told == Encoding::SecurityKeyOutcome::AlreadyHeld))
  {
    m_exitStatus = Encoding::STATUS_SECURITY_KEY_ANSWERED;
  }
  if (!isSent)
  {
    return End(m_exitStatus);
  }
  m_stage = Stage::AwaitingBroker;
  m_deadlineNanoseconds = m_port.MonotonicNanoseconds() + LAST_WAIT_NANOSECONDS;
  return Turn();
}

NextTurn SecurityKeyProgram::GiveUp() noexcept
{
  if (m_stage == Stage::AwaitingKey)
  {
    m_port.GiveUpSecurityKey();
    m_stage = Stage::GivingUp;
    m_deadlineNanoseconds = m_port.MonotonicNanoseconds() + LAST_WAIT_NANOSECONDS;
    return Turn();
  }
  // While it is giving up, the broker's end says nothing about how long the platform takes.
  if (m_stage == Stage::GivingUp && m_port.MonotonicNanoseconds() < m_deadlineNanoseconds)
  {
    return Turn();
  }
  return End(m_exitStatus);
}

NextTurn SecurityKeyProgram::Turn() const noexcept
{
  return {.deadlineNanoseconds = m_deadlineNanoseconds};
}

} // namespace Neuron::SecurityKeyCore
