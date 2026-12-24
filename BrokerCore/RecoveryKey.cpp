// BrokerCore/RecoveryKey.cpp
#include "pch.h"
#include "BrokerCore/RecoveryKey.h"
#include "BrokerCore/EpochKeys.h"
#include "BrokerCore/Restoring.h"
#include "Crypto/HashKind.h"
#include "Encoding/PeerMessages.h"
#include "Rules/KeyEventLog.h"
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
constexpr std::uint32_t TOLD_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::TOLD_LOCKS_BYTES_MAX + 4096);
/// How long a home device is given to take the locks, and how long until those that were not there are tried again.
constexpr std::uint64_t TELL_LOCKS_NANOSECONDS = 60'000'000'000ULL;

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
                       // Locks that do not read are no locks: the device then holds none, and says so.
                       if (auto locks = read->bytes ? Encoding::ReadRecoveryKeyLocks(*read->bytes)
                                                    : std::expected<Encoding::RecoveryKeyLocks, Encoding::EncodingFault>(
                                                        std::unexpected(Encoding::EncodingFault::Truncated)))
                       {
                         m_locks = std::move(*locks);
                       }
                       ReadTold();
                     });
}

void RecoveryKey::ReadTold() noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_TOLD_LOCKS}});
  m_parts.store.Call(
    std::move(record).value_or(std::vector<std::uint8_t>{}), TOLD_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
    [this, alive = std::weak_ptr<bool>(m_alive)](CallResult&& _result)
    {
      if (alive.expired())
      {
        return;
      }
      const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
      auto answer =
        bytes != nullptr
          ? Encoding::ReadBrokerToStoreAnswer(*bytes)
          : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      const auto* read =
        answer && answer->outcome == Outcome::Done && answer->results ? std::get_if<Encoding::KeptValueRead>(&*answer->results) : nullptr;
      if (read == nullptr)
      {
        return; // the store is gone or refuses: the next start asks again
      }
      m_isRead = true;
      if (auto told = read->bytes
                        ? Encoding::ReadToldLocks(*read->bytes)
                        : std::expected<Encoding::ToldLocks, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated)))
      {
        m_told = std::move(*told);
      }
    });
}

bool RecoveryKey::IsHomeDeviceOfMine(const Crypto::Hash256& _device) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Rules::DeviceStanding standing = Rules::StandingOf(identity.log.Judged(), _device);
  return _device != identity.Self() && standing.isYours && !standing.isRemoved && !standing.isSuspended &&
         standing.role == Rules::DeviceRole::Home && identity.log.IsAccepted(_device);
}

void RecoveryKey::Receive(const Crypto::Hash256& _from, Encoding::PeerLocks&& _told, OnTaken&& _onTaken) noexcept
{
  // Another home device's record of locks, as it holds it itself (ADR-137). It is that device's word: it is kept under
  // its name and replaces only what the same device told before, so no device takes another's locks away. Whether a
  // lock opens is found when the person gives a secret, as for every lock. Only a home device is heard, since only a
  // home device is one the person locks and unlocks at.
  const LocalIdentity& identity = m_parts.identity;
  const std::optional<Crypto::Hash256> name = NameInLog();
  const auto locks = Encoding::ReadRecoveryKeyLocks(_told.record);
  const auto held = std::ranges::find(m_told.tellers, _from, &Encoding::TellersLocks::device);
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  // Never kept, however often it is told: from a device that is no home device, unreadable, of another identity, empty.
  // A device the log does not name yet may become a home device, so it is asked to tell again.
  // Nor is one that is only suspended told that its locks were taken: a lift may come, and it tells again then.
  const Rules::DeviceStanding standing = Rules::StandingOf(identity.log.Judged(), _from);
  const bool isKnown = standing.isKnown;
  const bool isOnlySuspended = standing.isSuspended && !standing.isRemoved;
  if ((isKnown && !isOnlySuspended && !IsHomeDeviceOfMine(_from)) || !locks || locks->identity != identity.log.Identity() ||
      locks->locks.empty() || (held != m_told.tellers.end() && held->record == _told.record))
  {
    _onTaken(true);
    return;
  }
  // Not now. One change a minute of one teller is kept, and what was told is kept apart from the device's own, so a
  // home device in other hands neither fills the store nor keeps the person from the desk (finding 43).
  const auto last = m_toldAtNanoseconds.find(_from);
  if (!m_isRead || m_isKeepingTold || identity.isReadOnly || !isKnown || isOnlySuspended || !name || locks->recoveryKey != *name ||
      (last != m_toldAtNanoseconds.end() && now < last->second + TELL_LOCKS_NANOSECONDS))
  {
    _onTaken(false);
    return;
  }
  Encoding::ToldLocks told = m_told;
  // A telling replaces what the same device told before and nothing else (finding 41): a device that was suspended or
  // removed since it told may be the only one that told the lock that opens. Only when every place is taken does the
  // entry of a removed device make way, and never that of one that is only suspended, which a device in other hands
  // can bring about.
  std::erase_if(told.tellers, [&_from](const Encoding::TellersLocks& _teller) { return _teller.device == _from; });
  if (told.tellers.size() >= Encoding::TOLD_LOCKS_DEVICES_MAX)
  {
    const auto removed = std::ranges::find_if(told.tellers, [&identity](const Encoding::TellersLocks& _teller)
                                              { return Rules::StandingOf(identity.log.Judged(), _teller.device).isRemoved; });
    if (removed == told.tellers.end())
    {
      _onTaken(true); // more home devices than this keeps locks of: the first that told stay
      return;
    }
    told.tellers.erase(removed);
  }
  told.tellers.push_back({.device = _from, .record = std::move(_told.record)});
  std::ranges::sort(told.tellers, {}, &Encoding::TellersLocks::device);
  auto bytes = Encoding::WriteToldLocks(told);
  if (!bytes)
  {
    _onTaken(true);
    return;
  }
  m_isKeepingTold = true;
  m_parts.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_TOLD_LOCKS, .bytes = std::move(bytes)}});
      return plan;
    },
    [this, alive = std::weak_ptr<bool>(m_alive), told = std::move(told), from = _from, now,
     onTaken = std::move(_onTaken)](CommitEnd&& _end) mutable
    {
      if (alive.expired())
      {
        return;
      }
      m_isKeepingTold = false;
      const bool isKept = PCode::EffectOf(_end.outcome) == PCode::Effect::Done;
      if (isKept)
      {
        m_told = std::move(told);
        // Of those that told and are held, so it is no longer than the list of them.
        std::erase_if(m_toldAtNanoseconds, [this](const auto& _teller)
                      { return !std::ranges::contains(m_told.tellers, _teller.first, &Encoding::TellersLocks::device); });
        m_toldAtNanoseconds[from] = now;
      }
      onTaken(isKept);
    });
}

void RecoveryKey::TellOthers() noexcept
{
  // Every home device holds the locks (ADR-137): this device tells each other one its own record, once in the life of
  // this process and again when the record changes. A device that is not there is tried again later.
  const LocalIdentity& identity = m_parts.identity;
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (!m_isRead || m_isTelling || identity.isReadOnly || now < m_tellAtNanoseconds)
  {
    return;
  }
  m_tellAtNanoseconds = now + TELL_LOCKS_NANOSECONDS;
  m_hasUntold = false;
  // Only a home device tells, as only a home device is heard.
  std::optional<std::vector<std::uint8_t>> record =
    Rules::StandingOf(identity.log.Judged(), identity.Self()).role == Rules::DeviceRole::Home ? LocksForBackup() : std::nullopt;
  if (!record)
  {
    return;
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::RecoveryKeyLocks, *record);
  // From the device after the one that was asked last, around: one that never takes the locks, or never answers, must
  // not keep those after it from being told (finding 44).
  std::vector<Crypto::Hash256> members = identity.log.Members();
  std::ranges::sort(members);
  std::ranges::rotate(members, std::ranges::upper_bound(members, m_askedLast));
  for (const Crypto::Hash256& device : members)
  {
    const auto told = m_toldTo.find(device);
    if (!IsHomeDeviceOfMine(device) || (told != m_toldTo.end() && told->second == name))
    {
      continue;
    }
    m_hasUntold = true;
    // No session is made for this: a device that syncs with this one is there, and is told then.
    if (!m_parts.sessions.WasThere(device))
    {
      continue;
    }
    auto request = Encoding::WritePeerRequest(Encoding::PeerLocks{.record = *record});
    if (!request)
    {
      return;
    }
    m_askedLast = device;
    m_isTelling = m_parts.sessions.Ask(
      device, std::move(*request), now + TELL_LOCKS_NANOSECONDS,
      [this, alive = std::weak_ptr<bool>(m_alive), device, name](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
      {
        if (alive.expired())
        {
          return;
        }
        m_isTelling = false;
        const auto answer =
          _outcome == Session::RequestOutcome::Answered
            ? Encoding::ReadPeerAnswer(_bytes)
            : std::expected<Encoding::PeerAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
        if (answer && std::holds_alternative<Encoding::PeerLocksTaken>(*answer))
        {
          m_toldTo[device] = name;
          m_tellAtNanoseconds = 0; // the next device at the next turn
        }
      });
    if (m_isTelling)
    {
      return; // one at a time
    }
  }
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
  TellOthers();
}

std::uint64_t RecoveryKey::NextWakeNanoseconds() const noexcept
{
  const std::uint64_t openUntil = m_open ? m_open->untilNanoseconds : std::numeric_limits<std::uint64_t>::max();
  // While a home device has not been told this device's locks, it is looked for again each minute. Not while this
  // device tells nobody: a wake for a telling that TellOthers then leaves undone would come again at once, for as long
  // as the device only reads. What ends that is an event, and the turn after it tells.
  const bool isTellingDue = m_hasUntold && !m_isTelling && m_isRead && !m_parts.identity.isReadOnly;
  return isTellingDue ? std::min(openUntil, m_tellAtNanoseconds) : openUntil;
}

const Crypto::XWingPrivateKey* RecoveryKey::Opened() const noexcept
{
  if (!m_open || m_parts.port.MonotonicNanoseconds() >= m_open->untilNanoseconds)
  {
    return nullptr;
  }
  // A recovery key that was rotated since is another key: what is open then opens nothing the log still wraps for.
  return NameInLog() == std::optional(m_open->name) ? &m_open->key : nullptr;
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
  // in the store or under a stand-in's lock (ADR-144), which is so for fixture keys and for nothing else.
  return _kind != Encoding::LockSecretKind::StandIn || m_parts.identity.hasFixtureKeys;
}

std::vector<RecoveryKey::Held> RecoveryKey::HeldFor(const Crypto::Hash256& _recoveryKey) const noexcept
{
  // Locks of another identity or of a recovery key the log names no more open nothing that is wrapped now.
  const Crypto::Hash256& identity = m_parts.identity.log.Identity();
  std::vector<Held> held;
  if (m_locks && m_locks->identity == identity && m_locks->recoveryKey == _recoveryKey)
  {
    held.push_back({.locks = *m_locks, .ofDevice = std::nullopt});
  }
  // A root key that has a lock in this device's own record is judged by that record alone: the device made or opened
  // that lock itself, and where it made it anew, the secret before it ends here as on a device that never was lost
  // (finding 37). So what backups brought for such a root key is neither tried nor shown.
  const std::vector<Encoding::RecoveryKeyLock> own = held.empty() ? std::vector<Encoding::RecoveryKeyLock>{} : held.front().locks.locks;
  const auto add = [&held, &own, &identity, &_recoveryKey](const Crypto::Hash256& _device, std::span<const std::uint8_t> _record)
  {
    auto locks = Encoding::ReadRecoveryKeyLocks(_record);
    if (locks && locks->identity == identity && locks->recoveryKey == _recoveryKey)
    {
      std::erase_if(locks->locks, [&own](const Encoding::RecoveryKeyLock& _lock)
                    { return std::ranges::find(own, _lock.rootKey, &Encoding::RecoveryKeyLock::rootKey) != own.end(); });
      held.push_back({.locks = std::move(*locks), .ofDevice = _device});
    }
  };
  // What the other home devices told, then what the lost devices backed up.
  for (const Encoding::TellersLocks& teller : m_told.tellers)
  {
    add(teller.device, teller.record);
  }
  for (const Encoding::RestoredLocks& restored :
       m_parts.restoring != nullptr ? m_parts.restoring->Locks() : std::span<const Encoding::RestoredLocks>{})
  {
    add(restored.device, restored.record);
  }
  return held;
}

std::optional<Crypto::Hash256> RecoveryKey::NameInLog() const noexcept
{
  const Encoding::KeyGroup* recovery = m_parts.identity.log.RecoveryKey();
  const auto name = recovery != nullptr ? Encoding::NameOf(*recovery) : std::unexpected(Encoding::EncodingFault::Truncated);
  return name ? std::optional(*name) : std::nullopt;
}

Encoding::RecoveryKeyState RecoveryKey::State() const noexcept
{
  Encoding::RecoveryKeyState state{.isOpen = Opened() != nullptr,
                                   .locks = {},
                                   .areEpochsCounted = false,
                                   .isLookingAtEpochs = false,
                                   .epochsLeftCount = 0,
                                   .epochsLeft = {}};
  if (m_parts.epochs != nullptr)
  {
    const EpochKeys::Left left = m_parts.epochs->EpochsLeft(); // and a new look, where the last is old
    state.areEpochsCounted = left.isCounted;
    state.isLookingAtEpochs = left.isLooking;
    state.epochsLeftCount = left.count;
    for (const Encoding::EpochWithoutGrant& epoch : left.first)
    {
      state.epochsLeft.push_back({.object = epoch.object, .epoch = epoch.epoch});
    }
  }
  const std::optional<Crypto::Hash256> name = NameInLog();
  if (m_locks && (!name || m_locks->recoveryKey != *name || m_locks->identity != m_parts.identity.log.Identity()))
  {
    // What the device keeps and can't use is shown all the same: the person sees that it is there.
    for (const Encoding::RecoveryKeyLock& lock : m_locks->locks)
    {
      state.locks.push_back(
        {.rootKey = lock.rootKey, .kind = lock.kind, .salt = lock.salt, .isOfRootKey = IsRootKey(lock.rootKey), .ofDevice = {}});
    }
  }
  for (const Held& held : name ? HeldFor(*name) : std::vector<Held>{})
  {
    for (const Encoding::RecoveryKeyLock& lock : held.locks.locks)
    {
      // One secret opens every lock of one root key, kind and salt. It is shown once for each device that brought it
      // all the same: a salt lies open on a node, and a device in other hands that copies one must not be the only
      // name the real lock is shown under.
      const bool isShown = std::ranges::any_of(state.locks,
                                               [&lock, &held](const Encoding::ShownLock& _shown)
                                               {
                                                 return _shown.rootKey == lock.rootKey && _shown.kind == lock.kind &&
                                                        _shown.salt == lock.salt && _shown.ofDevice == held.ofDevice;
                                               });
      if (!isShown && state.locks.size() < Encoding::SHOWN_LOCKS_MAX)
      {
        state.locks.push_back({.rootKey = lock.rootKey,
                               .kind = lock.kind,
                               .salt = lock.salt,
                               .isOfRootKey = IsRootKey(lock.rootKey),
                               .ofDevice = held.ofDevice});
      }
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
  const std::optional<Crypto::Hash256> name = NameInLog();
  if (!MayUse(_asked.kind) || _asked.secret.size() != Encoding::LOCK_SECRET_BYTES)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  // This device's own locks, and on a device that came back those the lost devices backed up, each device's apart.
  const Crypto::Hash256 recoveryKey = name.value_or(Crypto::Hash256{});
  const std::vector<Held> all = name ? HeldFor(recoveryKey) : std::vector<Held>{};
  if (all.empty())
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::NotHere)));
    return;
  }
  const Crypto::Hash256& identity = m_parts.identity.log.Identity();
  const std::span<const std::uint8_t, Encoding::LOCK_SECRET_BYTES> secret(_asked.secret.data(), Encoding::LOCK_SECRET_BYTES);
  const auto hasStandingLock = [this](const Held& _held)
  { return std::ranges::any_of(_held.locks.locks, [this](const Encoding::RecoveryKeyLock& _lock) { return IsRootKey(_lock.rootKey); }); };
  // The secret of a key that is no root key any more opens nothing while a root key that stands has a lock that this
  // device made or opened itself: the key was replaced because it is lost or in other hands.
  const bool isShutForOldKeys = !all.front().ofDevice && hasStandingLock(all.front());
  for (const Held& held : all)
  {
    // Nor does it open a record a backup brought in which a root key that stands has a lock. A record with only locks
    // of old keys is its device's last way to the content, and it stays. A backup's record is judged alone: a lock
    // that another device made up for a root key that stands closes nothing of this one (ADR-137).
    if (!IsRootKey(_asked.rootKey) && (isShutForOldKeys || hasStandingLock(held)))
    {
      continue;
    }
    for (const Encoding::RecoveryKeyLock& lock : held.locks.locks)
    {
      Crypto::SecretBytes<Crypto::XWING_SEED_BYTES> seed;
      if (lock.rootKey != _asked.rootKey || lock.kind != _asked.kind ||
          !Encoding::UnlockRecoveryKey(identity, recoveryKey, lock, secret, seed))
      {
        continue;
      }
      // The locks are signed by nobody, and a lost device's manifest only says which it backed up. What shows that this
      // one was not exchanged is that its seed gives exactly the recovery key the log names.
      auto open = std::make_unique<Open>(seed.View());
      if (open->name != recoveryKey)
      {
        continue;
      }
      open->untilNanoseconds = m_parts.port.MonotonicNanoseconds() + RECOVERY_KEY_OPEN_NANOSECONDS;
      m_open = std::move(open);
      // Every epoch that was wrapped only for lost devices is wrapped for this one now, a few at a time (ADR-137), so
      // that none waits for somebody to ask for it within the hour.
      if (m_parts.epochs != nullptr)
      {
        m_parts.epochs->LookForEpochsLeft();
      }
      Adopt(lock, std::move(_onAnswer));
      return;
    }
  }
  _onAnswer(Refused(Outcome::Rejected, DetailOf(Encoding::ServiceDetail::RecoveryKeyNotOpened)));
}

Encoding::RecoveryKeyLocks RecoveryKey::OwnWith(const Encoding::RecoveryKeyLock& _lock) const noexcept
{
  // The locks of the root keys that stand, and of this lock's key only this one. A key that is no root key any more
  // gets no lock from here on; the copies of its old lock that nodes hold stay (ADR-136).
  Encoding::RecoveryKeyLocks locks{
    .identity = m_parts.identity.log.Identity(), .recoveryKey = m_open ? m_open->name : Crypto::Hash256{}, .locks = {}};
  if (m_locks && m_locks->identity == locks.identity && m_locks->recoveryKey == locks.recoveryKey)
  {
    for (const Encoding::RecoveryKeyLock& held : m_locks->locks)
    {
      if (held.rootKey != _lock.rootKey && IsRootKey(held.rootKey))
      {
        locks.locks.push_back(held);
      }
    }
  }
  locks.locks.push_back(_lock);
  std::ranges::sort(locks.locks, Encoding::IsLockBefore);
  return locks;
}

void RecoveryKey::Adopt(const Encoding::RecoveryKeyLock& _lock, OnAnswer&& _onAnswer) noexcept
{
  // A lock that a backup brought and that opened is this device's own from here on, so its next backup carries a lock
  // that is known to open. Not on a device that only reads, which keeps nothing new, and not the lock of a key that is
  // no root key any more.
  const bool isOwn = m_locks && m_open && m_locks->recoveryKey == m_open->name && std::ranges::contains(m_locks->locks, _lock);
  if (isOwn || m_parts.identity.isReadOnly || !IsRootKey(_lock.rootKey))
  {
    _onAnswer(Done(State()));
    return;
  }
  // The key is open whether or not the store keeps the lock: the next opening tries again.
  Keep(OwnWith(_lock), [this, onAnswer = std::move(_onAnswer)](const OwnerAnswer& /*_kept*/) { onAnswer(Done(State())); });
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
  if (Opened() == nullptr)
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
  auto lock =
    Encoding::LockRecoveryKey(identity.log.Identity(), m_open->name, _asked.rootKey, _asked.kind, _asked.salt, secret, m_open->seed.View());
  if (!lock)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  // The new lock counts once the store has it: the next backup then carries it.
  Keep(OwnWith(*lock), std::move(_onAnswer));
}

void RecoveryKey::Keep(Encoding::RecoveryKeyLocks&& _locks, OnAnswer&& _onAnswer) noexcept
{
  auto bytes = Encoding::WriteRecoveryKeyLocks(_locks);
  if (!bytes)
  {
    _onAnswer(Refused(Outcome::Rejected, DetailOf(PCode::Detail::BadValue)));
    return;
  }
  m_isKeeping = true;
  m_parts.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_RECOVERY_KEY_LOCKS, .bytes = std::move(bytes)}});
      return plan;
    },
    [this, alive = std::weak_ptr<bool>(m_alive), locks = std::move(_locks), onAnswer = std::move(_onAnswer)](CommitEnd&& _end) mutable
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
      m_tellAtNanoseconds = 0; // the other home devices are told the new record
      m_hasUntold = true;
      onAnswer(Done(State()));
    });
}

} // namespace Neuron::BrokerCore
