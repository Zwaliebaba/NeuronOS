// ObjectStoreCore/ObjectStore.cpp
#include "pch.h"
#include "ObjectStoreCore/ObjectStore.h"

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "ObjectStoreCore/StoreAnswers.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <expected>
#include <format>
#include <utility>
#include <variant>

namespace Neuron::ObjectStoreCore
{
namespace
{

using Encoding::InstallationProcess;

static_assert(Encoding::SERVICE_RECORD_BYTES_MAX == Ipc::RECORD_BYTES_MAX);

/// What a service may have here at once: a few of the largest calls, and many small ones.
constexpr Ipc::Window SERVICE_WINDOW{
  .callCountMax = 256, .callBytesMax = std::uint64_t{48} << 20u, .answerBytesMax = Ipc::WINDOW_BYTES_MAX};
constexpr Ipc::Window LAUNCHER_WINDOW{
  .callCountMax = 1, .callBytesMax = Encoding::LAUNCHER_RECORD_BYTES_MAX, .answerBytesMax = Encoding::LAUNCHER_RECORD_BYTES_MAX};

struct AnswerRecords
{
  std::vector<std::uint8_t> whole;
  std::vector<std::uint8_t> brief;
};

/// To a call that is not one of those agreed on.
template <class Answer> [[nodiscard]] Answer Unread() noexcept
{
  return {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(PCode::Detail::BadValue), .results = std::nullopt};
}

/// The bytes of an answer. One that can't be written, or has no room at the caller's, is a read's: what a commit is
/// answered is small and fixed, or is the reason for a refusal, which the outcome and the detail say too.
template <class Answer, class Write> [[nodiscard]] AnswerRecords RecordsOf(const Answer& _answer, Write _write) noexcept
{
  Answer brief{.outcome = _answer.outcome, .detail = _answer.detail, .results = std::nullopt};
  if (_answer.outcome == PCode::Outcome::Done)
  {
    brief.outcome = PCode::Outcome::Rejected;
    brief.detail = static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge);
  }
  AnswerRecords records;
  records.brief = _write(brief).value_or(std::vector<std::uint8_t>{});
  records.whole = _write(_answer).value_or(records.brief);
  return records;
}

} // namespace

ObjectStore::ObjectStore(Platform::Port& _port) noexcept
  : m_port(_port),
    m_storage(_port)
{
}

ObjectStore::~ObjectStore() = default;

Platform::NextTurn ObjectStore::Start() noexcept
{
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  const auto channels = m_port.StartupChannels();
  if (!start || start->service != InstallationProcess::ObjectStore || start->channels.size() != channels.size())
  {
    return {.exitStatus = EXIT_NOT_STARTED};
  }
  for (std::size_t index = 0; index < channels.size(); ++index)
  {
    const InstallationProcess neighbor = start->channels[index];
    if (neighbor == InstallationProcess::Launcher)
    {
      m_launcher = std::make_unique<Ipc::ChannelLink>(m_port, channels[index], LAUNCHER_WINDOW);
    }
    else if (neighbor == InstallationProcess::Broker)
    {
      m_broker = std::make_unique<Ipc::ChannelLink>(m_port, channels[index], SERVICE_WINDOW);
    }
    else if (neighbor == InstallationProcess::RuntimeService)
    {
      m_runtime = std::make_unique<Ipc::ChannelLink>(m_port, channels[index], SERVICE_WINDOW);
    }
  }
  if (!m_launcher || !m_broker || !m_runtime)
  {
    return {.exitStatus = EXIT_NOT_STARTED};
  }
  m_storage.Open();
  return EndTurn();
}

Platform::NextTurn ObjectStore::OnEvent(const Platform::Event& _event) noexcept
{
  m_storage.Handle(_event);
  for (Ipc::ChannelLink* link : {m_launcher.get(), m_broker.get(), m_runtime.get()})
  {
    link->Handle(_event);
  }
  return EndTurn();
}

void ObjectStore::TakeLauncherCalls() noexcept
{
  while (const auto event = m_launcher->Calls().NextEvent())
  {
    const auto* arrived = std::get_if<Ipc::CallArrived>(&*event);
    if (arrived == nullptr)
    {
      continue;
    }
    const auto call = Encoding::ReadServiceCall(arrived->record);
    if (call && std::holds_alternative<Encoding::StopService>(*call))
    {
      m_stopCall = arrived->call;
    }
    else
    {
      static_cast<void>(m_launcher->Calls().Refuse(arrived->call));
    }
  }
}

void ObjectStore::TakeServiceCalls() noexcept
{
  for (Ipc::ChannelLink* link : {m_broker.get(), m_runtime.get()})
  {
    // What a neighbor asked before it was gone is still carried out. Its answer reaches nobody, and the launcher is
    // about to start everything again.
    while (const auto event = link->Calls().NextEvent())
    {
      if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        OnServiceCall(*link, *arrived);
      }
    }
  }
}

void ObjectStore::OnServiceCall(Ipc::ChannelLink& _link, const Ipc::CallArrived& _arrived) noexcept
{
  // It may have waited while the byte store was read.
  if (m_stopCall || _arrived.deadlineNanoseconds <= m_port.MonotonicNanoseconds())
  {
    static_cast<void>(_link.Calls().Refuse(_arrived.call));
    return;
  }
  AnswerRecords records;
  if (&_link == m_broker.get())
  {
    auto request = Encoding::ReadBrokerToStore(_arrived.record);
    records = RecordsOf(request ? AnswerBroker(m_storage, std::move(*request)) : Unread<Encoding::BrokerToStoreAnswer>(),
                        Encoding::WriteBrokerToStoreAnswer);
  }
  else
  {
    auto request = Encoding::ReadRuntimeToStore(_arrived.record);
    records = RecordsOf(request ? AnswerRuntime(m_storage, std::move(*request)) : Unread<Encoding::RuntimeToStoreAnswer>(),
                        Encoding::WriteRuntimeToStoreAnswer);
  }
  m_answers.push_back({.link = &_link,
                       .call = _arrived.call,
                       .receipt = m_storage.Receipt(),
                       .record = std::move(records.whole),
                       .shortRecord = std::move(records.brief)});
}

void ObjectStore::GiveAnswers() noexcept
{
  while (!m_answers.empty() && m_storage.IsDurable(m_answers.front().receipt))
  {
    HeldAnswer& held = m_answers.front();
    Ipc::Connection& calls = held.link->Calls();
    // A caller that is gone has nobody left to answer, and one that left no room even for the short one gave its call
    // a deadline or waits for nothing.
    if (const auto given = calls.Answer(held.call, std::move(held.record)); !given && given.error() == Ipc::CallFault::TooLarge)
    {
      static_cast<void>(calls.Answer(held.call, std::move(held.shortRecord)));
    }
    m_answers.pop_front();
  }
}

Platform::NextTurn ObjectStore::EndTurn() noexcept
{
  TakeLauncherCalls();
  if (m_storage.IsOpen() && !m_storage.Failure())
  {
    TakeServiceCalls();
    m_storage.WriteWaiting();
  }
  if (const auto& failure = m_storage.Failure())
  {
    return EndForFailure(*failure);
  }
  GiveAnswers();

  Platform::NextTurn next;
  if (m_stopCall && m_storage.IsDurable(m_storage.Receipt()))
  {
    static_cast<void>(m_launcher->Calls().Answer(*m_stopCall, {}));
    next.exitStatus = EXIT_STOPPED;
  }
  for (Ipc::ChannelLink* link : {m_launcher.get(), m_broker.get(), m_runtime.get()})
  {
    link->SendWaiting();
  }
  return next;
}

Platform::NextTurn ObjectStore::EndForFailure(const StorageFailure& _failure) noexcept
{
  if (const auto* fault = std::get_if<Platform::PortFault>(&_failure))
  {
    Say(std::format("ObjectStore: the byte store failed with {}", static_cast<std::uint32_t>(*fault)));
    return {.exitStatus = EXIT_STORE_FAILED};
  }
  Say(std::format("ObjectStore: the byte store holds what this build can't take, {}. Nothing was changed",
                  static_cast<std::uint32_t>(std::get<StoreFault>(_failure))));
  return {.exitStatus = EXIT_STORE_UNREAD};
}

void ObjectStore::Say(std::string_view _line) noexcept
{
  // Without a console there is nobody to tell.
  static_cast<void>(m_port.WriteLine(_line));
}

} // namespace Neuron::ObjectStoreCore
