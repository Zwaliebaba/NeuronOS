// RuntimeServiceCore/TaskPinning.cpp
#include "pch.h"
#include "RuntimeServiceCore/TaskPinning.h"

#include "Encoding/ServiceAnswer.h"
#include "Ipc/Frame.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
/// How often a task that is on its way is looked at, for the counts beside it: the store says only when it is ready.
constexpr std::uint64_t PROGRESS_NANOSECONDS = 10'000'000'000;
/// Of the objects of all tasks together, so that what is stated fits in a record (Encoding/ServiceAnswer.h).
constexpr std::size_t STATED_OBJECTS_MAX = 262'144;

/// Whether the store will say by itself when it stands another way, or never.
[[nodiscard]] bool IsOnItsWay(const std::optional<Encoding::OfflineStateRead>& _read) noexcept
{
  return !_read || _read->state != Encoding::OfflineState::Ready;
}

} // namespace

TaskPinning::TaskPinning(CallBook& _calls, std::function<void(const Crypto::Hash256&)> _onChange) noexcept
  : m_calls(_calls),
    m_onChange(std::move(_onChange))
{
}

void TaskPinning::OnTasks(const std::vector<TaskToPin>& _tasks) noexcept
{
  if (_tasks.empty())
  {
    return; // it would let everything go
  }
  Encoding::StatePinned wanted{.tasks = {}, .pinnedBytesMax = PINNED_CONTENT_BYTES_MAX, .recentBytesMax = RECENT_CONTENT_BYTES_MAX};
  std::size_t objectCount = 0;
  for (const TaskToPin& task : _tasks)
  {
    // One that would be stated in part would be called ready with something missing, so it is left out whole.
    if (task.objects.size() > Encoding::PINNED_OBJECTS_MAX || objectCount + task.objects.size() > STATED_OBJECTS_MAX ||
        wanted.tasks.size() == Encoding::SERVICE_LIST_MAX)
    {
      continue;
    }
    objectCount += task.objects.size();
    wanted.tasks.push_back({.task = task.task, .objects = {task.objects.begin(), task.objects.end()}});
  }
  m_wanted = std::move(wanted);
  State();
}

void TaskPinning::State() noexcept
{
  if (!m_wanted || m_isStating || m_wanted == m_stated || m_stateAtNanoseconds > m_calls.Now().monotonicNanoseconds)
  {
    return;
  }
  m_isStating = true;
  m_calls.AskStore(*m_wanted,
                   [this, stated = *m_wanted](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer) mutable
                   {
                     m_isStating = false;
                     if (!_answer || _answer->outcome != PCode::Outcome::Done)
                     {
                       m_stateAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
                       return;
                     }
                     m_stateAtNanoseconds = 0;
                     const std::optional<Encoding::StatePinned> before = std::exchange(m_stated, std::move(stated));
                     std::map<Crypto::Hash256, Followed> tasks;
                     for (const Encoding::PinnedTask& task : m_stated->tasks)
                     {
                       auto known = m_tasks.extract(task.task);
                       tasks.emplace(task.task, known.empty() ? Followed{} : std::move(known.mapped()));
                     }
                     const std::map<Crypto::Hash256, Followed> gone = std::exchange(m_tasks, std::move(tasks));
                     for (const auto& [task, followed] : gone)
                     {
                       m_onChange(task);
                     }
                     for (const Encoding::PinnedTask& task : m_stated->tasks)
                     {
                       // One that is ready and needs what it needed is asked about when the store says that it changed.
                       const Encoding::OfflineStateRead* read = StateOf(task.task);
                       if (read == nullptr || read->state != Encoding::OfflineState::Ready || !before ||
                           !std::ranges::contains(before->tasks, task))
                       {
                         Read(task.task);
                       }
                     }
                     FindMissingKeys();
                     State(); // what is wanted may be another by now
                   });
}

void TaskPinning::OnOfflineStateChanged(const Crypto::Hash256& _task) noexcept
{
  Read(_task);
}

void TaskPinning::Read(const Crypto::Hash256& _task) noexcept
{
  const auto found = m_tasks.find(_task);
  if (found == m_tasks.end())
  {
    return;
  }
  if (found->second.isAsked)
  {
    found->second.isStale = true;
    return;
  }
  found->second.isAsked = true;
  found->second.isStale = false;
  m_calls.AskStore(Encoding::ReadOfflineState{.task = _task},
                   [this, _task](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     const auto* read = _answer && _answer->outcome == PCode::Outcome::Done && _answer->results
                                          ? std::get_if<Encoding::OfflineStateRead>(&*_answer->results)
                                          : nullptr;
                     TakeRead(_task, read == nullptr ? std::nullopt : std::optional(*read));
                   });
}

void TaskPinning::TakeRead(const Crypto::Hash256& _task, std::optional<Encoding::OfflineStateRead> _read) noexcept
{
  const auto found = m_tasks.find(_task);
  if (found == m_tasks.end())
  {
    return;
  }
  Followed& followed = found->second;
  followed.isAsked = false;
  const bool isStale = std::exchange(followed.isStale, false);
  const bool isOther = followed.read != _read;
  // An answer that did not come says nothing of the task, and what was said before may be true no longer.
  followed.read = std::move(_read);
  if (IsOnItsWay(followed.read) && m_readAtNanoseconds == 0)
  {
    m_readAtNanoseconds = m_calls.Now().monotonicNanoseconds + PROGRESS_NANOSECONDS;
  }
  FindMissingKeys();
  if (isStale)
  {
    Read(_task);
  }
  if (isOther)
  {
    m_onChange(_task);
  }
}

const Encoding::OfflineStateRead* TaskPinning::StateOf(const Crypto::Hash256& _task) const noexcept
{
  const auto found = m_tasks.find(_task);
  return found == m_tasks.end() || !found->second.read ? nullptr : &*found->second.read;
}

// ── Keys ──

void TaskPinning::FindMissingKeys() noexcept
{
  std::map<Crypto::Hash256, Crypto::Hash256> missing; // epochs, with their objects
  for (const auto& [task, followed] : m_tasks)
  {
    if (!followed.read)
    {
      continue;
    }
    for (const Encoding::MissingKey& key : followed.read->missingKeys)
    {
      missing.emplace(key.epoch, key.object);
    }
  }
  std::erase_if(m_keys, [&missing](const auto& _entry) { return !_entry.second.isAsked && !missing.contains(_entry.first); });
  for (const auto& [epoch, object] : missing)
  {
    m_keys.try_emplace(epoch, KeyAsk{.object = object});
  }
  AskForKeys();
}

void TaskPinning::AskForKeys() noexcept
{
  const std::uint64_t now = m_calls.Now().monotonicNanoseconds;
  auto askedCount = static_cast<std::size_t>(std::ranges::count_if(m_keys, [](const auto& _entry) { return _entry.second.isAsked; }));
  for (auto& [epoch, ask] : m_keys)
  {
    if (askedCount == KEY_ASKS_MAX)
    {
      return;
    }
    if (ask.isAsked || ask.dueNanoseconds > now)
    {
      continue;
    }
    ask.isAsked = true;
    ++askedCount;
    // The broker has a home device hand the key over, and the store keeps the grant of it. What comes back here is the key
    // itself, which nothing is opened with now, so it is let go.
    m_calls.AskBroker(Encoding::FindEpoch{.object = ask.object, .epoch = epoch},
                      [this, epoch](std::optional<Encoding::RuntimeToBrokerAnswer>&&)
                      {
                        const auto found = m_keys.find(epoch);
                        if (found == m_keys.end())
                        {
                          return; // never: one that is asked for is kept
                        }
                        KeyAsk& ended = found->second;
                        ended.isAsked = false;
                        ended.waitNanoseconds = std::clamp(2 * ended.waitNanoseconds, KEY_ASK_NANOSECONDS_MIN, KEY_ASK_NANOSECONDS_MAX);
                        ended.endedNanoseconds = m_calls.Now().monotonicNanoseconds;
                        ended.dueNanoseconds = ended.endedNanoseconds + ended.waitNanoseconds;
                        // Whether it came is the store's to say, whatever the answer was.
                        std::vector<Crypto::Hash256> lacking;
                        for (const auto& [task, followed] : m_tasks)
                        {
                          if (followed.read && std::ranges::contains(followed.read->missingKeys, epoch, &Encoding::MissingKey::epoch))
                          {
                            lacking.push_back(task);
                          }
                        }
                        for (const Crypto::Hash256& task : lacking)
                        {
                          Read(task);
                        }
                        AskForKeys();
                      });
  }
}

void TaskPinning::OnDeviceHeard() noexcept
{
  for (auto& [epoch, ask] : m_keys)
  {
    if (!ask.isAsked && ask.waitNanoseconds != 0)
    {
      ask.waitNanoseconds = KEY_ASK_NANOSECONDS_MIN;
      ask.dueNanoseconds = std::min(ask.dueNanoseconds, ask.endedNanoseconds + KEY_ASK_NANOSECONDS_MIN);
    }
  }
  AskForKeys();
}

// ── Time ──

void TaskPinning::OnTime() noexcept
{
  const std::uint64_t now = m_calls.Now().monotonicNanoseconds;
  if (m_stateAtNanoseconds != 0 && m_stateAtNanoseconds <= now)
  {
    m_stateAtNanoseconds = 0;
    State();
  }
  if (m_readAtNanoseconds != 0 && m_readAtNanoseconds <= now)
  {
    m_readAtNanoseconds = 0;
    std::vector<Crypto::Hash256> onTheirWay;
    for (const auto& [task, followed] : m_tasks)
    {
      if (IsOnItsWay(followed.read))
      {
        onTheirWay.push_back(task);
      }
    }
    for (const Crypto::Hash256& task : onTheirWay)
    {
      Read(task);
    }
  }
  AskForKeys();
}

std::uint64_t TaskPinning::NextDeadlineNanoseconds() const noexcept
{
  std::uint64_t next = Ipc::NO_DEADLINE;
  for (const std::uint64_t due : {m_stateAtNanoseconds, m_readAtNanoseconds})
  {
    next = due == 0 ? next : std::min(next, due);
  }
  for (const auto& [epoch, ask] : m_keys)
  {
    next = ask.isAsked || ask.dueNanoseconds == 0 ? next : std::min(next, ask.dueNanoseconds);
  }
  return next;
}

} // namespace Neuron::RuntimeServiceCore
