// RuntimeServiceCore/BrokerRootKeys.cpp
#include "pch.h"
#include "RuntimeServiceCore/BrokerRootKeys.h"

#include "PCode/Outcome.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Encoding::RootKeyTrouble;
using Views::RootKeyStage;

[[nodiscard]] RootKeyStage StageOf(RootKeyTrouble _trouble) noexcept
{
  switch (_trouble)
  {
  case RootKeyTrouble::NotAnswered:
    return RootKeyStage::NotAnswered;
  case RootKeyTrouble::AlreadyYours:
    return RootKeyStage::AlreadyYours;
  case RootKeyTrouble::NotUsable:
  case RootKeyTrouble::Refused:
  case RootKeyTrouble::NotRight:
    return RootKeyStage::NotUsable;
  case RootKeyTrouble::TooSoon:
    return RootKeyStage::TooSoon;
  case RootKeyTrouble::KeyFull:
    return RootKeyStage::KeyFull;
  case RootKeyTrouble::NotPrepared:
    return RootKeyStage::NotPrepared;
  case RootKeyTrouble::OtherKey:
    return RootKeyStage::OtherKey;
  case RootKeyTrouble::WindowsTooOld:
  case RootKeyTrouble::NoScreen:
  case RootKeyTrouble::NotAsked:
  case RootKeyTrouble::NotKept:
  case RootKeyTrouble::NotAccepted:
    break;
  }
  return RootKeyStage::NotPossible;
}

[[nodiscard]] Encoding::RootKeySigns SignsOf(SignedKind _kind) noexcept
{
  // No default: a kind that is added later has to be given its place here, or the compiler says so.
  switch (_kind)
  {
  case SignedKind::KeyEvent:
    return Encoding::RootKeySigns::KeyEvent;
  case SignedKind::Approval:
    return Encoding::RootKeySigns::Approval;
  case SignedKind::BackupPermit:
    return Encoding::RootKeySigns::BackupPermit;
  }
  return Encoding::RootKeySigns::KeyEvent;
}

[[nodiscard]] bool IsSame(const RootKeyProgress& _one, const RootKeyProgress& _other) noexcept
{
  return _one.stage == _other.stage && _one.step == _other.step && _one.stepCount == _other.stepCount && _one.rootKey == _other.rootKey &&
         _one.mayLeaveEntry == _other.mayLeaveEntry;
}

} // namespace

BrokerRootKeys::BrokerRootKeys(Host _host) noexcept
  : m_host(std::move(_host))
{
}

void BrokerRootKeys::AskWhichKeys() noexcept
{
  m_host.ask(Encoding::AskRootKeysHere{},
             [this, count = ++m_whichKeys](const Encoding::OwnerAnswer& /*answer*/, const Encoding::RootKeyResult* _result)
             {
               const auto* const here = _result != nullptr ? std::get_if<Encoding::RootKeysHere>(_result) : nullptr;
               if (count != m_whichKeys || here == nullptr || here->rootKeys == m_keys)
               {
                 return; // what was known stays: a desk that is busy now knows no fewer keys
               }
               m_keys = here->rootKeys;
               m_host.onKeysChanged();
             });
}

void BrokerRootKeys::OnTime() noexcept
{
  if (!m_asked || m_asked->atNanoseconds == 0 || m_asked->atNanoseconds > m_host.nowNanoseconds())
  {
    return;
  }
  if (m_asked->isBegun)
  {
    Send(Encoding::AskRootKeyProgress{.number = m_asked->number});
  }
  else
  {
    Send(Encoding::RootKeyRequest{m_asked->begin});
  }
}

std::uint64_t BrokerRootKeys::NextNanoseconds() const noexcept
{
  return m_asked ? m_asked->atNanoseconds : 0;
}

std::vector<Crypto::Hash256> BrokerRootKeys::Keys() const noexcept
{
  return m_keys;
}

bool BrokerRootKeys::IsStandIn() const noexcept
{
  return false;
}

void BrokerRootKeys::Make(bool _isUnsureAllowed, OnMade _onProgress) noexcept
{
  Begin(Encoding::AskMakeRootKey{.number = NewNumber(), .isUnsureAllowed = _isUnsureAllowed}, std::move(_onProgress), {});
}

void BrokerRootKeys::Sign(const Crypto::Hash256& _rootKey, SignedKind _kind, std::span<const std::uint8_t> _record,
                          OnSigned _onProgress) noexcept
{
  Begin(Encoding::AskSignWithRootKey{.number = NewNumber(),
                                     .rootKey = _rootKey,
                                     .kind = SignsOf(_kind),
                                     .record = std::vector<std::uint8_t>(_record.begin(), _record.end())},
        {}, std::move(_onProgress));
}

void BrokerRootKeys::GoOn() noexcept
{
  if (m_asked)
  {
    m_asked->isGoingOn = true;
    Send(Encoding::AskGoOnWithRootKey{.number = m_asked->number}, true);
  }
}

void BrokerRootKeys::GiveUp() noexcept
{
  if (m_asked)
  {
    const std::uint64_t number = m_asked->number;
    m_asked.reset();
    m_host.ask(Encoding::AskGiveUpRootKey{.number = number}, [](const Encoding::OwnerAnswer&, const Encoding::RootKeyResult*) {});
  }
}

std::optional<LockSecret> BrokerRootKeys::SecretOfLock(const Crypto::Hash256& /*rootKey*/, const Crypto::Hash256& /*salt*/) noexcept
{
  return std::nullopt;
}

std::optional<LockSecret> BrokerRootKeys::SecretForNewLock(const Crypto::Hash256& /*rootKey*/) noexcept
{
  return std::nullopt;
}

std::uint64_t BrokerRootKeys::NewNumber() noexcept
{
  // The broker may still have one under way that a runtime before this one began. The clock doesn't go back while the
  // machine runs, so that one's number is lower than any from here, and the broker ends it for the new one.
  m_lastNumber = std::max(m_lastNumber + 1, m_host.nowNanoseconds());
  return m_lastNumber;
}

void BrokerRootKeys::Begin(Encoding::RootKeyRequest _request, OnMade _onMade, OnSigned _onSigned) noexcept
{
  // One at a time: whoever began the one before it hears nothing more of it, and the desk drops it for the new number.
  Asked asked;
  asked.number = m_lastNumber;
  asked.begin = std::move(_request);
  asked.onMade = std::move(_onMade);
  asked.onSigned = std::move(_onSigned);
  const Encoding::RootKeyRequest begin = asked.begin;
  m_asked = std::move(asked);
  Send(begin);
}

void BrokerRootKeys::Send(const Encoding::RootKeyRequest& _request, bool _isGoOn) noexcept
{
  if (!m_asked)
  {
    return; // nothing is under way
  }
  if (!_isGoOn)
  {
    m_asked->atNanoseconds = 0;
  }
  m_host.ask(_request,
             [this, number = m_asked->number, _isGoOn](const Encoding::OwnerAnswer& _answer, const Encoding::RootKeyResult* _result)
             {
               if (!m_asked || m_asked->number != number)
               {
                 return;
               }
               if (_isGoOn)
               {
                 m_asked->isGoingOn = false;
                 if (_result == nullptr)
                 {
                   m_asked->said.reset(); // the desk may not know of the swap, and then it has to be asked for again
                 }
               }
               Take(_answer, _result);
             });
}

void BrokerRootKeys::Take(const Encoding::OwnerAnswer& _answer, const Encoding::RootKeyResult* _result) noexcept
{
  if (!m_asked)
  {
    return; // nothing is under way
  }
  const auto* const progress = _result != nullptr ? std::get_if<Encoding::RootKeyProgress>(_result) : nullptr;
  if (progress != nullptr && progress->number == m_asked->number)
  {
    m_asked->isBegun = true;
    m_asked->unanswered = 0;
    TakeProgress(*progress);
    return;
  }
  const bool mayComeYet = _result == nullptr && (_answer.outcome == PCode::Outcome::Busy || _answer.outcome == PCode::Outcome::TimedOut);
  if (mayComeYet && ++m_asked->unanswered < UNANSWERED_MAX)
  {
    m_asked->atNanoseconds = m_host.nowNanoseconds() + ASK_AGAIN_NANOSECONDS;
    return;
  }
  End(RootKeyStage::NotPossible);
}

void BrokerRootKeys::TakeProgress(const Encoding::RootKeyProgress& _progress) noexcept
{
  if (!m_asked)
  {
    return; // nothing is under way
  }
  using Stage = Encoding::RootKeyStage;
  const bool isMaking = static_cast<bool>(m_asked->onMade);
  RootKeyProgress said{.stage = RootKeyStage::NotUsable,
                       .step = _progress.step,
                       .stepCount = _progress.stepCount,
                       .rootKey = _progress.rootKey,
                       .mayLeaveEntry = _progress.mayLeaveEntry};
  switch (_progress.stage)
  {
  case Stage::Touch:
  case Stage::SwapKeys:
    if (_progress.stage == Stage::Touch || !m_asked->isGoingOn)
    {
      said.stage = _progress.stage == Stage::Touch ? RootKeyStage::Touch : RootKeyStage::SwapKeys;
      Say(said);
    }
    if (m_asked && m_asked->number == _progress.number) // whoever was told may have given it up, or begun another
    {
      m_asked->atNanoseconds = m_host.nowNanoseconds() + ASK_AGAIN_NANOSECONDS;
    }
    return;
  case Stage::Done:
    if (isMaking ? _progress.made.has_value() : !_progress.signatures.empty())
    {
      said.stage = RootKeyStage::Done;
      EndWith(said, isMaking ? &*_progress.made : nullptr, isMaking ? nullptr : &_progress.signatures);
      return;
    }
    break;
  case Stage::Failed:
    said.stage =
      isMaking && _progress.isOtherUnknown ? RootKeyStage::CannotTell : StageOf(_progress.trouble.value_or(RootKeyTrouble::NotAsked));
    break;
  case Stage::Nothing:
    // The broker started again, or something else took its place there. An entry may be left where that was said before.
    said.stage = RootKeyStage::NotAnswered;
    said.mayLeaveEntry = m_asked->said && m_asked->said->mayLeaveEntry;
    break;
  }
  EndWith(said, nullptr, nullptr);
}

void BrokerRootKeys::Say(const RootKeyProgress& _progress) noexcept
{
  if (!m_asked)
  {
    return; // nothing is under way
  }
  if (m_asked->said && IsSame(*m_asked->said, _progress))
  {
    return;
  }
  m_asked->said = _progress;
  // A copy: whoever is told may begin something else, and then this one is gone.
  if (const OnMade onMade = m_asked->onMade)
  {
    onMade(_progress, nullptr);
  }
  else if (const OnSigned onSigned = m_asked->onSigned)
  {
    onSigned(_progress, nullptr);
  }
}

void BrokerRootKeys::End(RootKeyStage _stage) noexcept
{
  if (!m_asked)
  {
    return; // nothing is under way
  }
  // A desk that was silent, or whose answer doesn't read, may have begun it all the same.
  const std::uint64_t number = m_asked->number;
  const bool mayLeaveEntry = m_asked->said && m_asked->said->mayLeaveEntry;
  m_host.ask(Encoding::AskGiveUpRootKey{.number = number}, [](const Encoding::OwnerAnswer&, const Encoding::RootKeyResult*) {});
  if (m_asked && m_asked->number == number)
  {
    EndWith({.stage = _stage, .mayLeaveEntry = mayLeaveEntry}, nullptr, nullptr);
  }
}

void BrokerRootKeys::EndWith(const RootKeyProgress& _progress, const Encoding::KeyGroup* _made,
                             const std::vector<std::uint8_t>* _signatures) noexcept
{
  if (!m_asked)
  {
    return; // nothing is under way
  }
  const Asked ended = std::move(*m_asked);
  m_asked.reset();
  if (ended.onMade)
  {
    ended.onMade(_progress, _made);
  }
  else if (ended.onSigned)
  {
    ended.onSigned(_progress, _signatures);
  }
}

} // namespace Neuron::RuntimeServiceCore
