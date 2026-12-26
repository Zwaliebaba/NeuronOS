// BrokerCore/StoreQuestions.cpp
#include "pch.h"
#include "BrokerCore/StoreQuestions.h"
#include "BrokerCore/Restoring.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/Credentials.h"
#include "Session/SessionEvent.h"

#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

/// The largest answer of the store to another device's: the message, and the names of what it concerns.
constexpr std::uint32_t SERVED_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::SYNC_BYTES_MAX) + std::uint32_t{64} * 1024;

} // namespace

StoreQuestions::StoreQuestions(ServingParts& _parts) noexcept
  : m_parts(_parts),
    m_scopes(_parts.identity)
{
}

void StoreQuestions::Say(Ipc::IncomingCallId _call, Encoding::StoreToBrokerAnswer&& _answer) noexcept
{
  Answer(m_parts.store, _call, _answer);
}

void StoreQuestions::Reject(Ipc::IncomingCallId _call, std::uint32_t _detail) noexcept
{
  Say(_call, {.outcome = PCode::Outcome::Rejected, .detail = _detail, .results = {}});
}

void StoreQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::TakeKeyEvents& _question) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  const std::uint64_t before = identity.log.Revision();
  Encoding::KeyEventsTaken taken{.verdicts = identity.log.TakeEvents(_question.events)};
  if (identity.log.Revision() != before)
  {
    OnKeyLogChanged(m_parts);
  }
  Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(taken)});
  // After the answer: the store commits what was taken before it is asked to drop what that made spent.
  DropSpentKeyEvents(m_parts);
}

void StoreQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::TakeCredentials& _question) noexcept
{
  const auto credentials = Encoding::ReadCredentials(_question.credentials);
  if (!credentials)
  {
    Reject(_call, DetailOf(PCode::Detail::BadValue));
    return;
  }
  // The store that asks keeps what was taken, so nothing is committed for it here.
  CredentialBook::Taken taken = m_parts.identity.credentials.Take(*credentials);
  if (!taken.added.items.empty())
  {
    m_parts.view.Bump();
  }
  Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::CredentialsTaken{std::move(taken.verdicts)}});
}

void StoreQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::TakeChain& _question) noexcept
{
  LocalIdentity& identity = m_parts.identity;
  if (_question.device == identity.Self())
  {
    // This device's chain grows by its own commits alone. More of it from elsewhere means a copy that signs too.
    Reject(_call, DetailOf(PCode::Detail::BadValue));
    return;
  }
  const std::uint64_t before = identity.chains.EndOf(_question.device).number;
  const std::uint64_t signedUpTo = identity.chains.Take(_question.device, _question.stretch, _question.signatures);
  if (identity.chains.EndOf(_question.device).number != before)
  {
    m_parts.view.Bump(); // changes that were not judged yet may be now
  }
  Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::ChainTaken{signedUpTo}});
}

void StoreQuestions::Serve(Ipc::IncomingCallId _call, Encoding::CarrySync&& _question, std::uint64_t _deadlineNanoseconds) noexcept
{
  if (_deadlineNanoseconds == Ipc::NO_DEADLINE)
  {
    Reject(_call, DetailOf(PCode::Detail::BadValue));
    return;
  }
  if (m_parts.identity.log.FindDevice(_question.device) == nullptr || _question.device == m_parts.identity.Self())
  {
    Reject(_call, DetailOf(Encoding::ServiceDetail::DeviceUnknown));
    return;
  }
  if (m_parts.restoring == nullptr || !m_parts.restoring->IsReading())
  {
    if (!m_parts.sessions.HasAddress())
    {
      Reject(_call, DetailOf(Encoding::ServiceDetail::DeviceUnknown));
      return;
    }
  }
  else
  {
    // This device came back from a backup and only reads (ADR-083): the message goes to nobody. The lost device's
    // backup answers it as that device's store would, or nothing does.
    m_parts.restoring->Carry(_question.device, _question.message,
                             [this, _call](PCode::Outcome _outcome, std::vector<std::uint8_t>&& _message)
                             {
                               Encoding::StoreToBrokerAnswer carried{.outcome = _outcome, .detail = 0, .results = {}};
                               if (_outcome == PCode::Outcome::Done)
                               {
                                 carried.results = Encoding::SyncCarried{.message = std::move(_message), .isBelieved = true};
                               }
                               Say(_call, std::move(carried));
                             });
    return;
  }
  m_parts.checks.Run(
    [this, _call, question = std::make_shared<Encoding::CarrySync>(std::move(_question)), _deadlineNanoseconds](bool _isLast)
    {
      const auto mayLeave =
        m_scopes.MayLeave(question->device, {.objects = question->objects, .described = {}, .isQuestion = true}, _isLast);
      if (!mayLeave && mayLeave.error() == ScopeFault::CreationMissing)
      {
        return CheckStep::NeedsCreations;
      }
      if (mayLeave.value_or(false))
      {
        Carry(_call, *question, _deadlineNanoseconds);
      }
      else
      {
        Reject(_call, DetailOf(Encoding::ServiceDetail::EgressRefused));
      }
      return CheckStep::Done;
    });
}

void StoreQuestions::Serve(Ipc::IncomingCallId _call, const Encoding::ReadSyncScope& _question) noexcept
{
  if (_question.device == m_parts.identity.Self() || !m_parts.identity.log.IsAccepted(_question.device))
  {
    Reject(_call, DetailOf(Encoding::ServiceDetail::DeviceUnknown));
    return;
  }
  // What a backup holds of a lost device's log is not word of that device: no round with it makes this view fresh.
  // A round that began while the backup answered may end after the verdict, so the devices it answered for are remembered.
  // Nor is what a locked device answered: behind its session there may be a thief, who ends the list where it suits
  // (ADR-144). A round of which any message went over such a session reads the log for the store and for nothing else.
  const bool wasCarriedLocked = m_carriedLocked.erase(_question.device) != 0 || m_parts.sessions.IsLockedThere(_question.device);
  if (_question.hasReadLog && !wasCarriedLocked &&
      (m_parts.restoring == nullptr || (!m_parts.restoring->IsReading() && !m_parts.restoring->HasAnsweredFor(_question.device))))
  {
    // The round's key events were shown to this broker before the store asked this.
    m_parts.identity.syncs.Note(_question.device, m_parts.identity.clock.NowNanoseconds());
    if (!m_parts.identity.log.Withheld().empty() && _question.device == m_parts.identity.log.WithheldBy())
    {
      // This device joined by a code and was told who is suspended. It has now read the log of the device that told
      // it to its end, so it holds the suspensions themselves, and goes by them from here on (ADR-125). A round with
      // another device does not do: that one may be behind. If the store does not forget the list, the next start
      // reads it and the next such round ends it again.
      m_parts.identity.log.Withhold({}, {});
      OnKeyLogChanged(m_parts);
      m_parts.committer.Commit(
        [](const Encoding::ChainPlace&)
        {
          CommitPlan plan;
          plan.entries.emplace_back(Encoding::ForgetKeptValue{Encoding::KEPT_WITHHELD_DEVICES});
          return std::optional(std::move(plan));
        },
        [](CommitEnd&&) {});
    }
  }
  m_parts.checks.Run(
    [this, _call, device = _question.device](bool _isLast)
    {
      auto scope = m_scopes.Find(device, _isLast);
      if (scope)
      {
        Say(_call, {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::SyncScopeRead{std::move(*scope)}});
        return CheckStep::Done;
      }
      if (scope.error() == ScopeFault::CreationMissing)
      {
        return CheckStep::NeedsCreations;
      }
      Reject(_call, DetailOf(PCode::Detail::TooLarge));
      return CheckStep::Done;
    });
}

void StoreQuestions::Carry(Ipc::IncomingCallId _call, Encoding::CarrySync& _question, std::uint64_t _deadlineNanoseconds) noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (_deadlineNanoseconds <= now)
  {
    Say(_call, {.outcome = PCode::Outcome::Unreachable, .detail = 0, .results = {}});
    return;
  }
  auto request = Encoding::WritePeerRequest(
    Encoding::PeerSync{.timeLeftNanoseconds = _deadlineNanoseconds - now, .message = std::move(_question.message)});
  const bool isLocked = m_parts.sessions.IsLockedThere(_question.device);
  const auto onEnded = [this, _call, isLocked](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
  {
    if (_outcome != Session::RequestOutcome::Answered)
    {
      const bool wasSent = _outcome == Session::RequestOutcome::TimedOut;
      Say(_call, {.outcome = wasSent ? PCode::Outcome::TimedOut : PCode::Outcome::Unreachable, .detail = 0, .results = {}});
      return;
    }
    auto answer = Encoding::ReadPeerAnswer(_bytes);
    auto* sync = answer ? std::get_if<Encoding::PeerSyncAnswer>(&*answer) : nullptr;
    if (sync == nullptr)
    {
      Say(_call, {.outcome = PCode::Outcome::NeedsChecking, .detail = DetailOf(PCode::Detail::Faulted), .results = {}});
      return;
    }
    Encoding::StoreToBrokerAnswer carried{.outcome = sync->outcome, .detail = sync->detail, .results = {}};
    if (sync->outcome == PCode::Outcome::Done)
    {
      // The store is told over which kind of session the answer came, so that it remembers nothing of a locked one's.
      carried.results = Encoding::SyncCarried{.message = std::move(sync->message), .isBelieved = !isLocked};
    }
    Say(_call, std::move(carried));
  };
  if (!request)
  {
    Reject(_call, DetailOf(PCode::Detail::TooLarge));
  }
  else if (isLocked)
  {
    // The device is there, locked: the round goes over the session it made. Its store gives what it holds, and each
    // item proves itself.
    m_carriedLocked.insert(_question.device);
    // Whoever has a copy of its standing key may be the one that is there. The device itself is looked for beside
    // it, as often as one that is away, or a copy would keep the two apart for as long as its certificate lasts.
    m_parts.sessions.LookFor(_question.device);
    if (!m_parts.sessions.AskLocked(_question.device, std::move(*request), _deadlineNanoseconds, onEnded))
    {
      Say(_call, {.outcome = PCode::Outcome::Busy, .detail = 0, .results = {}});
    }
  }
  else if (!m_parts.sessions.Ask(_question.device, std::move(*request), _deadlineNanoseconds, onEnded))
  {
    // Away, and not tried again yet (ADR-140), or no room for one more request.
    Say(_call, {.outcome = m_parts.sessions.IsAway(_question.device) ? PCode::Outcome::Unreachable : PCode::Outcome::Busy,
                .detail = 0,
                .results = {}});
  }
}

void StoreQuestions::Receive(const Crypto::Hash256& _from, bool _isLocked, Encoding::PeerSync&& _arrived, OnAnswer&& _onAnswer) noexcept
{
  if (!m_parts.identity.log.IsAccepted(_from))
  {
    _onAnswer({.outcome = PCode::Outcome::Rejected, .detail = DetailOf(Refusal::Revoked), .message = {}});
    return;
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  const std::uint64_t deadline =
    _arrived.timeLeftNanoseconds < Ipc::NO_DEADLINE - now ? now + _arrived.timeLeftNanoseconds : Ipc::NO_DEADLINE - 1;
  m_parts.checks.Run(
    [this, _from, isLocked = _isLocked, deadline, message = std::make_shared<std::vector<std::uint8_t>>(std::move(_arrived.message)),
     onAnswer = std::move(_onAnswer)](bool _isLast)
    {
      auto scope = m_scopes.Find(_from, _isLast);
      if (!scope && scope.error() == ScopeFault::CreationMissing)
      {
        return CheckStep::NeedsCreations;
      }
      auto request = scope ? Encoding::WriteBrokerToStore(Encoding::ServeSync{
                               .device = _from, .message = std::move(*message), .scope = std::move(*scope), .isBelieved = !isLocked})
                           : std::unexpected(Encoding::EncodingFault::TooLarge);
      if (!request)
      {
        onAnswer({.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::TooLarge), .message = {}});
        return CheckStep::Done;
      }
      HandToStore(_from, std::move(*request), deadline, onAnswer);
      return CheckStep::Done;
    });
}

void StoreQuestions::HandToStore(const Crypto::Hash256& _from, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                 const OnAnswer& _onAnswer) noexcept
{
  m_parts.store.Call(
    std::move(_request), SERVED_ANSWER_BYTES_MAX, _deadlineNanoseconds,
    [this, _from, onAnswer = _onAnswer](CallResult&& _result)
    {
      if (const auto* end = std::get_if<Ipc::CallEnd>(&_result))
      {
        onAnswer({.outcome = Ipc::OutcomeOf(*end), .detail = 0, .message = {}});
        return;
      }
      auto answer = Encoding::ReadBrokerToStoreAnswer(std::get<std::vector<std::uint8_t>>(_result));
      auto* read = answer && answer->results ? std::get_if<Encoding::SyncServed>(&*answer->results) : nullptr;
      if (!answer || (answer->outcome == PCode::Outcome::Done && read == nullptr))
      {
        onAnswer({.outcome = PCode::Outcome::NeedsChecking, .detail = DetailOf(PCode::Detail::Faulted), .message = {}});
        return;
      }
      if (answer->outcome != PCode::Outcome::Done)
      {
        onAnswer({.outcome = answer->outcome, .detail = answer->detail, .message = {}});
        return;
      }
      m_parts.checks.Run(
        [this, _from, onAnswer, served = std::make_shared<Encoding::SyncServed>(std::move(*read))](bool _isLast)
        {
          const auto mayLeave = m_scopes.MayLeave(_from, {.objects = served->objects, .described = served->described}, _isLast);
          if (!mayLeave && mayLeave.error() == ScopeFault::CreationMissing)
          {
            return CheckStep::NeedsCreations;
          }
          if (mayLeave.value_or(false))
          {
            onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .message = std::move(served->message)});
          }
          else
          {
            onAnswer({.outcome = PCode::Outcome::Rejected, .detail = DetailOf(Encoding::ServiceDetail::EgressRefused), .message = {}});
          }
          return CheckStep::Done;
        });
    });
}

} // namespace Neuron::BrokerCore
