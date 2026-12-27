// ObjectStoreCore/ObjectStore.cpp
#include "pch.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "Encoding/NodeCalls.h"

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "ObjectStoreCore/StoreAnswers.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <expected>
#include <string>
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

ObjectStore::ObjectStore(Platform::Port& _port, std::uint64_t _heldBytesMax, const RewriteRule& _rule, const HistoryRule& _history,
                         const DayCountRule& _days) noexcept
  : m_port(_port),
    m_storage(_port, _heldBytesMax, _rule, _days, _history),
    m_sync(m_storage, _history),
    m_node(_port)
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
  // An event of the node's byte store is the node's alone.
  if (!m_node.Handle(_event))
  {
    m_storage.Handle(_event);
  }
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
      Refuse(*m_launcher, arrived->call);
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
      else if (link == m_broker.get())
      {
        m_sync.OnBrokerEvent(*event, m_port.MonotonicNanoseconds());
      }
      else
      {
        m_sync.OnRuntimeEvent(*event);
      }
    }
  }
}

void ObjectStore::OnServiceCall(Ipc::ChannelLink& _link, const Ipc::CallArrived& _arrived) noexcept
{
  // It may have waited while the byte store was read.
  if (m_stopCall || _arrived.deadlineNanoseconds <= m_port.MonotonicNanoseconds())
  {
    Refuse(_link, _arrived.call);
    return;
  }
  OpenCall open{.link = &_link, .call = _arrived.call, .deadlineNanoseconds = _arrived.deadlineNanoseconds, .request = {}, .reading = {}};
  AnswerRecords unread;
  if (&_link == m_broker.get())
  {
    if (auto request = Encoding::ReadBrokerToStore(_arrived.record))
    {
      open.request = std::move(*request);
    }
    else
    {
      unread = RecordsOf(Unread<Encoding::BrokerToStoreAnswer>(), Encoding::WriteBrokerToStoreAnswer);
    }
  }
  else if (auto request = Encoding::ReadRuntimeToStore(_arrived.record))
  {
    open.request = std::move(*request);
  }
  else
  {
    unread = RecordsOf(Unread<Encoding::RuntimeToStoreAnswer>(), Encoding::WriteRuntimeToStoreAnswer);
  }
  const auto* broker = std::get_if<Encoding::BrokerToStore>(&open.request);
  if (const auto* node = unread.whole.empty() && broker != nullptr ? std::get_if<Encoding::ServeNode>(broker) : nullptr)
  {
    ServeNode(_link, _arrived.call, *node);
    return;
  }
  if (!unread.whole.empty())
  {
    m_answers.push_back({.link = &_link,
                         .call = _arrived.call,
                         .receipt = m_storage.Receipt(),
                         .record = std::move(unread.whole),
                         .shortRecord = std::move(unread.brief)});
  }
  else if (m_storage.IsQuiet() || !m_heldCalls.empty())
  {
    // The last of a new store is being written. A read waits as well, so that it is answered after the writes before it.
    m_heldCalls.push_back(std::move(open));
  }
  else
  {
    AnswerOrWait(std::move(open));
  }
}

void ObjectStore::AnswerHeldCalls() noexcept
{
  while (!m_heldCalls.empty() && !m_storage.IsQuiet())
  {
    OpenCall open = std::move(m_heldCalls.front());
    m_heldCalls.pop_front();
    if (m_stopCall || open.deadlineNanoseconds <= m_port.MonotonicNanoseconds())
    {
      Refuse(*open.link, open.call);
    }
    else
    {
      AnswerOrWait(std::move(open));
    }
  }
}

void ObjectStore::ServeNode(Ipc::ChannelLink& _link, Ipc::IncomingCallId _call, const Encoding::ServeNode& _request) noexcept
{
  auto call = Encoding::ReadNodeStoreCall(_request.call);
  if (!call)
  {
    HeldAnswer unread{.link = &_link, .call = _call, .receipt = 0, .record = {}, .shortRecord = {}};
    unread.shortRecord = Encoding::WriteBrokerToStoreAnswer(Unread<Encoding::BrokerToStoreAnswer>()).value_or(std::vector<std::uint8_t>{});
    unread.record = unread.shortRecord;
    GiveAnswer(unread);
    return;
  }
  const std::uint64_t token = ++m_nodeCallCount;
  m_nodeCalls.emplace(token, std::pair{&_link, _call});
  m_node.Serve(token, std::move(*call));
}

void ObjectStore::GiveNodeAnswers() noexcept
{
  for (NodeKeeper::Served& served : m_node.TakeServed())
  {
    const auto waiting = m_nodeCalls.find(served.token);
    if (waiting == m_nodeCalls.end())
    {
      continue;
    }
    Encoding::BrokerToStoreAnswer answer = Unread<Encoding::BrokerToStoreAnswer>();
    if (auto bytes = Encoding::WriteNodeStoreAnswer(served.answer))
    {
      answer = {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::NodeServed{.answer = std::move(*bytes)}};
    }
    const AnswerRecords records = RecordsOf(answer, Encoding::WriteBrokerToStoreAnswer);
    HeldAnswer held{
      .link = waiting->second.first, .call = waiting->second.second, .receipt = 0, .record = records.whole, .shortRecord = records.brief};
    GiveAnswer(held);
    m_nodeCalls.erase(waiting);
  }
}

void ObjectStore::AnswerOrWait(OpenCall _open) noexcept
{
  switch (Answer(_open))
  {
  case Waits::ForNothing:
    break;
  case Waits::ForReading:
    m_openCalls.push_back(std::move(_open));
    break;
  case Waits::ForFetching:
    m_fetchingCalls.push_back(std::move(_open));
    break;
  }
}

ObjectStore::Waits ObjectStore::Answer(OpenCall& _open) noexcept
{
  AnswerRecords records;
  if (auto* broker = std::get_if<Encoding::BrokerToStore>(&_open.request))
  {
    const auto answer = AnswerBroker(m_storage, m_sync, *broker, _open.reading, m_port.MonotonicNanoseconds());
    if (_open.reading.IsLacking())
    {
      return Waits::ForReading;
    }
    records = RecordsOf(answer, Encoding::WriteBrokerToStoreAnswer);
  }
  else if (auto* runtime = std::get_if<Encoding::RuntimeToStore>(&_open.request))
  {
    const auto* read = std::get_if<Encoding::ReadItem>(runtime);
    if (read != nullptr && _open.isWaitedFor && !IsHere(m_storage.Index(), *read))
    {
      const bool isFirst = !std::exchange(_open.isFetching, true);
      m_sync.Keeping().NoteUse(read->object, m_port.MonotonicNanoseconds()); // so that it does not give way as it comes
      if (m_sync.Fetch(*read, isFirst))
      {
        return Waits::ForFetching;
      }
    }
    const auto answer = AnswerRuntime(m_storage, m_sync, *runtime, _open.reading, m_port.MonotonicNanoseconds());
    if (_open.reading.IsLacking())
    {
      return Waits::ForReading;
    }
    records = RecordsOf(answer, Encoding::WriteRuntimeToStoreAnswer);
  }
  // Made from the index as it is now, whenever the call came, so it waits for what is taken by now.
  m_answers.push_back({.link = _open.link,
                       .call = _open.call,
                       .receipt = m_storage.Receipt(),
                       .record = std::move(records.whole),
                       .shortRecord = std::move(records.brief)});
  return Waits::ForNothing;
}

void ObjectStore::AdvanceFetching() noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  for (OpenCall& open : std::exchange(m_fetchingCalls, {}))
  {
    if (m_stopCall || open.deadlineNanoseconds <= now)
    {
      Refuse(*open.link, open.call);
      continue;
    }
    // The item goes on being fetched, so whoever asks again later may find it.
    open.isWaitedFor = open.deadlineNanoseconds - now > FETCH_ANSWER_NANOSECONDS;
    AnswerOrWait(std::move(open));
  }
}

void ObjectStore::AdvanceReading() noexcept
{
  while (!m_openCalls.empty() && !m_storage.Failure())
  {
    OpenCall& open = m_openCalls.front();
    // A read changes nothing, so one that is given up half way was not begun as far as its caller can tell.
    if (m_stopCall || open.deadlineNanoseconds <= m_port.MonotonicNanoseconds())
    {
      Refuse(*open.link, open.call);
    }
    else
    {
      m_storage.ReadFor(open.reading);
      if (open.reading.IsLacking() || m_storage.Failure())
      {
        return;
      }
      const Waits waits = Answer(open);
      if (waits == Waits::ForReading)
      {
        continue; // what it read says what to read next
      }
      if (waits == Waits::ForFetching)
      {
        // What it was to read gave way meanwhile. It is asked for in a turn of its own, since sync had its part of this one.
        open.reading = {};
        m_fetchingCalls.push_back(std::move(open));
        m_isFetchToAsk = true;
      }
    }
    m_storage.StopReading();
    m_openCalls.pop_front();
  }
}

void ObjectStore::ReadBack() noexcept
{
  if (!m_openCalls.empty() || m_storage.Failure() || m_stopCall)
  {
    // A call goes first. What was asked for is read again when nothing waits.
    if (m_readingBack && m_openCalls.empty())
    {
      m_storage.StopReading();
    }
    m_readingBack.reset();
    return;
  }
  ContentKeeping& keeping = m_sync.Keeping();
  if (!m_readingBack)
  {
    const auto next = keeping.NextToReadBack();
    if (!next)
    {
      return;
    }
    m_readingBack.emplace(*next, ItemReading{});
  }
  auto& [item, reading] = *m_readingBack;
  const HeldItem* held = m_storage.Index().FindItem(item.first, item.second);
  const std::vector<std::uint8_t>* bytes = held == nullptr ? nullptr : reading.Find(item.first, item.second, *held);
  if (held != nullptr && bytes == nullptr)
  {
    m_storage.ReadFor(reading);
    if (reading.IsLacking() || m_storage.Failure())
    {
      return;
    }
    bytes = reading.Find(item.first, item.second, *held);
  }
  if (bytes != nullptr)
  {
    keeping.NoteReadBack(item, *bytes);
  }
  m_storage.StopReading();
  m_readingBack.reset();
}

void ObjectStore::AdvanceRewrite() noexcept
{
  m_storage.CountDays(m_port.MonotonicNanoseconds(), m_port.WallClockNanoseconds());
  m_isRewriteToGoOn = !m_stopCall && m_storage.AdvanceRewrite(m_port.MonotonicNanoseconds());
  const auto report = m_storage.TakeRewriteReport();
  if (!report)
  {
    return;
  }
  const std::string before = std::to_string(report->bytesBefore);
  switch (report->outcome)
  {
  case RewriteReport::Outcome::Done:
    Say({"the byte store was written anew without what is of no use any more: ", std::to_string(report->bytesAfter), " bytes, and ", before,
         " before."});
    return;
  case RewriteReport::Outcome::NoRoom:
    Say({"the byte store, ", before,
         " bytes, could not be written anew: there was no room for it, or the platform failed. It goes on as it is."});
    return;
  case RewriteReport::Outcome::TooSlow:
    Say({"the byte store, ", before, " bytes, could not be written anew in the time it has. It goes on as it is."});
    return;
  case RewriteReport::Outcome::NotTheSame:
    Say({"the byte store, ", before, " bytes, was not written anew: the new one would not have held the same. It goes on as it is."});
    return;
  case RewriteReport::Outcome::SpareInUse:
    Say({"the byte store, ", before, " bytes, could not be written anew: its other name is not free. It goes on as it is."});
    return;
  }
}

void ObjectStore::Refuse(Ipc::ChannelLink& _link, Ipc::IncomingCallId _call) noexcept
{
  if (!_link.Calls().Refuse(_call))
  {
    _link.Close(); // it is a call that was just handed over, so it is there to be refused
  }
}

void ObjectStore::GiveAnswer(HeldAnswer& _held) noexcept
{
  // A caller that is gone, or that waited no longer, has nobody left to answer.
  Ipc::Connection& calls = _held.link->Calls();
  const auto given = calls.Answer(_held.call, std::move(_held.record));
  if (given || given.error() != Ipc::CallFault::TooLarge)
  {
    return;
  }
  if (!calls.Answer(_held.call, std::move(_held.shortRecord)))
  {
    _held.link->Close(); // one that has no room for a few bytes breaks the rules
  }
}

void ObjectStore::GiveAnswers() noexcept
{
  while (!m_answers.empty() && m_storage.IsDurable(m_answers.front().receipt))
  {
    GiveAnswer(m_answers.front());
    m_answers.pop_front();
  }
}

Platform::NextTurn ObjectStore::EndTurn() noexcept
{
  TakeLauncherCalls();
  if (m_storage.IsOpen() && !m_storage.Failure())
  {
    AnswerHeldCalls();
    TakeServiceCalls();
    if (!m_stopCall)
    {
      // The days are counted, and the count kept, before the look at the versions: kept after it, in the turn that
      // both are due in, the count would be a write between a question to the broker and its answer, which is then
      // thrown away. In a store that takes nothing else that is every time (ADR-130).
      m_storage.CountDays(m_port.MonotonicNanoseconds(), m_port.WallClockNanoseconds());
      m_sync.Advance(m_port.MonotonicNanoseconds(), m_broker->Calls(), m_runtime->Calls());
    }
    AdvanceFetching();
    if (m_rewriteCount != m_storage.RewriteCount())
    {
      // The store is a new one, and every item is in another place. What was being read is read again from the first.
      m_rewriteCount = m_storage.RewriteCount();
      for (OpenCall& open : m_openCalls)
      {
        open.reading = {};
      }
      m_readingBack.reset();
    }
    AdvanceReading();
    ReadBack();
    AdvanceRewrite();
    m_storage.WriteWaiting();
  }
  if (const auto& failure = m_storage.Failure())
  {
    return EndForFailure(*failure);
  }
  m_node.Turn();
  if (const auto& failure = m_node.Failure())
  {
    return EndForFailure(StorageFailure{*failure});
  }
  GiveAnswers();
  GiveNodeAnswers();

  Platform::NextTurn next;
  if (m_stopCall && m_storage.IsDurable(m_storage.Receipt()))
  {
    if (!m_launcher->Calls().Answer(*m_stopCall, {}))
    {
      m_launcher->Close();
    }
    next.exitStatus = EXIT_STOPPED;
  }
  for (Ipc::ChannelLink* link : {m_launcher.get(), m_broker.get(), m_runtime.get()})
  {
    link->SendWaiting();
  }
  if (m_storage.IsOpen() && !m_stopCall)
  {
    // Only sync calls out of here, and only sync does anything without being asked. Every event of the two links has
    // been taken above, so their deadlines are those of its calls.
    next.deadlineNanoseconds =
      std::min({m_sync.NextWakeNanoseconds(), m_broker->Calls().NextDeadlineNanoseconds(), m_runtime->Calls().NextDeadlineNanoseconds()});
    const bool isReadBackDue = !m_readingBack && m_openCalls.empty() && m_sync.Keeping().NextToReadBack();
    next.deadlineNanoseconds = std::min({next.deadlineNanoseconds, m_storage.RewriteWakeNanoseconds(), m_storage.DaysWakeNanoseconds()});
    if (std::exchange(m_isFetchToAsk, false) || isReadBackDue || m_isRewriteToGoOn)
    {
      next.deadlineNanoseconds = 0; // the next one is read back in a turn of its own
    }
    for (const OpenCall& open : m_fetchingCalls)
    {
      next.deadlineNanoseconds =
        std::min(next.deadlineNanoseconds, open.deadlineNanoseconds - std::min(open.deadlineNanoseconds, FETCH_ANSWER_NANOSECONDS));
    }
  }
  return next;
}

Platform::NextTurn ObjectStore::EndForFailure(const StorageFailure& _failure) noexcept
{
  if (const auto* unread = std::get_if<StoreFault>(&_failure))
  {
    if (*unread == StoreFault::CopyOutOfPlace)
    {
      Say({"the byte stores \"", Encoding::OBJECT_STORE_NAME, "\" and \"", Encoding::OBJECT_STORE_OTHER_NAME,
           "\" do not belong together: there is half a copy with no whole store beside it, or a record of a copy where none can be. ",
           "Starting again does not help. Nothing was changed."});
    }
    else
    {
      Say({"the byte store holds what this build can't take, fault ", std::to_string(static_cast<std::uint32_t>(*unread)),
           ". Starting again does not help. Nothing was changed."});
    }
    return {.exitStatus = Encoding::STATUS_STORE_UNREAD};
  }
  if (const auto* fault = std::get_if<Platform::PortFault>(&_failure))
  {
    if (*fault == Platform::PortFault::Damaged)
    {
      const std::string_view name = m_storage.DamagedName().empty() ? Encoding::OBJECT_STORE_NAME : m_storage.DamagedName();
      if (m_storage.IsOtherWhole())
      {
        // Only one of the two ever takes records, so a whole one beside it holds all it held (ADR-114).
        Say({"the byte store \"", name, "\" is damaged, and starting again does not help. The store beside it is whole and holds ",
             "everything this one held: remove \"", name, "\" and start again. Nothing was changed."});
      }
      else
      {
        Say({"the byte store \"", name,
             "\" is damaged, and starting again does not help. Put it back from a copy, or remove it. Nothing was changed."});
      }
      return {.exitStatus = Encoding::STATUS_STORE_DAMAGED};
    }
    Say({"the byte store failed, port fault ", std::to_string(static_cast<std::uint32_t>(*fault)), "."});
  }
  return {.exitStatus = EXIT_STORE_FAILED};
}

void ObjectStore::Say(std::initializer_list<std::string_view> _parts) noexcept
{
  // Without a console there is nobody to tell.
  std::string line = "ObjectStore: ";
  for (const std::string_view part : _parts)
  {
    line += part;
  }
  static_cast<void>(m_port.WriteLine(line).has_value());
}

} // namespace Neuron::ObjectStoreCore
