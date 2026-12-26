// RuntimeServiceCore/RecoveryKeyDesk.cpp
#include "pch.h"
#include "RuntimeServiceCore/RecoveryKeyDesk.h"

#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

constexpr std::uint64_t RESTING_NANOSECONDS = 30'000'000'000;
constexpr std::uint64_t BUSY_NANOSECONDS = 2'000'000'000; // while it is open, or the store is looked through

void Wipe(std::vector<std::uint8_t>& _secret) noexcept
{
  Crypto::SecureWipe(_secret.data(), _secret.size()); // AGENTS.md R15
}

} // namespace

RecoveryKeyDesk::RecoveryKeyDesk(Host _host, RootKeys* _rootKeys) noexcept
  : m_host(std::move(_host)),
    m_rootKeys(_rootKeys)
{
}

const std::optional<Encoding::RecoveryKeyState>& RecoveryKeyDesk::Shown() const noexcept
{
  return m_shown;
}

void RecoveryKeyDesk::Begin() noexcept
{
  m_isWanted = true;
  AskState();
}

void RecoveryKeyDesk::Rest() noexcept
{
  m_isWanted = false;
  m_atNanoseconds = 0;
}

void RecoveryKeyDesk::AskState() noexcept
{
  m_atNanoseconds = 0;
  if (std::exchange(m_isAsking, true))
  {
    return;
  }
  m_host.ask(Encoding::AskRecoveryKeyState{},
             [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               m_isAsking = false;
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryKeyState>(_result) : nullptr)
               {
                 Take(*state);
               }
               else if (m_isWanted && _answer.outcome != PCode::Outcome::Rejected) // a device that keeps no locks says no
               {
                 m_atNanoseconds = m_host.nowNanoseconds() + BUSY_NANOSECONDS;
               }
             });
}

void RecoveryKeyDesk::Take(const Encoding::RecoveryKeyState& _state) noexcept
{
  if (m_isWanted)
  {
    m_atNanoseconds = m_host.nowNanoseconds() + (_state.isOpen || _state.isLookingAtEpochs ? BUSY_NANOSECONDS : RESTING_NANOSECONDS);
  }
  // While it is open the broker opens with it what it is asked for. What it looked through it keeps for itself.
  const bool isMoreOpened =
    (_state.isOpen && !(m_shown && m_shown->isOpen)) || (m_shown && m_shown->isLookingAtEpochs && !_state.isLookingAtEpochs);
  if (m_shown != _state)
  {
    m_shown = _state;
    m_host.onChanged();
  }
  if (isMoreOpened)
  {
    m_host.onKeysFound();
  }
}

void RecoveryKeyDesk::Open(const Crypto::Hash256& _rootKey) noexcept
{
  if (!m_shown || m_rootKeys == nullptr)
  {
    return;
  }
  // The device's own lock comes first. What others brought may be made up, and then only the next one opens.
  std::vector<Crypto::Hash256> salts;
  for (const Encoding::ShownLock& lock : m_shown->locks)
  {
    if (lock.rootKey == _rootKey && !std::ranges::contains(salts, lock.salt))
    {
      salts.push_back(lock.salt);
    }
  }
  TryLock(_rootKey, std::move(salts), 0);
}

void RecoveryKeyDesk::TryLock(const Crypto::Hash256& _rootKey, std::vector<Crypto::Hash256> _salts, std::size_t _place) noexcept
{
  auto secret = _place < _salts.size() ? m_rootKeys->SecretOfLock(_rootKey, _salts[_place]) : std::nullopt;
  if (!secret)
  {
    m_host.say("The key gave nothing that opens it. The recovery key stays locked.", true);
    return;
  }
  Encoding::AskUnlockRecoveryKey request{.rootKey = _rootKey, .kind = secret->kind, .secret = std::move(secret->secret)};
  Encoding::BackupRequest asked{std::move(request)};
  m_host.ask(
    asked,
    [this, _rootKey, salts = std::move(_salts), _place](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
    {
      const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryKeyState>(_result) : nullptr;
      if (state != nullptr)
      {
        Take(*state);
        m_host.say("The recovery key is open, for an hour at most.", false);
      }
      else if (_answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::RecoveryKeyNotOpened) && _place + 1 < salts.size())
      {
        TryLock(_rootKey, salts, _place + 1);
      }
      else
      {
        m_host.sayRefused(_answer);
        AskState();
      }
    });
  if (auto* sent = std::get_if<Encoding::AskUnlockRecoveryKey>(&asked))
  {
    Wipe(sent->secret);
  }
}

void RecoveryKeyDesk::Lock(const Crypto::Hash256& _rootKey) noexcept
{
  auto secret = m_rootKeys != nullptr ? m_rootKeys->SecretForNewLock(_rootKey) : std::nullopt;
  if (!secret)
  {
    m_host.say("The key gave no secret. No lock was made.", true);
    return;
  }
  Encoding::BackupRequest asked{
    Encoding::AskLockRecoveryKey{.rootKey = _rootKey, .kind = secret->kind, .salt = secret->salt, .secret = std::move(secret->secret)}};
  m_host.ask(asked,
             [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryKeyState>(_result) : nullptr)
               {
                 Take(*state);
                 m_host.say("Locked for that root key too. It goes with the next backup.", false);
                 return;
               }
               m_host.sayRefused(_answer);
               AskState();
             });
  if (auto* sent = std::get_if<Encoding::AskLockRecoveryKey>(&asked))
  {
    Wipe(sent->secret);
  }
}

void RecoveryKeyDesk::Close() noexcept
{
  m_host.ask(Encoding::AskForgetRecoveryKey{},
             [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
             {
               if (const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryKeyState>(_result) : nullptr)
               {
                 Take(*state);
                 return;
               }
               m_host.sayRefused(_answer);
             });
}

void RecoveryKeyDesk::OnTime() noexcept
{
  if (m_atNanoseconds != 0 && m_atNanoseconds <= m_host.nowNanoseconds())
  {
    AskState();
  }
}

std::uint64_t RecoveryKeyDesk::NextNanoseconds() const noexcept
{
  return m_atNanoseconds;
}

} // namespace Neuron::RuntimeServiceCore
