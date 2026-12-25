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
