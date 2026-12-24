// Tests/RuntimeServiceCoreTests/TaskPinningTests.cpp
//
// What the store is told to keep for when there is no network, and what is done about a key that is missing (ADR-117).
// The test plays the store and the broker.
#include "pch.h"
#include "CppUnitTest.h"

#include "RuntimeServiceCore/TaskPinning.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Encoding::OfflineState;
using Encoding::OfflineStateRead;
using PCode::Outcome;
using RuntimeServiceCore::TaskPinning;
using RuntimeServiceCore::TaskToPin;

constexpr Crypto::Hash256 FIRST{0x71};
constexpr Crypto::Hash256 SECOND{0x72};
constexpr Crypto::Hash256 OBJECT{0x61};
constexpr Crypto::Hash256 EPOCH{0xA1};
constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;

/// The pinning by itself, with every call it made and has no answer to.
struct Bench
{
  Bench()
    : pinning(calls, [this](const Crypto::Hash256& _task) { changed.push_back(_task); })
  {
    PassTime(1);
  }

  void PassTime(std::uint64_t _nanoseconds)
  {
    now += _nanoseconds;
    calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
    pinning.OnTime();
  }

  /// The calls of one kind that wait for an answer, the oldest first.
  template <class Asked> [[nodiscard]] std::vector<std::pair<std::uint64_t, Asked>> Waiting()
  {
    for (RuntimeServiceCore::Output& output : calls.TakeOutputs())
    {
      const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output);
      Assert::IsNotNull(call);
      waiting.emplace_back(call->tag, call->record);
    }
    std::vector<std::pair<std::uint64_t, Asked>> found;
    for (const auto& [tag, record] : waiting)
    {
      if constexpr (std::is_same_v<Asked, Encoding::FindEpoch>)
      {
        Collect(found, tag, Encoding::ReadRuntimeToBroker(record));
      }
      else
      {
        Collect(found, tag, Encoding::ReadRuntimeToStore(record));
      }
    }
    return found;
  }

  template <class Asked, class Request>
  static void Collect(std::vector<std::pair<std::uint64_t, Asked>>& _found, std::uint64_t _tag, const Request& _request)
  {
    const auto* asked = _request ? std::get_if<Asked>(&*_request) : nullptr;
    if (asked != nullptr)
    {
      _found.emplace_back(_tag, *asked);
    }
  }

  void End(std::uint64_t _tag, const std::vector<std::uint8_t>& _record)
  {
    std::erase_if(waiting, [_tag](const auto& _call) { return _call.first == _tag; });
    calls.OnAnswer(_tag, _record);
  }

  /// Answers the one time that tasks are stated.
  Encoding::StatePinned TakeStated(Outcome _outcome = Outcome::Done)
  {
    const auto stated = Waiting<Encoding::StatePinned>();
    Assert::AreEqual(std::size_t{1}, stated.size(), L"it was to be stated once");
    Encoding::RuntimeToStoreAnswer answer{.outcome = _outcome, .detail = 0, .results = std::nullopt};
    if (_outcome == Outcome::Done)
    {
      answer.results = Encoding::PinnedStated{};
    }
    End(stated.front().first, Encoding::WriteRuntimeToStoreAnswer(answer).value_or(std::vector<std::uint8_t>{}));
    return stated.front().second;
  }

  /// Answers every question about how a task stands with this. How many there were.
  std::size_t AnswerReads(const OfflineStateRead& _read)
  {
    const auto reads = Waiting<Encoding::ReadOfflineState>();
    for (const auto& [tag, read] : reads)
    {
      End(tag, Encoding::WriteRuntimeToStoreAnswer({.outcome = Outcome::Done, .detail = 0, .results = _read})
                 .value_or(std::vector<std::uint8_t>{}));
    }
    return reads.size();
  }

  /// Has the broker say that no key can be had. How many were asked for.
  std::size_t RefuseKeys()
  {
    const auto asked = Waiting<Encoding::FindEpoch>();
    for (const auto& [tag, find] : asked)
    {
      End(tag, Encoding::WriteRuntimeToBrokerAnswer({.outcome = Outcome::NotAvailableOffline, .detail = 0, .results = std::nullopt})
                 .value_or(std::vector<std::uint8_t>{}));
    }
    return asked.size();
  }

  [[nodiscard]] OfflineState StateOf(const Crypto::Hash256& _task) const
  {
    const OfflineStateRead* read = pinning.StateOf(_task);
    Assert::IsNotNull(read, L"nothing is known of the task");
    return read == nullptr ? OfflineState::Unknown : read->state;
  }

  std::uint64_t now = 0;
  RuntimeServiceCore::CallBook calls;
  std::vector<Crypto::Hash256> changed;
  std::vector<std::pair<std::uint64_t, std::vector<std::uint8_t>>> waiting;
  TaskPinning pinning;
};

[[nodiscard]] OfflineStateRead Reading(OfflineState _state, std::uint64_t _readyCount = 5)
{
  return {.state = _state, .neededCount = 5, .readyCount = _readyCount, .missingKeys = {}};
}

[[nodiscard]] OfflineStateRead Lacking(const std::vector<Crypto::Hash256>& _epochs)
{
  OfflineStateRead read = Reading(OfflineState::KeyMissing);
  for (const Crypto::Hash256& epoch : _epochs)
  {
    read.missingKeys.push_back({.object = OBJECT, .epoch = epoch});
  }
  return read;
}

} // namespace

TEST_CLASS(TaskPinningTests)
{
public:
  TEST_METHOD(NothingIsStatedBeforeTheWorkspaceWasRead)
  {
    Bench bench;
    bench.PassTime(3600 * SECOND_NANOSECONDS);
    bench.pinning.OnDeviceHeard();
    bench.pinning.OnOfflineStateChanged(FIRST);
    Assert::IsTrue(bench.calls.TakeOutputs().empty(), L"the store was told something, and would let go of what it has");
    Assert::IsNull(bench.pinning.StateOf(FIRST));
  }

  TEST_METHOD(TasksAreStatedInTheirOrderAndAgainOnlyWhenTheyChange)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = SECOND, .objects = {OBJECT, SECOND}}, {.task = FIRST, .objects = {FIRST}}});
    const Encoding::StatePinned stated = bench.TakeStated();
    Assert::IsTrue(stated.tasks ==
                   std::vector<Encoding::PinnedTask>{{.task = SECOND, .objects = {OBJECT, SECOND}}, {.task = FIRST, .objects = {FIRST}}});
    Assert::AreEqual(RuntimeServiceCore::PINNED_CONTENT_BYTES_MAX, stated.pinnedBytesMax);
    Assert::AreEqual(RuntimeServiceCore::RECENT_CONTENT_BYTES_MAX, stated.recentBytesMax);

    bench.pinning.OnTasks({{.task = SECOND, .objects = {OBJECT, SECOND}}, {.task = FIRST, .objects = {FIRST}}});
    Assert::IsTrue(bench.Waiting<Encoding::StatePinned>().empty(), L"the same was stated again");
    // The first is finished, and the last one too: now the list is empty because it was read and is.
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    Assert::AreEqual(std::size_t{1}, bench.TakeStated().tasks.size());
    Assert::IsTrue(std::ranges::contains(bench.changed, SECOND));
    bench.pinning.OnTasks({});
    Assert::IsTrue(bench.TakeStated().tasks.empty());
  }

  TEST_METHOD(WhatChangesWhileItIsStatedIsStatedAfterwards)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    static_cast<void>(bench.Waiting<Encoding::StatePinned>());
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST, OBJECT}}});
    Assert::AreEqual(std::size_t{1}, bench.TakeStated().tasks.front().objects.size());
    Assert::AreEqual(std::size_t{2}, bench.TakeStated().tasks.front().objects.size());
  }

  TEST_METHOD(AStoreThatRefusesIsToldAgain)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    static_cast<void>(bench.TakeStated(Outcome::Busy));
    Assert::IsTrue(bench.Waiting<Encoding::StatePinned>().empty());
    bench.PassTime(bench.pinning.NextDeadlineNanoseconds() - bench.now);
    Assert::AreEqual(std::size_t{1}, bench.TakeStated().tasks.size());
  }

  TEST_METHOD(ATaskWithTooManyObjectsIsLeftOutAndNotStatedInPart)
  {
    Bench bench;
    TaskToPin large{.task = FIRST, .objects = {}};
    for (std::size_t number = 0; number != Encoding::PINNED_OBJECTS_MAX + 1; ++number)
    {
      large.objects.insert({static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(number >> 8u)});
    }
    bench.pinning.OnTasks({large, {.task = SECOND, .objects = {SECOND}}});
    const Encoding::StatePinned stated = bench.TakeStated();
    Assert::IsTrue(stated.tasks.size() == 1 && stated.tasks.front().task == SECOND);
    Assert::IsNull(bench.pinning.StateOf(FIRST));
  }

  TEST_METHOD(HowATaskStandsIsReadWhenItChangesAndWhileItIsOnItsWay)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    static_cast<void>(bench.TakeStated());
    Assert::AreEqual(std::size_t{1}, bench.AnswerReads(Reading(OfflineState::Arriving, 1)));
    Assert::IsTrue(bench.StateOf(FIRST) == OfflineState::Arriving);
    bench.PassTime(bench.pinning.NextDeadlineNanoseconds() - bench.now);
    Assert::AreEqual(std::size_t{1}, bench.AnswerReads(Reading(OfflineState::Arriving, 3)), L"the count was not read again");
    bench.changed.clear();
    bench.pinning.OnOfflineStateChanged(FIRST);
    // It changes once more while the answer is out, so it is asked again after it.
    static_cast<void>(bench.Waiting<Encoding::ReadOfflineState>());
    bench.pinning.OnOfflineStateChanged(FIRST);
    Assert::AreEqual(std::size_t{1}, bench.AnswerReads(Reading(OfflineState::Arriving, 4)));
    Assert::AreEqual(std::size_t{1}, bench.AnswerReads(Reading(OfflineState::Ready)));
    Assert::IsTrue(bench.StateOf(FIRST) == OfflineState::Ready);
    Assert::AreEqual(std::size_t{2}, bench.changed.size());
    // Nothing is asked by itself any more.
    bench.PassTime(60 * SECOND_NANOSECONDS);
    bench.PassTime(60 * SECOND_NANOSECONDS);
    Assert::AreEqual(std::size_t{0}, bench.AnswerReads(Reading(OfflineState::Ready)));
  }

  TEST_METHOD(AStateThatCouldNotBeReadIsNotReady)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    static_cast<void>(bench.TakeStated());
    static_cast<void>(bench.AnswerReads(Reading(OfflineState::Ready)));
    bench.pinning.OnOfflineStateChanged(FIRST);
    const auto reads = bench.Waiting<Encoding::ReadOfflineState>();
    Assert::AreEqual(std::size_t{1}, reads.size());
    bench.calls.OnCallEnded(reads.front().first);
    Assert::IsNull(bench.pinning.StateOf(FIRST), L"what was true before is still said");
  }

  TEST_METHOD(AMissingKeyIsAskedForLessAndLessOften)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    static_cast<void>(bench.TakeStated());
    static_cast<void>(bench.AnswerReads(Lacking({EPOCH})));
    const auto asked = bench.Waiting<Encoding::FindEpoch>();
    Assert::IsTrue(asked.size() == 1 && asked.front().second == Encoding::FindEpoch{.object = OBJECT, .epoch = EPOCH});
    std::size_t count = bench.RefuseKeys();
    for (int passed = 0; passed != 3600; ++passed)
    {
      static_cast<void>(bench.AnswerReads(Lacking({EPOCH})));
      bench.PassTime(SECOND_NANOSECONDS);
      count += bench.RefuseKeys();
    }
    // At 0, 10, 30, 70, 150, 310 and 630 seconds, and then every 600.
    Assert::AreEqual(std::size_t{11}, count);

    // Another device is heard from, and it is asked for at once.
    bench.pinning.OnDeviceHeard();
    Assert::AreEqual(std::size_t{1}, bench.RefuseKeys());
    for (int heard = 0; heard != 100; ++heard)
    {
      bench.pinning.OnDeviceHeard();
    }
    Assert::AreEqual(std::size_t{0}, bench.RefuseKeys(), L"hearing much from others asks no more often than every ten seconds");
  }

  TEST_METHOD(OnlySomeKeysAreAskedForAtOnceAndNoneThatIsNotLackedAnyMore)
  {
    Bench bench;
    bench.pinning.OnTasks({{.task = FIRST, .objects = {FIRST}}});
    static_cast<void>(bench.TakeStated());
    std::vector<Crypto::Hash256> epochs;
    for (std::uint8_t number = 0; number != 10; ++number)
    {
      epochs.push_back({0xA0, number});
    }
    static_cast<void>(bench.AnswerReads(Lacking(epochs)));
    Assert::AreEqual(RuntimeServiceCore::KEY_ASKS_MAX, bench.Waiting<Encoding::FindEpoch>().size());
    std::size_t count = 0;
    for (std::size_t round = 0; round != epochs.size(); ++round)
    {
      count += bench.RefuseKeys();
    }
    Assert::AreEqual(epochs.size(), count, L"each once");

    static_cast<void>(bench.AnswerReads(Reading(OfflineState::Ready)));
    bench.PassTime(3600 * SECOND_NANOSECONDS);
    Assert::AreEqual(std::size_t{0}, bench.RefuseKeys());
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
