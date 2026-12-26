// Tools/FixtureCore/StandInProgram.cpp
#include "pch.h"
#include "Tools/FixtureCore/StandInProgram.h"
#include "Crypto/HashKind.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/BackupMessages.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <utility>
#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

using Encoding::InstallationProcess;
using Encoding::RecoveryStage;
using PCode::Outcome;

constexpr std::uint64_t MILLISECOND = 1'000'000;
constexpr std::uint64_t SECOND = 1'000 * MILLISECOND;
constexpr std::uint64_t LOOK_NANOSECONDS = 20 * MILLISECOND;
constexpr std::uint64_t AGAIN_NANOSECONDS = 250 * MILLISECOND;
constexpr std::uint64_t POLL_NANOSECONDS = 500 * MILLISECOND;
constexpr std::uint64_t BACK_UP_AGAIN_NANOSECONDS = 15 * SECOND;
constexpr std::uint64_t CALL_NANOSECONDS = 30 * SECOND;
/// The first count after a restore can come before all of it is in the store.
constexpr std::uint64_t COUNT_NANOSECONDS = 60 * SECOND;
constexpr Ipc::Window WINDOW{.callCountMax = 16, .callBytesMax = std::uint64_t{1} << 20u, .answerBytesMax = std::uint64_t{1} << 20u};
constexpr std::uint32_t ANSWER_BYTES_MAX = std::uint32_t{1} << 20u;

[[nodiscard]] std::string_view VerdictOf(Encoding::BackupVerdict _verdict) noexcept
{
  switch (_verdict)
  {
  case Encoding::BackupVerdict::Verified:
    return "verified";
  case Encoding::BackupVerdict::Stale:
    return "stale";
  case Encoding::BackupVerdict::Incomplete:
    return "incomplete";
  case Encoding::BackupVerdict::Unknown:
    return "unknown";
  case Encoding::BackupVerdict::NotYet:
    break;
  }
  return "not yet judged";
}

} // namespace

StandInProgram::StandInProgram(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

Platform::NextTurn StandInProgram::Start() noexcept
{
  const auto channels = m_port.StartupChannels();
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  if (!start || start->channels.size() != channels.size())
  {
    return {.deadlineNanoseconds = Platform::WAIT_FOREVER, .exitStatus = static_cast<std::uint32_t>(StandInExit::BadStart)};
  }
  for (std::size_t index = 0; index < channels.size(); ++index)
  {
    m_links[start->channels[index]] = std::make_unique<Ipc::ChannelLink>(m_port, channels[index], WINDOW);
  }
  Say("THIS IS A TEST PROGRAM in the runtime's place. It asks the identity broker as a person would, with public keys");
  return Turn();
}

Platform::NextTurn StandInProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event))
  {
    return End(StandInExit::Stopped);
  }
  if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&_event))
  {
    m_port.CloseChannel(handed->channel); // a placement scheduler that was replaced, which is asked nothing
  }
  for (auto& [neighbor, link] : m_links)
  {
    [[maybe_unused]] const bool isTaken = link->Handle(_event);
  }
  return Turn();
}

Platform::NextTurn StandInProgram::End(StandInExit _exit) noexcept
{
  m_links.clear();
  return {.deadlineNanoseconds = Platform::WAIT_FOREVER, .exitStatus = static_cast<std::uint32_t>(_exit)};
}

void StandInProgram::Say(std::string_view _what) noexcept
{
  m_said = _what;
  // A console that is full loses the line. The test then fails, which is the right end of it.
  [[maybe_unused]] const auto written = m_port.WriteLine("stand-in: " + std::string(_what));
}

void StandInProgram::SayOnce(std::string_view _what) noexcept
{
  if (m_said != _what)
  {
    Say(_what);
  }
}

Platform::NextTurn StandInProgram::Turn() noexcept
{
  for (auto& [neighbor, link] : m_links)
  {
    while (auto event = link->Calls().NextEvent())
    {
      if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        const auto call = neighbor == InstallationProcess::Launcher ? Encoding::ReadServiceCall(arrived->record)
                                                                    : std::unexpected(Encoding::EncodingFault{});
        if (call && std::holds_alternative<Encoding::StopService>(*call))
        {
          [[maybe_unused]] const auto answered = link->Calls().Answer(arrived->call, {});
          link->SendWaiting();
          return End(StandInExit::Stopped);
        }
        [[maybe_unused]] const auto refused = link->Calls().Refuse(arrived->call);
      }
      else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
      {
        if (answer->call == m_scriptCall)
        {
          m_scriptCall.reset();
          OnScript(answer->record);
        }
        else if (answer->call == m_brokerCall)
        {
          m_brokerCall.reset();
          OnBrokerAnswer(Encoding::ReadRuntimeToBrokerAnswer(answer->record)
                           .value_or(Encoding::RuntimeToBrokerAnswer{.outcome = Outcome::NeedsChecking, .detail = 0, .results = {}}));
        }
      }
      else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
      {
        if (ended->call == m_scriptCall)
        {
          m_scriptCall.reset();
        }
        else if (ended->call == m_brokerCall)
        {
          m_brokerCall.reset();
          OnBrokerAnswer({.outcome = Ipc::OutcomeOf(ended->end), .detail = 0, .results = {}});
        }
      }
      else if (std::holds_alternative<Ipc::ConnectionClosed>(*event) && neighbor != InstallationProcess::Placement)
      {
        // Without the launcher, the store or the broker there is no installation, and all are started again.
        return End(StandInExit::NeighborLost);
      }
    }
  }
  Send();
  for (auto& [neighbor, link] : m_links)
  {
    link->SendWaiting();
  }
  return {.deadlineNanoseconds = m_port.MonotonicNanoseconds() + LOOK_NANOSECONDS, .exitStatus = std::nullopt};
}

void StandInProgram::Send() noexcept
{
  const std::uint64_t deadline = m_port.MonotonicNanoseconds() + CALL_NANOSECONDS;
  if (!m_isRead && !m_hasEnded)
  {
    const auto store = m_links.find(InstallationProcess::ObjectStore);
    if (store != m_links.end() && !m_scriptCall)
    {
      auto record = Encoding::WriteRuntimeToStore(Encoding::ReadKeptValue{.name = KEPT_STAND_IN_SCRIPT});
      if (record)
      {
        const auto call = store->second->Calls().Call(std::move(*record), ANSWER_BYTES_MAX, deadline);
        if (call) // the store says at once what it takes, so this is soon
        {
          m_scriptCall = *call;
        }
      }
    }
    return;
  }
  const auto broker = m_links.find(InstallationProcess::Broker);
  if (broker == m_links.end() || m_brokerCall || !m_next || m_port.MonotonicNanoseconds() < m_notBefore)
  {
    return;
  }
  const auto* identityRequest = std::get_if<Encoding::IdentityRequest>(&*m_next);
  const auto* backupRequest = std::get_if<Encoding::BackupRequest>(&*m_next);
  const auto body = identityRequest != nullptr ? Encoding::WriteIdentityRequest(*identityRequest)
                    : backupRequest != nullptr ? Encoding::WriteBackupRequest(*backupRequest)
                                               : std::unexpected(Encoding::EncodingFault::Truncated);
  const auto desk = identityRequest != nullptr ? Encoding::OwnerDesk::Identity : Encoding::OwnerDesk::Backup;
  const auto request = body ? Encoding::WriteOwnerRequest({.desk = desk, .body = *body}) : std::unexpected(body.error());
  auto record =
    request ? Encoding::WriteRuntimeToBroker(Encoding::OwnerAsks{*request}) : std::unexpected(Encoding::EncodingFault::Truncated);
  if (!record)
  {
    Say("a question could not be written");
    m_next.reset();
    m_hasEnded = true;
    return;
  }
  const auto call = broker->second->Calls().Call(std::move(*record), ANSWER_BYTES_MAX, deadline);
  if (call) // the broker has not said yet what it takes, or has as much as it takes
  {
    m_brokerCall = *call;
  }
}

void StandInProgram::Ask(std::optional<Question> _question, std::uint64_t _afterNanoseconds) noexcept
{
  m_next = std::move(_question);
  m_notBefore = m_port.MonotonicNanoseconds() + _afterNanoseconds;
}

void StandInProgram::AskScripted(std::size_t _index) noexcept
{
  m_scripted = _index;
  auto request = Encoding::ReadBackupRequest(m_script.requests[_index]);
  if (!request)
  {
    Say("the script does not read");
    m_hasEnded = true;
    return;
  }
  Ask(std::move(*request), 0);
}

void StandInProgram::OnScript(std::span<const std::uint8_t> _answer) noexcept
{
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_answer);
  const auto* read = answer && answer->results ? std::get_if<Encoding::KeptValueRead>(&*answer->results) : nullptr;
  if (read == nullptr)
  {
    return; // the store is busy or starting: asked again at the next turn
  }
  m_isRead = true;
  auto script = read->bytes ? ReadStandInScript(*read->bytes) : std::nullopt;
  if (!script)
  {
    Say("nothing was left for me to ask");
    m_hasEnded = true;
    return;
  }
  m_script = std::move(*script);
  if (m_script.role == StandInRole::Recover)
  {
    Ask(Encoding::AskRecoveryState{}, 0); // first where it stands: this may be the start after becoming a device
  }
  else
  {
    AskScripted(0);
  }
}

void StandInProgram::OnBrokerAnswer(const Encoding::RuntimeToBrokerAnswer& _answer) noexcept
{
  if (m_hasEnded || !m_next)
  {
    return;
  }
  Outcome outcome = _answer.outcome;
  std::uint32_t detail = _answer.detail;
  std::vector<std::uint8_t> body;
  if (outcome == Outcome::Done)
  {
    const auto* answered = _answer.results ? std::get_if<Encoding::OwnerAnswered>(&*_answer.results) : nullptr;
    const auto owner =
      answered != nullptr ? Encoding::ReadOwnerAnswer(answered->answer) : std::unexpected(Encoding::EncodingFault::Truncated);
    outcome = owner ? owner->outcome : Outcome::NeedsChecking;
    detail = owner ? owner->detail : 0;
    body = owner ? owner->body : std::vector<std::uint8_t>{};
  }
  if (outcome != Outcome::Done)
  {
    // Busy while a desk reads or keeps its list, unreachable while a broker starts. Every question here may be asked twice.
    const bool isSoon = outcome == Outcome::Busy || outcome == Outcome::Unreachable || outcome == Outcome::TimedOut;
    if (!isSoon)
    {
      SayOnce("the broker did not do what was asked: outcome " + std::to_string(static_cast<unsigned>(outcome)) + ", detail " +
              std::to_string(detail));
    }
    m_notBefore = m_port.MonotonicNanoseconds() + (isSoon ? AGAIN_NANOSECONDS : SECOND);
    // A step of a recovery that was refused is looked at again from where the broker says it stands.
    if (!isSoon && m_script.role == StandInRole::Recover && !m_isBack)
    {
      Ask(Encoding::AskRecoveryState{}, SECOND);
    }
    return;
  }
  if (std::holds_alternative<Encoding::IdentityRequest>(*m_next))
  {
    if (const auto done = Encoding::ReadIdentityResult(body))
    {
      OnIdentityResult(*done);
      return;
    }
  }
  else if (const auto result = Encoding::ReadBackupResult(body))
  {
    OnResult(*result);
    return;
  }
  SayOnce("the broker's answer does not read");
  m_notBefore = m_port.MonotonicNanoseconds() + SECOND;
}

void StandInProgram::OnResult(const Encoding::BackupResult& _result) noexcept
{
  if (std::holds_alternative<Encoding::ServingChanged>(_result))
  {
    Say("this node serves the device now");
    Ask(std::nullopt, 0);
  }
  else if (std::holds_alternative<Encoding::NodesChanged>(_result))
  {
    if (m_scripted + 1 < m_script.requests.size())
    {
      AskScripted(m_scripted + 1);
    }
    else
    {
      Say("the two nodes are named. Backing up");
      m_askedAgainAt = m_port.MonotonicNanoseconds() + BACK_UP_AGAIN_NANOSECONDS;
      Ask(Encoding::AskBackUpNow{}, 0);
    }
  }
  else if (std::holds_alternative<Encoding::BackupBegun>(_result))
  {
    Ask(Encoding::AskBackupState{}, POLL_NANOSECONDS);
  }
  else if (const auto* state = std::get_if<Encoding::BackupState>(&_result))
  {
    OnBackupState(*state);
  }
  else if (const auto* begun = std::get_if<Encoding::RecoveryBegun>(&_result); begun != nullptr && begun->permits.empty())
  {
    SayOnce("looking for the two nodes by their addresses and numbers");
    Ask(Encoding::AskRecoveryState{}, POLL_NANOSECONDS);
  }
  else if (begun != nullptr)
  {
    Encoding::AskReadBackup read;
    for (const std::vector<std::uint8_t>& permit : begun->permits)
    {
      const auto signature = SignNameWithRootKey(m_script.seed, FixtureRootKey::One, Encoding::NameOfBackupPermit(permit));
      if (signature)
      {
        read.permits.push_back({.permit = permit, .signatures = *signature});
      }
    }
    Say("the root key signed what lets the two nodes show the backup. Reading");
    Ask(std::move(read), 0);
  }
  else if (const auto* recovery = std::get_if<Encoding::RecoveryState>(&_result))
  {
    OnRecoveryState(*recovery);
  }
  else if (const auto* key = std::get_if<Encoding::RecoveryKeyState>(&_result))
  {
    OnRecoveryKeyState(*key);
  }
}

void StandInProgram::OnBackupState(const Encoding::BackupState& _state) noexcept
{
  if (_state.doneGeneration != 0)
  {
    Say("the backup is whole on the nodes, generation " + std::to_string(_state.doneGeneration));
    Ask(std::nullopt, 0);
    return;
  }
  if (_state.trouble != Encoding::BackupTrouble::None)
  {
    SayOnce("the backup is not through yet, trouble " + std::to_string(static_cast<unsigned>(_state.trouble)));
    if (m_port.MonotonicNanoseconds() >= m_askedAgainAt)
    {
      m_askedAgainAt = m_port.MonotonicNanoseconds() + BACK_UP_AGAIN_NANOSECONDS;
      Ask(Encoding::AskBackUpNow{}, 0);
      return;
    }
  }
  Ask(Encoding::AskBackupState{}, POLL_NANOSECONDS);
}

void StandInProgram::OnRecoveryState(const Encoding::RecoveryState& _state) noexcept
{
  if (_state.verdict != Encoding::BackupVerdict::NotYet)
  {
    Say("recovered. The backup is " + std::string(VerdictOf(_state.verdict)) +
        (_state.isReadOnly ? ", and this device only reads" : ", and this device may write") +
        ". Lost devices to remove: " + std::to_string(_state.toRemove.size()));
    if (_state.isReadOnly)
    {
      Ask(std::nullopt, 0);
      return;
    }
    m_isBack = true;
    m_lost = _state.toRemove;
    m_countedUntil = m_port.MonotonicNanoseconds() + COUNT_NANOSECONDS;
    Ask(Encoding::AskRecoveryKeyState{}, 0);
    return;
  }
  switch (_state.stage)
  {
  case RecoveryStage::None:
  case RecoveryStage::Failed:
    if (!m_hasBegun)
    {
      m_hasBegun = true;
      AskScripted(0);
      return;
    }
    if (_state.stage == RecoveryStage::Failed)
    {
      Say("the recovery failed, trouble " + std::to_string(static_cast<unsigned>(_state.trouble)));
      Ask(std::nullopt, 0);
      return;
    }
    break;
  case RecoveryStage::AwaitingSignature:
  {
    const Crypto::Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, _state.addDevice);
    const auto signature = SignNameWithRootKey(m_script.seed, FixtureRootKey::One, device);
    if (signature)
    {
      SayOnce("the backup's key log was read. The root key signs this machine in as a device");
      Ask(Encoding::AskRecover{{.record = _state.addDevice, .signatures = *signature}}, 0);
      return;
    }
    break;
  }
  case RecoveryStage::AwaitingPermits:
    // Both nodes were found: the same request again has the permissions.
    AskScripted(0);
    return;
  case RecoveryStage::FindingNodes:
  case RecoveryStage::Reading:
  case RecoveryStage::Adopting:
  case RecoveryStage::Restoring:
  case RecoveryStage::Done:
    break;
  }
  Ask(Encoding::AskRecoveryState{}, POLL_NANOSECONDS);
}

void StandInProgram::OnRecoveryKeyState(const Encoding::RecoveryKeyState& _state) noexcept
{
  if (_state.isOpen && !m_hasUnlocked)
  {
    m_hasUnlocked = true;
    Say("the recovery key is unlocked");
  }
  const bool isCounted = _state.areEpochsCounted && !_state.isLookingAtEpochs;
  if (m_hasUnlocked && isCounted && _state.epochsLeftCount == 0)
  {
    Say("every content key opens here now");
    RemoveNext();
    return;
  }
  const bool isTold = isCounted && (_state.epochsLeftCount != 0 || m_port.MonotonicNanoseconds() >= m_countedUntil);
  if (m_hasUnlocked || !isTold)
  {
    Ask(Encoding::AskRecoveryKeyState{}, POLL_NANOSECONDS);
    return;
  }
  const auto rootKey = RootKeyName(m_script.seed, FixtureRootKey::One);
  if (!rootKey)
  {
    Say("the root key has no name");
    Ask(std::nullopt, 0);
    return;
  }
  Say("content keys that do not open here, because the lost devices had them: " + std::to_string(_state.epochsLeftCount) +
      ". Unlocking the recovery key");
  const Crypto::Hash256 secret = FixtureSecret(m_script.seed, LOCK_SECRET_OF_ROOT_KEY_ONE);
  Ask(Encoding::AskUnlockRecoveryKey{.rootKey = *rootKey,
                                     .kind = Encoding::LockSecretKind::StandIn,
                                     .secret = {secret.begin(), secret.end()}},
      0);
}

void StandInProgram::RemoveNext() noexcept
{
  const auto rootKey = RootKeyName(m_script.seed, FixtureRootKey::One);
  if (m_lost.empty() || !rootKey)
  {
    Say(m_lost.empty() ? "no lost device is left to remove. Done" : "the root key has no name");
    Ask(std::nullopt, 0);
    return;
  }
  Ask(Encoding::IdentityRequest(Encoding::AskPrepare{
        .rootKey = *rootKey, .wish = Encoding::RemoveWish{.device = m_lost.front(), .isInherited = true, .keeps = {}}}),
      0);
}

void StandInProgram::OnIdentityResult(const Encoding::IdentityResult& _result) noexcept
{
  if (const auto* prepared = std::get_if<Encoding::EventPrepared>(&_result))
  {
    auto event = SignWithRootKey(m_script.seed, FixtureRootKey::One, prepared->event);
    if (event)
    {
      Ask(Encoding::IdentityRequest(Encoding::AskSubmit{std::move(*event)}), 0);
      return;
    }
  }
  const auto* submitted = std::get_if<Encoding::EventSubmitted>(&_result);
  if (submitted != nullptr && submitted->verdict == Encoding::RecordVerdict::Taken && submitted->counts && !m_lost.empty())
  {
    m_lost.erase(m_lost.begin());
    Say("a lost device is removed, and this one is its heir. Left to remove: " + std::to_string(m_lost.size()));
    RemoveNext();
    return;
  }
  SayOnce("the removal of a lost device does not count yet");
  RemoveNext();
  m_notBefore = m_port.MonotonicNanoseconds() + SECOND;
}

} // namespace Neuron::FixtureCore
