// Tests/RuntimeServiceCoreTests/Rig.cpp
#include "pch.h"

#include "Ipc/Frame.h"
#include "Tests/RuntimeServiceCoreTests/Rig.h"

#include "Ipc/CallEvent.h"

#include <algorithm>

namespace Neuron::RuntimeServiceCoreTests
{

using RuntimeServiceCore::Neighbor;

Rig::Rig(World& _world, RuntimeServiceCore::RuntimeSettings _settings) noexcept : m_world(_world), m_settings(std::move(_settings))
{
  m_settings.interfaces = TestInterfaces();
  m_settings.readShape = ReadTestShape;
  StartCore();
}

RuntimeServiceCore::Moment Rig::Moment() const noexcept
{
  return {.monotonicNanoseconds = m_now, .wallNanoseconds = static_cast<std::int64_t>(WallNanoseconds())};
}

void Rig::StartCore() noexcept
{
  m_core = std::make_unique<RuntimeServiceCore::RuntimeCore>(m_settings);
  m_core->Start(Moment());
  Drain();
}

void Rig::Crash() noexcept
{
  ++crashCount;
  m_queue.clear();
  m_unanswered.clear();
  m_instances.clear();
  for (const std::uint64_t call : m_openCalls)
  {
    m_answers[call] = CallerAnswer{.isLost = true};
  }
  m_openCalls.clear();
  m_world.Restart();
  // The launcher takes a moment, and no clock runs backwards over it.
  m_now += ONE_SECOND / 10;
  StartCore();
}

std::uint64_t Rig::Serve(const Encoding::ServeCall& _call, std::uint64_t _waitNanoseconds) noexcept
{
  const std::uint64_t call = ++m_lastCall;
  m_openCalls.insert(call);
  m_queue.emplace_back(CallToCore{.from = Neighbor::Broker,
                                  .instance = 0,
                                  .call = call,
                                  .deadlineNanoseconds = m_now + _waitNanoseconds,
                                  .record = Encoding::WriteBrokerToRuntime(_call).value_or(std::vector<std::uint8_t>{})});
  return call;
}

const CallerAnswer* Rig::AnswerOf(std::uint64_t _call) const noexcept
{
  const auto found = m_answers.find(_call);
  return found == m_answers.end() ? nullptr : &found->second;
}

void Rig::Drain() noexcept
{
  for (RuntimeServiceCore::Output& output : m_core->TakeOutputs())
  {
    if (auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output))
    {
      m_queue.emplace_back(ToWorld{std::move(*call)});
    }
    else if (auto* answer = std::get_if<RuntimeServiceCore::OutgoingAnswer>(&output))
    {
      if (answer->to == Neighbor::Broker && m_openCalls.erase(answer->call) == 1)
      {
        CallerAnswer taken;
        if (const auto read = Encoding::ReadBrokerToRuntimeAnswer(answer->record))
        {
          taken.outcome = read->outcome;
          taken.detail = read->detail;
          if (read->results)
          {
            if (const auto* served = std::get_if<Encoding::CallServed>(&*read->results))
            {
              taken.isWorkOwed = served->isWorkOwed;
              taken.values = served->values;
            }
          }
        }
        else
        {
          taken.isLost = true;
        }
        m_answers[answer->call] = std::move(taken);
      }
      else if (answer->to == Neighbor::Instance)
      {
        const auto found = m_instances.find(answer->instance);
        const auto read = Encoding::ReadInstanceToRuntimeAnswer(answer->record);
        if (found != m_instances.end() && read && found->second.isEntered && found->second.lastCall == answer->call)
        {
          AppReply reply{.outcome = read->outcome, .detail = read->detail, .values = {}};
          if (read->results)
          {
            reply.values = std::get<Encoding::CallOutResults>(*read->results).values;
          }
          found->second.replies.push_back(std::move(reply));
          StepApp(answer->instance);
        }
      }
    }
    else if (const auto* text = std::get_if<RuntimeServiceCore::ConsoleText>(&output))
    {
      m_world.console.push_back(text->text);
    }
    else if (const auto* dropped = std::get_if<RuntimeServiceCore::InstanceDropped>(&output))
    {
      m_instances.erase(dropped->instance);
    }
  }
}

void Rig::StepApp(std::uint64_t _number) noexcept
{
  Instance& instance = m_instances[_number];
  const App& app = instance.component == TALLY_COMPONENT ? m_world.tallyApp : m_world.vaultApp;
  const AppStep step = app ? app(instance.entered.interfaceIndex, instance.entered.operation, instance.entered.values, instance.replies)
                           : AppStep{AppFault{}};
  if (const auto* call = std::get_if<AppCall>(&step))
  {
    instance.lastCall = ++m_lastCall;
    const Encoding::CallOut callOut{.handle = call->handle,
                                    .operation = call->operation,
                                    .isRetry = false,
                                    .entryNumber = call->isSplittable ? 1u : 0u,
                                    .callNumber = instance.splittableCount,
                                    .passedHandles = {},
                                    .values = call->values};
    if (call->isSplittable)
    {
      ++instance.splittableCount;
    }
    m_queue.emplace_back(CallToCore{.from = Neighbor::Instance,
                                    .instance = _number,
                                    .call = instance.lastCall,
                                    .deadlineNanoseconds = m_now + 5 * ONE_SECOND,
                                    .record = Encoding::WriteInstanceToRuntime(callOut).value_or(std::vector<std::uint8_t>{})});
    return;
  }
  Encoding::InstanceEntered entered;
  if (const auto* returned = std::get_if<AppReturn>(&step))
  {
    entered.end = Encoding::OperationReturned{.outcome = returned->outcome, .detail = 0, .handles = {}, .values = returned->values};
  }
  else
  {
    entered.end = Encoding::InstanceFaulted{.kind = 1, .memberIndex = 0, .functionNumber = 0, .instructionIndex = 0, .stopNumber = 0};
  }
  instance.isEntered = false;
  m_queue.emplace_back(AnswerToCore{
    .tag = instance.enterTag,
    .record = Encoding::WriteRuntimeToInstanceAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(entered)})
                .value_or(std::vector<std::uint8_t>{})});
}

void Rig::ToInstance(const RuntimeServiceCore::OutgoingCall& _call) noexcept
{
  const auto request = Encoding::ReadRuntimeToInstance(_call.record);
  if (!request || !m_world.instances.contains(_call.instance))
  {
    return;
  }
  Instance& instance = m_instances[_call.instance];
  if (const auto* start = std::get_if<Encoding::StartInstance>(&*request))
  {
    instance.component = start->members.empty() || start->members[0].component.empty() ? 0 : start->members[0].component[0];
    m_queue.emplace_back(AnswerToCore{
      .tag = _call.tag,
      .record = Encoding::WriteRuntimeToInstanceAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::InstanceStarted{}})
                  .value_or(std::vector<std::uint8_t>{})});
    return;
  }
  instance.isEntered = true;
  instance.enterTag = _call.tag;
  instance.entered = std::get<Encoding::EnterInstance>(*request);
  instance.replies.clear();
  instance.splittableCount = 0;
  StepApp(_call.instance);
}

void Rig::Take(Item _item) noexcept
{
  if (auto* toWorld = std::get_if<ToWorld>(&_item))
  {
    const RuntimeServiceCore::OutgoingCall& call = toWorld->call;
    if (call.to == Neighbor::Instance)
    {
      ToInstance(call);
      return;
    }
    auto answer = m_world.Serve(call.to, call.record);
    if (!answer)
    {
      m_unanswered[call.tag] = call.deadlineNanoseconds;
      return;
    }
    if (call.to == Neighbor::Launcher)
    {
      const auto launcherCall = Encoding::ReadLauncherCall(call.record);
      const auto launcherAnswer = Encoding::ReadLauncherAnswer(*answer);
      if (launcherCall && launcherAnswer && *launcherAnswer == Encoding::LauncherAnswer::Done)
      {
        if (const auto* launch = std::get_if<Encoding::LaunchInstance>(&*launcherCall))
        {
          m_queue.emplace_back(ChannelUp{launch->instance});
        }
      }
    }
    m_queue.emplace_back(AnswerToCore{.tag = call.tag, .record = std::move(*answer)});
    return;
  }
  if (const auto* answer = std::get_if<AnswerToCore>(&_item))
  {
    m_core->OnAnswer(answer->tag, answer->record, Moment());
  }
  else if (const auto* call = std::get_if<CallToCore>(&_item))
  {
    m_core->OnCall(call->from, call->instance, call->call, call->deadlineNanoseconds, call->record, Moment());
  }
  else
  {
    m_core->OnInstanceChannel(std::get<ChannelUp>(_item).instance, Moment());
  }
  Drain();
}

bool Rig::PassTime(std::uint64_t _until) noexcept
{
  std::uint64_t next = m_core->NextDeadlineNanoseconds();
  for (const auto& [tag, deadline] : m_unanswered)
  {
    next = std::min(next, deadline);
  }
  if (next == Ipc::NO_DEADLINE || next > _until)
  {
    return false;
  }
  m_now = std::max(m_now, next) + 1;
  std::vector<std::uint64_t> ended;
  for (const auto& [tag, deadline] : m_unanswered)
  {
    if (deadline <= m_now)
    {
      ended.push_back(tag);
    }
  }
  for (const std::uint64_t tag : ended)
  {
    m_unanswered.erase(tag);
    m_core->OnCallEnded(tag, Ipc::CallEnd::TimedOut, Moment());
    Drain();
  }
  m_core->OnTime(Moment());
  Drain();
  return true;
}

void Rig::Run(std::uint64_t _horizonNanoseconds) noexcept
{
  const std::uint64_t until = m_now + _horizonNanoseconds;
  // R16: a test that never settles ends here, and its assertions then fail.
  for (std::uint32_t round = 0; round < 100'000; ++round)
  {
    if (m_queue.empty())
    {
      if (!PassTime(until))
      {
        return;
      }
      continue;
    }
    ++stepCount;
    if (crashSteps.contains(stepCount))
    {
      Crash();
      continue;
    }
    Item item = std::move(m_queue.front());
    m_queue.pop_front();
    Take(std::move(item));
  }
}

} // namespace Neuron::RuntimeServiceCoreTests
