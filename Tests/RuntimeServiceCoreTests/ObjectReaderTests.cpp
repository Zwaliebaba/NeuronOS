// Tests/RuntimeServiceCoreTests/ObjectReaderTests.cpp: what a device had no key for, and reads once it has one
// (ADR-136).
#include "pch.h"
#include "CppUnitTest.h"

#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ObjectReader.h"
#include "RuntimeServiceCore/RecoveryKeyDesk.h"
#include "RuntimeServiceCore/TaskPinning.h"
#include "Tests/RuntimeServiceCoreTests/World.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/PlacementChoices.h"

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using RuntimeServiceCore::Output;

const Creation WORKSPACE_CREATION = CreationOf(
  50,
  {.mode = Encoding::MergeMode{}, .objectType = WorkspaceCore::WORKSPACE_OBJECT_TYPE, .owningTask = std::nullopt, .binding = std::nullopt});

/// Answers all that is asked, until nothing is asked any more.
void Run(World& _world, RuntimeServiceCore::CallBook& _calls)
{
  for (std::vector<Output> outputs = _calls.TakeOutputs(); !outputs.empty(); outputs = _calls.TakeOutputs())
  {
    for (const Output& output : outputs)
    {
      const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output);
      Assert::IsTrue(call != nullptr);
      if (const auto answer = _world.Serve(call->to, call->record))
      {
        _calls.OnAnswer(call->tag, *answer);
      }
    }
  }
}

} // namespace

TEST_CLASS(ObjectReaderTests)
{
public:
  TEST_METHOD(WhatHadNoKeyIsReadOnceTheKeyIsThere)
  {
    World world;
    world.AddObject(WORKSPACE_CREATION);
    WorkspaceCore::MergeDocument document(WORKSPACE_CREATION.name);
    WorkspaceCore::Edit edit;
    Assert::IsTrue(WorkspaceCore::ChooseMachine(edit, TALLY, CENTRAL));
    const auto written = document.Write(edit);
    Assert::IsTrue(written.has_value());
    world.WriteObject(WORKSPACE_CREATION.name, written ? written->content : std::vector<std::uint8_t>{});
    RuntimeServiceCore::CallBook calls;
    std::uint32_t changeCount = 0;
    RuntimeServiceCore::ObjectReader reader(calls, [&changeCount](const Crypto::Hash256&) { ++changeCount; });
    const auto choices = [&reader]
    {
      const WorkspaceCore::MergeDocument* read = reader.DocumentOf(WORKSPACE_CREATION.name);
      return read != nullptr ? WorkspaceCore::MachinesChosenFor(*read, TALLY) : std::vector<Crypto::Hash256>{};
    };
    const auto unreadable = [&reader]
    {
      const RuntimeServiceCore::ReadObjectState* state = reader.StateOf(WORKSPACE_CREATION.name);
      return state != nullptr ? state->unreadableCount : 99;
    };

    world.isReadKeyRefused = true;
    reader.Open(WORKSPACE_CREATION.name, RuntimeServiceCore::ReadContent::Yes);
    Run(world, calls);
    Assert::IsTrue(choices().empty() && unreadable() == 1);
    // Still none: it says so again, and asks once for each time it is told.
    const std::uint64_t askCount = world.readKeyAskCount;
    reader.OnKeysFound();
    Run(world, calls);
    Assert::IsTrue(choices().empty() && unreadable() == 1);
    Assert::AreEqual(askCount + 1, world.readKeyAskCount);

    world.isReadKeyRefused = false;
    changeCount = 0;
    reader.OnKeysFound();
    Run(world, calls);
    Assert::IsTrue(choices() == std::vector{CENTRAL} && unreadable() == 0);
    Assert::AreEqual(1U, changeCount);

    // All is read, so nothing is asked again.
    reader.OnKeysFound();
    Assert::IsTrue(calls.TakeOutputs().empty());
  }

  TEST_METHOD(AChangeThatCameBeforeItsKeyIsReadWithoutBeingToldOf)
  {
    World world;
    world.AddObject(WORKSPACE_CREATION);
    WorkspaceCore::MergeDocument document(WORKSPACE_CREATION.name);
    for (const Crypto::Hash256& object : {TALLY, VAULT})
    {
      WorkspaceCore::Edit edit;
      Assert::IsTrue(WorkspaceCore::ChooseMachine(edit, object, CENTRAL));
      const auto written = document.Write(edit);
      Assert::IsTrue(written.has_value());
      world.WriteObject(WORKSPACE_CREATION.name, written ? written->content : std::vector<std::uint8_t>{});
    }
    RuntimeServiceCore::CallBook calls;
    RuntimeServiceCore::ObjectReader reader(calls, [](const Crypto::Hash256&) {});
    std::uint64_t now = 1;
    calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
    const auto pass = [&](std::uint64_t _nanoseconds)
    {
      now += _nanoseconds;
      calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
      reader.OnTime();
      Run(world, calls);
    };
    world.isReadKeyRefused = true;
    reader.Open(WORKSPACE_CREATION.name, RuntimeServiceCore::ReadContent::Yes);
    Run(world, calls);
    Assert::AreEqual(std::uint64_t{1}, world.readKeyAskCount, L"two changes of one epoch are asked for once");

    // Less and less often, and soon again once another device is there.
    pass(reader.NextDeadlineNanoseconds() - now - 1);
    Assert::AreEqual(std::uint64_t{1}, world.readKeyAskCount);
    pass(1);
    Assert::AreEqual(std::uint64_t{2}, world.readKeyAskCount);
    Assert::AreEqual(now + 2 * RuntimeServiceCore::KEY_ASK_NANOSECONDS_MIN, reader.NextDeadlineNanoseconds());
    reader.OnDeviceHeard();
    Assert::AreEqual(now + RuntimeServiceCore::KEY_ASK_NANOSECONDS_MIN, reader.NextDeadlineNanoseconds());

    world.isReadKeyRefused = false;
    pass(RuntimeServiceCore::KEY_ASK_NANOSECONDS_MIN);
    const WorkspaceCore::MergeDocument* read = reader.DocumentOf(WORKSPACE_CREATION.name);
    Assert::IsTrue(read != nullptr && WorkspaceCore::ObjectsWithAChoice(*read).size() == 2);
    Assert::IsTrue(reader.NextDeadlineNanoseconds() > now + RuntimeServiceCore::KEY_ASK_NANOSECONDS_MAX);
  }

  TEST_METHOD(ReviewKeysThatNeverComeDoNotHoldUpWhatCanBeReadOrYourEdits)
  {
    World world;
    world.AddObject(WORKSPACE_CREATION);
    // Two epochs that whoever may write made without a key for this device, and after them a change that it can read.
    for (const std::uint8_t epoch : {std::uint8_t{101}, std::uint8_t{102}})
    {
      Encoding::CommitVersion commit;
      commit.object = WORKSPACE_CREATION.name;
      commit.follows = world.objects[WORKSPACE_CREATION.name].heads;
      commit.objectType = WorkspaceCore::WORKSPACE_OBJECT_TYPE;
      commit.contentVersion = 1;
      commit.chunks.push_back({.address = NameOf(9, epoch), .epoch = NameOf(4, epoch), .writer = EDGE});
      world.chunks[NameOf(9, epoch)] = {1};
      const auto record = Encoding::WriteRuntimeToBroker(commit);
      Assert::IsTrue(record && world.Serve(RuntimeServiceCore::Neighbor::Broker, *record).has_value());
    }
    WorkspaceCore::MergeDocument document(WORKSPACE_CREATION.name);
    WorkspaceCore::Edit edit;
    Assert::IsTrue(WorkspaceCore::ChooseMachine(edit, TALLY, CENTRAL));
    const auto written = document.Write(edit);
    Assert::IsTrue(written.has_value());
    world.WriteObject(WORKSPACE_CREATION.name, written ? written->content : std::vector<std::uint8_t>{});

    Assert::AreEqual(std::size_t{3}, world.objects[WORKSPACE_CREATION.name].versions.size());

    RuntimeServiceCore::CallBook calls;
    RuntimeServiceCore::ObjectReader reader(calls, [](const Crypto::Hash256&) {});
    constexpr std::uint64_t SECOND = 1'000'000'000;
    std::uint64_t now = 1;
    calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
    reader.Open(WORKSPACE_CREATION.name, RuntimeServiceCore::ReadContent::Yes);
    bool isEdited = false;
    WorkspaceCore::Edit own;
    Assert::IsTrue(WorkspaceCore::ChooseMachine(own, VAULT, CENTRAL));
    reader.Write(WORKSPACE_CREATION.name, std::move(own), [&isEdited](PCode::Outcome, std::uint32_t) { isEdited = true; });

    // A key that nobody has takes the broker 20 seconds, for as long as it asks the other devices. All else is at once.
    // Another device comes and goes meanwhile.
    std::vector<std::pair<std::uint64_t, RuntimeServiceCore::OutgoingCall>> slow;
    for (int second = 0; second < 1800; ++second)
    {
      for (std::vector<Output> outputs = calls.TakeOutputs(); !outputs.empty(); outputs = calls.TakeOutputs())
      {
        for (const Output& output : outputs)
        {
          const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output);
          Assert::IsTrue(call != nullptr);
          const std::uint64_t askCount = world.readKeyAskCount;
          const auto answer = world.Serve(call->to, call->record);
          const bool isKeyAsk = world.readKeyAskCount != askCount;
          if (isKeyAsk)
          {
            slow.emplace_back(now + 20 * SECOND, *call);
          }
          else if (answer)
          {
            calls.OnAnswer(call->tag, *answer);
          }
        }
      }
      now += SECOND;
      calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
      if (!slow.empty() && slow.front().first <= now)
      {
        const RuntimeServiceCore::OutgoingCall call = slow.front().second;
        slow.erase(slow.begin());
        if (const auto answer = world.Serve(call.to, call.record))
        {
          calls.OnAnswer(call.tag, *answer);
        }
      }
      reader.OnDeviceHeard();
      if (reader.NextDeadlineNanoseconds() <= now)
      {
        reader.OnTime();
      }
    }
    const RuntimeServiceCore::ReadObjectState* state = reader.StateOf(WORKSPACE_CREATION.name);
    Assert::IsTrue(state != nullptr && state->isRead, L"what can be read is shown");
    Assert::IsTrue(isEdited, L"your edit is written");
  }

  TEST_METHOD(KeysAreFoundWhenTheRecoveryKeyOpensAndWhenItHasLookedThroughTheEpochs)
  {
    Encoding::RecoveryKeyState state;
    std::uint64_t now = 1;
    std::uint32_t foundCount = 0;
    RuntimeServiceCore::RecoveryKeyDesk desk(
      {.ask =
         [&state](const Encoding::BackupRequest&, const RuntimeServiceCore::RecoveryKeyDesk::OnAnswer& _then)
       {
         const Encoding::BackupResult result{state};
         _then(Encoding::OwnerAnswer{.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &result);
       },
       .nowNanoseconds = [&now] { return now; },
       .onChanged = [] {},
       .onKeysFound = [&foundCount] { ++foundCount; },
       .say = [](const std::string&, bool) {},
       .sayRefused = [](const Encoding::OwnerAnswer&) {}},
      nullptr);
    const auto looksAgain = [&](bool _isOpen, bool _isLooking)
    {
      state.isOpen = _isOpen;
      state.isLookingAtEpochs = _isLooking;
      now = desk.NextNanoseconds();
      desk.OnTime();
      return std::exchange(foundCount, 0);
    };

    desk.Begin();
    Assert::AreEqual(0U, foundCount);
    Assert::AreEqual(1U, looksAgain(true, true));
    Assert::AreEqual(0U, looksAgain(true, true));
    Assert::AreEqual(1U, looksAgain(true, false));
    Assert::AreEqual(0U, looksAgain(true, false));
    Assert::AreEqual(0U, looksAgain(false, false));
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
