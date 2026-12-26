// Tests/RuntimeServiceCoreTests/Rig.h
//
// Drives a RuntimeCore against the World by hand, one record at a time, so that a test can end the installation before
// any of them and see what the next run makes of what was stored.
//
// Everything the core sends waits in one queue, and so does every answer to it. A step takes the first of them. A
// crash drops the queue, the instances and the core, and starts a new core, which is what the launcher does when any
// service ends (ADR-057). What a caller on another machine sees of that is a call that got no answer.
#pragma once

#include "Tests/RuntimeServiceCoreTests/World.h"

#include <deque>
#include <memory>

namespace Neuron::RuntimeServiceCoreTests
{

/// What the broker was told a call came to, or that the runtime went before it said.
struct CallerAnswer
{
  bool isLost = false;
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  bool isWorkOwed = false;
  std::vector<std::uint8_t> values;
};

inline constexpr std::uint64_t ONE_SECOND = 1'000'000'000;

class Rig
{
public:
  explicit Rig(World& _world, RuntimeServiceCore::RuntimeSettings _settings = {});

  /// The steps, counted from 1 over the rig's whole life, before which the installation ends and starts again.
  std::set<std::uint64_t> crashSteps;
  std::uint64_t stepCount = 0;
  std::uint64_t crashCount = 0;

  /// How long an instance waits for the answer to a call of its own.
  std::uint64_t instanceWaitNanoseconds = 5 * ONE_SECOND;
  /// How long after it was asked for something arrives that the world has as late.
  std::uint64_t lateNanoseconds = 200 * ONE_SECOND;
  /// How far the wall clock is put back whenever the installation ends and starts again.
  std::uint64_t putBackAtCrashNanoseconds = 0;
  void PutClockBack(std::uint64_t _nanoseconds) noexcept
  {
    m_putBack += _nanoseconds;
  }

  /// A call for an active object here, as the broker hands it over. Answers with its number.
  std::uint64_t Serve(const Encoding::ServeCall& _call, std::uint64_t _waitNanoseconds);
  [[nodiscard]] const CallerAnswer* AnswerOf(std::uint64_t _call) const;

  /// Takes steps until nothing is queued and nothing is due before the horizon, which is counted from now.
  void Run(std::uint64_t _horizonNanoseconds = 0);
  /// The same, and the time has passed also where nothing was due.
  void PassQuietly(std::uint64_t _nanoseconds);
  void Crash();

  /// The store tells the runtime something, as it does when another device's word arrives.
  void TellFromStore(const Encoding::StoreToRuntime& _told);
  /// The person opens an app in a task, whose page showed the version that `_version` published.
  void OpenView(const Crypto::Hash256& _app, const Crypto::Hash256& _task, const Crypto::Hash256& _version);

  /// The core that runs now.
  [[nodiscard]] RuntimeServiceCore::RuntimeCore& Core() noexcept
  {
    return *m_core;
  }
  [[nodiscard]] std::uint64_t NowNanoseconds() const noexcept
  {
    return m_now;
  }
  [[nodiscard]] std::uint64_t WallNanoseconds() const noexcept
  {
    return WALL_START + m_now - m_putBack;
  }

  /// The time the broker gives with each call it hands over. The rig stands for the broker, whose time is this machine's
  /// clock, and that is put back only where a test lowers the floor.
  [[nodiscard]] std::uint64_t BrokerNanoseconds() const noexcept
  {
    return WallNanoseconds();
  }

  static constexpr std::uint64_t WALL_START = std::uint64_t{1'800'000'000} * ONE_SECOND;

private:
  /// A call as the broker hands it over: with its time, where the test gave none.
  [[nodiscard]] Encoding::ServeCall AtBrokersTime(Encoding::ServeCall _call) const;

  struct ToWorld
  {
    RuntimeServiceCore::OutgoingCall call;
  };
  struct AnswerToCore
  {
    std::uint64_t tag = 0;
    std::vector<std::uint8_t> record;
  };
  struct CallToCore
  {
    RuntimeServiceCore::Neighbor from = RuntimeServiceCore::Neighbor::Broker;
    std::uint64_t instance = 0;
    std::uint64_t call = 0;
    std::uint64_t deadlineNanoseconds = 0;
    std::vector<std::uint8_t> record;
  };
  struct ChannelUp
  {
    std::uint64_t instance = 0;
  };
  using Item = std::variant<ToWorld, AnswerToCore, CallToCore, ChannelUp>;

  struct Instance
  {
    FakeInstance fake;
    std::uint64_t enterTag = 0;
    std::uint64_t lastCall = 0;
    std::uint64_t lastCallNumber = 0; // the number the component gave it
  };
  struct Late
  {
    std::uint64_t atNanoseconds = 0;
    Item item;
    bool isWrite = false; // to the store, so it ends with the installation; a call from elsewhere does not
  };

  [[nodiscard]] RuntimeServiceCore::Moment Moment() const;
  void StartCore();
  void Drain();
  void Take(Item _item);
  /// Whether a call to a service is one of those whose answer does not come, or that arrive late.
  [[nodiscard]] bool TakesFault(const RuntimeServiceCore::OutgoingCall& _call);
  void ToInstance(const RuntimeServiceCore::OutgoingCall& _call);
  void StepApp(std::uint64_t _number);
  bool PassTime(std::uint64_t _until);

  World& m_world;
  RuntimeServiceCore::RuntimeSettings m_settings;
  std::unique_ptr<RuntimeServiceCore::RuntimeCore> m_core;
  std::deque<Item> m_queue;
  std::map<std::uint64_t, std::uint64_t> m_unanswered; // calls of the core's that nothing answers, and their deadlines
  std::map<std::uint64_t, Instance> m_instances;
  std::map<std::uint64_t, CallerAnswer> m_answers;
  std::set<std::uint64_t> m_openCalls;
  std::map<std::uint64_t, std::uint64_t> m_localCalls; // calls the broker handed back to this machine, and the core's tag for each
  std::deque<Late> m_late;
  std::uint64_t m_putBack = 0;
  std::uint64_t m_lastCall = 0;
  std::uint64_t m_now = ONE_SECOND;
};

} // namespace Neuron::RuntimeServiceCoreTests
