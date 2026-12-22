// Tests/BrokerCoreTests/CrashTests.cpp
//
// Two brokers, and the power that fails after every single step of what they do. Whatever has a chain number is on the
// store's chain before anyone else sees it, and no number is ever skipped or given twice.
#include "pch.h"
#include "Encoding/CallRecord.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using PCode::Outcome;

constexpr std::size_t SENDER = 0; // the places of the two brokers
constexpr std::size_t RECEIVER = 1;

struct TwoBrokers
{
  explicit TwoBrokers(std::uint64_t _seed)
    : machine(house, {EDGE, CENTER}, false, _seed)
  {
    machine.At(SENDER).store.credentials.insert(machine.At(SENDER).store.credentials.end(), {starterHosting, invoke});
    machine.At(RECEIVER).store.credentials.push_back(counterHosting);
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
                                                      .delegation =
                                                        Encoding::Delegation{Encoding::NameOf(invoke), Encoding::NameOf(starterHosting)}},
                                       .interfaceHash = Filled(0x52),
                                       .operation = 3,
                                       .purpose = Encoding::FirstSend{.intent = Filled(intent), .endsAtNanoseconds = WALL_START + DAY},
                                       .evidence = Encoding::EvidencePolicy::Yours,
                                       .passedHandles = {},
                                       .values = {intent},
                                       .kept = {{.name = Filled(intent), .bytes = {intent}}}},
         .timeLeftNanoseconds = 20 * SECOND});
      asked.push_back({.request = Encoding::CommitVersion{.object = house.starter,
                                                          .follows = {house.starter},
                                                          .delegation = {},
                                                          .intent = {},
                                                          .objectType = 4,
                                                          .contentVersion = 1,
                                                          .chunks = {{.address = Filled(intent), .epoch = Filled(2), .writer = Filled(3)}},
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
    AskAll(7);
    Assert::IsTrue(machine.RunUntil([this] { return HaveAllEnded(); }), L"it did not go on after the crash");
    CheckDone();
    Assert::AreEqual(numberAtCrash + 4, machine.At(SENDER).store.Number());
    Assert::IsTrue(std::ranges::all_of(servedCount, [](const auto& _one) { return _one.second == 1; }), L"a first send was served twice");
    return true;
  }

  Household house;
  Credential starterHosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
  Credential counterHosting = house.Hosting(CENTER, house.counter, CENTER, house.task);
  Credential invoke = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE);
  std::uint64_t firstNumber = house.chains[EDGE].end.number;
  std::map<Hash256, std::size_t> servedCount;
  bool isWrong = false;
  Machine machine;
};

/// Every step from this one on, by strides, until a run ends before its crash.
void CrashAtEvery(std::size_t _first, std::size_t _stride)
{
  std::size_t count = _first;
  while (TwoBrokers(1).CrashAfter(count))
  {
    count += _stride;
  }
  Assert::IsTrue(count > 100, L"it ended before anything could go wrong");
}

} // namespace

TEST_CLASS(CrashTests)
{
public:
  TEST_METHOD(TwoBrokersTalk)
  {
    for (std::uint64_t seed = 1; seed <= 5; ++seed)
    {
      TwoBrokers brokers(seed);
      brokers.machine.Start();
      brokers.AskAll(5);
      Assert::IsTrue(brokers.machine.RunUntil([&brokers] { return brokers.HaveAllEnded(); }));
      brokers.CheckDone();
      Assert::AreEqual(std::size_t{2}, brokers.servedCount.size());
      Assert::AreEqual(brokers.firstNumber + 4, brokers.machine.At(SENDER).store.Number());
    }
  }

  TEST_METHOD(TheGateIsReplacedWhileTheyTalk)
  {
    // Whatever moment it comes at, everything ends as if it had not, and nothing is served twice.
    for (std::size_t step = 20; step <= 400; step += 20)
    {
      TwoBrokers brokers(step);
      brokers.machine.Start();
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

  // The steps are shared out, so that no one test takes long.
  TEST_METHOD(ThePowerFailsAfterEachStepA)
  {
    CrashAtEvery(0, 4);
  }
  TEST_METHOD(ThePowerFailsAfterEachStepB)
  {
    CrashAtEvery(1, 4);
  }
  TEST_METHOD(ThePowerFailsAfterEachStepC)
  {
    CrashAtEvery(2, 4);
  }
  TEST_METHOD(ThePowerFailsAfterEachStepD)
  {
    CrashAtEvery(3, 4);
  }
};

} // namespace Neuron::BrokerCoreTests
