// RuntimeServiceCore/RunningAgain.cpp
//
// What the runtime does when the broker asks it to check a result (ADR-092): an instance of its own for each check, with
// nothing behind its handles but the record (ResultCheck.h).
//
// The broker is told whether the result is the same, or that this could not be found out. It returns the result only
// after the first.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Encoding/LauncherRecords.h"
#include "RuntimeServiceCore/CallParts.h"

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// At the same time. One more could not be checked now, so its result goes nowhere.
constexpr std::size_t CHECKS_MAX = 4;

[[nodiscard]] OutgoingAnswer AnswerOf(std::uint64_t _brokerCall, std::optional<bool> _isSame) noexcept
{
  Encoding::BrokerToRuntimeAnswer answer;
  if (_isSame)
  {
    answer.results = Encoding::ResultChecked{.isSame = *_isSame};
  }
  else
  {
    answer.outcome = PCode::Outcome::Busy;
  }
  auto record = Encoding::WriteBrokerToRuntimeAnswer(answer);
  return {.to = Neighbor::Broker, .instance = 0, .call = _brokerCall, .record = record ? std::move(*record) : std::vector<std::uint8_t>{}};
}

} // namespace

void RuntimeCore::OnCheckResult(std::uint64_t _call, std::uint64_t _deadlineNanoseconds, Encoding::CheckResult _asked) noexcept
{
  if (m_checks.size() >= CHECKS_MAX || _deadlineNanoseconds == Ipc::NO_DEADLINE || _deadlineNanoseconds <= m_now.monotonicNanoseconds)
  {
    m_outputs.emplace_back(AnswerOf(_call, std::nullopt));
    return;
  }
  auto check = ResultCheck::Make(std::move(_asked));
  if (!check)
  {
    m_outputs.emplace_back(AnswerOf(_call, false)); // no run of it gives any result
    return;
  }
  const std::uint64_t id = ++m_lastServing;
  Checking& checking = m_checks
                         .emplace(id, Checking{.brokerCall = _call,
                                               .deadlineNanoseconds = _deadlineNanoseconds,
                                               .instance = 0,
                                               .isLaunched = false,
                                               .hasChannel = false,
                                               .hasInstanceEnded = false,
                                               .check = std::move(*check)})
                         .first->second;
  LaunchCheck(id, checking);
}

std::uint64_t RuntimeCore::CheckOfInstance(std::uint64_t _instance) const noexcept
{
  const auto found = m_instances.find(_instance);
  return found != m_instances.end() && m_checks.contains(found->second) ? found->second : 0;
}

void RuntimeCore::LaunchCheck(std::uint64_t _id, Checking& _checking) noexcept
{
  _checking.instance = NextInstanceNumber();
  m_instances[_checking.instance] = _id;
  Ask(Neighbor::Launcher, 0, Encoding::WriteLauncherCall(Encoding::LaunchInstance{.instance = _checking.instance}),
      _checking.deadlineNanoseconds, {.what = What::CheckLaunch, .serving = _id, .kept = {}});
}

void RuntimeCore::StartCheckIfReady(std::uint64_t _id, Checking& _checking) noexcept
{
  if (_checking.isLaunched && _checking.hasChannel)
  {
    Ask(Neighbor::Instance, _checking.instance, Encoding::WriteRuntimeToInstance(_checking.check.TakeStart()),
        _checking.deadlineNanoseconds, {.what = What::CheckStart, .serving = _id, .kept = {}});
  }
}

void RuntimeCore::HandleCheck(std::uint64_t _id, What _what, std::span<const std::uint8_t> _record,
                              std::optional<Ipc::CallEnd> _end) noexcept
{
  Checking& checking = m_checks.at(_id);
  if (_what == What::CheckLaunch)
  {
    const auto answer = Encoding::ReadLauncherAnswer(_record);
    if (answer && *answer == Encoding::LauncherAnswer::NumberInUse)
    {
      m_instances.erase(checking.instance);
      LaunchCheck(_id, checking);
      return;
    }
    if (_end || !answer || *answer != Encoding::LauncherAnswer::Done)
    {
      checking.hasInstanceEnded = true; // none was started
      EndCheck(_id, std::nullopt);
      return;
    }
    checking.isLaunched = true;
    StartCheckIfReady(_id, checking);
    return;
  }
  auto answer = Encoding::ReadRuntimeToInstanceAnswer(_record);
  if (_what == What::CheckStart)
  {
    if (!DoneResultsOf<Encoding::InstanceStarted>(std::move(answer)))
    {
      EndCheck(_id, std::nullopt); // there was no room for it, or it is no component of that shape
      return;
    }
    Ask(Neighbor::Instance, checking.instance, Encoding::WriteRuntimeToInstance(checking.check.Entry()), checking.deadlineNanoseconds,
        {.what = What::CheckEnter, .serving = _id, .kept = {}});
    return;
  }
  if (_end || !answer)
  {
    EndCheck(_id, std::nullopt);
    return;
  }
  // An operation that takes no such values was not entered there either.
  const auto entered = DoneResultsOf<Encoding::InstanceEntered>(std::move(answer));
  EndCheck(_id, entered && checking.check.IsSame(*entered));
}

void RuntimeCore::OnCallOutOfCheck(std::uint64_t _id, std::uint64_t _call, std::span<const std::uint8_t> _record) noexcept
{
  Checking& checking = m_checks.at(_id);
  const auto request = Encoding::ReadInstanceToRuntime(_record);
  const auto* call = request ? std::get_if<Encoding::CallOut>(&*request) : nullptr;
  auto answer = call != nullptr ? checking.check.Answer(*call) : std::nullopt;
  auto written = answer ? Encoding::WriteInstanceToRuntimeAnswer(*answer) : std::unexpected(Encoding::EncodingFault::None);
  if (!written)
  {
    EndCheck(_id, false);
    return;
  }
  m_outputs.emplace_back(
    OutgoingAnswer{.to = Neighbor::Instance, .instance = checking.instance, .call = _call, .record = std::move(*written)});
}

void RuntimeCore::EndCheck(std::uint64_t _id, std::optional<bool> _isSame) noexcept
{
  const auto found = m_checks.find(_id);
  if (found == m_checks.end())
  {
    return;
  }
  const Checking& checking = found->second;
  m_outputs.emplace_back(AnswerOf(checking.brokerCall, _isSame));
  m_instances.erase(checking.instance);
  m_outputs.emplace_back(InstanceDropped{checking.instance});
  if (!checking.hasInstanceEnded)
  {
    Ask(Neighbor::Launcher, 0, Encoding::WriteLauncherCall(Encoding::EndInstance{.instance = checking.instance}), Ipc::NO_DEADLINE,
        {.what = What::Ignored, .serving = 0, .kept = {}});
  }
  m_checks.erase(found);
}

void RuntimeCore::EndLateChecks() noexcept
{
  std::vector<std::uint64_t> late;
  for (const auto& [id, checking] : m_checks)
  {
    if (checking.deadlineNanoseconds <= m_now.monotonicNanoseconds)
    {
      late.push_back(id);
    }
  }
  for (const std::uint64_t id : late)
  {
    EndCheck(id, std::nullopt);
  }
}

} // namespace Neuron::RuntimeServiceCore
