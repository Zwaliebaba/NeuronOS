// BrokerCore/CallSending.cpp
#include "pch.h"
#include "BrokerCore/CallSending.h"
#include "Crypto/HashKind.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Credentials.h"
#include "Encoding/SigningChain.h"

#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

CallSending::CallSending(ServingParts& _parts, CallReceiving& _receiving) noexcept
  : m_parts(_parts),
    m_receiving(_receiving)
{
}

void CallSending::Say(const Sending& _sending, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept
{
  Answer(m_parts.runtime, _sending.call, _answer);
}

void CallSending::End(const Sending& _sending, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  Say(_sending, {.outcome = _outcome, .detail = _detail, .results = {}});
}

std::optional<std::expected<void, std::uint32_t>> CallSending::Judge(const Encoding::SendCall& _asked, bool _isLast) noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const auto refuse = [](std::uint32_t _detail) { return std::expected<void, std::uint32_t>(std::unexpected(_detail)); };
  const auto refuseFor = [&refuse, _isLast](Refusal _refusal)
  { return _refusal == Refusal::CreationMissing && !_isLast ? std::nullopt : std::optional(refuse(DetailOf(_refusal))); };

  if (const auto signer = identity.authority.CheckSigner(identity.signer->Name()); !signer)
  {
    return refuseFor(signer.error());
  }
  const auto granted = identity.authority.FindGrant(_asked.caller, identity.Self(), _asked.capability);
  if (!granted)
  {
    return refuseFor(granted.error());
  }
  if ((granted->rights & Encoding::RIGHT_INVOKE) == 0)
  {
    return refuse(DetailOf(PCode::Detail::CapabilityInvalid));
  }

  // The egress check. The callee and everything handed to it have to be hosted on a receiver that is a node, and what is
  // handed over is of the callee's own task wherever it goes.
  if (identity.log.FindDevice(_asked.receiver) == nullptr)
  {
    return refuse(DetailOf(Encoding::ServiceDetail::DeviceUnknown));
  }
  std::vector<Crypto::Hash256> leaving{_asked.capability.object};
  const Encoding::Principal callee{.kind = Encoding::PrincipalKind::ActiveObject, .name = _asked.capability.object};
  for (const Encoding::RemoteCapability& handle : _asked.passedHandles)
  {
    leaving.push_back(handle.object);
  }
  if (const auto handed = identity.authority.FindPassedGrants(callee, _asked.receiver, _asked.passedHandles, callee.name); !handed)
  {
    return refuseFor(handed.error());
  }
  if (const auto mayLeave = CheckEgress(identity, _asked.receiver, leaving); !mayLeave)
  {
    return mayLeave.error() == Refusal::CreationMissing && !_isLast
             ? std::nullopt
             : std::optional(refuse(DetailOf(Encoding::ServiceDetail::EgressRefused)));
  }
  return std::expected<void, std::uint32_t>{};
}

void CallSending::Serve(Ipc::IncomingCallId _call, Encoding::SendCall&& _sending, std::uint64_t _deadlineNanoseconds) noexcept
{
  auto sending = std::make_shared<Sending>();
  sending->call = _call;
  sending->asked = std::move(_sending);
  sending->deadlineNanoseconds = _deadlineNanoseconds;
  const bool isFirstSend = std::holds_alternative<Encoding::FirstSend>(sending->asked.purpose);
  if (_deadlineNanoseconds == Ipc::NO_DEADLINE || (!isFirstSend && !sending->asked.kept.empty()))
  {
    End(*sending, PCode::Outcome::Rejected, DetailOf(PCode::Detail::BadValue));
    return;
  }
  m_parts.checks.Run(
    [this, sending](bool _isLast)
    {
      const auto judged = Judge(sending->asked, _isLast);
      if (!judged)
      {
        return CheckStep::NeedsCreations;
      }
      if (*judged)
      {
        Dispatch(sending);
      }
      else
      {
        End(*sending, PCode::Outcome::Rejected, judged->error());
      }
      return CheckStep::Done;
    });
}

void CallSending::Dispatch(const std::shared_ptr<Sending>& _sending) noexcept
{
  const bool isLocal = _sending->asked.receiver == m_parts.identity.Self();
  if (!isLocal && !m_parts.sessions.HasAddress())
  {
    End(*_sending, PCode::Outcome::Rejected, DetailOf(Encoding::ServiceDetail::DeviceUnknown));
    return;
  }
  if (!std::holds_alternative<Encoding::FirstSend>(_sending->asked.purpose))
  {
    if (Sign(*_sending, std::nullopt))
    {
      Send(_sending);
    }
    return;
  }
  if (isLocal)
  {
    CommitAndSend(_sending);
    return;
  }
  // Whether the receiver is there comes first, so that no number is spent on a call that can't leave.
  const bool isAsked = m_parts.sessions.Reach(_sending->asked.receiver, _sending->deadlineNanoseconds,
                                              [this, _sending](bool _isReached)
                                              {
                                                if (_isReached)
                                                {
                                                  CommitAndSend(_sending);
                                                }
                                                else
                                                {
                                                  End(*_sending, PCode::Outcome::Unreachable);
                                                }
                                              });
  if (!isAsked)
  {
    // Away, and not tried again yet (ADR-140), or no room for one more request.
    End(*_sending, m_parts.sessions.IsAway(_sending->asked.receiver) ? PCode::Outcome::Unreachable : PCode::Outcome::Busy);
  }
}

bool CallSending::Sign(Sending& _sending, const std::optional<Encoding::ChainPlace>& _place) noexcept
{
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  if (_sending.deadlineNanoseconds <= now)
  {
    End(_sending, PCode::Outcome::Unreachable);
    return false;
  }
  // It may have waited for the other machine or behind other commits, and a suspension may have come in meanwhile.
  if (const auto judged = Judge(_sending.asked, true); !judged || !*judged)
  {
    End(_sending, PCode::Outcome::Rejected, judged ? judged->error() : DetailOf(Refusal::CreationMissing));
    return false;
  }

  LocalIdentity& identity = m_parts.identity;
  const Encoding::SendCall& asked = _sending.asked;
  auto call = Encoding::WriteCallRecord({.interfaceHash = asked.interfaceHash,
                                         .operation = asked.operation,
                                         .purpose = asked.purpose,
                                         .evidence = asked.evidence,
                                         .route = {.signer = identity.signer->Name(),
                                                   .place = _place,
                                                   .receiver = asked.receiver,
                                                   .signedAtNanoseconds = identity.clock.NowNanoseconds(),
                                                   .timeLeftNanoseconds = _sending.deadlineNanoseconds - now,
                                                   .answerBytesMax = static_cast<std::uint32_t>(Encoding::PEER_CALL_BYTES_MAX),
                                                   .capability = asked.capability,
                                                   .passedHandles = asked.passedHandles},
                                         .values = asked.values});
  if (!call || call->size() > Encoding::PEER_CALL_BYTES_MAX)
  {
    End(_sending, PCode::Outcome::Rejected, DetailOf(call ? PCode::Detail::TooLarge : PCode::Detail::BadValue));
    return false;
  }

  // Everything the receiver needs for its checks goes along, because it may hold none of it. A passed handle rests on the
  // receiver's own hosting decision too, which FindPassedGrant looks for there.
  std::vector<Encoding::Delegation> delegations;
  if (asked.capability.delegation)
  {
    delegations.push_back(*asked.capability.delegation);
  }
  for (const Encoding::RemoteCapability& handle : asked.passedHandles)
  {
    if (handle.delegation)
    {
      delegations.push_back(*handle.delegation);
    }
  }
  const auto collected = identity.credentials.Collect(identity.signer->Name().certificate, delegations);
  auto credentials =
    collected ? Encoding::WriteCredentials(*collected)
              : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::TooLarge));
  if (!credentials)
  {
    End(_sending, PCode::Outcome::Rejected, DetailOf(PCode::Detail::TooLarge));
    return false;
  }

  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, *call);
  const Crypto::Hash256 subject = _place ? Encoding::LinkOf(identity.Self(), *_place, Encoding::LinkKind::Call, name) : name;
  _sending.signedCall = {
    .place = _place, .call = std::move(*call), .signatures = identity.signer->Sign(subject), .credentials = std::move(*credentials)};
  return true;
}

void CallSending::CommitAndSend(const std::shared_ptr<Sending>& _sending) noexcept
{
  m_parts.committer.Commit(
    [this, _sending](const Encoding::ChainPlace& _place) -> std::optional<CommitPlan>
    {
      if (!Sign(*_sending, _place))
      {
        return std::nullopt;
      }
      const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, _sending->signedCall.call);
      CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::Call, .name = name}};
      plan.entries.emplace_back(Encoding::CommitLink{
        .device = m_parts.identity.Self(),
        .entry = {.number = _place.number, .kind = Encoding::LinkKind::Call, .item = name, .previous = _place.previous}});
      plan.entries.emplace_back(Encoding::CommitSignatures{_sending->signedCall.signatures});
      for (Encoding::KeptValue& value : _sending->asked.kept)
      {
        plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Runtime, .value = std::move(value)});
      }
      return plan;
    },
    [this, _sending](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
      {
        Send(_sending);
      }
      else
      {
        End(*_sending, _end.outcome, _end.detail);
      }
    });
}

void CallSending::Send(const std::shared_ptr<Sending>& _sending) noexcept
{
  if (_sending->asked.receiver == m_parts.identity.Self())
  {
    m_receiving.Receive(m_parts.identity.Self(), std::move(_sending->signedCall),
                        [this, _sending](Encoding::PeerCallAnswer&& _answer) { Finish(_sending, _answer); });
    return;
  }
  auto request = Encoding::WritePeerRequest(std::move(_sending->signedCall));
  const bool isAsked =
    request && m_parts.sessions.Ask(_sending->asked.receiver, std::move(*request), _sending->deadlineNanoseconds,
                                    [this, _sending](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
                                    {
                                      if (_outcome != Session::RequestOutcome::Answered)
                                      {
                                        End(*_sending, _outcome == Session::RequestOutcome::Unreachable ? PCode::Outcome::Unreachable
                                                                                                        : PCode::Outcome::TimedOut);
                                        return;
                                      }
                                      auto answer = Encoding::ReadPeerAnswer(_bytes);
                                      Finish(_sending, answer && std::holds_alternative<Encoding::PeerCallAnswer>(*answer)
                                                         ? std::get<Encoding::PeerCallAnswer>(*answer)
                                                         : Encoding::PeerCallAnswer{});
                                    });
  if (!isAsked)
  {
    // A number that was given stays given. The runtime sends the intent again as a retry, or lets it go.
    End(*_sending, m_parts.sessions.IsAway(_sending->asked.receiver) ? PCode::Outcome::Unreachable : PCode::Outcome::Busy);
  }
}

void CallSending::Finish(const std::shared_ptr<Sending>& _sending, const Encoding::PeerCallAnswer& _answer) noexcept
{
  auto answer = Encoding::ReadAnswerRecord(_answer.answer);
  if (!answer)
  {
    // The receiver had the call, and nothing is known of what it did with it.
    End(*_sending, PCode::Outcome::NeedsChecking, DetailOf(PCode::Detail::Faulted));
    return;
  }
  if (PCode::EffectOf(answer->outcome) != PCode::Effect::Done)
  {
    End(*_sending, answer->outcome, answer->detail);
    return;
  }
  if (!_answer.credentials.empty())
  {
    // Whatever does not hold is left out here, and the handle that needed it is refused below.
    if (const auto credentials = Encoding::ReadCredentials(_answer.credentials))
    {
      static_cast<void>(TakeCredentials(m_parts, *credentials));
    }
  }
  m_parts.checks.Run(
    [this, _sending, answer = std::move(*answer)](bool _isLast)
    {
      const Encoding::SendCall& asked = _sending->asked;
      auto handed =
        m_parts.identity.authority.FindPassedGrants(asked.caller, m_parts.identity.Self(), answer.handles, asked.capability.object);
      if (!handed)
      {
        if (handed.error() == Refusal::CreationMissing && !_isLast)
        {
          return CheckStep::NeedsCreations;
        }
        const bool isRead = std::holds_alternative<Encoding::ReadPurpose>(asked.purpose);
        End(*_sending, isRead ? PCode::Outcome::Rejected : PCode::Outcome::NeedsChecking, DetailOf(handed.error()));
        return CheckStep::Done;
      }
      Encoding::CallAnswered answered{.isWorkOwed = answer.isWorkOwed, .handles = std::move(*handed), .values = answer.values};
      Say(*_sending, {.outcome = answer.outcome, .detail = answer.detail, .results = std::move(answered)});
      return CheckStep::Done;
    });
}

} // namespace Neuron::BrokerCore
