// RuntimeServiceCore/MachineDesk.cpp
#include "pch.h"
#include "RuntimeServiceCore/MachineDesk.h"

#include "Encoding/ServiceAnswer.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Encoding::IntroductionVerdict;
using Views::ServingStep;

constexpr std::uint64_t AGAIN_NANOSECONDS = 1'000'000'000;
constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
/// The room that is used changes by itself, and with every answer the node adds up what it holds.
constexpr std::uint64_t USED_ROOM_NANOSECONDS = 30'000'000'000;
/// The broker's own five minutes began a little earlier, so what is shown is never good for longer than it says.
constexpr std::uint64_t OPEN_NANOSECONDS = 300'000'000'000;

} // namespace

MachineDesk::MachineDesk(Host _host) noexcept
  : m_host(std::move(_host))
{
}

const std::optional<Views::ShownMachine>& MachineDesk::Shown() const noexcept
{
  return m_shown;
}

void MachineDesk::Begin() noexcept
{
  if (!m_shown)
  {
    m_shown.emplace();
    AskServed();
    GoOnJoining(); // it may be under way since before this process started
    m_host.onChanged();
  }
}

void MachineDesk::Forget() noexcept
{
  if (m_shown)
  {
    End();
    StopJoining();
    m_shown.reset();
    m_listAtNanoseconds = 0;
    m_host.onChanged();
  }
}

void MachineDesk::AskServed() noexcept
{
  m_listAtNanoseconds = 0;
  m_host.ask(Encoding::AskServed{},
             [this](const Encoding::OwnerAnswer& /*answer*/, const Encoding::BackupResult* _result)
             {
               const auto* listed = _result != nullptr ? std::get_if<Encoding::ServedListed>(_result) : nullptr;
               if (!m_shown)
               {
                 return;
               }
               if (listed == nullptr)
               {
                 m_listAtNanoseconds = m_host.nowNanoseconds() + RETRY_NANOSECONDS;
                 return;
               }
               if (!listed->served.machines.empty() && m_host.isSeen())
               {
                 m_listAtNanoseconds = m_host.nowNanoseconds() + USED_ROOM_NANOSECONDS;
               }
               m_shown->served.clear();
               m_shown->node = Encoding::NameOf(listed->nodeKeys).value_or(Crypto::Hash256{});
               for (std::size_t index = 0; index != listed->served.machines.size(); ++index)
               {
                 const Encoding::ServedMachine& machine = listed->served.machines[index];
                 m_shown->served.push_back(
                   {.machine = Encoding::NameOf(machine.keys).value_or(Crypto::Hash256{}),
                    .identity = machine.holding,
                    .right = machine.right,
                    .roomBytes = machine.roomBytes,
                    .usedBytes = index < listed->usedBytes.size() ? std::optional(listed->usedBytes[index]) : std::nullopt});
               }
               m_host.onChanged();
             });
}

bool MachineDesk::IsStill(std::uint32_t _count) const noexcept
{
  return _count == m_count && m_shown && m_shown->serving;
}

void MachineDesk::SetStep(ServingStep _step) noexcept
{
  if (!m_shown || !m_shown->serving)
  {
    return;
  }
  m_shown->serving->step = _step;
  m_atNanoseconds = 0;
  if (_step == ServingStep::Listed || _step == ServingStep::Ended || _step == ServingStep::Removed)
  {
    m_endsAtNanoseconds = 0;
  }
  m_host.onChanged();
}

void MachineDesk::Open() noexcept
{
  if (!m_shown)
  {
    return;
  }
  End();
  m_host.ask(Encoding::AskOpenIntroduction{},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               const auto* open = _result != nullptr ? std::get_if<Encoding::IntroductionIsOpen>(_result) : nullptr;
               if (open == nullptr)
               {
                 m_host.sayRefused(_answer);
               }
               else if (count == m_count && m_shown)
               {
                 m_shown->serving = Views::ShownServing{.number = open->number, .asked = {}};
                 m_endsAtNanoseconds = m_host.nowNanoseconds() + OPEN_NANOSECONDS;
                 m_host.onChanged();
               }
             });
}

void MachineDesk::TypeCode(std::uint32_t _code) noexcept
{
  if (m_shown && m_shown->serving && m_shown->serving->step == ServingStep::Number)
  {
    m_code = _code;
    Compare();
  }
}

void MachineDesk::Compare() noexcept
{
  m_atNanoseconds = 0;
  m_host.ask(Encoding::AskTypeIntroductionCode{.code = m_code.value_or(0), .roomBytes = std::nullopt},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (!IsStill(count))
               {
                 return;
               }
               const auto* typed = _result != nullptr ? std::get_if<Encoding::IntroductionCodeTyped>(_result) : nullptr;
               if (typed == nullptr)
               {
                 if (_answer.outcome == PCode::Outcome::Busy) // it reads what it holds of that identity
                 {
                   SetStep(ServingStep::Waiting);
                   m_atNanoseconds = m_host.nowNanoseconds() + AGAIN_NANOSECONDS;
                   return;
                 }
                 if (_answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceWasRemoved))
                 {
                   SetStep(ServingStep::Removed);
                   return;
                 }
                 m_host.sayRefused(_answer);
                 SetStep(ServingStep::Number);
                 return;
               }
               switch (typed->verdict)
               {
               case IntroductionVerdict::Matches:
                 m_shown->serving->asked = typed->asked;
                 SetStep(typed->asked ? ServingStep::Asked : ServingStep::Ended);
                 return;
               case IntroductionVerdict::Mismatch:
                 m_host.sayWrong(
                   "That code doesn’t match. Look again at the device. If it is typed right, something else asked in its place: "
                   "stop.");
                 SetStep(ServingStep::Number);
                 return;
               case IntroductionVerdict::Waiting:
                 SetStep(ServingStep::Waiting);
                 m_atNanoseconds = m_host.nowNanoseconds() + AGAIN_NANOSECONDS;
                 return;
               case IntroductionVerdict::Ended:
                 SetStep(ServingStep::Ended);
                 return;
               }
             });
}

void MachineDesk::GiveRoom(std::uint64_t _bytes) noexcept
{
  if (!m_shown || !m_shown->serving || m_shown->serving->step != ServingStep::Asked || !m_code)
  {
    return;
  }
  m_host.ask(Encoding::AskTypeIntroductionCode{.code = *m_code, .roomBytes = _bytes},
             [this, count = m_count](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (!m_shown)
               {
                 return;
               }
               AskServed(); // it may be on the list whatever was answered, and whoever looks at it now
               if (!IsStill(count))
               {
                 return;
               }
               const auto* typed = _result != nullptr ? std::get_if<Encoding::IntroductionCodeTyped>(_result) : nullptr;
               if (typed == nullptr)
               {
                 m_host.sayRefused(_answer);
               }
               else if (typed->confirmation)
               {
                 m_shown->serving->confirmation = *typed->confirmation;
                 SetStep(ServingStep::Listed);
               }
               else
               {
                 SetStep(ServingStep::Ended);
               }
             });
}

void MachineDesk::End() noexcept
{
  ++m_count;
  m_code.reset();
  m_atNanoseconds = 0;
  m_endsAtNanoseconds = 0;
  if (m_shown && m_shown->serving)
  {
    m_shown->serving.reset();
    m_host.onChanged();
  }
}

void MachineDesk::StopServing(const Crypto::Hash256& _machine) noexcept
{
  m_host.ask(Encoding::AskStopServing{.machine = _machine},
             [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (_result == nullptr)
               {
                 m_host.sayRefused(_answer);
               }
               AskServed();
             });
}

// ── Joining ──

void MachineDesk::Join(const Encoding::PairingRequest& _asked) noexcept
{
  if (!m_shown)
  {
    return;
  }
  StopJoining();
  m_host.askPairing(_asked,
                    [this, count = m_joinCount](const Encoding::OwnerAnswer& _answer, const Encoding::PairingResult* _result)
                    {
                      if (count != m_joinCount || !m_shown)
                      {
                        return;
                      }
                      if (_result == nullptr || !std::holds_alternative<Encoding::JoinBegun>(*_result))
                      {
                        m_host.sayRefused(_answer);
                        return;
                      }
                      TakeJoinState({.stage = Encoding::JoinStage::Asking});
                    });
}

void MachineDesk::BringSecondNumber(std::uint32_t _number) noexcept
{
  if (m_shown && m_shown->joining)
  {
    m_second = _number;
    GoOnJoining();
  }
}

void MachineDesk::StopJoining() noexcept
{
  ++m_joinCount;
  m_second.reset();
  m_isSecondUnanswered = false;
  m_joinAtNanoseconds = 0;
  if (m_shown && m_shown->joining)
  {
    m_shown->joining.reset();
    m_host.onChanged();
  }
}

void MachineDesk::MakeNewKeys() noexcept
{
  if (!m_shown)
  {
    return;
  }
  StopJoining();
  m_host.askPairing(Encoding::AskNewKeys{},
                    [this](const Encoding::OwnerAnswer& _answer, const Encoding::PairingResult* _result)
                    {
                      if (!m_shown || (_result != nullptr && std::holds_alternative<Encoding::NewKeysMade>(*_result)))
                      {
                        return;
                      }
                      if (_answer.outcome == PCode::Outcome::Busy)
                      {
                        m_host.sayWrong("Not yet: what was begun here with the old keys goes on until its five minutes are over. Try again "
                                        "then.");
                        return;
                      }
                      m_host.sayRefused(_answer);
                    });
}

void MachineDesk::TakeJoinState(const Encoding::JoinState& _state) noexcept
{
  using Encoding::JoinStage;
  if (!m_shown)
  {
    return;
  }
  const bool isOver =
    _state.stage == JoinStage::NotAsked || _state.stage == JoinStage::Ended || _state.stage == JoinStage::EndedTwoAnswered;
  if (isOver && !m_shown->joining)
  {
    return; // nothing was under way when this process started
  }
  if (_state.stage == JoinStage::CodeShown && std::exchange(m_isSecondUnanswered, false))
  {
    m_host.sayWrong("The number got no answer. Type it again.");
  }
  // A broker that ended meanwhile, and is still nobody's, knows nothing of it.
  const JoinStage ended = _state.stage == JoinStage::EndedTwoAnswered ? JoinStage::EndedTwoAnswered : JoinStage::Ended;
  const Encoding::JoinState shown = isOver ? Encoding::JoinState{.stage = ended} : _state;
  m_joinAtNanoseconds = isOver ? 0 : m_host.nowNanoseconds() + AGAIN_NANOSECONDS;
  if (isOver)
  {
    m_second.reset();
  }
  if (m_shown->joining != shown)
  {
    m_shown->joining = shown;
    m_host.onChanged();
  }
}

void MachineDesk::GoOnJoining() noexcept
{
  m_joinAtNanoseconds = 0;
  if (m_isAskingJoin || !m_shown)
  {
    return;
  }
  m_isAskingJoin = true;
  const bool isBringing = m_second && m_shown->joining && m_shown->joining->stage == Encoding::JoinStage::CodeShown;
  const Encoding::PairingRequest request = isBringing ? Encoding::PairingRequest(Encoding::AskConfirmJoin{.confirmation = *m_second})
                                                      : Encoding::PairingRequest(Encoding::AskJoinState{});
  m_host.askPairing(request,
                    [this, isBringing, brought = m_second, count = m_joinCount](const Encoding::OwnerAnswer& _answer,
                                                                                const Encoding::PairingResult* _result)
                    {
                      m_isAskingJoin = false;
                      if (!m_shown)
                      {
                        return;
                      }
                      if (count != m_joinCount)
                      {
                        if (m_shown->joining)
                        {
                          GoOnJoining();
                        }
                        return;
                      }
                      m_joinAtNanoseconds = m_host.nowNanoseconds() + AGAIN_NANOSECONDS;
                      if (const auto* state = _result != nullptr ? std::get_if<Encoding::JoinState>(_result) : nullptr)
                      {
                        TakeJoinState(*state);
                        if (m_second && state->stage == Encoding::JoinStage::CodeShown)
                        {
                          GoOnJoining();
                        }
                        return;
                      }
                      if (const auto* confirmed = _result != nullptr ? std::get_if<Encoding::JoinConfirmed>(_result) : nullptr)
                      {
                        if (m_second == brought)
                        {
                          m_second.reset();
                        }
                        if (confirmed->isRight)
                        {
                          TakeJoinState({.stage = Encoding::JoinStage::Confirmed});
                        }
                        else
                        {
                          m_host.sayWrong("That is not the number your device shows. Look again.");
                        }
                        return;
                      }
                      if (isBringing && _answer.outcome == PCode::Outcome::Rejected)
                      {
                        // Too early: the other device has not taken this machine's keys yet. It is brought again after
                        // the next look at how it stands.
                        return;
                      }
                      if (isBringing)
                      {
                        // Where a root key signed first, the broker ends as soon as the number is right, and answers
                        // nothing more (ADR-125). Bringing the number again could count as a second wrong one.
                        m_second.reset();
                        m_isSecondUnanswered = true;
                      }
                      else if (_answer.outcome == PCode::Outcome::Rejected)
                      {
                        m_host.askWhatThisIs(); // a device refuses the question
                      }
                    });
}

void MachineDesk::OnTime() noexcept
{
  const std::uint64_t now = m_host.nowNanoseconds();
  if (m_listAtNanoseconds != 0 && m_listAtNanoseconds <= now)
  {
    AskServed();
  }
  if (m_joinAtNanoseconds != 0 && m_joinAtNanoseconds <= now)
  {
    GoOnJoining();
  }
  if (m_endsAtNanoseconds != 0 && m_endsAtNanoseconds <= now)
  {
    SetStep(ServingStep::Ended);
  }
  if (m_atNanoseconds != 0 && m_atNanoseconds <= now)
  {
    Compare();
  }
}

std::uint64_t MachineDesk::NextNanoseconds() const noexcept
{
  std::uint64_t next = 0;
  for (const std::uint64_t at : {m_atNanoseconds, m_endsAtNanoseconds, m_listAtNanoseconds, m_joinAtNanoseconds})
  {
    next = at == 0 ? next : next == 0 ? at : std::min(next, at);
  }
  return next;
}

} // namespace Neuron::RuntimeServiceCore
