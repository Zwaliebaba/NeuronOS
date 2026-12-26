// BrokerCore/EpochKeys.cpp
#include "pch.h"
#include "BrokerCore/EpochKeys.h"
#include "BrokerCore/Restoring.h"
#include "BrokerCore/RecoveryKey.h"

#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"
#include "Crypto/Hkdf.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"
#include "Rules/Freshness.h"
#include "Rules/KeyEpoch.h"

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>
#include <variant>

namespace Neuron::BrokerCore
{

namespace
{

using Encoding::ServiceDetail;

// An answer holds a record of an epoch and a grant.
constexpr std::uint32_t EPOCH_ANSWER_BYTES_MAX = std::uint32_t{2} * 1024 * 1024;

// What each derivation is bound to beside its own input (RFC 5869, the info). Every part that follows has a fixed size.
constexpr std::string_view EPOCH_KEY_LABEL = "NeuronCore epoch key 1";
constexpr std::string_view WRAP_RANDOM_LABEL = "NeuronCore wrap randomness 1";

[[nodiscard]] bool IsXWing(const Encoding::WrappedKey& _wrap) noexcept
{
  return _wrap.algorithm == Crypto::WRAP_ALGORITHM_XWING;
}

} // namespace

EpochKeys::EpochKeys(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

template <class Result, class Request, class Fn> void EpochKeys::AskStore(const Request& _request, Fn&& _goOn) noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{_request});
  if (!record)
  {
    _goOn(static_cast<Result*>(nullptr), Failure{.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::TooLarge)});
    return;
  }
  // Without a deadline: the store answers what it holds, and a store that is gone ends the installation.
  m_parts.store.Call(
    std::move(*record), EPOCH_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE,
    [goOn = std::forward<Fn>(_goOn)](CallResult&& _result)
    {
      auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
      if (bytes == nullptr)
      {
        return; // the store is gone, and with it whoever would be answered
      }
      auto answer = Encoding::ReadBrokerToStoreAnswer(*bytes);
      if (!answer)
      {
        goOn(static_cast<Result*>(nullptr), Failure{.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::Faulted)});
        return;
      }
      Result* result = answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Result>(&*answer->results) : nullptr;
      goOn(result,
           Failure{.outcome = result != nullptr || answer->outcome != PCode::Outcome::Done ? answer->outcome : PCode::Outcome::Rejected,
                   .detail = answer->detail});
    });
}

void EpochKeys::Say(Ipc::IncomingCallId _call, Failure _failure) noexcept
{
  Answer(m_parts.runtime, _call, Encoding::RuntimeToBrokerAnswer{.outcome = _failure.outcome, .detail = _failure.detail, .results = {}});
}

void EpochKeys::SayFound(Ipc::IncomingCallId _call, const Crypto::Hash256& _epoch, const Known& _known) noexcept
{
  Encoding::RuntimeToBrokerAnswer answer{.outcome = PCode::Outcome::Done,
                                         .detail = 0,
                                         .results = Encoding::EpochFound{.epoch = _epoch, .writer = m_parts.identity.Self(), .key = {}}};
  Encoding::EpochFound* found = answer.results ? std::get_if<Encoding::EpochFound>(&*answer.results) : nullptr;
  if (found == nullptr)
  {
    return;
  }
  std::ranges::copy(_known.key.View(), found->key.begin());
  Answer(m_parts.runtime, _call, answer);
  // The record that went into the channel is not wiped: that is the channel's, and a limit this build has (ADR-072).
  Crypto::SecureWipeObject(found->key);
}

// ── What the runtime asks ──

void EpochKeys::Serve(Ipc::IncomingCallId _call, const Encoding::FindKeepingKey&) noexcept
{
  Encoding::RuntimeToBrokerAnswer answer{.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::KeepingKeyFound{}};
  Encoding::KeepingKeyFound* found = answer.results ? std::get_if<Encoding::KeepingKeyFound>(&*answer.results) : nullptr;
  if (found == nullptr)
  {
    return;
  }
  std::ranges::copy(m_parts.identity.unwrapper->KeepingKey().View(), found->key.begin());
  found->timeNanoseconds = m_parts.identity.clock.NowNanoseconds();
  Answer(m_parts.runtime, _call, answer);
  Crypto::SecureWipeObject(found->key);
}

void EpochKeys::Serve(Ipc::IncomingCallId _call, const Encoding::FindEpoch& _question, std::uint64_t _deadlineNanoseconds) noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  const std::uint64_t deadline = _deadlineNanoseconds == Ipc::NO_DEADLINE ? now + KEY_ASK_NANOSECONDS : _deadlineNanoseconds;
  m_parts.checks.Run(
    [this, _call, deadline, object = _question.object, epoch = _question.epoch](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      if (identity.creations.Find(object) == nullptr)
      {
        if (!_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        Say(_call, {.outcome = PCode::Outcome::Rejected, .detail = DetailOf(ServiceDetail::NotHere)});
        return CheckStep::Done;
      }
      // A node reads and writes nothing but what is placed on it. The right to write is checked where a version is
      // signed (BrokerCore/VersionCommits.h), and whoever reads was let through to the object before this is asked.
      if (const auto isAllowed = CheckEgress(identity, identity.Self(), {&object, 1}); !isAllowed)
      {
        if (isAllowed.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        Say(_call, {.outcome = PCode::Outcome::Rejected, .detail = DetailOf(isAllowed.error())});
        return CheckStep::Done;
      }
      if (epoch)
      {
        Open(std::make_shared<Opening>(Opening{.object = object,
                                               .epoch = *epoch,
                                               .mayAskPeers = true,
                                               .deadlineNanoseconds = deadline,
                                               .onOpened =
                                                 [this, _call](const Crypto::Hash256* _epoch, const Known* _known, Failure _failure)
                                               {
                                                 if (_known != nullptr)
                                                 {
                                                   SayFound(_call, *_epoch, *_known);
                                                 }
                                                 else
                                                 {
                                                   Say(_call, _failure);
                                                 }
                                               },
                                               .record = {},
                                               .peers = {}}));
        return CheckStep::Done;
      }
      // Who hosts decides who reads, so the creations that takes are fetched before anything is looked at.
      std::vector<Host> hosts;
      if (!FindHosts(object, hosts) && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      FindWritable(std::make_shared<Writing>(Writing{.onFound =
                                                       [this, _call](const Crypto::Hash256* _epoch, const Known* _known, Failure _failure)
                                                     {
                                                       if (_known != nullptr)
                                                       {
                                                         SayFound(_call, *_epoch, *_known);
                                                       }
                                                       else
                                                       {
                                                         Say(_call, _failure);
                                                       }
                                                     },
                                                     .object = object,
                                                     .deadlineNanoseconds = deadline,
                                                     .candidates = {},
                                                     .next = 0,
                                                     .started = {},
                                                     .made = {}}));
      return CheckStep::Done;
    });
}

void EpochKeys::FindWritableKey(const Crypto::Hash256& _object, std::uint64_t _deadlineNanoseconds, OnWritable&& _onWritable) noexcept
{
  const auto onWritable = std::make_shared<OnWritable>(std::move(_onWritable));
  m_parts.checks.Run(
    [this, _deadlineNanoseconds, object = _object, onWritable](bool _isLast)
    {
      if (m_parts.identity.creations.Find(object) == nullptr)
      {
        if (!_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        (*onWritable)(nullptr, nullptr);
        return CheckStep::Done;
      }
      std::vector<Host> hosts;
      if (!FindHosts(object, hosts) && !_isLast)
      {
        return CheckStep::NeedsCreations;
      }
      FindWritable(std::make_shared<Writing>(Writing{.onFound = [onWritable](const Crypto::Hash256* _epoch, const Known* _known, Failure)
                                                     { (*onWritable)(_epoch, _known != nullptr ? &_known->key : nullptr); },
                                                     .object = object,
                                                     .deadlineNanoseconds = _deadlineNanoseconds,
                                                     .candidates = {},
                                                     .next = 0,
                                                     .started = {},
                                                     .made = {}}));
      return CheckStep::Done;
    });
}

// ── Getting a key out ──

const EpochKeys::Known* EpochKeys::Keep(const Crypto::Hash256& _epoch, Known&& _known) noexcept
{
  if (m_known.size() >= KNOWN_EPOCHS_MAX && !m_known.contains(_epoch))
  {
    m_known.clear();
    m_ungranted.clear();
    m_untold.clear();
    m_writing.clear();
  }
  return &m_known.insert_or_assign(_epoch, std::move(_known)).first->second;
}

std::optional<Encoding::EpochKey> EpochKeys::OpenGrant(const Encoding::EpochRecord& _record, const Crypto::Hash256& _epoch,
                                                       std::span<const std::uint8_t> _grant) const noexcept
{
  const Unwrapper& unwrapper = *m_parts.identity.unwrapper;
  const auto grant = Encoding::ReadKeyGrant(_grant);
  if (!grant || grant->head.epoch != _epoch || grant->reader.keyGroup != unwrapper.Group())
  {
    return std::nullopt;
  }
  const auto context = Encoding::WrapContextOf(grant->head);
  // The commitment is the record's: a grant that holds another key than every other reader has is no grant.
  return context ? Encoding::OpenEpochKey(*context, _record.head.keyCommitment, unwrapper.Key(), grant->reader) : std::nullopt;
}

void EpochKeys::Open(const std::shared_ptr<Opening>& _opening) noexcept
{
  // A key that only the recovery key opened is this device's own once it holds a grant. Until then it is known for as
  // long as the recovery key is open: a device that only reads forgets it with the recovery key, and one that may write
  // by now signs the grant it could not sign before (ADR-136).
  if (m_ungranted.contains(_opening->epoch))
  {
    if (!m_parts.identity.isReadOnly)
    {
      GrantToSelf(_opening->object, _opening->epoch);
    }
    else if (m_parts.recoveryKey == nullptr || m_parts.recoveryKey->Opened() == nullptr)
    {
      m_known.erase(_opening->epoch);
      m_ungranted.erase(_opening->epoch);
    }
  }
  if (const auto known = m_known.find(_opening->epoch); known != m_known.end())
  {
    if (known->second.object == _opening->object)
    {
      if (const auto untold = m_untold.find(_opening->epoch); untold != m_untold.end())
      {
        TellOpened(_opening, std::vector(untold->second));
        return;
      }
      _opening->onOpened(&known->first, &known->second, {});
    }
    else
    {
      _opening->onOpened(nullptr, nullptr, {.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue)});
    }
    return;
  }
  AskStore<Encoding::EpochRead>(
    Encoding::ReadEpoch{.epoch = _opening->epoch, .keyGroup = m_parts.identity.unwrapper->Group(), .signedBy = m_parts.identity.Self()},
    [this, _opening](Encoding::EpochRead* _read, Failure _failure)
    {
      if (_read == nullptr)
      {
        _opening->onOpened(nullptr, nullptr, _failure);
        return;
      }
      Take(_opening, *_read);
    });
}

void EpochKeys::Take(const std::shared_ptr<Opening>& _opening, const Encoding::EpochRead& _read) noexcept
{
  const Unwrapper& unwrapper = *m_parts.identity.unwrapper;
  auto record = Encoding::ReadEpochRecord(_read.record);
  const auto context = record ? Encoding::WrapContextOf(record->head) : std::unexpected(Encoding::EncodingFault::Truncated);
  // An epoch is of one object. A key asked for under another's name is not handed out, whoever may read either.
  if (!record || !context || record->head.object != _opening->object)
  {
    _opening->onOpened(nullptr, nullptr, {.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue)});
    return;
  }
  std::optional<Encoding::EpochKey> key;
  const auto own = std::ranges::find(record->readers, unwrapper.Group(), &Encoding::WrappedKey::keyGroup);
  if (own != record->readers.end())
  {
    key = Encoding::OpenEpochKey(*context, record->head.keyCommitment, unwrapper.Key(), *own);
  }
  bool isByOthersGrant = false;
  if (!key && !_read.grant.empty())
  {
    key = OpenGrant(*record, _opening->epoch, _read.grant);
    const auto grant = Encoding::ReadKeyGrant(_read.grant);
    isByOthersGrant = key && grant && grant->head.signer.device != m_parts.identity.Self();
  }
  // The devices it was wrapped for may all be gone. While the person holds the recovery key's private half open here,
  // the wrap that every epoch has for it is opened (ADR-136), and the device wraps the key for itself once it may write,
  // so that the recovery key is needed for each epoch once.
  bool isByRecoveryKey = false;
  if (const Crypto::XWingPrivateKey* recovery = m_parts.recoveryKey != nullptr ? m_parts.recoveryKey->Opened() : nullptr;
      !key && recovery != nullptr && IsXWing(record->recovery))
  {
    key = Encoding::OpenEpochKey(*context, record->head.keyCommitment, *recovery, record->recovery);
    isByRecoveryKey = key.has_value();
  }
  if (key)
  {
    const Known* known = Keep(
      _opening->epoch,
      Known{.object = _opening->object, .record = std::move(*record), .readers = {}, .areReadersKnown = false, .key = std::move(*key)});
    if (isByRecoveryKey)
    {
      m_ungranted.insert(_opening->epoch);
      GrantToSelf(_opening->object, _opening->epoch);
    }
    if (isByOthersGrant)
    {
      // The store holds it, and can't know that it opens: it is told so once after each start.
      TellOpened(_opening, std::vector(_read.grant));
      return;
    }
    _opening->onOpened(&_opening->epoch, known, {});
    return;
  }
  if (!_opening->mayAskPeers)
  {
    _opening->onOpened(nullptr, nullptr, {.outcome = PCode::Outcome::Rejected, .detail = DetailOf(ServiceDetail::NotHere)});
    return;
  }
  // This device became a reader after the epoch began: a later host, or a device that was added since. A home device
  // that reads wraps the key again. Those that were heard of last are asked first.
  _opening->record = std::move(*record);
  const LocalIdentity& identity = m_parts.identity;
  for (const Crypto::Hash256& peer : identity.PeerDevices())
  {
    const Encoding::AddDevice* added = identity.log.FindDevice(peer);
    if (added != nullptr && added->role == Encoding::DeviceRole::Home)
    {
      _opening->peers.push_back(peer);
    }
  }
  std::ranges::stable_partition(_opening->peers, [this](const Crypto::Hash256& _peer) { return !m_parts.sessions.WasThere(_peer); });
  AskNextPeer(_opening);
}

void EpochKeys::GrantToSelf(const Crypto::Hash256& _object, const Crypto::Hash256& _epoch) noexcept
{
  const Crypto::Hash256 self = m_parts.identity.Self();
  // A device that only reads signs nothing. It opens the epoch through the recovery key again another time.
  if (m_parts.identity.isReadOnly || !m_granting.insert({_epoch, self}).second)
  {
    return;
  }
  auto granting = std::make_shared<Granting>(
    Granting{.to = self, .epoch = _epoch, .object = _object, .onAnswer = [](Encoding::PeerKeyAnswer&&) {}, .grant = {}});
  m_parts.committer.Commit([this, granting](const Encoding::ChainPlace& _place) { return BuildGrant(*granting, _place); },
                           [this, granting](CommitEnd&& _end)
                           {
                             m_granting.erase({granting->epoch, granting->to});
                             if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
                             {
                               m_ungranted.erase(granting->epoch);
                             }
                           });
}

void EpochKeys::AskNextPeer(const std::shared_ptr<Opening>& _opening) noexcept
{
  while (!_opening->peers.empty())
  {
    const Crypto::Hash256 peer = _opening->peers.back();
    _opening->peers.pop_back();
    auto request = Encoding::WritePeerRequest(Encoding::PeerKeyAsk{.object = _opening->object, .epoch = _opening->epoch});
    if (!request || _opening->deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
    {
      break;
    }
    const bool isAsked = m_parts.sessions.Ask(peer, std::move(*request), _opening->deadlineNanoseconds,
                                              [this, _opening](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
                                              {
                                                if (_outcome == Session::RequestOutcome::Answered)
                                                {
                                                  auto answer = Encoding::ReadPeerAnswer(_bytes);
                                                  auto* key = answer ? std::get_if<Encoding::PeerKeyAnswer>(&*answer) : nullptr;
                                                  if (key != nullptr && key->outcome == PCode::Outcome::Done)
                                                  {
                                                    TakeGrant(_opening, std::move(key->grant));
                                                    return;
                                                  }
                                                }
                                                AskNextPeer(_opening);
                                              });
    if (isAsked)
    {
      return;
    }
  }
  // Nothing was changed anywhere that the asker has to know of: it asks again when a device is there.
  _opening->onOpened(nullptr, nullptr, {.outcome = PCode::Outcome::Unreachable, .detail = DetailOf(ServiceDetail::NotHere)});
}

void EpochKeys::TakeGrant(const std::shared_ptr<Opening>& _opening, std::vector<std::uint8_t>&& _grant) noexcept
{
  std::optional<Encoding::EpochKey> key = OpenGrant(_opening->record, _opening->epoch, _grant);
  if (!key)
  {
    // Whoever answered is not what it says, or wrapped for another. The next one is asked.
    AskNextPeer(_opening);
    return;
  }
  static_cast<void>(Keep(
    _opening->epoch,
    Known{
      .object = _opening->object, .record = std::move(_opening->record), .readers = {}, .areReadersKnown = false, .key = std::move(*key)}));
  // The store keeps it, so that no device has to be asked again.
  TellOpened(_opening, std::move(_grant));
}

void EpochKeys::TellOpened(const std::shared_ptr<Opening>& _opening, std::vector<std::uint8_t>&& _grant) noexcept
{
  // Where the store does not take it, it is told again when the key is asked for next.
  const Encoding::KeepKeyGrant keep{std::move(_grant)};
  m_untold.insert_or_assign(_opening->epoch, keep.grant);
  AskStore<Encoding::KeyGrantKept>(keep,
                                   [this, _opening](const Encoding::KeyGrantKept* _kept, Failure)
                                   {
                                     if (_kept != nullptr)
                                     {
                                       m_untold.erase(_opening->epoch);
                                     }
                                     const auto known = m_known.find(_opening->epoch);
                                     if (known != m_known.end())
                                     {
                                       _opening->onOpened(&known->first, &known->second, {});
                                     }
                                     else
                                     {
                                       _opening->onOpened(nullptr, nullptr, {.outcome = PCode::Outcome::Busy, .detail = 0});
                                     }
                                   });
}

// ── Every epoch, after the recovery key opened (ADR-137) ──

void EpochKeys::LookForEpochsLeft() noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::AddDevice* self = identity.log.FindDevice(identity.Self());
  // A node reads what is placed on it and nothing else, so nothing is "left" for it.
  if (identity.unwrapper == nullptr || self == nullptr || self->role != Encoding::DeviceRole::Home)
  {
    return;
  }
  // One that is under way is given up and begun anew at once: the person may have opened the recovery key during a
  // count, and what the count passed over is wrapped now. What the store still answers for the old one is not heard.
  ++m_lookNumber;
  m_look = Look{};
  m_look.isRunning = true;
  m_look.stepAtNanoseconds = m_parts.port.MonotonicNanoseconds();
  m_left.isLooking = true;
}

EpochKeys::Left EpochKeys::EpochsLeft() noexcept
{
  const bool hasComeBack = m_parts.restoring != nullptr && m_parts.restoring->HasComeBack();
  if (!m_look.isRunning && (hasComeBack || m_left.isCounted) &&
      m_parts.port.MonotonicNanoseconds() >= m_lookedAtNanoseconds + EPOCH_LOOK_AGAIN_NANOSECONDS)
  {
    LookForEpochsLeft();
  }
  return m_left;
}

std::uint64_t EpochKeys::NextWakeNanoseconds() const noexcept
{
  return m_look.isRunning && !m_look.isAsking ? m_look.stepAtNanoseconds : std::numeric_limits<std::uint64_t>::max();
}

void EpochKeys::NoteLeft(const Encoding::EpochWithoutGrant& _epoch) noexcept
{
  ++m_look.count;
  if (m_look.first.size() < Encoding::EPOCHS_LEFT_SHOWN_MAX)
  {
    m_look.first.push_back(_epoch);
  }
}

void EpochKeys::Turn() noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (!m_look.isRunning || m_look.isAsking || now < m_look.stepAtNanoseconds)
  {
    return;
  }
  m_look.stepAtNanoseconds = now + EPOCH_LOOK_STEP_NANOSECONDS;
  if (m_look.granting)
  {
    // The grant of the epoch before is waited for, so that no more keys are held open for this than one. Then the
    // epoch is read once more: whether it is this device's own now is what the store says, not what was asked of it.
    if (m_granting.contains({m_look.granting->epoch, m_parts.identity.Self()}))
    {
      return;
    }
    m_look.granting.reset();
    m_look.isSecondLook = true;
    --m_look.next;
  }
  LookAtNext();
}

void EpochKeys::LookAtNext() noexcept
{
  const std::uint64_t number = m_lookNumber;
  if (m_look.next < m_look.part.size())
  {
    const Encoding::EpochWithoutGrant epoch = m_look.part[m_look.next++];
    const bool isSecondLook = std::exchange(m_look.isSecondLook, false);
    m_look.isAsking = true;
    AskStore<Encoding::EpochRead>(
      Encoding::ReadEpoch{.epoch = epoch.epoch, .keyGroup = m_parts.identity.unwrapper->Group(), .signedBy = m_parts.identity.Self()},
      [this, number, epoch, isSecondLook](Encoding::EpochRead* _read, Failure _failure)
      {
        if (number != m_lookNumber)
        {
          return;
        }
        m_look.isAsking = false;
        if (_read != nullptr)
        {
          LookAt(epoch, *_read, isSecondLook);
        }
        else if (_failure.detail != DetailOf(ServiceDetail::NotHere))
        {
          NoteLeft(epoch); // not read, so not known to open. Dropped since it was listed: gone.
        }
      });
    return;
  }
  if (m_look.isLastPart)
  {
    m_left = {.isCounted = true, .isLooking = false, .count = m_look.count, .first = std::move(m_look.first)};
    m_lookedAtNanoseconds = m_parts.port.MonotonicNanoseconds();
    m_look = Look{};
    return;
  }
  m_look.isAsking = true;
  AskStore<Encoding::EpochsWithoutGrantListed>(Encoding::ListEpochsWithoutGrant{.keyGroup = m_parts.identity.unwrapper->Group(),
                                                                                .signedBy = m_parts.identity.Self(),
                                                                                .after = m_look.after},
                                               [this, number](Encoding::EpochsWithoutGrantListed* _listed, Failure)
                                               {
                                                 if (number != m_lookNumber)
                                                 {
                                                   return;
                                                 }
                                                 m_look.isAsking = false;
                                                 // A store that does not answer this ends the look: what was counted before stands.
                                                 if (_listed == nullptr || (!_listed->isLast && !(m_look.after < _listed->through)))
                                                 {
                                                   m_look = Look{};
                                                   m_left.isLooking = false;
                                                   m_lookedAtNanoseconds = m_parts.port.MonotonicNanoseconds();
                                                   return;
                                                 }
                                                 m_look.part = std::move(_listed->epochs);
                                                 m_look.next = 0;
                                                 m_look.after = _listed->through;
                                                 m_look.isLastPart = _listed->isLast;
                                               });
}

void EpochKeys::LookAt(const Encoding::EpochWithoutGrant& _epoch, const Encoding::EpochRead& _read, bool _isSecondLook) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Unwrapper& unwrapper = *identity.unwrapper;
  const auto record = Encoding::ReadEpochRecord(_read.record);
  const auto context = record ? Encoding::WrapContextOf(record->head) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!record || !context || record->head.object != _epoch.object)
  {
    NoteLeft(_epoch);
    return;
  }
  // The epoch is this device's own where its record wraps the key for it, or where a grant that this device signed
  // itself does, and the wrap opens. Nothing else counts: a grant that another device signed may open nothing, and one
  // that opens today may be followed by one that does not (findings 45 and 46).
  const auto ownWrap = std::ranges::find(record->readers, unwrapper.Group(), &Encoding::WrappedKey::keyGroup);
  const auto grant = _read.grant.empty() ? std::unexpected(Encoding::EncodingFault::Truncated) : Encoding::ReadKeyGrant(_read.grant);
  const bool isOwn = (ownWrap != record->readers.end() &&
                      Encoding::OpenEpochKey(*context, record->head.keyCommitment, unwrapper.Key(), *ownWrap).has_value()) ||
                     (grant && grant->head.signer.device == identity.Self() && OpenGrant(*record, _epoch.epoch, _read.grant).has_value());
  if (isOwn)
  {
    return;
  }
  // A second look after a grant was asked for: it was not kept, and the person is told so rather than asked to wait.
  if (_isSecondLook)
  {
    NoteLeft(_epoch);
    return;
  }
  // As when the runtime asks for it: another device's grant or the open recovery key gives the key, and a device that
  // may write then grants it to itself, one item of its chain. A device that only reads signs nothing and leaves it.
  Take(std::make_shared<Opening>(Opening{.object = _epoch.object,
                                         .epoch = _epoch.epoch,
                                         .mayAskPeers = false,
                                         .deadlineNanoseconds = 0,
                                         .onOpened =
                                           [this, _epoch](const Crypto::Hash256*, const Known* _known, Failure)
                                         {
                                           if (_known == nullptr || m_parts.identity.isReadOnly)
                                           {
                                             NoteLeft(_epoch);
                                             return;
                                           }
                                           GrantToSelf(_epoch.object, _epoch.epoch);
                                           m_look.granting = _epoch;
                                         },
                                         .record = {},
                                         .peers = {}}),
       _read);
}

// ── Writing ──

bool EpochKeys::FindHosts(const Crypto::Hash256& _object, std::vector<Host>& _outHosts) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  bool isWhole = true;
  // In ascending order of the devices' names.
  std::set<Crypto::Hash256> candidates;
  for (const auto& [name, decision] : identity.credentials.HostingDecisions())
  {
    if (decision.object == _object)
    {
      candidates.insert(decision.host);
    }
  }
  for (const Crypto::Hash256& device : candidates)
  {
    const auto hosting = identity.authority.FindHosting(_object, device);
    if (hosting)
    {
      _outHosts.push_back({.device = device, .decision = *hosting});
    }
    else if (hosting.error() == Refusal::CreationMissing)
    {
      isWhole = false;
    }
  }
  return isWhole;
}

bool EpochKeys::IsWritable(const Crypto::Hash256& _epoch, const Known& _known) const noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const Encoding::EpochHead& head = _known.record.head;
  // Its record counts as its signer's: a device that was removed can't start an epoch for the others to write under.
  if (identity.authority.JudgeChainItem(head.signer, head.place, head.position,
                                        {.kind = Encoding::LinkKind::EpochRecord, .name = _epoch}) != Encoding::ChangeVerdict::Admitted)
  {
    return false;
  }
  // The recovery key is the one that stands, and every wrap is of a kind the log still accepts.
  const Encoding::KeyGroup* recovery = identity.log.RecoveryKey();
  const auto recoveryName = recovery != nullptr ? Encoding::NameOf(*recovery) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!identity.log.IsWrappingAccepted(Crypto::WRAP_ALGORITHM_XWING) || !recoveryName || *recoveryName != _known.record.recovery.keyGroup ||
      !IsXWing(_known.record.recovery) || !std::ranges::all_of(_known.record.readers, IsXWing))
  {
    return false;
  }
  // Every reader is a device the log names, and a node among them hosts the object now.
  std::vector<Crypto::Hash256> readers;
  readers.reserve(_known.record.readers.size());
  for (const Encoding::WrappedKey& wrap : _known.record.readers)
  {
    const Crypto::Hash256* device = identity.log.FindUnwrappingDevice(wrap.keyGroup);
    const Encoding::AddDevice* added = device != nullptr ? identity.log.FindDevice(*device) : nullptr;
    if (added == nullptr || (added->role == Encoding::DeviceRole::Node && !identity.authority.FindHosting(_known.object, *device)))
    {
      return false;
    }
    readers.push_back(*device);
  }
  // The hosting decisions it was made with: one whose host hosts no longer is an exit the record did not know.
  std::vector<Crypto::Hash256> exits;
  for (const Crypto::Hash256& name : head.hostingDecisions)
  {
    const Encoding::HostingDecision* decision = identity.credentials.FindHostingDecision(name);
    if (decision == nullptr || decision->object != _known.object || !identity.authority.FindHosting(_known.object, decision->host))
    {
      exits.push_back(name);
    }
  }
  // Seam with the rules: what the position says is read by Rules/KeyEpoch.h and by nothing here.
  return Rules::MayWriteUnder(identity.log.Judged(), {.cites = head.position, .readers = readers, .hostingExits = {}}, exits);
}

bool EpochKeys::MayWriteUnder(const Crypto::Hash256& _object, std::span<const Encoding::ManifestChunk> _chunks) const noexcept
{
  const Crypto::Hash256* last = nullptr;
  for (const Encoding::ManifestChunk& chunk : _chunks)
  {
    if (chunk.writer != m_parts.identity.Self())
    {
      return false;
    }
    if (last != nullptr && *last == chunk.epoch)
    {
      continue;
    }
    const auto known = m_known.find(chunk.epoch);
    if (known == m_known.end() || known->second.object != _object || !IsWritable(chunk.epoch, known->second))
    {
      return false;
    }
    last = &chunk.epoch;
  }
  return true;
}

void EpochKeys::FindWritable(const std::shared_ptr<Writing>& _writing) noexcept
{
  if (const auto last = m_writing.find(_writing->object); last != m_writing.end())
  {
    const auto known = m_known.find(last->second);
    if (known != m_known.end() && IsWritable(known->first, known->second))
    {
      _writing->onFound(&known->first, &known->second, {});
      return;
    }
    m_writing.erase(last);
  }
  AskStore<Encoding::EpochsListed>(Encoding::ListEpochs{.object = _writing->object, .start = 0},
                                   [this, _writing](Encoding::EpochsListed* _listed, Failure _failure)
                                   {
                                     if (_listed == nullptr)
                                     {
                                       _writing->onFound(nullptr, nullptr, _failure);
                                       return;
                                     }
                                     _listed->epochs.resize(std::min(_listed->epochs.size(), EPOCH_CANDIDATES_MAX));
                                     _writing->candidates = std::move(_listed->epochs);
                                     TryCandidate(_writing);
                                   });
}

void EpochKeys::TryCandidate(const std::shared_ptr<Writing>& _writing) noexcept
{
  if (_writing->next == _writing->candidates.size())
  {
    Start(_writing);
    return;
  }
  const Crypto::Hash256 epoch = _writing->candidates[_writing->next++];
  Open(std::make_shared<Opening>(Opening{.object = _writing->object,
                                         .epoch = epoch,
                                         .mayAskPeers = false,
                                         .deadlineNanoseconds = _writing->deadlineNanoseconds,
                                         .onOpened =
                                           [this, _writing](const Crypto::Hash256* _epoch, const Known* _known, Failure)
                                         {
                                           if (_known != nullptr && IsWritable(*_epoch, *_known))
                                           {
                                             m_writing.insert_or_assign(_writing->object, *_epoch);
                                             _writing->onFound(_epoch, _known, {});
                                             return;
                                           }
                                           TryCandidate(_writing);
                                         },
                                         .record = {},
                                         .peers = {}}));
}

void EpochKeys::Start(const std::shared_ptr<Writing>& _writing) noexcept
{
  m_parts.committer.Commit([this, _writing](const Encoding::ChainPlace& _place) { return BuildEpoch(*_writing, _place); },
                           [this, _writing](CommitEnd&& _end)
                           {
                             if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done || !_writing->made)
                             {
                               _writing->onFound(nullptr, nullptr, {.outcome = _end.outcome, .detail = _end.detail});
                               return;
                             }
                             const Known* known = Keep(_writing->started, std::move(*_writing->made));
                             _writing->made.reset();
                             m_writing.insert_or_assign(_writing->object, _writing->started);
                             _writing->onFound(&_writing->started, known, {});
                           });
}

void EpochKeys::DeriveEpochKey(std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _fresh,
                               const Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>& _hedgingKey, const Crypto::Hash256& _draft,
                               const Crypto::Hash256& _recoveryGroup, std::span<const Crypto::Hash256> _readerGroups,
                               Encoding::EpochKey& _outKey) noexcept
{
  Crypto::SecretBytes<Crypto::HMAC_BYTES> gathered;
  Crypto::HkdfExtract(_fresh, _hedgingKey.View(), gathered);
  // Every part has one length but the last, which is as many names as are left.
  std::vector<std::uint8_t> info(EPOCH_KEY_LABEL.begin(), EPOCH_KEY_LABEL.end());
  info.reserve(info.size() + (2 + _readerGroups.size()) * Crypto::HASH256_BYTES);
  info.insert(info.end(), _draft.begin(), _draft.end());
  info.insert(info.end(), _recoveryGroup.begin(), _recoveryGroup.end());
  for (const Crypto::Hash256& group : _readerGroups)
  {
    info.insert(info.end(), group.begin(), group.end());
  }
  static_cast<void>(Crypto::HkdfExpand(gathered.View(), info, _outKey.Fill())); // one block, which HKDF always gives
}

bool EpochKeys::FillWrapRandom(const Crypto::Hash256& _context, const Crypto::Hash256& _reader, const Encoding::EpochKey& _key,
                               std::span<std::uint8_t, Crypto::XWING_RANDOM_BYTES> _outRandom) noexcept
{
  std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> fresh{};
  if (!m_parts.port.FillRandom(fresh))
  {
    return false;
  }
  Crypto::SecretBytes<Crypto::HMAC_BYTES> gathered;
  Crypto::HkdfExtract(fresh, _key.View(), gathered);
  Crypto::SecureWipeObject(fresh);
  std::array<std::uint8_t, WRAP_RANDOM_LABEL.size() + 2 * Crypto::HASH256_BYTES> info{};
  auto next = std::ranges::copy(WRAP_RANDOM_LABEL, info.begin()).out;
  next = std::ranges::copy(_context, next).out;
  std::ranges::copy(_reader, next);
  return Crypto::HkdfExpand(gathered.View(), info, _outRandom);
}

std::optional<Encoding::WrappedKey> EpochKeys::Wrap(const Crypto::Hash256& _context, const Encoding::KeyGroup& _reader,
                                                    const Encoding::EpochKey& _key) noexcept
{
  const auto name = Encoding::NameOf(_reader);
  Crypto::SecretBytes<Crypto::XWING_RANDOM_BYTES> random;
  if (!name || !FillWrapRandom(_context, *name, _key, random.Fill()))
  {
    return std::nullopt;
  }
  return Encoding::WrapEpochKey(_context, _reader, _key, random.View());
}

std::optional<CommitPlan> EpochKeys::BuildEpoch(Writing& _writing, const Encoding::ChainPlace& _place) noexcept
{
  const auto refuse = [&_writing](PCode::Outcome _outcome, std::uint32_t _detail) -> std::optional<CommitPlan>
  {
    _writing.onFound(nullptr, nullptr, {.outcome = _outcome, .detail = _detail});
    return std::nullopt;
  };
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& self = identity.Self();
  if (_writing.deadlineNanoseconds <= m_parts.port.MonotonicNanoseconds())
  {
    return refuse(PCode::Outcome::Busy, 0); // nothing was done, and whoever asked no longer waits
  }
  // It may have waited behind other commits, and a suspension may have come in meanwhile.
  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(signer.error()));
  }
  if (const auto isAllowed = CheckEgress(identity, self, {&_writing.object, 1}); !isAllowed)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(isAllowed.error()));
  }
  const Encoding::KeyGroup* recovery = identity.log.RecoveryKey();
  if (recovery == nullptr || !identity.log.IsWrappingAccepted(Crypto::WRAP_ALGORITHM_XWING))
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(ServiceDetail::NoWrap));
  }

  // Who reads: your home devices that are neither removed nor suspended, the nodes that host the object now, and this
  // device. A device that comes later, or back from a suspension, asks a home device for a grant.
  std::vector<Host> hosts;
  static_cast<void>(FindHosts(_writing.object, hosts)); // a decision that can't be checked gives no reader
  std::set<Crypto::Hash256> readers{self};
  for (const Crypto::Hash256& device : identity.log.Members())
  {
    const Encoding::AddDevice* added = identity.log.FindDevice(device);
    if (added != nullptr && added->role == Encoding::DeviceRole::Home && identity.log.IsAccepted(device))
    {
      readers.insert(device);
    }
  }
  Encoding::EpochHead head{.object = _writing.object,
                           .signer = identity.signer->Name(),
                           .place = _place,
                           // Seam with the rules: the one place that fills an epoch's position, which may be empty.
                           .position = Rules::WithdrawalsSeen(identity.log.Judged()),
                           .hostingDecisions = {},
                           .keyCommitment = {}};
  for (const Host& host : hosts)
  {
    readers.insert(host.device);
    head.hostingDecisions.push_back(host.decision);
  }
  std::ranges::sort(head.hostingDecisions);
  if (readers.size() > Encoding::EPOCH_READERS_MAX)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
  }

  // The key: from the port's generator, and bound to this device's own secret, to the place the record takes, which no
  // two records share, and to who reads. A generator that repeats itself, as after a machine was put back to an earlier
  // state, then still gives a key that no other epoch has: also not the epoch that the same place held before, unless
  // it had the very same readers.
  const auto recoveryGroup = Encoding::NameOf(*recovery);
  std::vector<Crypto::Hash256> readerGroups;
  for (const Crypto::Hash256& device : readers)
  {
    const Encoding::AddDevice* added = identity.log.FindDevice(device);
    const auto group = added != nullptr ? Encoding::NameOf(added->unwrappingKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
    if (!group)
    {
      return refuse(PCode::Outcome::Rejected, DetailOf(ServiceDetail::NoWrap));
    }
    readerGroups.push_back(*group);
  }
  std::ranges::sort(readerGroups);
  // The head as it is before its key is known. No name is all zeros, so the commitment's place holds ones.
  Encoding::EpochHead draftHead = head;
  draftHead.keyCommitment.fill(0xFF);
  const auto draft = Encoding::WrapContextOf(draftHead);
  if (!recoveryGroup || !draft)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge)); // the position names more than a record holds
  }
  Known made{.object = _writing.object, .record = {}, .readers = {}, .areReadersKnown = false, .key = {}};
  {
    std::array<std::uint8_t, Crypto::CONTENT_KEY_BYTES> fresh{};
    if (!m_parts.port.FillRandom(fresh))
    {
      return refuse(PCode::Outcome::Rejected, DetailOf(PCode::Detail::Faulted));
    }
    DeriveEpochKey(fresh, identity.unwrapper->HedgingKey(), *draft, *recoveryGroup, readerGroups, made.key);
    Crypto::SecureWipeObject(fresh);
  }
  head.keyCommitment = Crypto::CommitToEpochKey(made.key);

  const auto context = Encoding::WrapContextOf(head);
  if (!context)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge)); // the position names more than a record holds
  }
  auto recoveryWrap = Wrap(*context, *recovery, made.key);
  if (!recoveryWrap)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(ServiceDetail::NoWrap));
  }
  made.record = {.head = std::move(head), .recovery = std::move(*recoveryWrap), .readers = {}};
  for (const Crypto::Hash256& device : readers)
  {
    const Encoding::AddDevice* added = identity.log.FindDevice(device);
    auto wrap = added != nullptr ? Wrap(*context, added->unwrappingKeys, made.key) : std::nullopt;
    if (!wrap)
    {
      // To leave a reader out would be to decide for the person that it reads no more.
      return refuse(PCode::Outcome::Rejected, DetailOf(ServiceDetail::NoWrap));
    }
    made.record.readers.push_back(std::move(*wrap));
  }
  std::ranges::sort(made.record.readers, {}, &Encoding::WrappedKey::keyGroup);
  auto record = Encoding::WriteEpochRecord(made.record);
  if (!record)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::EpochRecord, *record);
  _writing.started = name;
  _writing.made = std::move(made);
  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::EpochRecord, .name = name}};
  plan.entries.emplace_back(Encoding::CommitKeyRecord{.kind = Encoding::KeyRecordKind::Epoch, .record = std::move(*record)});
  plan.entries.emplace_back(
    Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(self, _place, Encoding::LinkKind::EpochRecord, name))});
  return plan;
}

// ── Wrapping a key again ──

void EpochKeys::Receive(const Crypto::Hash256& _from, const Encoding::PeerKeyAsk& _asked, OnAnswer&& _onAnswer) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const auto reject = [](const OnAnswer& _answer, PCode::Outcome _outcome, std::uint32_t _detail)
  { _answer({.outcome = _outcome, .detail = _detail, .grant = {}}); };
  const Encoding::AddDevice* self = identity.log.FindDevice(identity.Self());
  const Encoding::AddDevice* asker = identity.log.FindDevice(_from);
  const auto group = asker != nullptr ? Encoding::NameOf(asker->unwrappingKeys) : std::unexpected(Encoding::EncodingFault::Truncated);
  // The session says who asks, and the first stage's session proves nothing of it. The wrap does not need it to: it
  // opens for the key the log names for that device, and for no other.
  if (!identity.log.IsAccepted(_from) || !group)
  {
    reject(_onAnswer, PCode::Outcome::Rejected, DetailOf(Refusal::Revoked));
    return;
  }
  // Handing a key over grows what the asker can do, so this device has to have heard of the log from another lately.
  if (!identity.IsCallerAccepted(_from, Rules::CallKind::Privileged))
  {
    reject(_onAnswer, PCode::Outcome::Rejected, DetailOf(ServiceDetail::ViewNotFresh));
    return;
  }
  // A home device hands keys on. A node holds what was placed on it and gives it to nobody.
  if (self == nullptr || self->role != Encoding::DeviceRole::Home)
  {
    reject(_onAnswer, PCode::Outcome::Rejected, DetailOf(ServiceDetail::NotHere));
    return;
  }
  if (m_granting.contains({_asked.epoch, _from}))
  {
    reject(_onAnswer, PCode::Outcome::Busy, 0);
    return;
  }
  auto granting = std::make_shared<Granting>(
    Granting{.to = _from, .epoch = _asked.epoch, .object = _asked.object, .onAnswer = std::move(_onAnswer), .grant = {}});
  m_parts.checks.Run(
    [this, granting, reject, group = *group](bool _isLast)
    {
      LocalIdentity& identity = m_parts.identity;
      if (identity.creations.Find(granting->object) == nullptr)
      {
        if (!_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        reject(granting->onAnswer, PCode::Outcome::Rejected, DetailOf(ServiceDetail::NotHere));
        return CheckStep::Done;
      }
      // What may be sent to the device at all: a node gets the key of what it hosts now, and of nothing else.
      if (const auto isAllowed = CheckEgress(identity, granting->to, {&granting->object, 1}); !isAllowed)
      {
        if (isAllowed.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        reject(granting->onAnswer, PCode::Outcome::Rejected, DetailOf(isAllowed.error()));
        return CheckStep::Done;
      }
      AskStore<Encoding::EpochRead>(
        Encoding::ReadEpoch{.epoch = granting->epoch, .keyGroup = group, .signedBy = m_parts.identity.Self()},
        [this, granting, reject](Encoding::EpochRead* _read, Failure _failure)
        {
          if (_read == nullptr)
          {
            reject(granting->onAnswer, _failure.outcome, _failure.detail);
            return;
          }
          const auto record = Encoding::ReadEpochRecord(_read->record);
          if (!record || record->head.object != granting->object)
          {
            reject(granting->onAnswer, PCode::Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
            return;
          }
          if (!_read->grant.empty())
          {
            // It was granted before, and the answer was lost or the asker's store was. No second item is signed for it.
            granting->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .grant = std::move(_read->grant)});
            return;
          }
          Open(std::make_shared<Opening>(Opening{
            .object = granting->object,
            .epoch = granting->epoch,
            .mayAskPeers = false,
            .deadlineNanoseconds = 0,
            .onOpened =
              [this, granting, reject](const Crypto::Hash256*, const Known* _known, Failure _failure)
            {
              if (_known == nullptr)
              {
                reject(granting->onAnswer, _failure.outcome, _failure.detail);
                return;
              }
              if (!m_granting.insert({granting->epoch, granting->to}).second)
              {
                reject(granting->onAnswer, PCode::Outcome::Busy, 0);
                return;
              }
              m_parts.committer.Commit(
                [this, granting](const Encoding::ChainPlace& _place) { return BuildGrant(*granting, _place); },
                [this, granting, reject](CommitEnd&& _end)
                {
                  m_granting.erase({granting->epoch, granting->to});
                  if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done || granting->grant.empty())
                  {
                    reject(granting->onAnswer, _end.outcome == PCode::Outcome::Done ? PCode::Outcome::Rejected : _end.outcome, _end.detail);
                    return;
                  }
                  granting->onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .grant = std::move(granting->grant)});
                });
            },
            .record = {},
            .peers = {}}));
        });
      return CheckStep::Done;
    });
}

std::optional<CommitPlan> EpochKeys::BuildGrant(Granting& _granting, const Encoding::ChainPlace& _place) noexcept
{
  const auto refuse = [this, &_granting](PCode::Outcome _outcome, std::uint32_t _detail) -> std::optional<CommitPlan>
  {
    m_granting.erase({_granting.epoch, _granting.to});
    _granting.onAnswer({.outcome = _outcome, .detail = _detail, .grant = {}});
    return std::nullopt;
  };
  LocalIdentity& identity = m_parts.identity;
  const Crypto::Hash256& self = identity.Self();
  const auto known = m_known.find(_granting.epoch);
  if (known == m_known.end())
  {
    return refuse(PCode::Outcome::Busy, 0);
  }
  // It may have waited behind other commits, and a removal or a suspension may have come in meanwhile.
  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(signer.error()));
  }
  if (const auto isAllowed = CheckEgress(identity, _granting.to, {&_granting.object, 1}); !isAllowed)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(isAllowed.error()));
  }
  const Encoding::AddDevice* reader = identity.log.FindDevice(_granting.to);
  if (reader == nullptr || !identity.log.IsWrappingAccepted(Crypto::WRAP_ALGORITHM_XWING))
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(ServiceDetail::NoWrap));
  }
  Encoding::KeyGrantHead head{.epoch = _granting.epoch,
                              .signer = identity.signer->Name(),
                              .place = _place,
                              // Admission alone reads a grant's position, so it is what any item of this device cites.
                              .position = identity.log.PositionOf(identity.Self()),
                              .hostingDecision = std::nullopt};
  if (reader->role == Encoding::DeviceRole::Node)
  {
    const auto hosting = identity.authority.FindHosting(_granting.object, _granting.to);
    if (!hosting)
    {
      return refuse(PCode::Outcome::Rejected, DetailOf(hosting.error()));
    }
    head.hostingDecision = *hosting;
  }
  const auto context = Encoding::WrapContextOf(head);
  auto wrap = context ? Wrap(*context, reader->unwrappingKeys, known->second.key) : std::nullopt;
  if (!wrap)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(ServiceDetail::NoWrap));
  }
  auto grant = Encoding::WriteKeyGrant({.head = std::move(head), .reader = std::move(*wrap)});
  if (!grant)
  {
    return refuse(PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
  }
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyGrant, *grant);
  _granting.grant = *grant;
  CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::KeyGrant, .name = name}};
  plan.entries.emplace_back(Encoding::CommitKeyRecord{.kind = Encoding::KeyRecordKind::Grant, .record = std::move(*grant)});
  plan.entries.emplace_back(
    Encoding::CommitSignatures{identity.signer->Sign(Encoding::LinkOf(self, _place, Encoding::LinkKind::KeyGrant, name))});
  return plan;
}

} // namespace Neuron::BrokerCore
