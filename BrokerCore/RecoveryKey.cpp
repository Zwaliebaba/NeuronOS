// BrokerCore/RecoveryKey.cpp
#include "pch.h"
#include "BrokerCore/RecoveryKey.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceAnswer.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <expected>
#include <iterator>
#include <limits>
#include <tuple>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

namespace
{

using Encoding::OwnerAnswer;
using PCode::Outcome;

constexpr std::uint32_t LOCKS_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::RECOVERY_KEY_LOCKS_BYTES_MAX + 4096);

[[nodiscard]] OwnerAnswer Refused(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .body = {}};
}

[[nodiscard]] OwnerAnswer Done(const Encoding::BackupResult& _result) noexcept
{
  auto body = Encoding::WriteBackupResult(_result);
  if (!body)
  {
    return Refused(Outcome::Rejected, DetailOf(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)};
}

/// The name of a private half's public half, as the key-event log names a recovery key.
[[nodiscard]] Crypto::Hash256 NameOfPublicHalf(const Crypto::XWingPrivateKey& _key) noexcept
{
  const auto made = _key.PublicKey();
  const Encoding::KeyGroup group{.keys = {{.algorithm = Crypto::WRAP_ALGORITHM_XWING, .bytes = {made.begin(), made.end()}}}};
  return Encoding::NameOf(group).value_or(Crypto::Hash256{});
}

} // namespace

RecoveryKey::Open::Open(std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES> _seed) noexcept
  : key(_seed),
    name(NameOfPublicHalf(key))
{
  std::ranges::copy(_seed, seed.Fill().begin());
}

RecoveryKey::RecoveryKey(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

void RecoveryKey::Start() noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_RECOVERY_KEY_LOCKS}});
  m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), LOCKS_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
                     [this, alive = std::weak_ptr<bool>(m_alive)](CallResult&& _result)
                     {
                       if (alive.expired())
                       {
                         return;
                       }
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                       const auto* read = answer && answer->outcome == Outcome::Done && answer->results
                                            ? std::get_if<Encoding::KeptValueRead>(&*answer->results)
                                            : nullptr;
                       if (read == nullptr)
                       {
                         return; // the store is gone or refuses: the next start asks again
                       }
                       m_isRead = true;
                       if (!read->bytes)
                       {
                         return;
                       }
                       // Locks that do not read are no locks: the device then holds none, and says so.
                       if (auto locks = Encoding::ReadRecoveryKeyLocks(*read->bytes))
                       {
                         m_locks = std::move(*locks);
                       }
                     });
}

bool RecoveryKey::IsAskedHere(const Encoding::BackupRequest& _request) noexcept
{
  return std::holds_alternative<Encoding::AskRecoveryKeyState>(_request) ||
         std::holds_alternative<Encoding::AskUnlockRecoveryKey>(_request) ||
         std::holds_alternative<Encoding::AskLockRecoveryKey>(_request) || std::holds_alternative<Encoding::AskForgetRecoveryKey>(_request);
}

void RecoveryKey::Turn() noexcept
{
  if (m_open && m_parts.port.MonotonicNanoseconds() >= m_open->untilNanoseconds)
  {
    m_open.reset();
  }
}

std::uint64_t RecoveryKey::NextWakeNanoseconds() const noexcept
{
  return m_open ? m_open->untilNanoseconds : std::numeric_limits<std::uint64_t>::max();
}

const Crypto::XWingPrivateKey* RecoveryKey::Opened() const noexcept
{
  if (!m_open || m_parts.port.MonotonicNanoseconds() >= m_open->untilNanoseconds)
  {
    return nullptr;
  }
  // A recovery key that was rotated since is another key: what is open then opens nothing the log still wraps for.
  const Encoding::KeyGroup* recovery = m_parts.identity.log.RecoveryKey();
  const auto name = recovery != nullptr ? Encoding::NameOf(*recovery) : std::unexpected(Encoding::EncodingFault::Truncated);
  return name && *name == m_open->name ? &m_open->key : nullptr;
}

std::optional<std::vector<std::uint8_t>> RecoveryKey::LocksForBackup() const noexcept
{
  // Only the locks of root keys that stand. The lock of a key that was replaced is sent nowhere new: the copies that
  // nodes already have stay there until the recovery key is rotated, and no more are made (the review's finding 31).
  if (!m_locks)
  {
    return std::nullopt;
  }
  Encoding::RecoveryKeyLocks sent{.identity = m_locks->identity, .recoveryKey = m_locks->recoveryKey, .locks = {}};
  std::ranges::copy_if(m_locks->locks, std::back_inserter(sent.locks),
                       [this](const Encoding::RecoveryKeyLock& _lock) { return IsRootKey(_lock.rootKey); });
  auto bytes = sent.locks.empty()
                 ? std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated))
                 : Encoding::WriteRecoveryKeyLocks(sent);
  return bytes ? std::optional(std::move(*bytes)) : std::nullopt;
}

std::uint32_t RecoveryKey::LockedRootKeyCount() const noexcept
{
  std::uint32_t count = 0;
  for (const Crypto::Hash256& rootKey : m_parts.identity.log.Judged().rootKeys)
  {
    count += IsRootKey(rootKey) && HasLockOf(rootKey) ? 1 : 0;
  }
  return count;
}

bool RecoveryKey::HasLockOf(const Crypto::Hash256& _rootKey) const noexcept
{
  return m_locks && std::ranges::find(m_locks->locks, _rootKey, &Encoding::RecoveryKeyLock::rootKey) != m_locks->locks.end();
}

bool RecoveryKey::IsRootKey(const Crypto::Hash256& _name) const noexcept
{
  const Rules::JudgedLog& judged = m_parts.identity.log.Judged();
  return _name != Crypto::Hash256{} && std::ranges::find(judged.rootKeys, _name) != judged.rootKeys.end();
}

bool RecoveryKey::MayUse(Encoding::LockSecretKind _kind) const noexcept
{
  // A stand-in protects nothing, so it is taken only where nothing is protected: where the device's own keys lie open
  // in the store, which is so for fixture keys and for nothing else.
  return _kind != Encoding::LockSecretKind::StandIn || m_parts.identity.hasFixtureKeys;
}

Encoding::RecoveryKeyState RecoveryKey::State() const noexcept
{
  Encoding::RecoveryKeyState state{.isOpen = Opened() != nullptr, .locks = {}};
  if (m_locks)
  {
    state.locks.reserve(m_locks->locks.size());
    for (const Encoding::RecoveryKeyLock& lock : m_locks->locks)
    {
      state.locks.push_back({.rootKey = lock.rootKey, .kind = lock.kind, .salt = lock.salt, .isOfRootKey = IsRootKey(lock.rootKey)});
    }
  }
  return state;
}

void RecoveryKey::Serve(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept
{
  if (!m_isRead || m_isKeeping)
  {
    _onAnswer(Refused(Outcome::Busy, 0));
    return;
  }
  if (const auto* unlock = std::get_if<Encoding::AskUnlockRecoveryKey>(&_request))
  {
    Unlock(*unlock, std::move(_onAnswer));
    return;
  }
  if (const auto* lock = std::get_if<Encoding::AskLockRecoveryKey>(&_request))
  {
    Lock(*lock, std::move(_onAnswer));
    return;
  }
  if (std::holds_alternative<Encoding::AskForgetRecoveryKey>(_request))
  {
    m_open.reset();
  }
  _onAnswer(Done(State()));
}

void RecoveryKey::Unlock(const Encoding::AskUnlockRecoveryKey& _asked, OnAnswer&& _onAnswer) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::KeyGroup* recovery = identity.log.RecoveryKey();
  const auto name = recovery != nullptr ? Encoding::NameOf(*recovery) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!MayUse(_asked.kind) || _asked.secret.size() != Encoding::LOCK_SECRET_BYTES)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  // Locks of another identity or of a recovery key the log names no more open nothing that is wrapped now.
  if (!m_locks || !name || m_locks->identity != identity.log.Identity() || m_locks->recoveryKey != *name)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::NotHere)));
    return;
  }
  // The secret of a key that is no root key any more opens nothing while a root key that stands has a lock here: the
  // key was replaced because it is lost or in other hands. Where only such locks are left, it is the person's last way
  // to their content, and it stays.
  const bool isAnyStandingLock =
    std::ranges::any_of(m_locks->locks, [this](const Encoding::RecoveryKeyLock& _lock) { return IsRootKey(_lock.rootKey); });
  if (isAnyStandingLock && !IsRootKey(_asked.rootKey))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::RecoveryKeyNotOpened)));
    return;
  }
  const std::span<const std::uint8_t, Encoding::LOCK_SECRET_BYTES> secret(_asked.secret.data(), Encoding::LOCK_SECRET_BYTES);
  for (const Encoding::RecoveryKeyLock& lock : m_locks->locks)
  {
    Crypto::SecretBytes<Crypto::XWING_SEED_BYTES> seed;
    if (lock.rootKey != _asked.rootKey || lock.kind != _asked.kind ||
        !Encoding::UnlockRecoveryKey(m_locks->identity, m_locks->recoveryKey, lock, secret, seed))
    {
      continue;
    }
    // The locks are signed by nobody. What shows that this one was not exchanged is that its seed gives exactly the
    // recovery key the log names.
    auto open = std::make_unique<Open>(seed.View());
    if (open->name != *name)
    {
      continue;
    }
    open->untilNanoseconds = m_parts.port.MonotonicNanoseconds() + RECOVERY_KEY_OPEN_NANOSECONDS;
    m_open = std::move(open);
    _onAnswer(Done(State()));
    return;
  }
  _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::RecoveryKeyNotOpened)));
}

void RecoveryKey::Lock(const Encoding::AskLockRecoveryKey& _asked, OnAnswer&& _onAnswer) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  if (!MayUse(_asked.kind) || _asked.secret.size() != Encoding::LOCK_SECRET_BYTES || !IsRootKey(_asked.rootKey))
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  // Only what is open can be locked again, and a device that only reads keeps nothing new.
  if (Opened() == nullptr || !m_locks)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::RecoveryKeyShut)));
    return;
  }
  if (identity.isReadOnly)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::ViewNotFresh)));
    return;
  }
  const std::span<const std::uint8_t, Encoding::LOCK_SECRET_BYTES> secret(_asked.secret.data(), Encoding::LOCK_SECRET_BYTES);
  auto lock = Encoding::LockRecoveryKey(m_locks->identity, m_locks->recoveryKey, _asked.rootKey, _asked.kind, _asked.salt, secret,
                                        m_open->seed.View());
  // The locks of the root keys that stand, and of this key only the new one. A key that is no root key any more gets
  // no lock from here on; the copies of its old lock that nodes hold stay (ADR-136).
  Encoding::RecoveryKeyLocks locks{.identity = m_locks->identity, .recoveryKey = m_locks->recoveryKey, .locks = {}};
  for (const Encoding::RecoveryKeyLock& held : m_locks->locks)
  {
    if (held.rootKey != _asked.rootKey && IsRootKey(held.rootKey))
    {
      locks.locks.push_back(held);
    }
  }
  if (lock)
  {
    locks.locks.push_back(std::move(*lock));
  }
  std::ranges::sort(locks.locks, Encoding::IsLockBefore);
  auto bytes = lock
                 ? Encoding::WriteRecoveryKeyLocks(locks)
                 : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  if (!bytes)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  // The new lock counts once the store has it: the next backup then carries it.
  m_isKeeping = true;
  m_parts.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_RECOVERY_KEY_LOCKS, .bytes = std::move(bytes)}});
      return plan;
    },
    [this, alive = std::weak_ptr<bool>(m_alive), locks = std::move(locks), onAnswer = std::move(_onAnswer)](CommitEnd&& _end) mutable
    {
      if (alive.expired())
      {
        return;
      }
      m_isKeeping = false;
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        onAnswer(Refused(_end.outcome, _end.detail));
        return;
      }
      m_locks = std::move(locks);
      onAnswer(Done(State()));
    });
}

} // namespace Neuron::BrokerCore
