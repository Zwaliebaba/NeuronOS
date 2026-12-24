// Tests/BrokerCoreTests/CrashTests.cpp
//
// Two brokers, and the power that fails after every single step of what they do. Whatever has a chain number is on the
// store's chain before anyone else sees it, and no number is ever skipped or given twice.
#include "pch.h"
#include "Encoding/CallRecord.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <array>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using PCode::Outcome;

constexpr std::size_t SENDER = 0; // the places of the two brokers
constexpr std::size_t RECEIVER = 1;

/// What a task owns, and who may do what with it. Made once, since signing takes most of a run's time.
struct Setting
{
  Household house;
  Credential starterHosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
  Credential counterHosting = house.Hosting(CENTER, house.counter, CENTER, house.task);
  Credential invoke = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE);
};

struct TwoBrokers
{
  TwoBrokers(const Setting& _setting, std::uint64_t _seed)
    : setting(_setting),
      machine(house, {EDGE, CENTER}, false, _seed)
  {
    machine.At(SENDER).store.credentials.insert(machine.At(SENDER).store.credentials.end(), {setting.starterHosting, setting.invoke});
    machine.At(RECEIVER).store.credentials.push_back(setting.counterHosting);
    machine.around.onLeft = [this] { CheckWhatLeft(); };
  }

  /// The runtime of the receiver was just handed a call.
  void CheckWhatLeft()
  {
    const Encoding::ServeCall& serve = machine.At(RECEIVER).served.back();
    const auto* place = std::get_if<Encoding::FirstSend>(&serve.purpose);
    isWrong = isWrong || place == nullptr;
    if (place == nullptr)
    {
      return;
    }
    // Its sender kept what the runtime wanted kept with it, in the same commit as its number.
    const StoreStandIn& store = machine.At(SENDER).store;
    isWrong = isWrong || !store.runtimeValues.contains(place->intent);
    ++servedCount[place->intent];
  }

  /// The epoch the versions are written under, as the runtime finds it before it seals. The first time it is started,
  /// and takes a number.
  void FindEpoch()
  {
    const auto found = machine.Ask(SENDER, Encoding::FindEpoch{.object = house.starter, .epoch = {}});
    epoch = ResultOf<Encoding::EpochFound>(found).epoch;
    machine.At(SENDER).runtimeAsked.clear();
  }

  /// Asks for two calls and two versions at once.
  void AskAll(std::uint8_t _first)
  {
    auto& asked = machine.At(SENDER).runtimeAsked;
    for (std::uint8_t intent = _first; intent < _first + 2; ++intent)
    {
      asked.push_back(
        {.request = Encoding::SendCall{.caller = ObjectPrincipal(house.starter),
                                       .receiver = house.devices[CENTER].name,
                                       .capability = {.object = house.counter,
                                                      .delegation = Encoding::Delegation{Encoding::NameOf(setting.invoke),
                                                                                         Encoding::NameOf(setting.starterHosting)}},
                                       .interfaceHash = Filled(0x52),
                                       .operation = 3,
                                       .purpose = Encoding::FirstSend{.intent = Filled(intent), .endsAtNanoseconds = WALL_START + DAY},
                                       .evidence = Encoding::EvidencePolicy::Yours,
                                       .passedHandles = {},
                                       .values = {intent},
                                       .kept = {{.name = Filled(intent), .bytes = {intent}}},
                                       .task = {}},
         .timeLeftNanoseconds = 20 * SECOND});
      asked.push_back(
        {.request = Encoding::CommitVersion{.object = house.starter,
                                            .follows = {house.starter},
                                            .delegation = {},
                                            .intent = {},
                                            .objectType = 6,
                                            .contentVersion = 1,
                                            .chunks = {{.address = Filled(intent), .epoch = epoch, .writer = house.devices[EDGE].name}},
                                            .served = {},
                                            .kept = {}},
         .timeLeftNanoseconds = 20 * SECOND});
    }
  }

  [[nodiscard]] bool HaveAllEnded() const
  {
    const auto& asked = machine.At(SENDER).runtimeAsked;
    return std::ranges::all_of(asked, [](const RuntimeAsked& _one) { return _one.end.index() != 0; });
  }

  void CheckDone() const
  {
    const auto& asked = machine.At(SENDER).runtimeAsked;
    for (const RuntimeAsked& one : asked)
    {
      const auto* answer = std::get_if<Encoding::RuntimeToBrokerAnswer>(&one.end);
      Assert::IsTrue(answer != nullptr && answer->outcome == Outcome::Done);
    }
    CheckStores();
  }

  void CheckStores() const
  {
    Assert::IsFalse(isWrong, L"a call was seen that its sender had not kept");
    Assert::IsFalse(machine.around.isBroken);
    // The store in these tests takes no commit whose number or whose previous link is not the next.
    Assert::IsFalse(machine.At(SENDER).store.isBroken || machine.At(RECEIVER).store.isBroken);
  }

  /// Lets the power fail after this many steps, and starts again. False when everything was done before that.
  [[nodiscard]] bool CrashAfter(std::size_t _stepCount)
  {
    machine.Start();
    FindEpoch();
    AskAll(5);
    for (std::size_t step = 0; step < _stepCount; ++step)
    {
      static_cast<void>(machine.Simulation().Step());
      if (HaveAllEnded())
      {
        return false;
      }
    }
    const std::uint64_t numberAtCrash = machine.At(SENDER).store.Number();
    machine.CutPower();
    CheckStores();
    // Every one that the runtime was told is done, is kept.
    auto& asked = machine.At(SENDER).runtimeAsked;
    const auto doneCount = static_cast<std::uint64_t>(std::ranges::count_if(
      asked, [](const RuntimeAsked& _one) { return std::holds_alternative<Encoding::RuntimeToBrokerAnswer>(_one.end); }));
    Assert::IsTrue(numberAtCrash >= firstNumber + doneCount && numberAtCrash >= firstNumber + servedCount.size());

    asked.clear(); // the runtime went with the power, and with it what it had asked and what it still would
    machine.Start();
    FindEpoch();
    AskAll(7);
    Assert::IsTrue(machine.RunUntil([this] { return HaveAllEnded(); }), L"it did not go on after the crash");
    CheckDone();
    Assert::AreEqual(numberAtCrash + 4, machine.At(SENDER).store.Number());
    Assert::IsTrue(std::ranges::all_of(servedCount, [](const auto& _one) { return _one.second == 1; }), L"a first send was served twice");
    return true;
  }

  const Setting& setting;
  const Household& house = setting.house;
  std::uint64_t firstNumber = house.chains[EDGE].end.number + 1; // after the epoch's record
  Hash256 epoch{};
  std::map<Hash256, std::size_t> servedCount;
  bool isWrong = false;
  Machine machine;
};

/// The steps after which something is there that outlives a power cut and was not there before: a commit in a store, or a
/// call that was served. A cut after any other step leaves the same behind as one after the last of these.
[[nodiscard]] std::vector<std::size_t> StepsThatLast(const Setting& _setting)
{
  TwoBrokers brokers(_setting, 1);
  const auto lasting = [&brokers]
  {
    return std::array{brokers.machine.At(SENDER).store.commitCount, brokers.machine.At(RECEIVER).store.commitCount,
                      brokers.machine.At(RECEIVER).served.size()};
  };
  brokers.machine.Start();
  brokers.FindEpoch();
  brokers.AskAll(5);
  std::vector<std::size_t> steps{0};
  auto before = lasting();
  for (std::size_t step = 1; !brokers.HaveAllEnded(); ++step)
  {
    static_cast<void>(brokers.machine.Simulation().Step());
    if (const auto now = lasting(); now != before)
    {
      steps.push_back(step);
      before = now;
    }
  }
  return steps;
}

} // namespace

TEST_CLASS(CrashTests)
{
public:
  TEST_METHOD(TwoBrokersTalk)
  {
    const Setting setting;
    for (std::uint64_t seed = 1; seed <= 5; ++seed)
    {
      TwoBrokers brokers(setting, seed);
      brokers.machine.Start();
      brokers.FindEpoch();
      brokers.AskAll(5);
      Assert::IsTrue(brokers.machine.RunUntil([&brokers] { return brokers.HaveAllEnded(); }));
      brokers.CheckDone();
      Assert::AreEqual(std::size_t{2}, brokers.servedCount.size());
      Assert::AreEqual(brokers.firstNumber + 4, brokers.machine.At(SENDER).store.Number());
    }
  }

  TEST_METHOD(TwoBrokersTalkForDays)
  {
    // Each of them draws a new session key every day and signs for it, and the other one takes it (ADR-074). Only the wall
    // clock moves by days. The rest of the time is what it takes to forget an idle connection.
    const Setting setting;
    TwoBrokers brokers(setting, 1);
    brokers.machine.around.onLeft = [] {};
    brokers.machine.Start();
    for (std::uint64_t day = 0; day < 2; ++day)
    {
      const auto answer = brokers.machine.Ask(
        SENDER, Encoding::SendCall{.caller = ObjectPrincipal(setting.house.starter),
                                   .receiver = setting.house.devices[CENTER].name,
                                   .capability = {.object = setting.house.counter,
                                                  .delegation = Encoding::Delegation{Encoding::NameOf(setting.invoke),
                                                                                     Encoding::NameOf(setting.starterHosting)}},
                                   .interfaceHash = Filled(0x52),
                                   .operation = 3,
                                   .purpose = Encoding::ReadPurpose{},
                                   .evidence = Encoding::EvidencePolicy::Yours,
                                   .passedHandles = {},
                                   .values = {1},
                                   .kept = {},
                                   .task = {}});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"no session after a day");
      if (day == 0)
      {
        brokers.machine.SetWallClock(WALL_START + 30 * HOUR);
        static_cast<void>(brokers.machine.RunUntil([] { return false; }, 360 * SECOND));
      }
    }
    brokers.CheckStores();
  }

  TEST_METHOD(TheGateIsReplacedWhileTheyTalk)
  {
    // Whatever moment it comes at, everything ends as if it had not, and nothing is served twice.
    const Setting setting;
    for (std::size_t step = 20; step <= 400; step += 20)
    {
      TwoBrokers brokers(setting, step);
      brokers.machine.Start();
      brokers.FindEpoch();
      brokers.AskAll(5);
      for (std::size_t count = 0; count < step; ++count)
      {
        static_cast<void>(brokers.machine.Simulation().Step());
      }
      for (const std::size_t place : {SENDER, RECEIVER})
      {
        brokers.machine.At(place).gateChange = step % 40 == 0 ? Installation::GateChange::NewFirst : Installation::GateChange::OldFirst;
      }
      Assert::IsTrue(brokers.machine.RunUntil([&brokers] { return brokers.HaveAllEnded(); }));
      brokers.CheckDone();
      Assert::IsTrue(brokers.servedCount.size() == 2 &&
                     std::ranges::all_of(brokers.servedCount, [](const auto& _one) { return _one.second == 1; }));
      Assert::IsFalse(brokers.machine.At(SENDER).exitStatus || brokers.machine.At(RECEIVER).exitStatus);
    }
  }

  TEST_METHOD(ThePowerFailsAfterEachStep)
  {
    // NEURON_CRASH_AT_EVERY_STEP does it after every step there is, which takes minutes.
    const Setting setting;
    const std::vector<std::size_t> steps = StepsThatLast(setting);
    Assert::IsTrue(steps.size() > 6, L"four commits and two served calls were expected");
#ifdef NEURON_CRASH_AT_EVERY_STEP
    for (std::size_t step = 0; TwoBrokers(setting, 1).CrashAfter(step); ++step)
    {
    }
#else
    for (const std::size_t step : steps)
    {
      Assert::IsTrue(TwoBrokers(setting, 1).CrashAfter(step) || step == steps.back());
    }
#endif
  }
};

} // namespace Neuron::BrokerCoreTests
