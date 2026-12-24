// Tests/RuntimeServiceCoreTests/Around.h
//
// Everything around the runtime's service as one process of a simulation: it starts the runtime as the launcher does,
// answers it from the World as the broker, the store, placement and the launcher would, runs the instances, and starts
// the runtime again when it ends. A test hands it calls to serve through the Desk and reads the answers there.
#pragma once

#include "Encoding/LauncherRecords.h"
#include "Ipc/ChannelLink.h"
#include "Ipc/Frame.h"
#include "Platform/Program.h"
#include "Tests/RuntimeServiceCoreTests/Rig.h"

#include <array>
#include <deque>
#include <memory>
#include <string_view>

namespace Neuron::RuntimeServiceCoreTests
{

/// What a test and the process share. The simulation runs on the test's own thread, so nothing is locked.
struct Desk
{
  struct Request
  {
    std::uint64_t number = 0;
    Encoding::ServeCall call;
    std::uint64_t waitNanoseconds = 0;
  };
  std::deque<Request> toServe;
  std::map<std::uint64_t, CallerAnswer> answers;
  std::uint64_t startCount = 0; // of the runtime
  bool isBrokerToEnd = false;   // a test sets it, and the broker's channel is closed at the next turn
  bool isBrokerEnded = false;
  std::uint64_t heardAfterBrokerEnded = 0; // calls and answers of the runtime's that arrived after that
};

inline constexpr std::uint64_t DESK_TICK_NANOSECONDS = 5'000'000;

class Around final : public Platform::Program
{
public:
  Around(Platform::Port& _port, World& _world, Desk& _desk) noexcept
    : m_port(_port),
      m_world(_world),
      m_desk(_desk)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    const std::string_view installation = "home";
    Disregard(m_port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(installation.data()), installation.size()}));
    StartRuntime();
    return EndTurn();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (const auto* ended = std::get_if<Platform::ProcessEnded>(&_event); ended != nullptr && m_runtime && ended->process == *m_runtime)
    {
      // As the launcher: whatever the runtime held is gone, and so is every instance.
      m_links.clear();
      m_instances.clear();
      for (const auto& [call, number] : m_served)
      {
        m_desk.answers[number].isLost = true;
      }
      m_served.clear();
      m_world.Restart();
      StartRuntime();
    }
    for (auto& [key, link] : m_links)
    {
      link->Handle(_event);
    }
    return EndTurn();
  }

private:
  using Neighbor = RuntimeServiceCore::Neighbor;
  using LinkKey = std::pair<Neighbor, std::uint64_t>;
  static constexpr Ipc::Window WINDOW{.callCountMax = 64,
                                      .callBytesMax = 4 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX},
                                      .answerBytesMax = 4 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX}};
  static constexpr auto ANSWER_ROOM = static_cast<std::uint32_t>(Encoding::SERVICE_RECORD_BYTES_MAX);

  struct Instance
  {
    FakeInstance fake;
    Ipc::IncomingCallId entered{};
  };

  void StartRuntime() noexcept
  {
    using Encoding::InstallationProcess;
    const std::array<std::pair<InstallationProcess, Neighbor>, 4> neighbors{{{InstallationProcess::Launcher, Neighbor::Launcher},
                                                                             {InstallationProcess::Broker, Neighbor::Broker},
                                                                             {InstallationProcess::ObjectStore, Neighbor::Store},
                                                                             {InstallationProcess::Placement, Neighbor::Placement}}};
    Encoding::ServiceStart start{
      .service = InstallationProcess::RuntimeService, .channels = {}, .ownAddress = std::nullopt, .peerAddress = std::nullopt};
    std::vector<Platform::ChannelId> handed;
    for (const auto& [process, neighbor] : neighbors)
    {
      const auto pair = m_port.CreateChannelPair();
      if (!pair)
      {
        return;
      }
      m_links[{neighbor, 0}] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, WINDOW);
      handed.push_back(pair->second);
      start.channels.push_back(process);
    }
    const auto bytes = Encoding::WriteServiceStart(start);
    const auto process =
      m_port.StartProcess({.program = "RuntimeService",
                           .channels = handed,
                           .startupBytes = bytes ? std::span<const std::uint8_t>(*bytes) : std::span<const std::uint8_t>{},
                           .grants = {.network = false, .storage = false, .receivesChannels = true}});
    m_runtime = process ? std::optional(*process) : std::nullopt;
    ++m_desk.startCount;
  }

  void StepInstance(std::uint64_t _number) noexcept
  {
    const auto link = m_links.find({Neighbor::Instance, _number});
    if (link == m_links.end())
    {
      return;
    }
    Instance& instance = m_instances[_number];
    const InstanceMove move = m_world.NextMove(instance.fake);
    Ipc::Connection& calls = link->second->Calls();
    if (const auto* callOut = std::get_if<Encoding::CallOut>(&move))
    {
      Disregard(calls.Call(Encoding::WriteInstanceToRuntime(*callOut).value_or(std::vector<std::uint8_t>{}), ANSWER_ROOM,
                           m_port.MonotonicNanoseconds() + 5 * ONE_SECOND));
    }
    else if (const auto* entered = std::get_if<Encoding::InstanceEntered>(&move))
    {
      Disregard(calls.Answer(instance.entered,
                             Encoding::WriteRuntimeToInstanceAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = *entered})
                               .value_or(std::vector<std::uint8_t>{})));
    }
  }

  void OnCall(const LinkKey& _key, Ipc::Connection& _calls, const Ipc::CallArrived& _arrived,
              std::vector<std::uint64_t>& _outLaunched) noexcept
  {
    m_desk.heardAfterBrokerEnded += m_desk.isBrokerEnded ? 1 : 0;
    if (_key.first == Neighbor::Instance)
    {
      const auto request = Encoding::ReadRuntimeToInstance(_arrived.record);
      if (!request)
      {
        Disregard(_calls.Refuse(_arrived.call));
        return;
      }
      Instance& instance = m_instances[_key.second];
      if (const auto* start = std::get_if<Encoding::StartInstance>(&*request))
      {
        instance.fake.component = start->members.empty() || start->members[0].component.empty() ? 0 : start->members[0].component[0];
        Disregard(_calls.Answer(_arrived.call, Encoding::WriteRuntimeToInstanceAnswer(
                                                 {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::InstanceStarted{}})
                                                 .value_or(std::vector<std::uint8_t>{})));
      }
      else if (const auto* enter = std::get_if<Encoding::EnterInstance>(&*request))
      {
        instance.entered = _arrived.call;
        instance.fake.isEntered = true;
        instance.fake.entered = *enter;
        instance.fake.replies.clear();
        instance.fake.splittableCount = 0;
        instance.fake.lastNumbers.clear();
        StepInstance(_key.second);
      }
      return;
    }
    if (const std::int64_t wall = m_port.WallClockNanoseconds(); wall > 0)
    {
      m_world.brokerNanoseconds = static_cast<std::uint64_t>(wall);
    }
    auto answer = m_world.Serve(_key.first, _arrived.record);
    if (!answer)
    {
      return; // it ends at its deadline, as a call does whose answer never comes
    }
    if (_key.first == Neighbor::Launcher)
    {
      const auto call = Encoding::ReadLauncherCall(_arrived.record);
      const auto said = Encoding::ReadLauncherAnswer(*answer);
      if (call && said && *said == Encoding::LauncherAnswer::Done)
      {
        if (const auto* launch = std::get_if<Encoding::LaunchInstance>(&*call))
        {
          _outLaunched.push_back(launch->instance);
        }
        else if (const auto* end = std::get_if<Encoding::EndInstance>(&*call))
        {
          m_ended.push_back(end->instance);
        }
      }
    }
    Disregard(_calls.Answer(_arrived.call, std::move(*answer)));
  }

  [[nodiscard]] Platform::NextTurn EndTurn() noexcept
  {
    if (const auto broker = m_links.find({Neighbor::Broker, 0}); broker != m_links.end() && m_desk.isBrokerToEnd)
    {
      broker->second->Close();
      m_links.erase(broker);
      m_desk.isBrokerEnded = true;
    }
    if (const auto broker = m_links.find({Neighbor::Broker, 0}); broker != m_links.end())
    {
      while (!m_desk.toServe.empty())
      {
        const Desk::Request& request = m_desk.toServe.front();
        // This program stands for the broker, which hands a call over with its time.
        Encoding::ServeCall serve = request.call;
        const std::int64_t wall = m_port.WallClockNanoseconds();
        serve.timeNanoseconds = serve.timeNanoseconds != 0 ? serve.timeNanoseconds : (wall > 0 ? static_cast<std::uint64_t>(wall) : 1);
        const auto called = broker->second->Calls().Call(Encoding::WriteBrokerToRuntime(serve).value_or(std::vector<std::uint8_t>{}),
                                                         ANSWER_ROOM, m_port.MonotonicNanoseconds() + request.waitNanoseconds);
        // A channel that closed is the old runtime's, whose end this program is told of in a moment: the call waits for
        // the new one, as a caller's next attempt would, and does not use up an attempt for every turn until then.
        if (!called && (called.error() == Ipc::CallFault::Full || called.error() == Ipc::CallFault::Closed))
        {
          break;
        }
        if (called)
        {
          m_served[static_cast<std::uint64_t>(*called)] = request.number;
        }
        else
        {
          m_desk.answers[request.number].isLost = true;
        }
        m_desk.toServe.pop_front();
      }
    }
    std::vector<std::uint64_t> launched;
    for (auto& [key, link] : m_links)
    {
      Ipc::Connection& calls = link->Calls();
      while (const auto event = calls.NextEvent())
      {
        if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
        {
          OnCall(key, calls, *arrived, launched);
        }
        else if (const auto* canceled = std::get_if<Ipc::CancelAsked>(&*event))
        {
          Disregard(calls.Refuse(canceled->call));
        }
        else if (key.first == Neighbor::Broker)
        {
          TakeServed(*event);
        }
        else if (key.first == Neighbor::Instance)
        {
          // An answer, and not the instance's own deadline ending its call.
          m_desk.heardAfterBrokerEnded += m_desk.isBrokerEnded && std::holds_alternative<Ipc::AnswerArrived>(*event) ? 1 : 0;
          TakeReply(key.second, *event);
        }
      }
    }
    // After the walk over the links, which these change.
    for (const std::uint64_t number : launched)
    {
      const auto pair = m_port.CreateChannelPair();
      if (pair && m_runtime && m_port.HandChannel(pair->second, *m_runtime, number))
      {
        m_links[{Neighbor::Instance, number}] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, WINDOW);
      }
    }
    for (const std::uint64_t number : m_ended)
    {
      m_links.erase({Neighbor::Instance, number});
      m_instances.erase(number);
    }
    m_ended.clear();
    Platform::NextTurn next{.deadlineNanoseconds = m_port.MonotonicNanoseconds() + DESK_TICK_NANOSECONDS, .exitStatus = std::nullopt};
    for (auto& [key, link] : m_links)
    {
      link->SendWaiting();
      next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, link->Calls().NextDeadlineNanoseconds());
    }
    return next;
  }

  void TakeServed(const Ipc::CallEvent& _event) noexcept
  {
    if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&_event))
    {
      const auto found = m_served.find(static_cast<std::uint64_t>(answered->call));
      if (found == m_served.end())
      {
        return;
      }
      CallerAnswer taken;
      const auto read = Encoding::ReadBrokerToRuntimeAnswer(answered->record);
      taken.isLost = !read.has_value();
      if (read)
      {
        taken.outcome = read->outcome;
        taken.detail = read->detail;
        if (const auto* served = read->results ? std::get_if<Encoding::CallServed>(&*read->results) : nullptr)
        {
          taken.isWorkOwed = served->isWorkOwed;
          taken.values = served->values;
        }
      }
      m_desk.answers[found->second] = std::move(taken);
      m_served.erase(found);
    }
    else if (const auto* ended = std::get_if<Ipc::CallEnded>(&_event))
    {
      if (const auto found = m_served.find(static_cast<std::uint64_t>(ended->call)); found != m_served.end())
      {
        // What the broker makes of a call that ended without an answer (Ipc/CallEvent.h).
        CallerAnswer taken;
        taken.isLost = ended->end == Ipc::CallEnd::Lost;
        taken.outcome = Ipc::OutcomeOf(ended->end);
        m_desk.answers[found->second] = std::move(taken);
        m_served.erase(found);
      }
    }
  }

  void TakeReply(std::uint64_t _number, const Ipc::CallEvent& _event) noexcept
  {
    const auto found = m_instances.find(_number);
    if (found == m_instances.end() || !found->second.fake.isEntered)
    {
      return;
    }
    AppReply reply;
    if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&_event))
    {
      const auto read = Encoding::ReadInstanceToRuntimeAnswer(answered->record);
      if (!read)
      {
        return;
      }
      reply = {.outcome = read->outcome, .detail = read->detail, .values = {}};
      if (const auto* results = read->results ? std::get_if<Encoding::CallOutResults>(&*read->results) : nullptr)
      {
        reply.values = results->values;
      }
    }
    else if (const auto* ended = std::get_if<Ipc::CallEnded>(&_event))
    {
      reply = {.outcome = Ipc::OutcomeOf(ended->end), .detail = 0, .values = {}};
    }
    else
    {
      return;
    }
    found->second.fake.replies.push_back(std::move(reply));
    StepInstance(_number);
  }

  Platform::Port& m_port;
  World& m_world;
  Desk& m_desk;
  std::optional<Platform::ProcessId> m_runtime;
  std::map<LinkKey, std::unique_ptr<Ipc::ChannelLink>> m_links;
  std::map<std::uint64_t, Instance> m_instances;
  std::map<std::uint64_t, std::uint64_t> m_served; // the desk's number of each call that is out, by its own here
  std::vector<std::uint64_t> m_ended;
};

} // namespace Neuron::RuntimeServiceCoreTests
