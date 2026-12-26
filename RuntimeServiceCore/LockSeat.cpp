// RuntimeServiceCore/LockSeat.cpp
#include "pch.h"
#include "RuntimeServiceCore/LockSeat.h"

#include "Crypto/SecureWipe.h"
#include "Encoding/ServiceAnswer.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
/// The broker locks a device where nobody was for a quarter of an hour. It hears of somebody this often at most.
constexpr std::uint64_t TELL_NANOSECONDS = 60'000'000'000;

} // namespace

LockSeat::LockSeat(Host _host) noexcept
  : m_host(std::move(_host))
{
}

const std::optional<Views::ShownLock>& LockSeat::Shown() const noexcept
{
  return m_shown;
}

bool LockSeat::CanBeLocked() const noexcept
{
  return m_canBeLocked;
}

bool LockSeat::HasLockOfATest() const noexcept
{
  return m_hasLockOfATest;
}

void LockSeat::Begin() noexcept
{
  if (!m_shown)
  {
    m_shown.emplace();
    m_isStateKnown = false;
    m_canBeLocked = false;
    m_wasTold = false;
    AskState();
    m_host.onChanged();
  }
}

void LockSeat::Forget() noexcept
{
  if (m_shown)
  {
    m_shown.reset();
    m_host.onChanged();
  }
  if (!m_isStateKnown)
  {
    AskState();
  }
}

void LockSeat::AskState() noexcept
{
  m_stateAtNanoseconds = 0;
  if (std::exchange(m_isAskingState, true))
  {
    return;
  }
  m_host.ask(Encoding::AskLockState{},
             [this](const Encoding::OwnerAnswer&, const Encoding::LockResult* _result)
             {
               m_isAskingState = false;
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::LockStateShown>(_result) : nullptr)
               {
                 TakeState(*state);
               }
               else
               {
                 m_stateAtNanoseconds = m_host.nowNanoseconds() + RETRY_NANOSECONDS;
               }
             });
}

void LockSeat::TakeState(const Encoding::LockStateShown& _state) noexcept
{
  using Encoding::DeviceLockKind;
  using Encoding::LockStanding;
  const bool hasLockOfATest = std::ranges::contains(_state.waysIn, DeviceLockKind::StandIn);
  if (_state.standing == LockStanding::Locked)
  {
    const bool isNew = !m_shown || m_shown->waysIn != _state.waysIn;
    if (!m_shown)
    {
      m_shown.emplace();
    }
    m_shown->waysIn = _state.waysIn;
    m_hasLockOfATest = hasLockOfATest;
    if (isNew)
    {
      m_host.onChanged();
    }
    return;
  }
  if (m_shown)
  {
    // It was opened in the meantime, and not from here.
    m_shown.reset();
    m_host.askWhatThisIs();
  }
  m_isStateKnown = true;
  m_hasLockOfATest = hasLockOfATest;
  m_host.onChanged();
}

void LockSeat::Unlock(Encoding::DeviceLockKind _kind, Views::TypedSecret _typed) noexcept
{
  if (!m_shown || std::exchange(m_shown->isAsked, true))
  {
    return;
  }
  m_shown->isSecurityKeyAsked = _kind == Encoding::DeviceLockKind::SecurityKeyAfterPin;
  Encoding::AskUnlock asked{.kind = _kind, .typed = {_typed.View().begin(), _typed.View().end()}};
  _typed.Wipe();
  Encoding::LockRequest request{std::move(asked)};
  m_host.ask(request,
             [this](const Encoding::OwnerAnswer& _answer, const Encoding::LockResult* _result)
             {
               if (!m_shown)
               {
                 return;
               }
               m_shown->isAsked = false;
               m_shown->isSecurityKeyAsked = false;
               const auto* state = _result != nullptr ? std::get_if<Encoding::LockStateShown>(_result) : nullptr;
               if (_result != nullptr && (state == nullptr || state->standing != Encoding::LockStanding::Locked))
               {
                 // Open. The broker reads what it could not read before, and says what this device is when it has.
                 m_shown.reset();
                 m_isStateKnown = false;
                 m_host.askWhatThisIs();
               }
               else if (_result == nullptr)
               {
                 m_host.sayRefused(_answer);
               }
               m_host.onChanged();
             });
  if (auto* written = std::get_if<Encoding::AskUnlock>(&request))
  {
    Crypto::SecureWipe(written->typed.data(), written->typed.size());
  }
  m_host.onChanged();
}

void LockSeat::LockNow() noexcept
{
  m_host.tellSeat(Encoding::SeatState::Left,
                  [this](std::optional<bool> _isKept)
                  {
                    if (!_isKept)
                    {
                      // The broker may have ended before its answer was sent, so nothing is said of the lock itself.
                      m_host.say("No answer came. If this device does not lock, try again.", true);
                    }
                    else if (!*_isKept)
                    {
                      m_canBeLocked = false;
                      m_host.say("This device has nothing to lock with.", true);
                      m_host.onChanged();
                    }
                    // Where it locks, everything here ends, and the next thing a person sees is the lock page.
                  });
}

void LockSeat::OnInput() noexcept
{
  // A device that is locked has no seat to tell of, and one that the broker never locks is told of once.
  if (m_shown || (m_wasTold && !m_canBeLocked))
  {
    return;
  }
  const std::uint64_t now = m_host.nowNanoseconds();
  if (m_wasTold && now - m_toldAtNanoseconds < TELL_NANOSECONDS)
  {
    return;
  }
  m_wasTold = true;
  m_toldAtNanoseconds = now;
  m_host.tellSeat(Encoding::SeatState::Taken,
                  [this](std::optional<bool> _isKept)
                  {
                    if (!_isKept)
                    {
                      m_wasTold = false; // the next thing somebody does says it again
                    }
                    else if (std::exchange(m_canBeLocked, *_isKept) != *_isKept)
                    {
                      m_host.onChanged();
                    }
                  });
}

void LockSeat::OnTime() noexcept
{
  if (m_stateAtNanoseconds != 0 && m_stateAtNanoseconds <= m_host.nowNanoseconds())
  {
    AskState();
  }
}

std::uint64_t LockSeat::NextNanoseconds() const noexcept
{
  return m_stateAtNanoseconds;
}

} // namespace Neuron::RuntimeServiceCore
