// RuntimeServiceCore/RuntimeCore.cpp
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Crypto/HashKind.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/Manifest.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/Token.h"
#include "Ipc/Frame.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/CallParts.h"
#include "Crypto/SecureWipe.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "Rules/Intent.h"
#include "Rules/LookUp.h"

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000;

/// The places of the operations in the interfaces of Apps/Nc, which are part of each one's hash.
constexpr std::uint32_t PROGRAM_RUN = 0;
constexpr std::uint32_t KEPT_RESOLVED = 0;

/// The largest message an instance may send for one call, which is what one kept value holds.
constexpr std::uint64_t MESSAGE_BYTES_MAX = Encoding::KEPT_BYTES_MAX;
/// The content version of what NcCounter and NcValue write.
constexpr std::uint32_t CONTENT_VERSION = 1;

[[nodiscard]] constexpr std::uint8_t HexDigit(char _digit) noexcept
{
  return static_cast<std::uint8_t>(_digit <= '9' ? _digit - '0' : _digit - 'a' + 10);
}

[[nodiscard]] constexpr Crypto::Hash256 HashFromHex(std::string_view _hex) noexcept
{
  Crypto::Hash256 hash{};
  for (std::size_t index = 0; index < hash.size() && index * 2 + 1 < _hex.size(); ++index)
  {
    hash[index] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(HexDigit(_hex[index * 2]) << 4u) | HexDigit(_hex[index * 2 + 1]));
  }
  return hash;
}

/// What says that two writes across a splittable link ask for the same thing.
[[nodiscard]] Crypto::Hash256 FingerprintOfCall(const Crypto::Hash256& _object, const Crypto::Hash256& _interfaceHash,
                                                std::uint32_t _operation, std::span<const std::uint8_t> _values) noexcept
{
  std::vector<std::uint8_t> bytes(_object.begin(), _object.end());
  bytes.insert(bytes.end(), _interfaceHash.begin(), _interfaceHash.end());
  AppendU32(bytes, _operation);
  bytes.insert(bytes.end(), _values.begin(), _values.end());
  return Crypto::HashOf(Crypto::HashKind::Request, bytes);
}

/// Whether placement ruled every host out. The hosting set's own order does not stand in for that.
[[nodiscard]] bool IsNoMachineFit(const std::expected<Encoding::RuntimeToPlacementAnswer, Encoding::EncodingFault>& _answer) noexcept
{
  return _answer && _answer->outcome == PCode::Outcome::Rejected &&
         _answer->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::NoMachineFits);
}

/// A record that could not be written is sent as no bytes, which no reader takes.
[[nodiscard]] std::vector<std::uint8_t> OrEmpty(std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record) noexcept
{
  return _record ? std::move(*_record) : std::vector<std::uint8_t>{};
}

/// Whether the answer to a marked retry is the receiver's word on the intent, and not only on the attempt (ADR-046).
[[nodiscard]] bool IsWordOnTheIntent(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  switch (_outcome)
  {
  case PCode::Outcome::Unreachable:
  case PCode::Outcome::Busy:
  case PCode::Outcome::WaitingForApproval:
  case PCode::Outcome::UnsupportedVersion:
    return false;
  case PCode::Outcome::Rejected:
    return _detail != DetailNumber(PCode::Detail::CapabilityInvalid) && _detail != DetailNumber(PCode::Detail::CapabilityExpired) &&
           _detail != DetailNumber(PCode::Detail::CapabilityRevoked);
  default:
    return true;
  }
}

[[nodiscard]] bool IsNotSent(PCode::Outcome _outcome, std::optional<Ipc::CallEnd> _end) noexcept
{
  if (_end)
  {
    return *_end == Ipc::CallEnd::NotStarted || *_end == Ipc::CallEnd::NotSent;
  }
  return _outcome == PCode::Outcome::Unreachable;
}

/// What the store holds as answered under an intent, whichever of the two places holds it.
[[nodiscard]] Rules::IntentRecord RecordOf(const std::optional<Encoding::ServedIntent>& _served, bool _hasRecord,
                                           const ActivationRecord& _record) noexcept
{
  if (_served)
  {
    return {.isHeld = true, .fingerprint = _served->fingerprint};
  }
  return {.isHeld = _hasRecord && _record.answer.has_value(), .fingerprint = _record.fingerprint};
}

/// Whether an activation has a write that may have reached another machine.
[[nodiscard]] bool HasSentOn(const ActivationRecord& _record) noexcept
{
  return std::ranges::any_of(_record.sent, [](const SentNote& _note) { return _note.receiver.has_value(); });
}

/// Whether an answer says for certain what became of a write that was asked of the store.
[[nodiscard]] bool IsCertain(PCode::Outcome _outcome) noexcept
{
  return PCode::EffectOf(_outcome) != PCode::Effect::Unknown;
}

[[nodiscard]] StoredAnswer NeverHappenedAnswer() noexcept
{
  return {.outcome = PCode::Outcome::NotCommitted, .detail = DetailNumber(PCode::Detail::NeverHappened), .isWorkOwed = false, .values = {}};
}

/// What the change that created `_object` says, or nothing for any other change. An object is named by that change's
/// hash, so which component an object runs is not the store's word.
[[nodiscard]] std::optional<Encoding::CreateObject> ReadCreation(const Crypto::Hash256& _object,
                                                                 std::span<const std::uint8_t> _change) noexcept
{
  if (Crypto::HashOf(Crypto::HashKind::Change, _change) != _object)
  {
    return std::nullopt;
  }
  auto change = Encoding::ReadChange(_change);
  auto* const created = change ? std::get_if<Encoding::CreateObject>(&change->body) : nullptr;
  return created == nullptr ? std::nullopt : std::optional(*created);
}

} // namespace

ProvidedInterfaces StandardInterfaces() noexcept
{
  return {.console = HashFromHex("16bf47db7df0d7f68087820b0a07f80766c2d464e747dcd339791abf2cfc6857"),
          .counter = HashFromHex("ca69f6d4ebf14076e912cfbedabb9bc088ff7534e36a2a3a3c5cf8f14984fa2a"),
          .value = HashFromHex("5a284d4757edf12f03fd2202a55fe14801f6013bf6b69d22d2de3c80b5a74456"),
          .content = HashFromHex("a259d8a1b21a8dd1243e6290eac1d38213e3f4d18d78dfe848616bd3052008e8"),
          .keeper = HashFromHex("3e94e570750638e32b886a33b4eebb45c53d5724aad6126d8b7484dc2e753bf5"),
          .kept = HashFromHex("e95cbfb331c0bdccbdbfb69ceb2ffb14d3319674f43e78248ce628cd1b3e18b6"),
          .watch = HashFromHex("e0af5de01c36f1bfb8a373ad9732e454f22508c7562f06239aba7314be4fcd12"),
          .view = HashFromHex("e002f40898f15518b7e4dc1247872c3b692a4ef1aa763327958915d60fe34adb"),
          .program = HashFromHex("1af73968d92e57d31af34dd090428ec60adfb79327315f127147ca6b2a58ccea")};
}

std::vector<PCode::InterfaceShape> KnownInterfaces(const ProvidedInterfaces& _interfaces) noexcept
{
  using enum PCode::InterfaceRole;
  using enum PCode::LinkKind;
  using enum PCode::OperationKind;
  return {{.role = Imported, .hash = _interfaces.console, .linkKind = Fused, .operations = {Write}},
          {.role = Imported, .hash = _interfaces.counter, .linkKind = Fused, .operations = {Write, Read}},
          {.role = Imported, .hash = _interfaces.value, .linkKind = Fused, .operations = {Read, Write}},
          {.role = Imported, .hash = _interfaces.content, .linkKind = Fused, .operations = {Read, Read, Write}},
          {.role = Imported, .hash = _interfaces.keeper, .linkKind = Fused, .operations = {Write}},
          {.role = Imported, .hash = _interfaces.watch, .linkKind = Splittable, .operations = {Read}},
          {.role = Imported, .hash = _interfaces.view, .linkKind = Splittable, .operations = {Read, Read}},
          {.role = Exported, .hash = _interfaces.kept, .linkKind = Fused, .operations = {Write}},
          {.role = Exported, .hash = _interfaces.program, .linkKind = Fused, .operations = {Write}}};
}

RuntimeCore::RuntimeCore(const RuntimeSettings& _settings) noexcept
  : m_settings(_settings)
{
}

// ── Calls and answers ──

std::uint64_t RuntimeCore::Ask(Neighbor _to, std::uint64_t _instance,
                               std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record,
                               std::uint64_t _deadlineNanoseconds, const Waiting& _waiting) noexcept
{
  const std::uint64_t tag = ++m_lastTag;
  m_waiting.emplace(tag, _waiting);
  if (!_record)
  {
    // A call that can't be written is one that was never sent, and ends as one.
    m_unsendable.push_back(tag);
    return tag;
  }
  m_outputs.emplace_back(
    OutgoingCall{.to = _to, .instance = _instance, .tag = tag, .record = std::move(*_record), .deadlineNanoseconds = _deadlineNanoseconds});
  return tag;
}

void RuntimeCore::AskFor(Serving& _serving, Neighbor _to, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record,
                         What _what) noexcept
{
  ++_serving.waitingCount;
  Ask(_to, _to == Neighbor::Instance ? _serving.instance : 0, std::move(_record), _serving.deadlineNanoseconds,
      {.what = _what, .serving = _serving.id, .kept = {}});
}

void RuntimeCore::Settle() noexcept
{
  while (!m_unsendable.empty())
  {
    const std::uint64_t tag = m_unsendable.front();
    m_unsendable.pop_front();
    Handle(tag, {}, Ipc::CallEnd::NotSent);
  }
  WakeWatchersOfKept();
  while (!m_unsendable.empty())
  {
    const std::uint64_t tag = m_unsendable.front();
    m_unsendable.pop_front();
    Handle(tag, {}, Ipc::CallEnd::NotSent);
  }
}

void RuntimeCore::Handle(std::uint64_t _tag, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept
{
  const auto found = m_waiting.find(_tag);
  if (found == m_waiting.end())
  {
    return;
  }
  const Waiting waiting = found->second;
  m_waiting.erase(found);
  if (m_checks.contains(waiting.serving))
  {
    HandleCheck(waiting.serving, waiting.what, _record, _end);
    return;
  }
  if (waiting.serving != 0)
  {
    if (Serving* serving = ServingOf(waiting.serving))
    {
      --serving->waitingCount;
      if (_end && !IsNotSent(PCode::Outcome::Done, _end) && WritesToTheStore(*serving, waiting.what))
      {
        LeaveUnsettled(*serving);
      }
      HandleServing(*serving, waiting.what, _record, _end);
    }
    return;
  }
  if (TakeForForgetting(waiting, _record, _end))
  {
    return;
  }
  // What the start reads is the start's, also where the record's intent was taken meanwhile.
  if (const auto kept = m_kept.find(waiting.kept); kept != m_kept.end() && waiting.what != What::ReadKept)
  {
    HandleKept(kept->second, waiting.what, _record, _end);
    return;
  }
  if (!_end)
  {
    HandleStartup(waiting.what, waiting.kept, _record);
  }
  else if (waiting.what == What::KeepingKey)
  {
    m_keyAskAtNanoseconds = m_now.monotonicNanoseconds + m_settings.attemptGapNanoseconds;
  }
}

void RuntimeCore::HandleStartup(What _what, const Crypto::Hash256& _name, std::span<const std::uint8_t> _record) noexcept
{
  if (_what == What::KeepingKey)
  {
    auto brokerAnswer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    auto* const found = brokerAnswer && brokerAnswer->outcome == PCode::Outcome::Done && brokerAnswer->results
                          ? std::get_if<Encoding::KeepingKeyFound>(&*brokerAnswer->results)
                          : nullptr;
    if (found == nullptr)
    {
      m_keyAskAtNanoseconds = m_now.monotonicNanoseconds + m_settings.attemptGapNanoseconds;
      return;
    }
    m_keeping.emplace(found->key);
    Crypto::SecureWipeObject(found->key);
    TakeBrokersTime(found->timeNanoseconds);
    // Before anything else is asked of the store: it answers one caller in the order asked, so the mark is here before
    // a record is, and no call is served without it.
    AskMark();
    Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ListKeptValues{}), Ipc::NO_DEADLINE,
        {.what = What::ListKept, .serving = 0, .kept = {}});
    Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ReadKeptValue{.name = Encoding::STARTED_PROGRAMS_NAME}),
        Ipc::NO_DEADLINE, {.what = What::ReadPrograms, .serving = 0, .kept = {}});
    return;
  }
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
  if (_what == What::ListKept)
  {
    const auto listed = DoneResultsOf<Encoding::KeptValuesListed>(answer);
    if (listed == std::nullopt)
    {
      return;
    }
    for (const Crypto::Hash256& name : listed->names)
    {
      Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ReadKeptValue{.name = name}), Ipc::NO_DEADLINE,
          {.what = What::ReadKept, .serving = 0, .kept = name});
    }
    if (!listed->isLast && !listed->names.empty())
    {
      Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ListKeptValues{.after = listed->names.back()}), Ipc::NO_DEADLINE,
          {.what = What::ListKept, .serving = 0, .kept = {}});
    }
    return;
  }
  if (_what == What::ReadPrograms)
  {
    const auto read = DoneResultsOf<Encoding::KeptValueRead>(answer);
    if (read == std::nullopt || !read->bytes)
    {
      return; // an installation need not start any
    }
    auto programs = Encoding::ReadStartedPrograms(*read->bytes);
    if (!programs)
    {
      m_outputs.emplace_back(ConsoleText{"the record of the programs to start can't be read, and none is started"});
      return;
    }
    std::uint64_t number = 0;
    for (Encoding::StartedProgram& program : programs->programs)
    {
      ++number;
      const Crypto::Hash256 intent = ProgramIntent(program, number);
      StartProgram(number, intent, std::move(program));
    }
    return;
  }
  if (_what == What::ReadKept)
  {
    const auto read = DoneResultsOf<Encoding::KeptValueRead>(answer);
    if (read == std::nullopt || !read->bytes)
    {
      return;
    }
    // Whatever else is kept under the runtime's names is not a record of these, and is left alone.
    const auto record = OpenedRecord(_name, *read->bytes);
    if (const auto* kept = record ? std::get_if<KeptIntentRecord>(&*record) : nullptr)
    {
      TakeKept(*kept);
    }
  }
}

void RuntimeCore::Start(const Moment& _now) noexcept
{
  m_now = _now;
  AskKeepingKey();
  Settle();
}

void RuntimeCore::AskKeepingKey() noexcept
{
  // Nothing the runtime keeps can be read or written without it, so nothing else begins before it is here.
  m_keyAskAtNanoseconds = Ipc::NO_DEADLINE;
  Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(Encoding::FindKeepingKey{}), Ipc::NO_DEADLINE,
      {.what = What::KeepingKey, .serving = 0, .kept = {}});
}

std::vector<std::uint8_t> RuntimeCore::SealedRecord(const Crypto::Hash256& _name, const RuntimeRecord& _record) const noexcept
{
  auto written = WriteRuntimeRecord(_record);
  // Without the two there is nothing the store may hold, and a record of no bytes is one that nobody reads.
  return written && m_keeping ? m_keeping->SealRecord(_name, *written) : std::vector<std::uint8_t>{};
}

std::optional<RuntimeRecord> RuntimeCore::OpenedRecord(const Crypto::Hash256& _name, std::span<const std::uint8_t> _sealed) const noexcept
{
  const auto opened = m_keeping ? m_keeping->OpenRecord(_name, _sealed) : std::nullopt;
  if (!opened)
  {
    return std::nullopt;
  }
  auto record = ReadRuntimeRecord(*opened);
  return record ? std::optional<RuntimeRecord>{std::move(*record)} : std::nullopt;
}

std::vector<std::uint8_t> RuntimeCore::SealedReply(const Crypto::Hash256& _intent, const StoredAnswer& _answer) const noexcept
{
  auto written = WriteStoredAnswer(_answer);
  return written && m_keeping ? m_keeping->SealReply(_intent, *written) : std::vector<std::uint8_t>{};
}

void RuntimeCore::OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record, const Moment& _now) noexcept
{
  m_now = _now;
  Handle(_tag, _record, std::nullopt);
  Settle();
}

void RuntimeCore::OnCallEnded(std::uint64_t _tag, Ipc::CallEnd _end, const Moment& _now) noexcept
{
  m_now = _now;
  Handle(_tag, {}, _end);
  Settle();
}

std::vector<Output> RuntimeCore::TakeOutputs() noexcept
{
  return std::exchange(m_outputs, {});
}

bool RuntimeCore::HasInstance(std::uint64_t _instance) const noexcept
{
  return m_instances.contains(_instance);
}

std::vector<const KeptIntentRecord*> RuntimeCore::KeptIntents() const noexcept
{
  std::vector<const KeptIntentRecord*> records;
  records.reserve(m_kept.size());
  for (const auto& [name, kept] : m_kept)
  {
    records.push_back(&kept.record);
  }
  return records;
}

std::vector<Crypto::Hash256> RuntimeCore::TakeWrittenObjects() noexcept
{
  return std::exchange(m_writtenObjects, {});
}

bool RuntimeCore::IsStopping() const noexcept
{
  return m_isStopping;
}

std::uint64_t RuntimeCore::WallNanoseconds() const noexcept
{
  return m_now.wallNanoseconds < 0 ? 0 : static_cast<std::uint64_t>(m_now.wallNanoseconds);
}

bool RuntimeCore::IsWait(const Binding& _binding) noexcept
{
  return std::holds_alternative<WatchBinding>(_binding) || std::holds_alternative<ViewBinding>(_binding);
}

RuntimeCore::Serving* RuntimeCore::ServingOf(std::uint64_t _id) noexcept
{
  const auto found = m_servings.find(_id);
  return found == m_servings.end() ? nullptr : &found->second;
}

RuntimeCore::Serving* RuntimeCore::ServingOfInstance(std::uint64_t _instance) noexcept
{
  const auto found = m_instances.find(_instance);
  return found == m_instances.end() ? nullptr : ServingOf(found->second);
}

std::uint64_t RuntimeCore::NextDeadlineNanoseconds() const noexcept
{
  std::uint64_t next = std::min({m_keyAskAtNanoseconds, m_markAskAtNanoseconds, m_forgetAtNanoseconds});
  for (const auto& [id, checking] : m_checks)
  {
    next = std::min(next, checking.deadlineNanoseconds);
  }
  for (const auto& [id, serving] : m_servings)
  {
    if (serving.stage != Stage::Committing)
    {
      next = std::min(next, serving.deadlineNanoseconds);
    }
    if (serving.callOut && IsWait(serving.handles[serving.callOut->binding]))
    {
      next = std::min(next, serving.callOut->deadlineNanoseconds);
    }
  }
  for (const auto& [name, kept] : m_kept)
  {
    if (kept.record.state == KeptState::Pending && !kept.isBusy)
    {
      next = std::min(next, kept.retryAtNanoseconds);
    }
  }
  return next;
}

void RuntimeCore::OnTime(const Moment& _now) noexcept
{
  m_now = _now;
  if (m_keyAskAtNanoseconds <= m_now.monotonicNanoseconds)
  {
    AskKeepingKey();
  }
  EndLateChecks();
  if (m_markAskAtNanoseconds <= m_now.monotonicNanoseconds)
  {
    AskMark();
  }
  if (m_forgetAtNanoseconds <= m_now.monotonicNanoseconds)
  {
    StartForgetting();
  }
  std::vector<std::uint64_t> late;
  for (const auto& [id, serving] : m_servings)
  {
    // A commit that is under way is waited for: its call has the same deadline, and ends by itself.
    if (serving.deadlineNanoseconds <= m_now.monotonicNanoseconds && serving.stage != Stage::Committing)
    {
      late.push_back(id);
    }
  }
  for (const std::uint64_t id : late)
  {
    if (Serving* serving = ServingOf(id))
    {
      // One that never started did nothing. One that did may have sent a write, and nothing of its own is committed.
      FinishNone(*serving, serving->stage == Stage::Queued ? PCode::Outcome::Busy : PCode::Outcome::TimedOut);
    }
  }
  for (auto& [id, serving] : m_servings)
  {
    // A wait for a change that did not come: nothing changed, and nothing is left to resolve (ADR-061).
    if (serving.callOut && IsWait(serving.handles[serving.callOut->binding]) &&
        serving.callOut->deadlineNanoseconds <= m_now.monotonicNanoseconds)
    {
      const std::uint64_t call = serving.callOut->call;
      AbandonCallOut(serving); // what was asked for this wait answers no later one
      AnswerInstance(serving.instance, call, PCode::Outcome::TimedOut, 0, {});
    }
  }
  std::vector<Crypto::Hash256> due;
  for (const auto& [name, kept] : m_kept)
  {
    if (kept.record.state == KeptState::Pending && !kept.isBusy && kept.retryAtNanoseconds <= m_now.monotonicNanoseconds)
    {
      due.push_back(name);
    }
  }
  for (const Crypto::Hash256& name : due)
  {
    if (const auto found = m_kept.find(name); found != m_kept.end())
    {
      Pump(found->second);
    }
  }
  Settle();
}

// ── What arrives ──

void RuntimeCore::OnCall(Neighbor _from, std::uint64_t _instance, std::uint64_t _call, std::uint64_t _deadlineNanoseconds,
                         std::span<const std::uint8_t> _record, const Moment& _now) noexcept
{
  m_now = _now;
  const auto answer = [this, _from, _instance, _call](std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _answer)
  {
    m_outputs.emplace_back(OutgoingAnswer{
      .to = _from, .instance = _instance, .call = _call, .record = _answer ? std::move(*_answer) : std::vector<std::uint8_t>{}});
  };
  switch (_from)
  {
  case Neighbor::Broker:
  {
    auto request = Encoding::ReadBrokerToRuntime(_record);
    if (auto* serve = request ? std::get_if<Encoding::ServeCall>(&*request) : nullptr)
    {
      OnServeCall(_call, _deadlineNanoseconds, std::move(*serve));
    }
    else if (auto* check = request ? std::get_if<Encoding::CheckResult>(&*request) : nullptr)
    {
      OnCheckResult(_call, _deadlineNanoseconds, std::move(*check));
    }
    else if (request)
    {
      m_manifests.ForgetAll(); // another publication of an app may count now
      answer(Encoding::WriteBrokerToRuntimeAnswer({.results = Encoding::ViewTaken{}}));
    }
    else
    {
      answer(Encoding::WriteBrokerToRuntimeAnswer({.outcome = PCode::Outcome::Rejected, .detail = 0, .results = std::nullopt}));
    }
    break;
  }
  case Neighbor::Store:
  {
    const auto request = Encoding::ReadStoreToRuntime(_record);
    if (const auto* synced = request ? std::get_if<Encoding::SyncStateChanged>(&*request) : nullptr)
    {
      answer(Encoding::WriteStoreToRuntimeAnswer({.results = Encoding::SyncStateChangeTaken{}}));
      WakeWatchers(synced->object);
    }
    else if (const auto* changed = request ? std::get_if<Encoding::ObjectChanged>(&*request) : nullptr)
    {
      answer(Encoding::WriteStoreToRuntimeAnswer({.results = Encoding::ObjectChangeTaken{}}));
      m_manifests.Forget(changed->object);
      WakeWatchers(changed->object);
    }
    else if (request && std::holds_alternative<Encoding::OfflineStateChanged>(*request))
    {
      answer(Encoding::WriteStoreToRuntimeAnswer({.results = Encoding::OfflineStateChangeTaken{}})); // the workspace's host acts on it
    }
    else
    {
      answer(Encoding::WriteStoreToRuntimeAnswer({.outcome = PCode::Outcome::Rejected, .detail = 0, .results = std::nullopt}));
    }
    break;
  }
  case Neighbor::Launcher:
  {
    const auto request = Encoding::ReadServiceCall(_record);
    answer(std::vector<std::uint8_t>{});
    if (!request)
    {
      break;
    }
    if (const auto* ended = std::get_if<Encoding::InstanceProcessEnded>(&*request))
    {
      if (Serving* serving = ServingOfInstance(ended->instance))
      {
        serving->hasInstanceEnded = true;
        Stopped(*serving, true);
      }
      else if (const auto check = m_checks.find(CheckOfInstance(ended->instance)); check != m_checks.end())
      {
        check->second.hasInstanceEnded = true;
        EndCheck(check->first, std::nullopt);
      }
    }
    else
    {
      m_isStopping = true;
    }
    break;
  }
  case Neighbor::Placement:
  case Neighbor::Screen:
    // Placement asks nothing (ADR-111), and the workspace answers the screen (WorkspaceHost.h).
    answer(std::vector<std::uint8_t>{});
    break;
  case Neighbor::Instance:
    OnCallOut(_instance, _call, _deadlineNanoseconds, _record);
    break;
  }
  Settle();
}

void RuntimeCore::OnInstanceChannel(std::uint64_t _instance, const Moment& _now) noexcept
{
  m_now = _now;
  if (Serving* serving = ServingOfInstance(_instance))
  {
    serving->hasChannel = true;
    StartInstanceIfReady(*serving);
  }
  else if (const auto check = m_checks.find(CheckOfInstance(_instance)); check != m_checks.end())
  {
    check->second.hasChannel = true;
    StartCheckIfReady(check->first, check->second);
  }
  Settle();
}

void RuntimeCore::OnInstanceGone(std::uint64_t _instance, const Moment& _now) noexcept
{
  m_now = _now;
  if (Serving* serving = ServingOfInstance(_instance))
  {
    Stopped(*serving, true);
  }
  else if (const std::uint64_t check = CheckOfInstance(_instance); check != 0)
  {
    EndCheck(check, std::nullopt);
  }
  Settle();
}

// ── Serving a call ──

std::uint64_t RuntimeCore::StartProgram(std::uint64_t _number, const Crypto::Hash256& _intent, Encoding::StartedProgram _program) noexcept
{
  // A program runs as an activation does, without an object of its own: under one intent, with where it got to stored
  // before its first call out, so that started again it writes under the IDs it wrote under before (ADR-060).
  Serving serving;
  serving.id = ++m_lastServing;
  serving.programNumber = _number;
  serving.deadlineNanoseconds = Ipc::NO_DEADLINE; // each of its calls out states its own
  serving.binding.app = _program.app;
  serving.binding.component = _program.component;
  serving.intent = _intent;
  serving.call.caller = _program.holder;
  serving.call.fingerprint = *serving.intent;
  serving.call.operation = PROGRAM_RUN;
  AppendU32(serving.call.values, static_cast<std::uint32_t>(_program.arguments.size()));
  serving.call.values.insert(serving.call.values.end(), _program.arguments.begin(), _program.arguments.end());
  serving.record.intent = *serving.intent;
  serving.record.fingerprint = serving.call.fingerprint;
  serving.program = std::move(_program);
  const std::uint64_t id = serving.id;
  Begin(m_servings.emplace(id, std::move(serving)).first->second);
  return id;
}

void RuntimeCore::OnServeCall(std::uint64_t _call, std::uint64_t _deadlineNanoseconds, Encoding::ServeCall _request) noexcept
{
  Serving serving;
  serving.brokerCall = _call;
  serving.deadlineNanoseconds = _deadlineNanoseconds;
  serving.object = _request.capability.capability.object;
  if (const auto* first = std::get_if<Encoding::FirstSend>(&_request.purpose))
  {
    serving.intent = first->intent;
    serving.endsAtNanoseconds = first->endsAtNanoseconds;
  }
  else if (const auto* retry = std::get_if<Encoding::Retry>(&_request.purpose))
  {
    serving.intent = retry->intent;
    serving.endsAtNanoseconds = retry->endsAtNanoseconds;
  }
  else if (const auto* lookUp = std::get_if<Encoding::LookUp>(&_request.purpose))
  {
    serving.intent = lookUp->intent;
    serving.endsAtNanoseconds = lookUp->endsAtNanoseconds;
  }
  TakeBrokersTime(_request.timeNanoseconds);
  serving.call = std::move(_request);
  Enqueue(std::move(serving));
}

void RuntimeCore::Enqueue(Serving _serving) noexcept
{
  const std::uint64_t id = ++m_lastServing;
  _serving.id = id;
  if (_serving.intent)
  {
    _serving.record.intent = *_serving.intent;
    _serving.record.fingerprint = _serving.call.fingerprint;
    // A program the installation starts runs under the same intent at every start, and its record has no end.
    _serving.record.endsAtNanoseconds = _serving.program ? 0 : _serving.endsAtNanoseconds;
  }
  Serving& serving = m_servings.emplace(id, std::move(_serving)).first->second;
  // A call across a splittable link states its deadline, or it is not entered (ADR-046, AGENTS.md R20).
  if (serving.deadlineNanoseconds == Ipc::NO_DEADLINE)
  {
    FinishNone(serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (serving.deadlineNanoseconds <= m_now.monotonicNanoseconds)
  {
    FinishNone(serving, PCode::Outcome::Busy);
    return;
  }
  if (!m_keeping || !m_isMarkRead)
  {
    // The runtime has just started and does not have its keeping key yet, so it can read nothing it kept, or it has
    // not read from the store which intents it may have forgotten (ADR-115). The call waits for both as it would wait
    // for the object, and its deadline counts meanwhile.
    if (m_early.size() >= EARLY_CALLS_MAX)
    {
      FinishNone(serving, PCode::Outcome::Busy);
      return;
    }
    m_early.push_back(id);
    return;
  }
  Admit(serving);
}

void RuntimeCore::Admit(Serving& _serving) noexcept
{
  Serving& serving = _serving;
  const std::uint64_t id = serving.id;
  ObjectQueue& queue = m_objects[serving.object];
  if (!queue.active)
  {
    queue.active = id;
    Begin(serving);
    return;
  }
  // What the runtime calls itself is not turned away: nobody would call again.
  if (serving.brokerCall && queue.waiting.size() >= m_settings.waitingCallsMax)
  {
    FinishNone(serving, PCode::Outcome::Busy);
    return;
  }
  queue.waiting.push_back(id);
}

void RuntimeCore::Begin(Serving& _serving) noexcept
{
  if (!_serving.intent)
  {
    ReadObject(_serving);
    return;
  }
  _serving.stage = Stage::Records;
  AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(Encoding::ReadServedIntent{.intent = *_serving.intent}),
         What::ServedIntent);
  AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(Encoding::ReadKeptValue{.name = ActivationRecordName(*_serving.intent)}),
         What::ActivationRecord);
}

void RuntimeCore::JudgeRecords(Serving& _serving) noexcept
{
  if (_serving.program)
  {
    if (_serving.hasRecord && _serving.record.answer)
    {
      // It ran to its end before, and is started once (Encoding/StartedPrograms.h).
      _serving.program.reset();
      Finish(_serving, {});
      return;
    }
    Prepare(_serving);
    return;
  }
  if (_serving.intent && (_serving.served || _serving.record.answer))
  {
    // Whatever was in doubt about the intent, the store has its answer now.
    m_unsettled.erase(*_serving.intent);
    m_closing.erase(*_serving.intent);
  }
  if (std::holds_alternative<Encoding::LookUp>(_serving.call.purpose))
  {
    JudgeLookUp(_serving);
    return;
  }
  const Rules::IntentRequest request{.fingerprint = _serving.call.fingerprint,
                                     .endSeconds = _serving.endsAtNanoseconds / NANOSECONDS_PER_SECOND,
                                     .isMarkedRetry = std::holds_alternative<Encoding::Retry>(_serving.call.purpose)};
  const Rules::ReceiverTime time{.nowSeconds = TimeNanoseconds() / NANOSECONDS_PER_SECOND,
                                 .longestEndSeconds = m_settings.longestEndSeconds,
                                 .forgottenThroughSeconds = m_settings.forgottenThroughSeconds};
  // The broker checked the caller's authority afresh before it handed the call over (ADR-111), and it says whether
  // the intent was first sent here. If not, only a retry or a lookup comes, and neither starts the work.
  const Rules::ReceiverRole role = _serving.call.isBoundHere ? Rules::ReceiverRole::Bound : Rules::ReceiverRole::Other;
  switch (Rules::JudgeRequest(request, RecordOf(_serving.served, _serving.hasRecord, _serving.record), role, true, time))
  {
  case Rules::IntentDecision::Start:
    if (_serving.hasRecord && _serving.record.fingerprint != _serving.call.fingerprint)
    {
      FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::RetryDiffers));
      return;
    }
    if (_serving.intent && m_closing.contains(*_serving.intent))
    {
      // The record that it never happens may be stored or not. Until that is known it must not start.
      FinishNone(_serving, PCode::Outcome::Busy);
      return;
    }
    // What an earlier run of this call noted as sent may have arrived, whatever this run goes on to do.
    _serving.hasSentWrite = _serving.hasRecord && HasSentOn(_serving.record);
    ReadObject(_serving);
    return;
  case Rules::IntentDecision::AnswerFromRecord:
    AnswerFromRecord(_serving);
    return;
  case Rules::IntentDecision::RejectDifferent:
    FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::RetryDiffers));
    return;
  case Rules::IntentDecision::NeedsChecking:
    Finish(_serving, {.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .isWorkOwed = false, .values = {}});
    return;
  case Rules::IntentDecision::RejectCaller:
  case Rules::IntentDecision::RejectEnd:
  case Rules::IntentDecision::RejectReceiver:
    break;
  }
  FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
}

void RuntimeCore::AnswerFromRecord(Serving& _serving) noexcept
{
  if (_serving.served)
  {
    AnswerFromStored(_serving, _serving.served->reply, _serving.served->fingerprint);
  }
  else if (_serving.record.answer)
  {
    Finish(_serving, *_serving.record.answer);
  }
  else
  {
    Finish(_serving, {.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .isWorkOwed = false, .values = {}});
  }
}

// ── Looking an outcome up ──

bool RuntimeCore::WritesToTheStore(const Serving& _serving, What _what) noexcept
{
  // A first send does too: the note that it is sent is stored with it. A record of Close's is kept track of apart.
  return _what == What::RecordStart || _what == What::Commit || _what == What::CommitKept ||
         (_what == What::Send && _serving.callOut && _serving.callOut->isWrite && !_serving.callOut->isRetrySend &&
          _serving.callOut->request.attempt != PCode::CallAttempt::LookUp);
}

void RuntimeCore::JudgeLookUp(Serving& _serving) noexcept
{
  if (!_serving.intent)
  {
    return;
  }
  const Crypto::Hash256& intent = *_serving.intent;
  const Rules::LookUpRequest request{.fingerprint = _serving.call.fingerprint,
                                     .endSeconds = _serving.endsAtNanoseconds / NANOSECONDS_PER_SECOND};
  Rules::IntentTrace trace{.record = RecordOf(_serving.served, _serving.hasRecord, _serving.record)};
  if (!trace.record.isHeld && _serving.hasRecord && _serving.record.fingerprint != _serving.call.fingerprint)
  {
    FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::RetryDiffers));
    return;
  }
  // An activation that noted a write as sent and has no answer stays open for good: what it sent may have happened.
  trace.isOpen = HasSentOn(_serving.record) || m_hasLostTrack || m_unsettled.contains(intent) ||
                 std::ranges::any_of(m_servings, [&_serving, &intent](const auto& _entry)
                                     { return _entry.first != _serving.id && _entry.second.intent == intent; });
  const Rules::ReceiverTime time{.nowSeconds = TimeNanoseconds() / NANOSECONDS_PER_SECOND,
                                 .longestEndSeconds = m_settings.longestEndSeconds,
                                 .forgottenThroughSeconds = m_settings.forgottenThroughSeconds};
  // The broker checked the caller's authority afresh, as for a retry (ADR-111).
  switch (Rules::JudgeLookUp(request, trace, _serving.call.isBoundHere ? Rules::ReceiverRole::Bound : Rules::ReceiverRole::Other, true,
                             time, m_settings.skewSeconds))
  {
  case Rules::LookUpDecision::AnswerFromRecord:
    AnswerFromRecord(_serving);
    return;
  case Rules::LookUpDecision::RejectDifferent:
    FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::RetryDiffers));
    return;
  case Rules::LookUpDecision::CloseThenNever:
    Close(_serving);
    return;
  case Rules::LookUpDecision::RejectCaller:
  case Rules::LookUpDecision::StillUnknown:
    break;
  }
  FinishNone(_serving, PCode::Outcome::NeedsChecking, DetailNumber(PCode::Detail::StillUnknown));
}

void RuntimeCore::Close(Serving& _serving) noexcept
{
  if (!_serving.intent)
  {
    return;
  }
  const Crypto::Hash256& intent = *_serving.intent;
  if (!m_closing.contains(intent) && m_closing.size() >= m_settings.unsettledIntentsMax)
  {
    FinishNone(_serving, PCode::Outcome::NeedsChecking, DetailNumber(PCode::Detail::StillUnknown));
    return;
  }
  // A copy of the request may still arrive, after a restart and by a clock that was put back. So the answer is stored
  // under the intent before anyone is told, and every later copy gets it.
  m_closing.insert(intent);
  _serving.stage = Stage::Committing;
  _serving.answer = NeverHappenedAnswer();
  _serving.record.answer = _serving.answer;
  const Crypto::Hash256 name = ActivationRecordName(intent);
  AskFor(_serving, Neighbor::Store,
         Encoding::WriteRuntimeToStore(
           Encoding::CommitKeptValues{.set = {{.name = name, .bytes = SealedRecord(name, _serving.record)}}, .forget = {}}),
         What::Close);
}

void RuntimeCore::OnClosed(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept
{
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
  const bool isStored = !_end && DoneResultsOf<Encoding::KeptValuesCommitted>(answer).has_value();
  if (_serving.intent &&
      (isStored || IsNotSent(PCode::Outcome::Done, _end) || (!_end && answer && PCode::EffectOf(answer->outcome) == PCode::Effect::None)))
  {
    m_closing.erase(*_serving.intent);
  }
  if (isStored)
  {
    Finish(_serving, std::move(_serving.answer));
    return;
  }
  FinishNone(_serving, PCode::Outcome::NeedsChecking, DetailNumber(PCode::Detail::StillUnknown));
}

void RuntimeCore::LeaveUnsettled(const Serving& _serving) noexcept
{
  if (!_serving.intent || m_unsettled.contains(*_serving.intent))
  {
    return;
  }
  if (m_unsettled.size() >= m_settings.unsettledIntentsMax)
  {
    m_hasLostTrack = true;
    return;
  }
  m_unsettled.insert(*_serving.intent);
}

void RuntimeCore::LeaveUnsettledWhatIsOut(const Serving& _serving) noexcept
{
  const std::uint64_t id = _serving.id;
  if (std::ranges::any_of(m_waiting, [id, &_serving](const auto& _entry)
                          { return _entry.second.serving == id && WritesToTheStore(_serving, _entry.second.what); }))
  {
    LeaveUnsettled(_serving);
  }
}

void RuntimeCore::ReadObject(Serving& _serving) noexcept
{
  _serving.stage = Stage::Object;
  AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(Encoding::ReadObject{.object = _serving.object}), What::Object);
  AskFor(_serving, Neighbor::Broker,
         Encoding::WriteRuntimeToBroker(
           Encoding::FindCapabilities{.holder = {.kind = Encoding::PrincipalKind::ActiveObject, .name = _serving.object}}),
         What::Capabilities);
}

void RuntimeCore::Prepare(Serving& _serving) noexcept
{
  _serving.stage = Stage::Preparing;
  if (_serving.view)
  {
    _serving.app.emplace(
      _serving.binding.app, _serving.view->version, [interfaces = m_settings.interfaces](const Encoding::AppManifest& _manifest)
      { return ViewOf(_manifest, interfaces); }, KnownInterfaces(m_settings.interfaces), m_epochKeys);
  }
  else
  {
    _serving.app.emplace(_serving.binding.app, _serving.binding.component, KnownInterfaces(m_settings.interfaces), m_epochKeys);
  }
  // Before the app is asked about, which may end the serving.
  Launch(_serving);
  ContinueApp(_serving);
}

std::uint64_t RuntimeCore::NextInstanceNumber() noexcept
{
  m_lastInstance = m_lastInstance < Encoding::INSTANCE_NUMBER_MAX ? m_lastInstance + 1 : 1;
  return m_lastInstance;
}

void RuntimeCore::Launch(Serving& _serving) noexcept
{
  _serving.instance = NextInstanceNumber();
  m_instances[_serving.instance] = _serving.id;
  AskFor(_serving, Neighbor::Launcher, Encoding::WriteLauncherCall(Encoding::LaunchInstance{.instance = _serving.instance}), What::Launch);
}

// ── The app, and what its links lead to ──

void RuntimeCore::ContinueApp(Serving& _serving) noexcept
{
  if (!_serving.app)
  {
    return;
  }
  if (const auto ask = _serving.app->Next())
  {
    if (const auto* store = std::get_if<Encoding::RuntimeToStore>(&*ask))
    {
      AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(*store), What::App);
    }
    else if (const auto* broker = std::get_if<Encoding::RuntimeToBroker>(&*ask))
    {
      AskFor(_serving, Neighbor::Broker, Encoding::WriteRuntimeToBroker(*broker), What::App);
    }
    return;
  }
  if (const std::optional<AppRefusal>& refusal = _serving.app->Refusal())
  {
    FinishNone(_serving, refusal->outcome, DetailNumber(refusal->detail));
    return;
  }
  if (const LoadedApp* const app = _serving.app->Loaded())
  {
    if (_serving.view && !_serving.view->isNode)
    {
      HandToView(_serving);
      return;
    }
    if (_serving.view)
    {
      // A node has no right to an object by itself, and needs what it was given. Any other device would only lose by it: a
      // token can allow less than the device may.
      AskFor(_serving, Neighbor::Broker, Encoding::WriteRuntimeToBroker(Encoding::FindCapabilities{.holder = _serving.call.caller}),
             What::Capabilities);
      return;
    }
    ListTargets(_serving, *app);
    ReadNextTarget(_serving);
  }
}

void RuntimeCore::ListTargets(Serving& _serving, const LoadedApp& _app) noexcept
{
  const auto add = [&_serving](const Crypto::Hash256& _object)
  {
    if (!std::ranges::contains(_serving.targets, _object))
    {
      _serving.targets.push_back(_object);
    }
  };
  if (_serving.program)
  {
    // What it watches counts as well as what it calls, since both have to be of one task (AGENTS.md R23).
    for (const Encoding::ProgramImport& import : _serving.program->imports)
    {
      if (const auto* object = std::get_if<Encoding::ActiveObjectImport>(&import))
      {
        add(object->capability.object);
      }
      else if (const auto* watch = std::get_if<Encoding::WatchImport>(&import))
      {
        add(watch->object);
      }
    }
    return;
  }
  // Only what an import can lead to is looked at, and most components have no such import.
  bool hasRemote = false;
  for (const std::uint32_t member : _app.members)
  {
    hasRemote = hasRemote || std::ranges::any_of(_app.manifest.components[member].interfaces,
                                                 [this](const PCode::InterfaceShape& _entry)
                                                 {
                                                   return _entry.role == PCode::InterfaceRole::Imported &&
                                                          _entry.linkKind == PCode::LinkKind::Splittable &&
                                                          _entry.hash != m_settings.interfaces.watch &&
                                                          _entry.hash != m_settings.interfaces.view;
                                                 });
  }
  if (!hasRemote)
  {
    return;
  }
  for (const Encoding::GrantedCapability& granted : _serving.granted)
  {
    if ((granted.rights & Encoding::RIGHT_INVOKE) != 0 && granted.capability.object != _serving.object)
    {
      add(granted.capability.object);
    }
  }
}

void RuntimeCore::ReadNextTarget(Serving& _serving) noexcept
{
  if (_serving.nextTarget < _serving.targets.size())
  {
    AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(Encoding::ReadObject{.object = _serving.targets[_serving.nextTarget]}),
           What::Target);
    return;
  }
  StartInstanceIfReady(_serving);
}

bool RuntimeCore::LeadsTo(const Serving& _serving, const LoadedApp& _app, const Encoding::AppLink* _link, const Crypto::Hash256& _object,
                          const Crypto::Hash256& _interfaceHash) noexcept
{
  const auto found = _serving.targetBindings.find(_object);
  if (found == _serving.targetBindings.end() || found->second.exportedInterface != _interfaceHash)
  {
    return false;
  }
  if (_link == nullptr)
  {
    return true; // out of the app, to whatever it was handed that has the interface
  }
  const std::vector<Encoding::ComponentBuild>& builds = _app.manifest.components[_link->exporter].builds;
  return found->second.app == _serving.binding.app &&
         std::ranges::contains(builds, found->second.component, &Encoding::ComponentBuild::component);
}

std::expected<RuntimeCore::Binding, PCode::Detail> RuntimeCore::BindProgramImport(const Serving& _serving, const LoadedApp& _app,
                                                                                  std::uint32_t _component,
                                                                                  const PCode::InterfaceShape& _import,
                                                                                  const Encoding::ProgramImport& _handed) const noexcept
{
  // The record says what each import is. Whether it fits is checked here.
  if (std::holds_alternative<Encoding::ConsoleImport>(_handed) && _import.hash == m_settings.interfaces.console)
  {
    return ConsoleBinding{};
  }
  if (const auto* watch = std::get_if<Encoding::WatchImport>(&_handed);
      watch != nullptr && _import.hash == m_settings.interfaces.watch && _import.linkKind == PCode::LinkKind::Splittable)
  {
    return WatchBinding{.object = watch->object, .version = 0, .changeCount = 0, .isNotYetSynced = false, .pendingCount = 0};
  }
  const auto* object = std::get_if<Encoding::ActiveObjectImport>(&_handed);
  if (object == nullptr || _import.hash != object->interfaceHash || _import.linkKind != PCode::LinkKind::Splittable)
  {
    return std::unexpected(PCode::Detail::WrongInterface);
  }
  if (!LeadsTo(_serving, _app, FindLink(_app.manifest, _component, _import.hash), object->capability.object, _import.hash))
  {
    return std::unexpected(PCode::Detail::LinkMismatch);
  }
  return RemoteBinding{.capability = object->capability, .interfaceHash = _import.hash, .operations = _import.operations};
}

std::expected<RuntimeCore::Binding, PCode::Detail> RuntimeCore::BindImport(const Serving& _serving, const LoadedApp& _app,
                                                                           std::uint32_t _component, const PCode::InterfaceShape& _import,
                                                                           std::size_t& _nextGranted) const noexcept
{
  const Encoding::AppLink* const link = FindLink(_app.manifest, _component, _import.hash);
  if (link == nullptr && _import.hash == m_settings.interfaces.console)
  {
    return ConsoleBinding{};
  }
  if (link == nullptr && _import.hash == m_settings.interfaces.counter &&
      std::holds_alternative<Encoding::MergeMode>(_serving.creation.mode))
  {
    return CounterBinding{};
  }
  // What is served on an object that one device decides, here and below, writes the whole value as each version. The
  // rule for whose old versions may be dropped rests on that (Encoding/Change.h, MayEachVersionBeWhole; ADR-130): whoever
  // adds an interface that writes such an object in another way changes that rule first.
  if (link == nullptr && _import.hash == m_settings.interfaces.value &&
      std::holds_alternative<Encoding::DecidedByOneDevice>(_serving.creation.mode))
  {
    return ValueBinding{};
  }
  if (link == nullptr && _import.hash == m_settings.interfaces.content &&
      std::holds_alternative<Encoding::DecidedByOneDevice>(_serving.creation.mode))
  {
    return ContentBinding{};
  }
  if (link == nullptr && _import.hash == m_settings.interfaces.keeper)
  {
    return KeeperBinding{};
  }
  // A watch and a view are only for a program the installation starts.
  if (_import.linkKind != PCode::LinkKind::Splittable || _import.hash == m_settings.interfaces.watch ||
      _import.hash == m_settings.interfaces.view)
  {
    return std::unexpected(PCode::Detail::WrongInterface);
  }
  // The next thing the object was delegated that it may call and that the link can lead to, in the order the broker holds
  // them. Where two imports ask for the same interface, the second gets the next one.
  for (; _nextGranted < _serving.granted.size(); ++_nextGranted)
  {
    const Encoding::GrantedCapability& granted = _serving.granted[_nextGranted];
    if ((granted.rights & Encoding::RIGHT_INVOKE) != 0 && granted.capability.object != _serving.object &&
        LeadsTo(_serving, _app, link, granted.capability.object, _import.hash))
    {
      ++_nextGranted;
      return RemoteBinding{.capability = granted.capability, .interfaceHash = _import.hash, .operations = _import.operations};
    }
  }
  return std::unexpected(link != nullptr ? PCode::Detail::LinkMismatch : PCode::Detail::WrongInterface);
}

PCode::Detail RuntimeCore::FindExport(Serving& _serving, const Encoding::AppComponent& _entry) noexcept
{
  const Crypto::Hash256 wanted = _serving.program ? m_settings.interfaces.program
                                                  : (_serving.delivered ? m_settings.interfaces.kept : _serving.binding.exportedInterface);
  const auto exported = FindInterface(_entry, PCode::InterfaceRole::Exported, wanted);
  if (!exported)
  {
    return PCode::Detail::WrongInterface;
  }
  const std::vector<PCode::OperationKind>& operations = _entry.interfaces[*exported].operations;
  // A call that says it is a read enters no operation that may write (AGENTS.md R22).
  if (!_serving.program && (_serving.call.operation >= operations.size() ||
                            (!_serving.intent && operations[_serving.call.operation] != PCode::OperationKind::Read)))
  {
    return PCode::Detail::WrongInterface;
  }
  _serving.exportIndex = *exported;
  return PCode::Detail::None;
}

PCode::Detail RuntimeCore::BindInstance(Serving& _serving, const LoadedApp& _app, Encoding::StartInstance& _outStart) noexcept
{
  if (const PCode::Detail detail = FindExport(_serving, _app.manifest.components[_app.members.front()]); detail != PCode::Detail::None)
  {
    return detail;
  }
  const std::vector<std::uint32_t>& group = _app.members;
  std::map<Crypto::Hash256, std::size_t> nextGranted; // for each interface, where to look on among what was granted
  std::size_t nextHanded = 0;
  for (std::size_t index = 0; index < group.size(); ++index)
  {
    const std::uint32_t component = group[index];
    const Encoding::AppComponent& described = _app.manifest.components[component];
    const Encoding::ComponentBuild* const build = BuildToRun(described);
    if (build == nullptr)
    {
      return PCode::Detail::NotPublished; // loading saw to it that there is one
    }
    const PCode::ComponentShape shape = ShapeOf(described, *build);
    Encoding::InstanceMember member;
    for (const PCode::InterfaceShape& entry : shape.interfaces)
    {
      if (entry.role != PCode::InterfaceRole::Imported)
      {
        continue;
      }
      const Encoding::AppLink* const link = FindLink(_app.manifest, component, entry.hash);
      if (link != nullptr && link->kind == PCode::LinkKind::Fused)
      {
        // Both are there: the group holds whatever a fused link leads to, and the links were checked.
        const auto place = static_cast<std::uint32_t>(std::ranges::find(group, link->exporter) - group.begin());
        const auto exported = FindInterface(_app.manifest.components[link->exporter], PCode::InterfaceRole::Exported, entry.hash);
        if (!exported)
        {
          return PCode::Detail::LinkMismatch;
        }
        member.imports.emplace_back(Encoding::MemberImport{.memberIndex = place, .interfaceIndex = *exported});
        continue;
      }
      std::expected<Binding, PCode::Detail> binding = std::unexpected(PCode::Detail::WrongInterface);
      if (!_serving.program)
      {
        binding = BindImport(_serving, _app, component, entry, nextGranted[entry.hash]);
      }
      else if (_serving.view && link == nullptr && entry.hash == m_settings.interfaces.view)
      {
        binding = ViewBinding{.events = _serving.eventsBefore};
      }
      else if (nextHanded < _serving.program->imports.size())
      {
        binding = BindProgramImport(_serving, _app, component, entry, _serving.program->imports[nextHanded++]);
      }
      if (!binding)
      {
        return binding.error();
      }
      _serving.handles.push_back(std::move(*binding));
      member.imports.emplace_back(Encoding::ProvidedImport{.providedIndex = static_cast<std::uint32_t>(_outStart.provided.size()),
                                                           .handle = _serving.handles.size()});
      _outStart.provided.push_back({.interfaceHash = entry.hash, .messageBytesMax = MESSAGE_BYTES_MAX});
    }
    member.component = _app.files[index];
    // Every component has a memory of its own, and frame slots of its own that the instance holds to one ceiling.
    _outStart.memoryBytesMax = shape.memoryBytes > std::numeric_limits<std::uint64_t>::max() - _outStart.memoryBytesMax
                                 ? std::numeric_limits<std::uint64_t>::max()
                                 : _outStart.memoryBytesMax + shape.memoryBytes;
    _outStart.frameSlotCountMax = std::max(_outStart.frameSlotCountMax, shape.frameSlotCount);
    member.shape = shape;
    _outStart.members.push_back(std::move(member));
  }
  // A record that hands more than the program asks for was made for another program.
  return _serving.program && nextHanded != _serving.program->imports.size() ? PCode::Detail::WrongInterface : PCode::Detail::None;
}

void RuntimeCore::StartInstanceIfReady(Serving& _serving) noexcept
{
  const LoadedApp* const app = _serving.app ? _serving.app->Loaded() : nullptr;
  if (_serving.stage != Stage::Preparing || !_serving.isLaunched || !_serving.hasChannel || app == nullptr ||
      (_serving.view && !_serving.isHanded) || _serving.nextTarget < _serving.targets.size())
  {
    return;
  }
  Encoding::StartInstance start;
  if (const PCode::Detail detail = BindInstance(_serving, *app, start); detail != PCode::Detail::None)
  {
    FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(detail));
    return;
  }
  m_manifests.Keep(_serving.binding.app, app->manifest, m_now.monotonicNanoseconds); // what it calls next may be of the same app
  _serving.app.reset(); // the files are on their way, and nothing else is read of them
  _serving.stage = Stage::Starting;
  AskFor(_serving, Neighbor::Instance, Encoding::WriteRuntimeToInstance(start), What::InstanceStart);
}

void RuntimeCore::Enter(Serving& _serving) noexcept
{
  _serving.stage = Stage::Entered;
  AskFor(_serving, Neighbor::Instance,
         Encoding::WriteRuntimeToInstance(Encoding::EnterInstance{.memberIndex = 0,
                                                                  .interfaceIndex = _serving.exportIndex,
                                                                  .operation = _serving.call.operation,
                                                                  .handles = {},
                                                                  .values = _serving.call.values}),
         What::Enter);
}

void RuntimeCore::Stopped(Serving& _serving, bool _isFault) noexcept
{
  if (_serving.stage == Stage::Sealing || _serving.stage == Stage::Committing)
  {
    // The operation returned before the instance went: what it did stands.
    return;
  }
  if (_serving.stage != Stage::Starting && _serving.stage != Stage::Entered)
  {
    FinishNone(_serving, PCode::Outcome::Busy);
    return;
  }
  // Every write the instance made went through here, so the runtime answers for it (Design/Components.md,
  // "Components and links"): nothing happened if it had sent no write, and otherwise nobody knows.
  Finish(_serving, {.outcome = _serving.hasSentWrite ? PCode::Outcome::NeedsChecking : PCode::Outcome::NotCommitted,
                    .detail = _isFault ? DetailNumber(PCode::Detail::Faulted) : 0,
                    .isWorkOwed = false,
                    .values = {}});
}

void RuntimeCore::OnEntered(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept
{
  const auto answer = Encoding::ReadRuntimeToInstanceAnswer(_record);
  if (_end || !answer)
  {
    Stopped(_serving, true);
    return;
  }
  const auto entered = DoneResultsOf<Encoding::InstanceEntered>(answer);
  if (entered == std::nullopt)
  {
    // The instance did not enter the operation.
    FinishNone(_serving, PCode::EffectOf(answer->outcome) == PCode::Effect::None ? answer->outcome : PCode::Outcome::NotCommitted,
               answer->detail);
    return;
  }
  if (const auto* faulted = std::get_if<Encoding::InstanceFaulted>(&entered->end))
  {
    m_outputs.emplace_back(ConsoleText{"instance " + std::to_string(_serving.instance) + " faulted: kind " + std::to_string(faulted->kind) +
                                       ", function " + std::to_string(faulted->functionNumber) + ", instruction " +
                                       std::to_string(faulted->instructionIndex)});
    Stopped(_serving, true);
    return;
  }
  const auto* returned = std::get_if<Encoding::OperationReturned>(&entered->end);
  if (returned == nullptr)
  {
    Stopped(_serving, false);
    return;
  }
  if (returned->values.size() > Encoding::REMOTE_VALUES_BYTES_MAX || !returned->handles.empty())
  {
    // A result that breaks the interface: *rejected* only where that promise holds (ADR-046).
    Finish(_serving, {.outcome = _serving.hasSentWrite ? PCode::Outcome::NeedsChecking : PCode::Outcome::Rejected,
                      .detail = DetailNumber(PCode::Detail::ResultTooLarge),
                      .isWorkOwed = false,
                      .values = {}});
    return;
  }
  if (PCode::EffectOf(returned->outcome) != PCode::Effect::Done)
  {
    // The component gave up, or does not know. Nothing it staged is committed, and no intent is kept.
    Finish(_serving, {.outcome = returned->outcome, .detail = returned->detail, .isWorkOwed = false, .values = {}});
    return;
  }
  const bool isWorkOwed = !_serving.stagedKept.empty();
  _serving.answer = {.outcome = isWorkOwed ? PCode::Outcome::Done : returned->outcome,
                     .detail = returned->detail,
                     .isWorkOwed = isWorkOwed,
                     .values = returned->values};
  Commit(_serving);
}

void RuntimeCore::Commit(Serving& _serving) noexcept
{
  FlushConsole(_serving);
  if (HasStaged(_serving))
  {
    Seal(_serving);
    return;
  }
  if (!_serving.intent || (!_serving.hasRecord && _serving.stagedKept.empty() && !_serving.delivered && !_serving.program))
  {
    // Nothing of the runtime's rests on this call: served again, it does the same again and changes nothing.
    Finish(_serving, std::move(_serving.answer));
    return;
  }
  // No version of the object carries the answer, so the activation's own record does, with what it kept.
  _serving.stage = Stage::Committing;
  Encoding::CommitKeptValues commit;
  _serving.record.answer = _serving.answer;
  commit.set.push_back(
    {.name = ActivationRecordName(*_serving.intent), .bytes = SealedRecord(ActivationRecordName(*_serving.intent), _serving.record)});
  for (const KeptIntentRecord& kept : _serving.stagedKept)
  {
    commit.set.push_back({.name = KeptIntentName(kept.intent), .bytes = SealedRecord(KeptIntentName(kept.intent), kept)});
  }
  std::ranges::sort(commit.set, {}, &Encoding::KeptValue::name);
  if (_serving.delivered)
  {
    commit.forget.push_back(*_serving.delivered);
  }
  AskFor(_serving, Neighbor::Store, Encoding::WriteRuntimeToStore(commit), What::CommitKept);
}

bool RuntimeCore::HasStaged(const Serving& _serving) noexcept
{
  return _serving.stagedAdd || _serving.stagedValue || _serving.isContentChanged;
}

void RuntimeCore::Seal(Serving& _serving) noexcept
{
  // The broker says which epoch the object is written under now, and starts one where the last one ended (ADR-072).
  _serving.stage = Stage::Sealing;
  AskFor(_serving, Neighbor::Broker, Encoding::WriteRuntimeToBroker(Encoding::FindEpoch{.object = _serving.object, .epoch = std::nullopt}),
         What::Epoch);
}

void RuntimeCore::SealWhole(Serving& _serving) noexcept
{
  std::vector<std::uint8_t> content;
  if (_serving.stagedAdd)
  {
    AppendU64(content, static_cast<std::uint64_t>(*_serving.stagedAdd));
  }
  else if (_serving.stagedValue)
  {
    content = *_serving.stagedValue;
  }
  const EpochKey* const key = m_epochKeys.Find(_serving.epoch.epoch);
  auto chunk = key != nullptr ? SealContent(*key, _serving.epoch.epoch, _serving.epoch.writer, content) : std::nullopt;
  if (!chunk)
  {
    FailToSeal(_serving);
    return;
  }
  AskFor(_serving, Neighbor::Store,
         Encoding::WriteRuntimeToStore(Encoding::KeepChunk{.object = _serving.object, .chunk = std::move(*chunk)}), What::KeepChunk);
}

void RuntimeCore::FailToSeal(Serving& _serving) noexcept
{
  Finish(_serving, {.outcome = _serving.hasSentWrite ? PCode::Outcome::NeedsChecking : PCode::Outcome::NotCommitted,
                    .detail = 0,
                    .isWorkOwed = false,
                    .values = {}});
}

void RuntimeCore::CommitVersion(Serving& _serving, std::vector<Encoding::ManifestChunk> _chunks, std::uint32_t _contentVersion) noexcept
{
  _serving.stage = Stage::Committing;
  Encoding::CommitVersion commit;
  commit.object = _serving.object;
  commit.follows = _serving.record.startHeads;
  commit.intent = _serving.intent;
  commit.objectType = _serving.creation.objectType;
  commit.contentVersion = _contentVersion;
  commit.chunks = std::move(_chunks);
  if (_serving.intent)
  {
    commit.served = Encoding::ServedIntent{.intent = *_serving.intent,
                                           .caller = _serving.call.caller,
                                           .fingerprint = _serving.call.fingerprint,
                                           .endsAtNanoseconds = _serving.endsAtNanoseconds,
                                           .reply = SealedReply(*_serving.intent, _serving.answer)};
  }
  for (const KeptIntentRecord& kept : _serving.stagedKept)
  {
    commit.kept.push_back({.name = KeptIntentName(kept.intent), .bytes = SealedRecord(KeptIntentName(kept.intent), kept)});
  }
  if (_serving.delivered)
  {
    if (const auto found = m_kept.find(*_serving.delivered); found != m_kept.end())
    {
      KeptIntentRecord delivered = found->second.record;
      delivered.state = KeptState::Delivered;
      commit.kept.push_back({.name = *_serving.delivered, .bytes = SealedRecord(*_serving.delivered, delivered)});
    }
  }
  std::ranges::sort(commit.kept, {}, &Encoding::KeptValue::name);
  AskFor(_serving, Neighbor::Broker, Encoding::WriteRuntimeToBroker(commit), What::Commit);
}

void RuntimeCore::OnCommitted(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept
{
  if (HasStaged(_serving) && !std::ranges::contains(m_writtenObjects, _serving.object))
  {
    m_writtenObjects.push_back(_serving.object);
  }
  // What became of a commit that got no answer is not known here. The caller asks again under the same intent, and is
  // then answered from the record or served from the same start.
  const StoredAnswer unknown{.outcome = PCode::Outcome::TimedOut, .detail = 0, .isWorkOwed = false, .values = {}};
  if (_end)
  {
    if (IsNotSent(PCode::Outcome::Done, _end) && !_serving.hasSentWrite)
    {
      FinishNone(_serving, PCode::Outcome::NotCommitted);
      return;
    }
    Finish(_serving, unknown);
    return;
  }
  bool isDone = false;
  PCode::Outcome outcome = PCode::Outcome::TimedOut;
  std::uint32_t detail = 0;
  if (HasStaged(_serving))
  {
    const auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    const auto committed = ResultsOf<Encoding::VersionCommitted>(answer);
    if (committed != std::nullopt && committed->refusal.knownIntent && _serving.intent &&
        committed->refusal.knownIntent->intent == *_serving.intent)
    {
      // The same intent was committed meanwhile: its answer is the answer.
      AnswerFromStored(_serving, committed->refusal.knownIntent->reply, committed->refusal.knownIntent->fingerprint);
      return;
    }
    if (answer && answer->outcome == PCode::Outcome::Rejected &&
        answer->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::EpochEnded) && !_serving.hasSealedAgain)
    {
      // The epoch ended between the sealing and the commit: a reader was removed, or the broker began again. Nothing
      // was committed, and the same content is sealed once more under the epoch that counts now.
      _serving.hasSealedAgain = true;
      Seal(_serving);
      return;
    }
    if (answer && answer->outcome == PCode::Outcome::Rejected &&
        answer->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::ChunkMissing) && _serving.isContentChanged &&
        !_serving.hasFetched && _serving.content)
    {
      // A cache device drops content that was not used of late (ADR-117), and nobody read the pieces beside the edit.
      _serving.hasFetched = true;
      _serving.stage = Stage::Sealing;
      _serving.toFetch = _serving.content->Chunks();
      FetchPieces(_serving);
      return;
    }
    isDone = answer && answer->outcome == PCode::Outcome::Done && committed != std::nullopt && committed->change.has_value();
    outcome = answer ? answer->outcome : outcome;
    detail = answer ? answer->detail : 0;
  }
  else
  {
    const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
    isDone = DoneResultsOf<Encoding::KeptValuesCommitted>(answer).has_value();
    outcome = answer ? answer->outcome : outcome;
    detail = answer ? answer->detail : 0;
  }
  if (!isDone && (!IsCertain(outcome) || outcome == PCode::Outcome::Done))
  {
    LeaveUnsettled(_serving);
  }
  if (isDone)
  {
    if (_serving.intent)
    {
      m_unsettled.erase(*_serving.intent);
    }
    for (const KeptIntentRecord& kept : _serving.stagedKept)
    {
      TakeKept(kept);
    }
    Finish(_serving, std::move(_serving.answer));
    return;
  }
  if (PCode::EffectOf(outcome) != PCode::Effect::None || outcome == PCode::Outcome::Done)
  {
    Finish(_serving, unknown);
    return;
  }
  if (_serving.hasSentWrite)
  {
    // The object's own write did not happen, and a write it sent on may have. *Conflict* or *not committed* would say
    // that nothing happened, and the caller would be right to start again under a new intent (ADR-060).
    Finish(_serving, {.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .isWorkOwed = false, .values = {}});
    return;
  }
  FinishNone(_serving, outcome == PCode::Outcome::Conflict ? outcome : PCode::Outcome::NotCommitted, DetailForApp(detail));
}

void RuntimeCore::AnswerFromStored(Serving& _serving, std::span<const std::uint8_t> _reply, const Crypto::Hash256& _fingerprint) noexcept
{
  if (_fingerprint != _serving.call.fingerprint)
  {
    FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::RetryDiffers));
    return;
  }
  // Another device's runtime sealed its answers under a key this one does not have (ADR-073).
  const auto opened = m_keeping && _serving.intent ? m_keeping->OpenReply(*_serving.intent, _reply) : std::nullopt;
  auto stored = ReadStoredAnswer(opened ? std::span<const std::uint8_t>{*opened} : std::span<const std::uint8_t>{});
  if (!opened || !stored)
  {
    // The intent was carried out, and what was answered can't be read back.
    Finish(_serving, {.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .isWorkOwed = false, .values = {}});
    return;
  }
  Finish(_serving, std::move(*stored));
}

void RuntimeCore::FinishNone(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  Finish(_serving, {.outcome = _outcome, .detail = _detail, .isWorkOwed = false, .values = {}});
}

void RuntimeCore::Finish(Serving& _serving, StoredAnswer _answer) noexcept
{
  FlushConsole(_serving);
  const std::uint64_t id = _serving.id;
  const Crypto::Hash256 object = _serving.object;
  const bool isDone = PCode::EffectOf(_answer.outcome) == PCode::Effect::Done;
  if (_serving.brokerCall)
  {
    Encoding::BrokerToRuntimeAnswer answer{.outcome = _answer.outcome, .detail = _answer.detail, .results = std::nullopt};
    if (isDone)
    {
      answer.results = Encoding::CallServed{.isWorkOwed = _answer.isWorkOwed, .handles = {}, .values = std::move(_answer.values)};
    }
    m_outputs.emplace_back(OutgoingAnswer{.to = Neighbor::Broker,
                                          .instance = 0,
                                          .call = *_serving.brokerCall,
                                          .record = OrEmpty(Encoding::WriteBrokerToRuntimeAnswer(answer))});
  }
  if (_serving.instance != 0)
  {
    m_instances.erase(_serving.instance);
    m_outputs.emplace_back(InstanceDropped{_serving.instance});
    if (!_serving.hasInstanceEnded)
    {
      Ask(Neighbor::Launcher, 0, Encoding::WriteLauncherCall(Encoding::EndInstance{.instance = _serving.instance}), Ipc::NO_DEADLINE,
          {.what = What::Ignored, .serving = 0, .kept = {}});
    }
  }
  const std::optional<Crypto::Hash256> delivered = _serving.delivered;
  const bool isProgram = _serving.program.has_value();
  if (isProgram)
  {
    // Nobody called it, so the console is told how it ended (Design/ActiveObjects.md, "What the first stage is made of").
    const std::string name = _serving.view ? "the view of an app" : "program " + std::to_string(_serving.programNumber);
    if (isDone && _answer.values.size() >= 4)
    {
      m_outputs.emplace_back(
        ConsoleText{name + " ended with status " + std::to_string(static_cast<std::int32_t>(U32At(_answer.values, 0)))});
    }
    else
    {
      m_outputs.emplace_back(ConsoleText{name + " did not run to its end: outcome " +
                                         std::to_string(static_cast<std::uint32_t>(_answer.outcome)) + ", detail " +
                                         std::to_string(_answer.detail)});
    }
  }
  if (id == m_openView)
  {
    m_openView = 0;
    m_outputs.emplace_back(ViewEnded{.app = _serving.binding.app, .outcome = _answer.outcome, .detail = _answer.detail});
  }
  const bool isPlain = !isProgram && _serving.programNumber == 0;
  LeaveUnsettledWhatIsOut(_serving);
  std::erase_if(m_waiting, [id](const auto& _entry) { return _entry.second.serving == id; });
  m_servings.erase(id);
  if (!isPlain)
  {
    return; // a program waits in no object's queue
  }
  // A program that watches this object reads its state again: a write made here is not told of by the store.
  WakeWatchers(object);

  if (delivered)
  {
    if (const auto found = m_kept.find(*delivered); found != m_kept.end())
    {
      if (isDone || _answer.outcome == PCode::Outcome::Rejected)
      {
        // The object has been told, or has nothing that could be told. The record has done its work.
        m_kept.erase(found);
        Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::CommitKeptValues{.set = {}, .forget = {*delivered}}),
            Ipc::NO_DEADLINE, {.what = What::Ignored, .serving = 0, .kept = {}});
      }
      else
      {
        found->second.isBusy = false;
        found->second.retryAtNanoseconds = After(m_now.monotonicNanoseconds, m_settings.awaitNanoseconds);
      }
    }
  }

  ObjectQueue& queue = m_objects[object];
  if (queue.active != id)
  {
    std::erase(queue.waiting, id);
    return;
  }
  queue.active.reset();
  while (!queue.active && !queue.waiting.empty())
  {
    const std::uint64_t next = queue.waiting.front();
    queue.waiting.pop_front();
    if (Serving* serving = ServingOf(next))
    {
      queue.active = next;
      Begin(*serving);
    }
  }
  if (!queue.active && queue.waiting.empty())
  {
    m_objects.erase(object);
  }
}

void RuntimeCore::HandleServing(Serving& _serving, What _what, std::span<const std::uint8_t> _record,
                                std::optional<Ipc::CallEnd> _end) noexcept
{
  switch (_what)
  {
  case What::ServedIntent:
  case What::ActivationRecord:
  {
    const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
    const auto served = DoneResultsOf<Encoding::ServedIntentRead>(answer);
    const auto kept = DoneResultsOf<Encoding::KeptValueRead>(answer);
    bool isRead = false;
    if (_what == What::ServedIntent && served != std::nullopt)
    {
      _serving.served = served->served;
      isRead = true;
    }
    else if (_what == What::ActivationRecord && kept != std::nullopt)
    {
      isRead = true;
      if (kept->bytes)
      {
        auto record = _serving.intent ? OpenedRecord(ActivationRecordName(*_serving.intent), *kept->bytes) : std::nullopt;
        ActivationRecord* const activation = record ? std::get_if<ActivationRecord>(&*record) : nullptr;
        isRead = activation != nullptr && _serving.intent && activation->intent == *_serving.intent;
        if (isRead)
        {
          _serving.record = std::move(*activation);
          _serving.hasRecord = true;
        }
      }
    }
    if (!isRead)
    {
      // Whether the intent was served before is not known, so it is not started. This attempt did nothing.
      FinishNone(_serving, PCode::Outcome::Busy);
    }
    else if (_serving.waitingCount == 0)
    {
      JudgeRecords(_serving);
    }
    return;
  }
  case What::Object:
  {
    const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
    const auto read = DoneResultsOf<Encoding::ObjectRead>(answer);
    const auto created = read != std::nullopt ? ReadCreation(_serving.object, read->creation) : std::nullopt;
    if (created == std::nullopt || !created->binding)
    {
      const bool isNone = answer && answer->outcome != PCode::Outcome::Done && PCode::EffectOf(answer->outcome) == PCode::Effect::None;
      FinishNone(_serving, _end || !answer ? PCode::Outcome::Busy : (isNone ? answer->outcome : PCode::Outcome::Rejected),
                 created != std::nullopt ? DetailNumber(PCode::Detail::WrongInterface) : 0);
      return;
    }
    _serving.creation = *created;
    _serving.binding = *created->binding;
    if (!_serving.hasRecord && read)
    {
      _serving.record.startHeads = read->heads;
      _serving.record.startChangeCount = read->changeCount;
    }
    break;
  }
  case What::Capabilities:
  {
    const auto found = DoneResultsOf<Encoding::CapabilitiesFound>(Encoding::ReadRuntimeToBrokerAnswer(_record));
    if (found == std::nullopt)
    {
      FinishNone(_serving, PCode::Outcome::Busy);
      return;
    }
    _serving.granted = found->capabilities;
    if (_serving.view)
    {
      HandToView(_serving);
      return;
    }
    break;
  }
  case What::App:
    if (_serving.app)
    {
      if (_end)
      {
        _serving.app->TakeEnd();
      }
      else
      {
        _serving.app->Take(_record);
      }
      ContinueApp(_serving);
    }
    return;
  case What::Target:
  {
    const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
    if (_end || !answer)
    {
      FinishNone(_serving, PCode::Outcome::Busy);
      return;
    }
    // One the store does not have is one no link can lead to.
    const auto read = DoneResultsOf<Encoding::ObjectRead>(answer);
    const Crypto::Hash256& target = _serving.targets[_serving.nextTarget];
    const auto created = read != std::nullopt ? ReadCreation(target, read->creation) : std::nullopt;
    if (_serving.program)
    {
      // An instance is handed objects of one task only (AGENTS.md R23). A program runs as no object, whose creation would
      // say its task, so what it was handed says it, and the broker is told with every call (ADR-088, ADR-090).
      if (created == std::nullopt)
      {
        m_outputs.emplace_back(ConsoleText{"a program was handed an object that is not here, and is not started"});
        FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::LinkMismatch));
        return;
      }
      if (_serving.hasTarget && _serving.task != created->owningTask)
      {
        m_outputs.emplace_back(ConsoleText{"a program was handed objects of more than one task, and is not started"});
        FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::LinkMismatch));
        return;
      }
      _serving.hasTarget = true;
      _serving.task = created->owningTask;
    }
    if (created != std::nullopt && created->binding)
    {
      _serving.targetBindings.insert_or_assign(target, *created->binding);
    }
    ++_serving.nextTarget;
    ReadNextTarget(_serving);
    return;
  }
  case What::Launch:
  {
    const auto answer = Encoding::ReadLauncherAnswer(_record);
    if (answer && *answer == Encoding::LauncherAnswer::NumberInUse)
    {
      m_instances.erase(_serving.instance);
      Launch(_serving);
      return;
    }
    if (_end || !answer || *answer != Encoding::LauncherAnswer::Done)
    {
      // No instance was started, so there is none to end.
      _serving.hasInstanceEnded = true;
      FinishNone(_serving, PCode::Outcome::Busy);
      return;
    }
    _serving.isLaunched = true;
    StartInstanceIfReady(_serving);
    return;
  }
  case What::InstanceStart:
    if (const auto started = Encoding::ReadRuntimeToInstanceAnswer(_record); !DoneResultsOf<Encoding::InstanceStarted>(started))
    {
      if (started && started->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::ShapeDiffers))
      {
        // The manifest says something of a component that is not so. Nothing of the app ran.
        FinishNone(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::LinkMismatch));
        return;
      }
      FinishNone(_serving, PCode::Outcome::NotCommitted, DetailNumber(PCode::Detail::Faulted));
      return;
    }
    Enter(_serving);
    return;
  case What::Enter:
    OnEntered(_serving, _record, _end);
    return;
  case What::Changes:
  case What::Judge:
  case What::Chunk:
  case What::ReadEpoch:
    if (_serving.reading && _serving.callOut)
    {
      ContentReading& reading = *_serving.reading;
      bool isRead = false;
      if (_what == What::Changes)
      {
        if (const auto changes = DoneResultsOf<Encoding::ChangesRead>(Encoding::ReadRuntimeToStoreAnswer(_record)))
        {
          isRead = true;
          const std::uint64_t left = reading.endChange - reading.nextChange;
          reading.versions.assign(changes->versions.begin(),
                                  changes->versions.begin() +
                                    static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(left, changes->versions.size())));
          reading.nextChange += reading.versions.size();
          reading.isLast = changes->isLast || reading.versions.empty() || reading.nextChange >= reading.endChange;
        }
      }
      else if (_what == What::Judge)
      {
        const auto judged = DoneResultsOf<Encoding::ChangesJudged>(Encoding::ReadRuntimeToBrokerAnswer(_record));
        if (judged != std::nullopt && judged->verdicts.size() == reading.versions.size())
        {
          isRead = true;
          const bool isDecided = std::holds_alternative<Encoding::DecidedByOneDevice>(_serving.creation.mode);
          for (std::size_t index = 0; index < reading.versions.size(); ++index)
          {
            const auto manifest = Encoding::ReadManifest(reading.versions[index].manifest);
            // Only what the broker admits counts, and only content this build wrote is read.
            const bool isWhole = manifest && manifest->contentVersion == CONTENT_VERSION && manifest->chunks.size() == 1;
            const bool isLarge = isDecided && manifest && manifest->contentVersion == LARGE_CONTENT_VERSION && !manifest->chunks.empty();
            if (judged->verdicts[index] != Encoding::ChangeVerdict::Admitted || (!isWhole && !isLarge))
            {
              continue;
            }
            if (isDecided)
            {
              reading.chunks.clear();
              reading.nextChunk = 0;
              reading.base.isLarge = isLarge;
              reading.pieces.assign(manifest->chunks.begin() + 1, manifest->chunks.end());
            }
            reading.chunks.push_back(manifest->chunks.front());
          }
          reading.versions.clear();
        }
      }
      else if (_what == What::ReadEpoch)
      {
        // The broker opens this device's wrap of the key, or asks a home device for one (ADR-072).
        auto brokerAnswer = Encoding::ReadRuntimeToBrokerAnswer(_record);
        auto* const epoch = brokerAnswer && brokerAnswer->outcome == PCode::Outcome::Done && brokerAnswer->results
                              ? std::get_if<Encoding::EpochFound>(&*brokerAnswer->results)
                              : nullptr;
        isRead = epoch != nullptr && reading.nextChunk < reading.chunks.size() && epoch->epoch == reading.chunks[reading.nextChunk].epoch;
        if (isRead)
        {
          m_epochKeys.Keep(epoch->epoch, epoch->key);
        }
        if (epoch != nullptr)
        {
          Crypto::SecureWipeObject(epoch->key);
        }
      }
      else if (const auto item = DoneResultsOf<Encoding::ItemRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
               item != std::nullopt && reading.nextChunk < reading.chunks.size())
      {
        const Encoding::ManifestChunk named = reading.chunks[reading.nextChunk];
        const EpochKey* const key = m_epochKeys.Find(named.epoch);
        if (key == nullptr)
        {
          ContinueBase(_serving); // the key was dropped meanwhile, and is asked for again
          return;
        }
        const bool isNamed = Crypto::HashOf(Crypto::HashKind::Chunk, item->bytes) == named.address;
        const auto content = isNamed && !reading.base.isLarge ? OpenContent(*key, named.epoch, named.writer, item->bytes) : std::nullopt;
        isRead = content.has_value();
        if (isNamed && reading.base.isLarge)
        {
          if (auto layout = OpenLayout(*key, named.epoch, named.writer, item->bytes))
          {
            reading.base.large = LargeContent::FromLayout(std::move(*layout), reading.pieces, m_settings.cutBounds);
          }
          isRead = reading.base.large.has_value();
        }
        else if (isRead && std::holds_alternative<Encoding::MergeMode>(_serving.creation.mode))
        {
          isRead = content->size() == 8;
          reading.base.counter = isRead ? SaturatingAdd(reading.base.counter, static_cast<std::int64_t>(U64At(*content, 0))) : 0;
        }
        else if (isRead)
        {
          reading.base.value.assign(content->begin(), content->end());
        }
        ++reading.nextChunk;
      }
      if (!isRead)
      {
        _serving.reading.reset();
        AnswerCallOut(_serving, PCode::Outcome::NotAvailableOffline, _what == What::ReadEpoch ? 0 : NotKeptDetailOf(_record));
        return;
      }
      ContinueBase(_serving);
    }
    return;
  case What::RecordStart:
    if (_serving.callOut)
    {
      const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
      if (!DoneResultsOf<Encoding::KeptValuesCommitted>(answer))
      {
        if (!_end && (!answer || PCode::EffectOf(answer->outcome) != PCode::Effect::None))
        {
          LeaveUnsettled(_serving);
        }
        // The start could not be stored, so nothing is sent (Design/ActiveObjects.md, "Calls").
        AnswerCallOut(_serving, PCode::Outcome::Unreachable, 0);
        return;
      }
      _serving.hasRecord = true;
      RemoteCall(_serving);
    }
    return;
  case What::Hosts:
    if (_serving.callOut)
    {
      const auto found = DoneResultsOf<Encoding::HostsFound>(Encoding::ReadRuntimeToBrokerAnswer(_record));
      if (found == std::nullopt || found->hosts.empty())
      {
        AnswerCallOut(_serving, PCode::Outcome::Unreachable, 0);
        return;
      }
      CallOutState& callOut = *_serving.callOut;
      // Until placement has ranked them, and where it can't be asked, this device comes first if it hosts the object:
      // a call that can be served here does not wait for a machine that may be out of reach.
      for (const bool isHere : {true, false})
      {
        for (const Encoding::HostCandidate& host : found->hosts)
        {
          if (host.isThisDevice == isHere)
          {
            callOut.candidates.push_back(host.device);
          }
        }
      }
      const auto target = _serving.targetBindings.find(callOut.object);
      callOut.plan.emplace(
        PlanFor(callOut.object, *found, target == _serving.targetBindings.end() ? std::nullopt : std::optional(target->second)));
      Continue(*callOut.plan, callOut.deadlineNanoseconds, {.what = What::Plan, .serving = _serving.id, .kept = {}});
    }
    return;
  case What::Plan:
    if (_serving.callOut && _serving.callOut->plan)
    {
      _serving.callOut->plan->Take(_record, m_now.monotonicNanoseconds);
      Continue(*_serving.callOut->plan, _serving.callOut->deadlineNanoseconds, {.what = What::Plan, .serving = _serving.id, .kept = {}});
    }
    return;
  case What::Rank:
    if (_serving.callOut)
    {
      const auto answer = Encoding::ReadRuntimeToPlacementAnswer(_record);
      Explain(_serving.callOut->object, _serving.callOut->plan, answer);
      if (IsNoMachineFit(answer))
      {
        AnswerCallOut(_serving, PCode::Outcome::Rejected, 0);
        return;
      }
      // Without a ranking the hosting set's own order stands.
      if (const auto ranked = DoneResultsOf<Encoding::HostsRanked>(answer); ranked != std::nullopt && !ranked->hosts.empty())
      {
        _serving.callOut->candidates.clear();
        for (const Encoding::RankedHost& host : ranked->hosts)
        {
          _serving.callOut->candidates.push_back(host.device);
        }
      }
      SendRemote(_serving);
    }
    return;
  case What::Send:
    if (_serving.callOut)
    {
      OnRemoteAnswered(_serving, _record, _end);
    }
    return;
  case What::Epoch:
  {
    auto brokerAnswer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    auto* const epoch = brokerAnswer && brokerAnswer->outcome == PCode::Outcome::Done && brokerAnswer->results
                          ? std::get_if<Encoding::EpochFound>(&*brokerAnswer->results)
                          : nullptr;
    if (epoch == nullptr)
    {
      FailContent(_serving, PCode::Outcome::NotCommitted);
      return;
    }
    m_epochKeys.Keep(epoch->epoch, epoch->key);
    Crypto::SecureWipeObject(epoch->key);
    _serving.epoch = *epoch; // which epoch and which writer; the key is not kept with the call
    const EpochKey* const key = m_epochKeys.Find(_serving.epoch.epoch);
    if (_serving.content && key != nullptr && !_serving.stagedValue)
    {
      _serving.content->SetWriter(*key, _serving.object, _serving.epoch.epoch, _serving.epoch.writer);
      ContinueContent(_serving);
      return;
    }
    SealWhole(_serving);
    return;
  }
  case What::KeepChunk:
  {
    const auto kept = DoneResultsOf<Encoding::ChunkKept>(Encoding::ReadRuntimeToStoreAnswer(_record));
    if (kept == std::nullopt)
    {
      FailContent(_serving, PCode::Outcome::NotCommitted);
      return;
    }
    if (_serving.content && !_serving.stagedValue)
    {
      _serving.content->OnKept(kept->name, m_sealedAnew);
      ContinueContent(_serving);
      return;
    }
    CommitVersion(_serving, {{.address = kept->name, .epoch = _serving.epoch.epoch, .writer = _serving.epoch.writer}}, CONTENT_VERSION);
    return;
  }
  case What::ReadPieceEpoch:
  case What::ReadPiece:
  case What::FetchPiece:
    HandleContent(_serving, _what, _record);
    return;
  case What::Commit:
  case What::CommitKept:
    OnCommitted(_serving, _record, _end);
    return;
  case What::Close:
    OnClosed(_serving, _record, _end);
    return;
  case What::Ignored:
  case What::KeepingKey:
  case What::ListKept:
  case What::ReadKept:
  case What::KeptHosts:
  case What::KeptPlan:
  case What::KeptRank:
  case What::KeptSend:
  case What::KeptAwait:
  case What::KeptResolve:
  case What::ReadPrograms:
  case What::CheckLaunch: // HandleCheck
  case What::CheckStart:
  case What::CheckEnter:
  case What::ReadMark:
  case What::ForgetListServed:
  case What::ForgetListKept:
  case What::ForgetReadKept:
  case What::Forget:
    return;
  case What::WatchAllowed:
  case What::WatchObject:
  case What::WatchHosts:
  case What::WatchSync:
    OnWatchAnswer(_serving, _what, _record);
    return;
  }
  // The object and what it may reach are both known.
  if (_serving.stage == Stage::Object && _serving.waitingCount == 0)
  {
    Prepare(_serving);
  }
}

// ── What an instance asks ──

void RuntimeCore::AnswerInstance(std::uint64_t _instance, std::uint64_t _call, PCode::Outcome _outcome, std::uint32_t _detail,
                                 std::vector<std::uint8_t> _values) noexcept
{
  Encoding::InstanceToRuntimeAnswer answer{.outcome = _outcome, .detail = _detail, .results = std::nullopt};
  if (PCode::EffectOf(_outcome) == PCode::Effect::Done)
  {
    answer.results = Encoding::CallOutResults{.handles = {}, .values = std::move(_values)};
  }
  m_outputs.emplace_back(OutgoingAnswer{
    .to = Neighbor::Instance, .instance = _instance, .call = _call, .record = OrEmpty(Encoding::WriteInstanceToRuntimeAnswer(answer))});
}

void RuntimeCore::AnswerCallOut(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail,
                                std::vector<std::uint8_t> _values) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  if (PCode::EffectOf(_outcome) == PCode::Effect::None)
  {
    NoteThatNothingHappened(_serving, _outcome, _detail);
  }
  const std::uint64_t call = _serving.callOut->call;
  _serving.callOut.reset();
  AnswerInstance(_serving.instance, call, _outcome, _detail, std::move(_values));
}

void RuntimeCore::NoteThatNothingHappened(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  // Only a write that got as far as having a fingerprint: what is refused before that is refused again in the next run.
  if (!_serving.callOut || !_serving.callOut->isWrite || _serving.callOut->fingerprint == Crypto::Hash256{})
  {
    return;
  }
  const CallOutState& callOut = *_serving.callOut;
  const std::uint64_t callNumber = callOut.request.callNumber;
  auto found = std::ranges::lower_bound(_serving.record.sent, callNumber, {}, &SentNote::callNumber);
  if (found == _serving.record.sent.end() || found->callNumber != callNumber)
  {
    if (_serving.record.sent.size() >= SENT_NOTES_MAX)
    {
      return;
    }
    found = _serving.record.sent.insert(found,
                                        SentNote{.callNumber = callNumber, .fingerprint = callOut.fingerprint, .receiver = {}, .told = {}});
  }
  if (_serving.unsentCalls.contains(callNumber))
  {
    found->receiver.reset();
  }
  // It becomes durable with the next write that is sent, and before that nothing rests on it.
  found->told = NothingHappened{.outcome = _outcome, .detail = _detail};
}

void RuntimeCore::OnCallOut(std::uint64_t _instance, std::uint64_t _call, std::uint64_t _deadlineNanoseconds,
                            std::span<const std::uint8_t> _record) noexcept
{
  if (const std::uint64_t check = CheckOfInstance(_instance); check != 0)
  {
    OnCallOutOfCheck(check, _call, _record);
    return;
  }
  Serving* serving = ServingOfInstance(_instance);
  auto request = Encoding::ReadInstanceToRuntime(_record);
  if (serving == nullptr || !request)
  {
    AnswerInstance(_instance, _call, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue), {});
    return;
  }
  if (serving->stage == Stage::Entered && serving->callOut)
  {
    // An instance makes one call at a time, and a call ends for its caller at its deadline (ADR-044). So the call
    // before this one has ended at the instance's side, as *timed out*, while its answer was still on the way here.
    AbandonCallOut(*serving);
  }
  if (serving->stage != Stage::Entered || serving->callOut)
  {
    // An instance makes no call when it is not in one.
    AnswerInstance(_instance, _call, PCode::Outcome::Busy, 0, {});
    return;
  }
  Encoding::CallOut* const callOut = std::get_if<Encoding::CallOut>(&*request);
  if (callOut == nullptr || callOut->handle == 0 || callOut->handle > serving->handles.size())
  {
    AnswerInstance(_instance, _call, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::NoSuchHandle), {});
    return;
  }
  if (!callOut->passedHandles.empty())
  {
    // Nothing the runtime provides takes a handle yet (ADR-061).
    AnswerInstance(_instance, _call, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue), {});
    return;
  }
  const auto binding = static_cast<std::size_t>(callOut->handle - 1);
  const RemoteBinding* const remote = std::get_if<RemoteBinding>(&serving->handles[binding]);
  serving->callOut = CallOutState{.call = _call,
                                  .deadlineNanoseconds = std::min(_deadlineNanoseconds, serving->deadlineNanoseconds),
                                  .request = std::move(*callOut),
                                  .binding = binding,
                                  .object = remote != nullptr ? remote->capability.object : Crypto::Hash256{},
                                  .fingerprint = {},
                                  .isWrite = false,
                                  .candidates = {},
                                  .nextCandidate = 0,
                                  .isRetrySend = false,
                                  .endsAtNanoseconds = 0};
  ContinueCallOut(*serving);
}

void RuntimeCore::AbandonCallOut(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const CallOutState& callOut = *_serving.callOut;
  if (callOut.request.attempt == PCode::CallAttempt::LookUp)
  {
    // It was a question, and changed nothing. What it asked about is no longer something to keep.
    _serving.lastWrite.reset();
  }
  else if (callOut.isWrite && std::holds_alternative<RemoteBinding>(_serving.handles[callOut.binding]))
  {
    // The instance saw *timed out*. If the write has a note it was handed to the broker, and may still go out after
    // this: it stays with the receiver the note names, and whoever keeps it sends it there, marked.
    const std::uint64_t callNumber = callOut.request.callNumber;
    const auto note = std::ranges::find(_serving.record.sent, callNumber, &SentNote::callNumber);
    const bool wasSent = note != _serving.record.sent.end() && !_serving.unsentCalls.contains(callNumber);
    _serving.hasSentWrite = _serving.hasSentWrite || wasSent;
    _serving.lastWrite = LastWrite{.callNumber = callNumber,
                                   .outcome = PCode::Outcome::TimedOut,
                                   .binding = callOut.binding,
                                   .operation = callOut.request.operation,
                                   .values = callOut.request.values,
                                   .receiver = wasSent ? note->receiver : std::nullopt,
                                   .endsAtNanoseconds = wasSent ? note->endsAtNanoseconds : 0,
                                   .isKept = false};
  }
  // Whatever was asked for that call is answered to nobody: a late answer must not be taken for the next call's.
  LeaveUnsettledWhatIsOut(_serving);
  const std::uint64_t id = _serving.id;
  const auto erased =
    std::erase_if(m_waiting, [id](const auto& _entry) { return _entry.second.serving == id && _entry.second.what != What::Enter; });
  _serving.waitingCount -= static_cast<std::uint32_t>(std::min<std::size_t>(erased, _serving.waitingCount));
  _serving.reading.reset();
  _serving.wantedPiece.reset();
  _serving.isWatchReading = false;
  _serving.isWatchStale = false;
  _serving.callOut.reset();
}

void RuntimeCore::ContinueCallOut(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Binding& binding = _serving.handles[_serving.callOut->binding];
  if (std::holds_alternative<ConsoleBinding>(binding))
  {
    ConsoleCall(_serving);
  }
  else if (std::holds_alternative<CounterBinding>(binding))
  {
    CounterCall(_serving);
  }
  else if (std::holds_alternative<ValueBinding>(binding))
  {
    ValueCall(_serving);
  }
  else if (std::holds_alternative<ContentBinding>(binding))
  {
    ContentCall(_serving);
  }
  else if (std::holds_alternative<KeeperBinding>(binding))
  {
    KeeperCall(_serving);
  }
  else if (std::holds_alternative<WatchBinding>(binding))
  {
    WatchCall(_serving);
  }
  else if (std::holds_alternative<ViewBinding>(binding))
  {
    ViewCall(_serving);
  }
  else
  {
    RemoteCall(_serving);
  }
}

void RuntimeCore::RemoteCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  CallOutState& callOut = *_serving.callOut;
  const RemoteBinding* const bound = std::get_if<RemoteBinding>(&_serving.handles[callOut.binding]);
  if (bound == nullptr)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::NoSuchHandle));
    return;
  }
  const RemoteBinding& remote = *bound;
  const Encoding::CallOut& request = callOut.request;
  if (request.operation >= remote.operations.size())
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (request.values.size() > Encoding::REMOTE_VALUES_BYTES_MAX)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
    return;
  }
  callOut.isWrite = remote.operations[request.operation] != PCode::OperationKind::Read;
  const SentNote* note = nullptr;
  if (callOut.isWrite)
  {
    if (!_serving.intent)
    {
      // A write belongs to an intent, and a call that is served as a read has none to derive one from.
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::OutOfOrder));
      return;
    }
    callOut.fingerprint = FingerprintOfCall(remote.capability.object, remote.interfaceHash, request.operation, request.values);
    const auto found = std::ranges::find(_serving.record.sent, request.callNumber, &SentNote::callNumber);
    note = found == _serving.record.sent.end() ? nullptr : &*found;
    if (note != nullptr && note->fingerprint != callOut.fingerprint)
    {
      // Sent on, it would carry other contents under an ID already used (Design/ActiveObjects.md, "Calls"). The
      // instance is stopped, and what an earlier run sent stands.
      m_outputs.emplace_back(ConsoleText{"an activation asked for something else than when it was first served, and was stopped"});
      Finish(
        _serving,
        {.outcome = PCode::Outcome::NeedsChecking, .detail = DetailNumber(PCode::Detail::RetryDiffers), .isWorkOwed = false, .values = {}});
      return;
    }
    if (request.attempt == PCode::CallAttempt::LookUp)
    {
      LookUpRemote(_serving, note);
      return;
    }
    if (note == nullptr && _serving.record.sent.size() >= SENT_NOTES_MAX)
    {
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
      return;
    }
  }
  if (request.attempt == PCode::CallAttempt::LookUp)
  {
    // Nothing became of a read, so there is nothing to ask.
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (note != nullptr && note->told)
  {
    // An earlier run told the component that nothing happened, and what it did next rests on that.
    const NothingHappened told = *note->told;
    _serving.lastWrite = LastWrite{.callNumber = request.callNumber,
                                   .outcome = told.outcome,
                                   .binding = callOut.binding,
                                   .operation = request.operation,
                                   .values = request.values,
                                   .receiver = note->receiver,
                                   .endsAtNanoseconds = note->endsAtNanoseconds,
                                   .isKept = false};
    AnswerCallOut(_serving, told.outcome, told.detail);
    return;
  }
  if (_serving.intent && !_serving.hasRecord)
  {
    // Where the activation started is stored before its first call out, and within that call's time: a program the
    // installation starts has no deadline of its own.
    ++_serving.waitingCount;
    Ask(Neighbor::Store, 0,
        Encoding::WriteRuntimeToStore(
          Encoding::CommitKeptValues{.set = {{.name = ActivationRecordName(*_serving.intent),
                                              .bytes = SealedRecord(ActivationRecordName(*_serving.intent), _serving.record)}},
                                     .forget = {}}),
        callOut.deadlineNanoseconds, {.what = What::RecordStart, .serving = _serving.id, .kept = {}});
    return;
  }
  if (note != nullptr && note->receiver && !_serving.unsentCalls.contains(request.callNumber))
  {
    // It was sent before, by this run or by an earlier one, and stays with its receiver.
    callOut.candidates = {*note->receiver};
    callOut.isRetrySend = true;
    callOut.endsAtNanoseconds = note->endsAtNanoseconds;
    SendRemote(_serving);
    return;
  }
  ++_serving.waitingCount;
  Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(Encoding::FindHosts{.object = remote.capability.object}),
      callOut.deadlineNanoseconds, {.what = What::Hosts, .serving = _serving.id, .kept = {}});
}

void RuntimeCore::SetPlacementKnowledge(PlacementKnowledge _knowledge) noexcept
{
  m_knowledge = std::move(_knowledge);
}

const PlacementExplained* RuntimeCore::PlacementOf(const Crypto::Hash256& _object) const noexcept
{
  return m_placements.Find(_object);
}

std::map<Crypto::Hash256, std::uint64_t> RuntimeCore::TakeMeasuredLatencies() noexcept
{
  return std::exchange(m_latencies, {});
}

PlacementPlan RuntimeCore::PlanFor(const Crypto::Hash256& _object, const Encoding::HostsFound& _found,
                                   const std::optional<Encoding::ActiveBinding>& _binding) noexcept
{
  for (const Encoding::HostCandidate& host : _found.hosts)
  {
    if (host.latencyMicroseconds)
    {
      m_latencies[host.device] = *host.latencyMicroseconds;
    }
  }
  return {_object, _found, _binding, m_epochKeys, m_manifests};
}

void RuntimeCore::Continue(PlacementPlan& _plan, std::uint64_t _deadlineNanoseconds, const Waiting& _waiting) noexcept
{
  if (Serving* const serving = ServingOf(_waiting.serving))
  {
    ++serving->waitingCount;
  }
  if (const auto ask = _plan.Next(m_now.monotonicNanoseconds))
  {
    if (const auto* store = std::get_if<Encoding::RuntimeToStore>(&*ask))
    {
      Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(*store), _deadlineNanoseconds, _waiting);
    }
    else if (const auto* broker = std::get_if<Encoding::RuntimeToBroker>(&*ask))
    {
      Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(*broker), _deadlineNanoseconds, _waiting);
    }
    return;
  }
  Waiting ranking = _waiting;
  ranking.what = _waiting.what == What::Plan ? What::Rank : What::KeptRank;
  Ask(Neighbor::Placement, 0, Encoding::WriteRuntimeToPlacement(_plan.Ranking(m_knowledge)), _deadlineNanoseconds, ranking);
}

void RuntimeCore::Explain(const Crypto::Hash256& _object, std::optional<PlacementPlan>& _plan,
                          const std::expected<Encoding::RuntimeToPlacementAnswer, Encoding::EncodingFault>& _answer) noexcept
{
  if (auto ranked = ResultsOf<Encoding::HostsRanked>(_answer); ranked != std::nullopt && _plan)
  {
    m_placements.Keep(_object, _plan->Explain(std::move(*ranked), m_knowledge));
  }
  _plan.reset();
}

void RuntimeCore::LookUpRemote(Serving& _serving, const SentNote* _note) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  CallOutState& callOut = *_serving.callOut;
  if (_note == nullptr || !_note->receiver || _serving.unsentCalls.contains(callOut.request.callNumber))
  {
    // The runtime knows of no attempt that was sent, and the component says there was one. Nobody can be asked.
    OnLookedUp(_serving, PCode::Outcome::NeedsChecking, 0, {});
    return;
  }
  // The question goes to the receiver the first attempt went to and to nobody else, and says what was sent and when it
  // was to end.
  callOut.candidates = {*_note->receiver};
  callOut.endsAtNanoseconds = _note->endsAtNanoseconds;
  SendRemote(_serving);
}

void RuntimeCore::OnLookedUp(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail, std::vector<std::uint8_t> _values) noexcept
{
  // It happened, or it never will: the write is settled either way, and there is nothing left that could be kept.
  _serving.lastWrite.reset();
  if (PCode::EffectOf(_outcome) == PCode::Effect::Done ||
      (_outcome == PCode::Outcome::NotCommitted && _detail == DetailNumber(PCode::Detail::NeverHappened)))
  {
    AnswerCallOut(_serving, _outcome, _detail, std::move(_values));
    return;
  }
  // Everything else says something of the question and nothing of the write. That the caller may no longer ask is said,
  // because waiting does not help it.
  const bool isCapability = _outcome == PCode::Outcome::Rejected && (_detail == DetailNumber(PCode::Detail::CapabilityInvalid) ||
                                                                     _detail == DetailNumber(PCode::Detail::CapabilityExpired) ||
                                                                     _detail == DetailNumber(PCode::Detail::CapabilityRevoked));
  AnswerCallOut(_serving, PCode::Outcome::NeedsChecking, isCapability ? _detail : DetailNumber(PCode::Detail::StillUnknown));
}

void RuntimeCore::SendRemote(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  CallOutState& callOut = *_serving.callOut;
  const RemoteBinding* const bound = std::get_if<RemoteBinding>(&_serving.handles[callOut.binding]);
  if (bound == nullptr)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::NoSuchHandle));
    return;
  }
  const RemoteBinding& remote = *bound;
  const Crypto::Hash256 receiver = callOut.candidates[callOut.nextCandidate];
  Encoding::SendCall send;
  send.caller = _serving.program ? _serving.program->holder
                                 : Encoding::Principal{.kind = Encoding::PrincipalKind::ActiveObject, .name = _serving.object};
  // A view is in the task it was opened in, and any other program in that of what it was handed to call. Of an active
  // object the broker reads it from the creation.
  if (_serving.program)
  {
    send.task = _serving.view ? std::optional(_serving.view->task) : _serving.task;
  }
  send.receiver = receiver;
  send.capability = remote.capability;
  if (send.caller.kind == Encoding::PrincipalKind::Agent)
  {
    // What an agent was given is renewed while it runs, so the broker names the delegation that counts now (ADR-090).
    send.capability.delegation.reset();
  }
  send.interfaceHash = remote.interfaceHash;
  send.operation = callOut.request.operation;
  send.values = callOut.request.values;
  if (callOut.isWrite && _serving.intent)
  {
    const Crypto::Hash256 intent = *_serving.intent;
    const Crypto::Hash256 derived = Encoding::DeriveIntent(intent, callOut.request.callNumber);
    if (callOut.request.attempt == PCode::CallAttempt::LookUp)
    {
      send.purpose = Encoding::LookUp{.intent = derived, .endsAtNanoseconds = callOut.endsAtNanoseconds, .boundTo = receiver};
    }
    else if (callOut.isRetrySend)
    {
      send.purpose = Encoding::Retry{.intent = derived, .endsAtNanoseconds = callOut.endsAtNanoseconds, .boundTo = receiver};
    }
    else
    {
      // The note that it is sent, and to whom, becomes durable with the call's link and before anything leaves.
      auto found = std::ranges::find(_serving.record.sent, callOut.request.callNumber, &SentNote::callNumber);
      if (found == _serving.record.sent.end())
      {
        found = _serving.record.sent.insert(
          std::ranges::upper_bound(_serving.record.sent, callOut.request.callNumber, {}, &SentNote::callNumber), SentNote{});
      }
      // Nobody waits for a program with a deadline, and it may run for longer than its writes may stay open.
      const std::uint64_t end = _serving.program ? After(TimeNanoseconds(), m_settings.programEndNanoseconds) : _serving.endsAtNanoseconds;
      *found = {.callNumber = callOut.request.callNumber,
                .fingerprint = callOut.fingerprint,
                .receiver = receiver,
                .endsAtNanoseconds = end,
                .told = std::nullopt};
      send.purpose = Encoding::FirstSend{.intent = derived, .endsAtNanoseconds = end};
      send.kept.push_back({.name = ActivationRecordName(intent), .bytes = SealedRecord(ActivationRecordName(intent), _serving.record)});
    }
  }
  ++_serving.waitingCount;
  Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(send), callOut.deadlineNanoseconds,
      {.what = What::Send, .serving = _serving.id, .kept = {}});
}

void RuntimeCore::OnRemoteAnswered(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  CallOutState& callOut = *_serving.callOut;
  const auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
  // A call that was sent and got no answer may have arrived.
  PCode::Outcome outcome = _end ? Ipc::OutcomeOf(*_end) : PCode::Outcome::TimedOut;
  std::uint32_t detail = 0;
  std::vector<std::uint8_t> values;
  if (!_end && answer)
  {
    outcome = answer->outcome;
    detail = DetailForApp(answer->detail);
    if (const auto answered = ResultsOf<Encoding::CallAnswered>(answer))
    {
      values = answered->values;
    }
    else if (PCode::EffectOf(outcome) == PCode::Effect::Done)
    {
      outcome = PCode::Outcome::TimedOut; // an answer that says done and holds nothing says nothing
    }
  }
  if (callOut.request.attempt == PCode::CallAttempt::LookUp)
  {
    OnLookedUp(_serving, outcome, detail, std::move(values));
    return;
  }
  if (!_end && !IsCertain(outcome) && WritesToTheStore(_serving, What::Send))
  {
    // The broker may not know either whether the note was stored.
    LeaveUnsettled(_serving);
  }
  const bool isNotSent = IsNotSent(outcome, _end);
  const std::uint64_t callNumber = callOut.request.callNumber;
  if (isNotSent)
  {
    outcome = PCode::Outcome::Unreachable;
    if (callOut.isWrite && !callOut.isRetrySend)
    {
      _serving.unsentCalls.insert(callNumber);
    }
    // Another host is tried only while nothing was sent (Design/Failure.md, "Intents and safe retries").
    if (!callOut.isRetrySend && ++callOut.nextCandidate < callOut.candidates.size())
    {
      SendRemote(_serving);
      return;
    }
  }
  else if (callOut.isWrite)
  {
    _serving.unsentCalls.erase(callNumber);
    // A write counts as sent whatever came back, except what promises that it was not (ADR-046).
    _serving.hasSentWrite = _serving.hasSentWrite || outcome != PCode::Outcome::WaitingForApproval;
  }
  if (callOut.isWrite && callOut.isRetrySend && !IsWordOnTheIntent(outcome, detail))
  {
    // An attempt that was not sent, or was turned away before the receiver looked for the intent, says nothing of the
    // write: an earlier attempt may have run. The component is not told that nothing happened (ADR-046), also where it
    // does not know that this is a retry because an earlier run of the activation made the first attempt.
    outcome = PCode::Outcome::TimedOut;
    values.clear();
  }
  if (callOut.isWrite)
  {
    const auto note = std::ranges::find(_serving.record.sent, callNumber, &SentNote::callNumber);
    const bool wasSent = note != _serving.record.sent.end() && !_serving.unsentCalls.contains(callNumber);
    _serving.lastWrite = LastWrite{.callNumber = callNumber,
                                   .outcome = outcome,
                                   .binding = callOut.binding,
                                   .operation = callOut.request.operation,
                                   .values = callOut.request.values,
                                   .receiver = wasSent ? note->receiver : std::nullopt,
                                   .endsAtNanoseconds = wasSent ? note->endsAtNanoseconds : 0,
                                   .isKept = false};
  }
  AnswerCallOut(_serving, outcome, detail, std::move(values));
}

void RuntimeCore::ReadBase(Serving& _serving) noexcept
{
  ContentReading reading;
  reading.firstChange = _serving.record.startChangeCount;
  reading.endChange = _serving.record.startChangeCount;
  if (!std::holds_alternative<Encoding::DecidedByOneDevice>(_serving.creation.mode))
  {
    reading.firstChange = 0;
  }
  else
  {
    static_cast<void>(LookFurtherBack(reading));
  }
  _serving.reading = std::move(reading);
  ContinueBase(_serving);
}

bool RuntimeCore::LookFurtherBack(ContentReading& _reading) noexcept
{
  if (_reading.firstChange == 0)
  {
    return false;
  }
  // The last change nearly always has it. Behind changes that do not count, each look takes twice as many.
  const std::uint64_t count = std::min(_reading.firstChange, std::max<std::uint64_t>((_reading.endChange - _reading.firstChange) * 2, 1));
  _reading.endChange = _reading.firstChange;
  _reading.firstChange -= count;
  _reading.nextChange = _reading.firstChange;
  _reading.isLast = false;
  return true;
}

void RuntimeCore::ContinueBase(Serving& _serving) noexcept
{
  if (!_serving.reading)
  {
    return;
  }
  ContentReading& reading = *_serving.reading;
  if (!reading.versions.empty())
  {
    Encoding::JudgeChanges judge;
    for (const Encoding::StoredVersion& version : reading.versions)
    {
      judge.changes.push_back(version.change);
    }
    AskFor(_serving, Neighbor::Broker, Encoding::WriteRuntimeToBroker(judge), What::Judge);
    return;
  }
  const bool isDecided = std::holds_alternative<Encoding::DecidedByOneDevice>(_serving.creation.mode);
  // Where one device decides, the value is the last admitted version's, so only that one is read, at the end.
  if (reading.nextChunk < reading.chunks.size() && (!isDecided || reading.isLast))
  {
    const Encoding::ManifestChunk named = reading.chunks[reading.nextChunk];
    if (m_epochKeys.Find(named.epoch) == nullptr)
    {
      AskFor(_serving, Neighbor::Broker,
             Encoding::WriteRuntimeToBroker(Encoding::FindEpoch{.object = _serving.object, .epoch = named.epoch}), What::ReadEpoch);
      return;
    }
    AskFor(_serving, Neighbor::Store,
           Encoding::WriteRuntimeToStore(
             Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = named.address, .object = _serving.object}),
           What::Chunk);
    return;
  }
  if (isDecided && reading.isLast && reading.chunks.empty())
  {
    static_cast<void>(LookFurtherBack(reading));
  }
  if (!reading.isLast && reading.nextChange < reading.endChange)
  {
    AskFor(_serving, Neighbor::Store,
           Encoding::WriteRuntimeToStore(Encoding::ReadChanges{.object = _serving.object, .start = reading.nextChange}), What::Changes);
    return;
  }
  _serving.base = std::move(reading.base);
  _serving.reading.reset();
  ContinueCallOut(_serving);
}

// ── Kept intents ──

void RuntimeCore::TakeKept(const KeptIntentRecord& _record) noexcept
{
  const Crypto::Hash256 name = KeptIntentName(_record.intent);
  if (_record.state == KeptState::Delivered)
  {
    Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::CommitKeptValues{.set = {}, .forget = {name}}), Ipc::NO_DEADLINE,
        {.what = What::Ignored, .serving = 0, .kept = {}});
    return;
  }
  Kept& kept =
    m_kept
      .insert_or_assign(
        name, Kept{.record = _record, .isBusy = false, .retryAtNanoseconds = 0, .candidates = {}, .nextCandidate = 0, .sending = {}})
      .first->second;
  if (_record.state == KeptState::Resolved)
  {
    Deliver(kept);
  }
  else
  {
    Pump(kept);
  }
}

void RuntimeCore::Later(Kept& _kept, std::uint64_t _afterNanoseconds) noexcept
{
  _kept.isBusy = false;
  _kept.retryAtNanoseconds = After(m_now.monotonicNanoseconds, std::max(_afterNanoseconds, m_settings.attemptGapNanoseconds));
}

void RuntimeCore::Pump(Kept& _kept) noexcept
{
  if (_kept.record.state != KeptState::Pending || _kept.isBusy || _kept.retryAtNanoseconds > m_now.monotonicNanoseconds)
  {
    return;
  }
  const Crypto::Hash256 name = KeptIntentName(_kept.record.intent);
  if (_kept.record.wasSent)
  {
    // It was sent, or a run that ended can't be sure: it stays with its receiver, and is marked (Rules/Intent.h).
    const Rules::CallerStep step = Rules::NextStep({.wasSent = true}, TimeNanoseconds() / NANOSECONDS_PER_SECOND,
                                                   _kept.record.endsAtNanoseconds / NANOSECONDS_PER_SECOND);
    if (step == Rules::CallerStep::NeedsChecking)
    {
      ResolveKept(_kept, PCode::Outcome::NeedsChecking, 0);
      return;
    }
    if (!_kept.record.receiver)
    {
      // A record that says it was sent names where to. One that does not was not written here.
      ResolveKept(_kept, PCode::Outcome::NeedsChecking, 0);
      return;
    }
    _kept.candidates = {*_kept.record.receiver};
    _kept.nextCandidate = 0;
    SendKept(_kept);
    return;
  }
  _kept.isBusy = true;
  Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(Encoding::FindHosts{.object = _kept.record.capability.object}),
      After(m_now.monotonicNanoseconds, m_settings.awaitNanoseconds), {.what = What::KeptHosts, .serving = 0, .kept = name});
}

void RuntimeCore::SendKept(Kept& _kept) noexcept
{
  _kept.isBusy = true;
  _kept.sending = _kept.record;
  Encoding::SendCall send;
  send.caller = {.kind = Encoding::PrincipalKind::ActiveObject, .name = _kept.record.object};
  send.receiver = _kept.candidates[_kept.nextCandidate];
  send.capability = _kept.record.capability;
  send.interfaceHash = _kept.record.interfaceHash;
  send.operation = _kept.record.operation;
  send.values = _kept.record.values;
  const Crypto::Hash256 name = KeptIntentName(_kept.record.intent);
  if (_kept.record.wasSent)
  {
    send.purpose = Encoding::Retry{.intent = _kept.record.intent,
                                   .endsAtNanoseconds = _kept.record.endsAtNanoseconds,
                                   .boundTo = _kept.record.receiver.value_or(send.receiver)};
  }
  else
  {
    _kept.sending.receiver = send.receiver;
    _kept.sending.wasSent = true;
    _kept.sending.endsAtNanoseconds = After(TimeNanoseconds(), m_settings.keptEndNanoseconds);
    send.purpose = Encoding::FirstSend{.intent = _kept.record.intent, .endsAtNanoseconds = _kept.sending.endsAtNanoseconds};
    send.kept.push_back({.name = name, .bytes = SealedRecord(name, _kept.sending)});
  }
  // Nobody waits for a kept intent, so each attempt takes the deadline the object stated (AGENTS.md R22).
  Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(send), After(m_now.monotonicNanoseconds, _kept.record.attemptNanoseconds),
      {.what = What::KeptSend, .serving = 0, .kept = name});
}

void RuntimeCore::ResolveKept(Kept& _kept, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  _kept.isBusy = true;
  _kept.sending = _kept.record;
  _kept.sending.state = KeptState::Resolved;
  _kept.sending.outcome = _outcome;
  _kept.sending.detail = _detail;
  const Crypto::Hash256 name = KeptIntentName(_kept.record.intent);
  Ask(Neighbor::Store, 0,
      Encoding::WriteRuntimeToStore(
        Encoding::CommitKeptValues{.set = {{.name = name, .bytes = SealedRecord(name, _kept.sending)}}, .forget = {}}),
      After(m_now.monotonicNanoseconds, m_settings.awaitNanoseconds), {.what = What::KeptResolve, .serving = 0, .kept = name});
}

void RuntimeCore::Deliver(Kept& _kept) noexcept
{
  _kept.isBusy = true;
  Serving serving;
  serving.delivered = KeptIntentName(_kept.record.intent);
  serving.deadlineNanoseconds = After(m_now.monotonicNanoseconds, m_settings.deliveryNanoseconds);
  serving.object = _kept.record.object;
  serving.intent = DeliveryIntent(_kept.record.intent);
  serving.endsAtNanoseconds = After(TimeNanoseconds(), m_settings.keptEndNanoseconds);
  serving.call.caller = {.kind = Encoding::PrincipalKind::ActiveObject, .name = _kept.record.object};
  serving.call.capability.capability.object = _kept.record.object;
  serving.call.operation = KEPT_RESOLVED;
  AppendU64(serving.call.values, _kept.record.token);
  AppendU32(serving.call.values, static_cast<std::uint32_t>(_kept.record.outcome));
  AppendU32(serving.call.values, _kept.record.detail);
  serving.call.purpose = Encoding::FirstSend{.intent = *serving.intent, .endsAtNanoseconds = serving.endsAtNanoseconds};
  serving.call.fingerprint = Crypto::HashOf(Crypto::HashKind::Request, serving.call.values);
  Enqueue(std::move(serving));
}

void RuntimeCore::HandleKept(Kept& _kept, What _what, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept
{
  const Crypto::Hash256 name = KeptIntentName(_kept.record.intent);
  switch (_what)
  {
  case What::KeptHosts:
  {
    const auto found = DoneResultsOf<Encoding::HostsFound>(Encoding::ReadRuntimeToBrokerAnswer(_record));
    if (found == std::nullopt || found->hosts.empty())
    {
      Later(_kept, m_settings.awaitNanoseconds);
      return;
    }
    _kept.candidates.clear();
    for (const Encoding::HostCandidate& host : found->hosts)
    {
      _kept.candidates.push_back(host.device);
    }
    _kept.nextCandidate = 0;
    _kept.plan.emplace(PlanFor(_kept.record.capability.object, *found, std::nullopt));
    Continue(*_kept.plan, After(m_now.monotonicNanoseconds, m_settings.awaitNanoseconds),
             {.what = What::KeptPlan, .serving = 0, .kept = name});
    return;
  }
  case What::KeptPlan:
    if (_kept.plan)
    {
      _kept.plan->Take(_record, m_now.monotonicNanoseconds);
      Continue(*_kept.plan, After(m_now.monotonicNanoseconds, m_settings.awaitNanoseconds),
               {.what = What::KeptPlan, .serving = 0, .kept = name});
    }
    return;
  case What::KeptRank:
  {
    const auto answer = Encoding::ReadRuntimeToPlacementAnswer(_record);
    Explain(_kept.record.capability.object, _kept.plan, answer);
    if (IsNoMachineFit(answer))
    {
      // What rules them out may change: a task is marked not sensitive, or a machine is described.
      Later(_kept, m_settings.awaitNanoseconds);
      return;
    }
    if (const auto ranked = DoneResultsOf<Encoding::HostsRanked>(answer); ranked != std::nullopt && !ranked->hosts.empty())
    {
      _kept.candidates.clear();
      for (const Encoding::RankedHost& host : ranked->hosts)
      {
        _kept.candidates.push_back(host.device);
      }
    }
    SendKept(_kept);
    return;
  }
  case What::KeptSend:
  {
    const auto answer = Encoding::ReadRuntimeToBrokerAnswer(_record);
    const PCode::Outcome outcome = _end ? Ipc::OutcomeOf(*_end) : (answer ? answer->outcome : PCode::Outcome::TimedOut);
    const bool wasFirst = !_kept.record.wasSent;
    if (IsNotSent(outcome, _end))
    {
      // Nothing was sent, so the intent waits for as long as the object is hosted, and is told when the way is open.
      if (wasFirst && ++_kept.nextCandidate < _kept.candidates.size())
      {
        SendKept(_kept);
        return;
      }
      Ask(Neighbor::Broker, 0, Encoding::WriteRuntimeToBroker(Encoding::AwaitDevice{.device = _kept.candidates.front()}),
          After(m_now.monotonicNanoseconds, m_settings.awaitNanoseconds), {.what = What::KeptAwait, .serving = 0, .kept = name});
      return;
    }
    if (wasFirst)
    {
      _kept.record = _kept.sending;
    }
    if (_end || !answer || outcome == PCode::Outcome::TimedOut || outcome == PCode::Outcome::Busy)
    {
      Later(_kept, _kept.record.attemptNanoseconds);
      return;
    }
    const std::uint32_t detail = DetailForApp(answer->detail);
    if (!wasFirst && !IsWordOnTheIntent(outcome, detail))
    {
      // This attempt was turned away before the receiver looked for the intent, perhaps by this machine's own broker while
      // it makes a new working key after a lift. An earlier attempt may have run, so the object is not told that nothing
      // happened (ADR-046). It is asked again until the intent's end.
      Later(_kept, _kept.record.attemptNanoseconds);
      return;
    }
    // Anything else is the receiver's word on the intent.
    ResolveKept(_kept, outcome, detail);
    return;
  }
  case What::KeptAwait:
    Later(_kept, 0);
    return;
  case What::KeptResolve:
    if (!DoneResultsOf<Encoding::KeptValuesCommitted>(Encoding::ReadRuntimeToStoreAnswer(_record)))
    {
      Later(_kept, m_settings.awaitNanoseconds);
      return;
    }
    _kept.record = _kept.sending;
    Deliver(_kept);
    return;
  default:
    return;
  }
}

} // namespace Neuron::RuntimeServiceCore
