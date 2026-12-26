// Tests/RuntimeServiceCoreTests/ProgramTests.cpp
//
// A program the installation starts (Encoding/StartedPrograms.h; ADR-060, ADR-061): the demonstrator's caller, which
// records one amount on the merge object and watches the object's state until it owes nothing and is synced
// (Design/ActiveObjects.md, "The demonstrator"). The app here does what Apps/Caller does, without its reads.
//
// What is promised: the program runs to its end once, whatever ends the installation on the way, and its write takes
// effect once.
#include "pch.h"

#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <algorithm>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

constexpr std::uint32_t RETRY_COUNT_MAX = 8;
constexpr std::uint32_t QUIET_WAIT_COUNT_MAX = 24;

/// An object's state as a watch gave it.
struct Seen
{
  std::uint64_t version = 0;
  bool isNotYetSynced = false;
  std::uint32_t pendingCount = 0;

  bool operator==(const Seen&) const = default;
};

[[nodiscard]] std::uint32_t Number32(std::span<const std::uint8_t> _bytes, std::size_t _offset) noexcept
{
  return static_cast<std::uint32_t>(Number64(_bytes, _offset) & 0xFFFFFFFFu);
}

[[nodiscard]] AppReturn Status(std::uint32_t _status) noexcept
{
  std::vector<std::uint8_t> values = Bytes64(_status);
  values.resize(4);
  return {.outcome = PCode::Outcome::Done, .values = std::move(values)};
}

/// What Apps/Caller does: one record, asked for again while its outcome is unknown, and then the object's states until
/// it is settled. `_outSeen` gets the states of the run that is under way.
[[nodiscard]] AppStep CallerApp(const std::vector<AppReply>& _replies, std::vector<Seen>& _outSeen) noexcept
{
  _outSeen.clear();
  std::size_t next = 0;
  std::uint32_t retryCount = 0;
  for (;; ++next, ++retryCount)
  {
    if (next == _replies.size())
    {
      return AppCall{.handle = CALLER_TALLY_HANDLE,
                     .operation = RECORD,
                     .values = Bytes64(static_cast<std::uint64_t>(AMOUNT)),
                     .isSplittable = true,
                     .attempt = next != 0 ? PCode::CallAttempt::Retry : PCode::CallAttempt::First};
    }
    if (_replies[next].outcome != PCode::Outcome::TimedOut || retryCount == RETRY_COUNT_MAX)
    {
      break;
    }
  }
  if (_replies[next].outcome != PCode::Outcome::Done)
  {
    return Status(1);
  }
  std::uint64_t version = 0;
  std::uint32_t quietCount = 0;
  for (++next; quietCount < QUIET_WAIT_COUNT_MAX; ++next)
  {
    if (next == _replies.size())
    {
      return AppCall{.handle = WATCH_HANDLE, .operation = 0, .values = Bytes64(version), .isSplittable = true};
    }
    const AppReply& reply = _replies[next];
    if (reply.outcome == PCode::Outcome::TimedOut)
    {
      ++quietCount;
      continue;
    }
    if (reply.outcome != PCode::Outcome::Done || reply.values.size() != 16)
    {
      return Status(1);
    }
    quietCount = 0;
    version = Number64(reply.values);
    _outSeen.push_back({.version = version, .isNotYetSynced = Number32(reply.values, 8) != 0, .pendingCount = Number32(reply.values, 12)});
    if (!_outSeen.back().isNotYetSynced && _outSeen.back().pendingCount == 0)
    {
      return Status(0);
    }
  }
  return Status(1);
}

/// What the caller is handed, for the object it calls.
[[nodiscard]] std::vector<Encoding::ProgramImport> CallerImports(const Crypto::Hash256& _object)
{
  return {Encoding::WatchImport{.object = _object},
          Encoding::ActiveObjectImport{
            .capability = {.object = _object, .delegation = Encoding::Delegation{.token = NameOf(9, 2), .hostingDecision = std::nullopt}},
            .interfaceHash = TALLY_INTERFACE},
          Encoding::ConsoleImport{}};
}

/// A world whose installation starts the caller, and what the caller saw.
struct Started
{
  World world;
  std::vector<Seen> seen;

  explicit Started(bool _isLinkUp)
  {
    world.isLinkUp = _isLinkUp;
    world.tallyApp = TallyApp;
    world.callerApp = [this](std::uint32_t /*exportIndex*/, std::uint32_t /*operation*/, std::span<const std::uint8_t> /*values*/,
                             const std::vector<AppReply>& _replies) { return CallerApp(_replies, seen); };
    world.StartCaller();
  }
};

[[nodiscard]] std::size_t CountOf(const World& _world, std::string_view _line) noexcept
{
  return static_cast<std::size_t>(std::ranges::count(_world.console, _line));
}

/// The way to the other machine opens, and the store says so once the other machine has what was written here.
void OpenTheWay(Started& _started, Rig& _rig)
{
  _started.world.isLinkUp = true;
  _rig.TellFromStore(Encoding::SyncStateChanged{.object = TALLY});
}

/// Whatever happened on the way: the caller's write took effect once, here and on the other machine.
[[nodiscard]] std::wstring Broken(const World& _world)
{
  if (_world.ledger.total != AMOUNT || _world.ledger.posts.size() != 1)
  {
    return L"the ledger was not posted to once";
  }
  if (_world.ledger.sawOtherContents || _world.ledger.sawWrongReceiver || _world.ledger.sawPostDenied)
  {
    return L"a write that was sent on was misstated";
  }
  if (_world.CounterValue(TALLY) != AMOUNT && _world.CounterValue(TALLY) != AMOUNT + RESOLVED_MARK)
  {
    return L"the counter does not hold the amount once";
  }
  if (!_world.instances.empty())
  {
    return L"an instance was left running";
  }
  // The console may have missed the line where the installation ended right after the program did. The record of its
  // end is what lasts.
  const auto named = _world.kept.find(Encoding::STARTED_PROGRAMS_NAME);
  const auto programs =
    named != _world.kept.end() ? Encoding::ReadStartedPrograms(named->second) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!programs || programs->programs.size() != 1)
  {
    return L"the record of the programs to start was changed";
  }
  const auto record =
    OpenedRecord(_world.kept, RuntimeServiceCore::ActivationRecordName(RuntimeServiceCore::ProgramIntent(programs->programs[0], 1)));
  const auto* activation = record ? std::get_if<RuntimeServiceCore::ActivationRecord>(&*record) : nullptr;
  if (activation == nullptr || !activation->answer || activation->answer->outcome != PCode::Outcome::Done ||
      activation->answer->values != std::vector<std::uint8_t>{0, 0, 0, 0})
  {
    return L"the program's end with status 0 is not on record";
  }
  if (CountOf(_world, "program 1 ended with status 0") > 1)
  {
    return L"the program ran to its end twice";
  }
  return {};
}

} // namespace

TEST_CLASS(ProgramTests)
{
public:
  TEST_METHOD(TheCallerIsStartedAndSeesTheObjectSettle)
  {
    Started started(true);
    Rig rig(started.world);
    rig.Run(60 * ONE_SECOND);

    Assert::IsTrue(Broken(started.world).empty(), Broken(started.world).c_str());
    Assert::AreEqual(std::size_t{1}, started.seen.size(), L"one state, and it is settled");
    Assert::IsTrue(started.seen[0] == Seen{.version = 1, .isNotYetSynced = false, .pendingCount = 0});
    Assert::AreEqual(std::size_t{1}, started.world.VersionCount(TALLY), L"the object was written once");
  }

  TEST_METHOD(TheCallerWatchesWhatIsOwedUntilTheWayIsOpen)
  {
    // The demonstrator's steps 2 to 4: the object answers while it is cut off, shown as not yet synced with a write
    // owed, and settles when the network returns.
    Started started(false);
    Rig rig(started.world);
    rig.Run(12 * ONE_SECOND);
    Assert::AreEqual(std::size_t{1}, started.seen.size(), L"one state while nothing changes");
    Assert::IsTrue(started.seen[0] == Seen{.version = 1, .isNotYetSynced = true, .pendingCount = 1});
    Assert::AreEqual(std::int64_t{0}, started.world.ledger.total, L"nothing reached the other machine");
    Assert::AreEqual(std::size_t{0}, CountOf(started.world, "program 1 ended with status 0"), L"and the caller waits");

    OpenTheWay(started, rig);
    rig.Run(120 * ONE_SECOND);
    // The object was told what became of its post, which is a write of its own: so the store says once more that the
    // other machine has everything. The model has no other machine to say it.
    rig.TellFromStore(Encoding::SyncStateChanged{.object = TALLY});
    rig.Run(60 * ONE_SECOND);

    Assert::IsTrue(Broken(started.world).empty(), Broken(started.world).c_str());
    Assert::IsTrue(started.seen.size() >= 2, L"the caller was told of the change");
    Assert::IsTrue(!started.seen.back().isNotYetSynced && started.seen.back().pendingCount == 0, L"and the last state is settled");
    for (std::size_t index = 1; index < started.seen.size(); ++index)
    {
      Assert::IsTrue(started.seen[index].version > started.seen[index - 1].version, L"each state has a later version");
    }
  }

  TEST_METHOD(AWaitThatSeesNoChangeTimesOut)
  {
    Started started(false);
    std::uint32_t quietCount = 0;
    started.world.callerApp = [&started, &quietCount](std::uint32_t /*exportIndex*/, std::uint32_t /*operation*/,
                                                      std::span<const std::uint8_t> /*values*/, const std::vector<AppReply>& _replies)
    {
      quietCount = static_cast<std::uint32_t>(std::ranges::count(_replies, PCode::Outcome::TimedOut, &AppReply::outcome));
      return CallerApp(_replies, started.seen);
    };
    Rig rig(started.world);
    rig.Run(600 * ONE_SECOND);
    // The post stays owed with no way to the other machine, so the caller gives up, as Apps/Caller does.
    Assert::AreEqual(QUIET_WAIT_COUNT_MAX, quietCount);
    Assert::AreEqual(std::size_t{1}, CountOf(started.world, "program 1 ended with status 1"));
    Assert::IsTrue(started.world.instances.empty(), L"its instance is ended");
  }

  TEST_METHOD(AProgramRunsToItsEndOnceWhereverTheInstallationEnds)
  {
    for (const bool isLinkUpAtFirst : {true, false})
    {
      std::uint64_t quietSteps = 0;
      for (std::uint64_t crashStep = 0; crashStep <= quietSteps + 20; ++crashStep)
      {
        Started started(isLinkUpAtFirst);
        Rig rig(started.world);
        if (crashStep != 0)
        {
          rig.crashSteps.insert(crashStep);
        }
        rig.Run(12 * ONE_SECOND);
        OpenTheWay(started, rig);
        rig.Run(120 * ONE_SECOND);
        rig.TellFromStore(Encoding::SyncStateChanged{.object = TALLY});
        rig.Run(60 * ONE_SECOND);
        const std::wstring broken = Broken(started.world);
        Assert::IsTrue(broken.empty(), (broken + L" (crash before step " + std::to_wstring(crashStep) + L")").c_str());

        // An installation that starts again does not start it again.
        const std::size_t lineCount = started.world.console.size();
        const std::uint64_t sendCount = started.world.sendCount;
        rig.Crash();
        rig.Run(60 * ONE_SECOND);
        Assert::AreEqual(lineCount, started.world.console.size(), L"a program that ran to its end said something again");
        Assert::AreEqual(sendCount, started.world.sendCount, L"or sent something");
        Assert::IsTrue(started.world.instances.empty(), L"or was given an instance");
        if (crashStep == 0)
        {
          quietSteps = rig.stepCount;
        }
      }
      Assert::IsTrue(quietSteps > 40, L"the search is as wide as it says");
    }
  }

  TEST_METHOD(AProgramWhoseImportsDoNotFitIsNotRun)
  {
    Started started(true);
    // The record names a console where the component imports a watch.
    started.world.StartCaller(
      {Encoding::ConsoleImport{},
       Encoding::ActiveObjectImport{.capability = {.object = TALLY, .delegation = std::nullopt}, .interfaceHash = TALLY_INTERFACE},
       Encoding::ConsoleImport{}});
    Rig rig(started.world);
    rig.Run(60 * ONE_SECOND);
    Assert::AreEqual(std::size_t{1}, started.world.console.size());
    Assert::IsTrue(started.world.console[0].starts_with("program 1 did not run to its end"));
    Assert::IsTrue(started.world.instances.empty(), L"its instance is ended");
    Assert::AreEqual(std::int64_t{0}, started.world.ledger.total);
  }

  TEST_METHOD(AnAgentsProgramSaysWhoItIsAndAsksBeforeEachRead)
  {
    Started started(true);
    const Encoding::Principal agent{.kind = Encoding::PrincipalKind::Agent, .name = NameOf(31, 1)};
    started.world.StartCaller(CallerImports(TALLY), agent);
    Rig rig(started.world);
    rig.Run(60 * ONE_SECOND);
    Assert::AreEqual(std::size_t{1}, CountOf(started.world, "program 1 ended with status 0"));
    const std::vector<Encoding::SendCall>& sends = started.world.localSends;
    Assert::AreEqual(std::size_t{1}, sends.size());
    Assert::IsTrue(sends[0].caller == agent && sends[0].task == TASK);
    // What the record was made with has been renewed since, so the broker names what counts now.
    Assert::IsFalse(sends[0].capability.delegation.has_value());
    Assert::IsFalse(started.seen.empty());
    Assert::IsTrue(started.world.agentReads.size() >= started.seen.size(), L"it was shown what nobody counted");
    Assert::IsTrue(started.world.agentReads[0] == Encoding::ReadAsAgent{.agent = agent.name, .object = TALLY});
  }

  TEST_METHOD(EachWatchIsAnsweredByItsOwnQuestion)
  {
    for (const bool isLate : {false, true})
    {
      World world;
      std::vector<std::vector<std::uint8_t>> files = EveryComponent();
      files.push_back({WATCHER_COMPONENT});
      world.Publish(MakeApp(files, 2));
      const Encoding::StartedPrograms programs{
        .programs = {{.component = ComponentName(WATCHER_COMPONENT),
                      .app = APP,
                      .holder = {.kind = Encoding::PrincipalKind::Agent, .name = NameOf(31, 1)},
                      .arguments = {'c', 0},
                      .imports = {Encoding::WatchImport{.object = TALLY}, Encoding::WatchImport{.object = VAULT}}}}};
      world.kept[Encoding::STARTED_PROGRAMS_NAME] = Encoding::WriteStartedPrograms(programs).value_or(std::vector<std::uint8_t>{});
      world.agentMayRead = TALLY;
      world.isNextAgentReadLate = isLate;
      std::vector<AppReply> seen;
      world.callerApp = [&seen](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>& _replies)
      {
        seen = _replies;
        return _replies.size() == 2
                 ? Status(0)
                 : AppStep{AppCall{.handle = _replies.size() + 1, .operation = 0, .values = Bytes64(0), .isSplittable = true}};
      };
      Rig rig(world);
      rig.lateNanoseconds = 6 * ONE_SECOND; // the program waits for five
      rig.Run(60 * ONE_SECOND);
      Assert::AreEqual(std::size_t{2}, seen.size());
      Assert::IsTrue(seen[0].outcome == (isLate ? PCode::Outcome::TimedOut : PCode::Outcome::Done));
      Assert::IsTrue(seen[1].outcome == PCode::Outcome::Rejected && seen[1].values.empty());
      Assert::AreEqual(std::size_t{2}, world.agentReads.size());
      Assert::IsTrue(world.agentReads[0].object == TALLY && world.agentReads[1].object == VAULT);
    }
  }

  TEST_METHOD(AnAgentThatWasStoppedIsShownNothing)
  {
    Started started(true);
    started.world.agentReadsMax = 0;
    started.world.StartCaller(CallerImports(TALLY), {.kind = Encoding::PrincipalKind::Agent, .name = NameOf(31, 1)});
    Rig rig(started.world);
    rig.Run(60 * ONE_SECOND);
    Assert::AreEqual(std::size_t{1}, started.world.agentReads.size());
    Assert::IsTrue(started.seen.empty(), L"it saw the object's state");
    Assert::AreEqual(std::size_t{1}, CountOf(started.world, "program 1 ended with status 1"));
  }

  TEST_METHOD(AProgramSaysItsTaskAndIsHandedObjectsOfOne)
  {
    Started started(true);
    Rig rig(started.world);
    rig.Run(60 * ONE_SECOND);
    Assert::IsTrue(!started.world.localSends.empty() && started.world.localSends[0].task == TASK);
    Assert::IsTrue(started.world.localSends[0].capability.delegation.has_value(), L"and only an agent's delegation is left out");

    std::vector<Encoding::ProgramImport> callsTwo = CallerImports(TALLY);
    callsTwo.push_back(CallerImports(FOREIGN)[1]);
    std::vector<Encoding::ProgramImport> watchesAnother = CallerImports(TALLY);
    watchesAnother[0] = Encoding::WatchImport{.object = FOREIGN};
    const std::vector<Encoding::ProgramImport> onlyWatches{Encoding::WatchImport{.object = TALLY},
                                                           Encoding::WatchImport{.object = FOREIGN}};
    for (const std::vector<Encoding::ProgramImport>& imports : {callsTwo, watchesAnother, onlyWatches})
    {
      Started mixed(true);
      mixed.world.StartCaller(imports);
      Rig other(mixed.world);
      other.Run(60 * ONE_SECOND);
      Assert::IsTrue(mixed.world.started.empty(), L"it was started with objects of two tasks");
      Assert::AreEqual(std::size_t{1}, CountOf(mixed.world, "a program was handed objects of more than one task, and is not started"));
    }
  }

  TEST_METHOD(AProgramIsNotStartedWithAnObjectThatIsNotHere)
  {
    Started started(true);
    std::vector<Encoding::ProgramImport> imports = CallerImports(TALLY);
    imports[0] = Encoding::WatchImport{.object = NameOf(40, 1)};
    started.world.StartCaller(std::move(imports));
    Rig rig(started.world);
    rig.Run(60 * ONE_SECOND);
    Assert::IsTrue(started.world.started.empty(), L"nothing says which task the object is of");
    Assert::AreEqual(std::size_t{1}, CountOf(started.world, "a program was handed an object that is not here, and is not started"));
  }

  TEST_METHOD(ARecordThatCanNotBeReadStartsNothing)
  {
    World world;
    world.kept[Encoding::STARTED_PROGRAMS_NAME] = {1, 2, 3};
    Rig rig(world);
    rig.Run(60 * ONE_SECOND);
    Assert::AreEqual(std::size_t{1}, world.console.size());
    Assert::IsTrue(world.instances.empty());
  }

  TEST_METHOD(AViewCallsAsTheTaskItWasOpenedIn)
  {
    Started started(true);
    World& world = started.world;
    std::vector<std::vector<std::uint8_t>> files = EveryComponent();
    files.push_back({VIEW_COMPONENT});
    const Crypto::Hash256 version = world.Publish(MakeApp(files, 2));
    world.callerApp = [](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>& _replies)
    {
      return !_replies.empty() ? Status(0)
                               : AppStep{AppCall{.handle = CALLER_TALLY_HANDLE,
                                                 .operation = RECORD,
                                                 .values = Bytes64(static_cast<std::uint64_t>(AMOUNT)),
                                                 .isSplittable = true,
                                                 .attempt = PCode::CallAttempt::First}};
    };
    world.StartCaller();

    Rig rig(world);
    rig.Run(10 * ONE_SECOND);
    Assert::AreEqual(std::size_t{1}, world.localSendTasks.size(), L"a view was started before anybody opened it");
    Assert::IsTrue(world.localSendTasks[0] == std::optional(TASK), L"a program is in the task of what it was handed to call");
    rig.OpenView(APP, NameOf(30, 1), version);
    rig.PassQuietly(10 * ONE_SECOND); // each opening is a run of its own by its time
    rig.OpenView(APP, NameOf(30, 2), version);
    rig.Run(10 * ONE_SECOND);
    Assert::AreEqual(std::size_t{3}, world.localSendTasks.size());
    Assert::IsTrue(world.localSendTasks[1] == std::optional(NameOf(30, 1)) && world.localSendTasks[2] == std::optional(NameOf(30, 2)));
  }

  /// Any home device can publish a version of an app, also one that was taken over. The page shows no such version, so what
  /// is opened is always one that it did show.
  TEST_METHOD(OnlyTheVersionThatThePageShowedIsOpened)
  {
    Started started(true);
    World& world = started.world;
    std::vector<std::vector<std::uint8_t>> files = EveryComponent();
    files.push_back({VIEW_COMPONENT});
    const Crypto::Hash256 shown = world.Publish(MakeApp(files, 2));
    AppToPublish forged = MakeApp(files, 3);
    forged.manifest.mark = NameOf(77, 1);
    const Crypto::Hash256 later = world.Publish(forged);
    world.callerApp = [](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>&) { return Status(0); };
    Rig rig(world);
    rig.Run(10 * ONE_SECOND);
    const std::size_t before = world.started.size();
    for (const Crypto::Hash256& version : {shown, Crypto::Hash256{}})
    {
      rig.OpenView(APP, NameOf(30, 1), version);
      rig.Run(10 * ONE_SECOND);
      Assert::AreEqual(before, world.started.size(), L"another version than the one that was shown ran as the view of the app");
    }
    rig.OpenView(APP, NameOf(30, 1), later);
    rig.Run(10 * ONE_SECOND);
    Assert::AreEqual(before + 1, world.started.size(), L"this one was asked for by its name");
  }

  TEST_METHOD(TwoInstallationsDoNotShareAProgramsIntent)
  {
    Encoding::StartedProgram program{.component = NameOf(6, 1),
                                     .app = APP,
                                     .holder = {.kind = Encoding::PrincipalKind::Device, .name = EDGE},
                                     .arguments = {},
                                     .imports = {Encoding::ConsoleImport{}}};
    const Crypto::Hash256 here = RuntimeServiceCore::ProgramIntent(program, 1);
    Assert::IsTrue(here == RuntimeServiceCore::ProgramIntent(program, 1), L"the same entry has the same intent");
    Assert::IsTrue(here != RuntimeServiceCore::ProgramIntent(program, 2), L"another place in the record has another");
    program.holder.name = CENTRAL;
    Assert::IsTrue(here != RuntimeServiceCore::ProgramIntent(program, 1), L"and so has another holder");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
