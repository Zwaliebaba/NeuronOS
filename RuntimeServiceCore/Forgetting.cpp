// RuntimeServiceCore/Forgetting.cpp
//
// The time by which the runtime judges the end of an intent, and the forgetting of the records of intents that ended long
// ago: served intents, which the store holds, and activations' records, which are kept values of the runtime's (ADR-115,
// ADR-116). The store keeps the mark, the latest end of anything forgotten, in the record that forgets.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "RuntimeServiceCore/CallParts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;

/// The second by which an intent has ended: its end rounded up, as the store takes it when it judges a forgetting.
[[nodiscard]] std::uint64_t EndSecondsOf(std::uint64_t _endsAtNanoseconds) noexcept
{
  return _endsAtNanoseconds / SECOND_NANOSECONDS + (_endsAtNanoseconds % SECOND_NANOSECONDS == 0 ? 0 : 1);
}

[[nodiscard]] std::uint64_t Plus(std::uint64_t _nanoseconds, std::uint64_t _byNanoseconds) noexcept
{
  return _byNanoseconds > std::numeric_limits<std::uint64_t>::max() - _nanoseconds ? std::numeric_limits<std::uint64_t>::max()
                                                                                   : _nanoseconds + _byNanoseconds;
}

/// Whether an activation's record may go once its intent ended long enough ago. One that noted a write as sent and has no
/// answer never goes: what it sent may have happened, and the record is all that says so (ADR-116). Its answer is in the
/// record, or it is the served intent that the store holds, and then `_isServed` says that this one goes with it.
[[nodiscard]] bool MayGo(const ActivationRecord& _record, std::uint64_t _bySeconds, bool _isServed) noexcept
{
  const bool hasSent = std::ranges::any_of(_record.sent, [](const SentNote& _note) { return _note.receiver.has_value(); });
  return _record.endsAtNanoseconds != 0 && EndSecondsOf(_record.endsAtNanoseconds) <= _bySeconds &&
         (!hasSent || _record.answer || _isServed);
}

} // namespace

void RuntimeCore::TakeBrokersTime(std::uint64_t _timeNanoseconds) noexcept
{
  // The latest word stands, also where it is earlier than the one before: only a root key lowers the broker's floor.
  if (_timeNanoseconds != 0)
  {
    m_brokersTime = BrokersTime{.timeNanoseconds = _timeNanoseconds, .atMonotonicNanoseconds = m_now.monotonicNanoseconds};
  }
}

std::uint64_t RuntimeCore::TimeNanoseconds() const noexcept
{
  if (!m_brokersTime)
  {
    // Before the broker has answered the first thing it is asked. Nothing is served, sent or forgotten before.
    return WallNanoseconds();
  }
  const std::uint64_t since = m_now.monotonicNanoseconds > m_brokersTime->atMonotonicNanoseconds
                                ? m_now.monotonicNanoseconds - m_brokersTime->atMonotonicNanoseconds
                                : 0;
  return Plus(m_brokersTime->timeNanoseconds, since);
}

void RuntimeCore::AskMark() noexcept
{
  m_markAskAtNanoseconds = Ipc::NO_DEADLINE;
  // No time, so no intent is listed: the answer is the mark.
  Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ListServedIntents{}), Ipc::NO_DEADLINE,
      {.what = What::ReadMark, .serving = 0, .kept = {}});
}

bool RuntimeCore::TakeForForgetting(const Waiting& _waiting, std::span<const std::uint8_t> _record,
                                    std::optional<Ipc::CallEnd> _end) noexcept
{
  if (_waiting.what != What::ReadMark && _waiting.what != What::ForgetListServed && _waiting.what != What::ForgetListKept &&
      _waiting.what != What::ForgetReadKept && _waiting.what != What::Forget)
  {
    return false;
  }
  const auto answer = _end ? std::unexpected(Encoding::EncodingFault::Truncated) : Encoding::ReadRuntimeToStoreAnswer(_record);
  if (_waiting.what == What::ReadMark)
  {
    const auto listed = DoneResultsOf<Encoding::ServedIntentsListed>(answer);
    if (listed == std::nullopt)
    {
      m_markAskAtNanoseconds = Plus(m_now.monotonicNanoseconds, m_settings.attemptGapNanoseconds);
      return true;
    }
    m_settings.forgottenThroughSeconds = std::max(m_settings.forgottenThroughSeconds, listed->forgottenThroughSeconds);
    if (!std::exchange(m_isMarkRead, true) && m_settings.forgetFirstNanoseconds != Ipc::NO_DEADLINE)
    {
      m_forgetAtNanoseconds = Plus(m_now.monotonicNanoseconds, m_settings.forgetFirstNanoseconds);
    }
    for (const std::uint64_t early : std::exchange(m_early, {}))
    {
      if (Serving* const serving = ServingOf(early))
      {
        Admit(*serving);
      }
    }
    return true;
  }
  if (!m_forgetting)
  {
    return true; // of a look that was given up
  }
  ForgettingPass& pass = *m_forgetting;
  const auto isInUse = [this](const Crypto::Hash256& _intent)
  {
    return m_unsettled.contains(_intent) || m_closing.contains(_intent) ||
           std::ranges::any_of(m_servings, [&_intent](const auto& _entry) { return _entry.second.intent == _intent; });
  };
  if (_waiting.what == What::ForgetListServed)
  {
    const auto listed = DoneResultsOf<Encoding::ServedIntentsListed>(answer);
    if (listed == std::nullopt)
    {
      EndForgetting(m_settings.forgetEveryNanoseconds);
      return true;
    }
    for (const Encoding::EndedIntent& ended : listed->intents)
    {
      if (pass.intents.size() == Encoding::FORGOTTEN_NAMES_MAX)
      {
        pass.isCutShort = true;
        break;
      }
      // What a call is being served under stays until that call is done with it.
      if (EndSecondsOf(ended.endsAtNanoseconds) <= pass.bySeconds && !isInUse(ended.intent))
      {
        pass.intents.push_back({.name = ended.intent, .endSeconds = EndSecondsOf(ended.endsAtNanoseconds)});
      }
    }
    if (!listed->isLast && !listed->intents.empty() && !pass.isCutShort)
    {
      ListServedToForget(listed->intents.back().intent);
    }
    else
    {
      ListKeptToForget({});
    }
    return true;
  }
  if (_waiting.what == What::ForgetListKept)
  {
    const auto listed = DoneResultsOf<Encoding::KeptValuesListed>(answer);
    if (listed == std::nullopt)
    {
      EndForgetting(m_settings.forgetEveryNanoseconds);
      return true;
    }
    pass.isListedToTheEnd = listed->isLast || listed->names.empty();
    for (const Crypto::Hash256& name : listed->names)
    {
      pass.listedThrough = name;
      ++pass.readCount;
      Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ReadKeptValue{.name = name}), Ipc::NO_DEADLINE,
          {.what = What::ForgetReadKept, .serving = 0, .kept = name});
    }
    if (pass.readCount == 0)
    {
      ForgetWhatWasFound();
    }
    return true;
  }
  if (_waiting.what == What::ForgetReadKept)
  {
    pass.readCount -= pass.readCount == 0 ? 0 : 1;
    const auto read = DoneResultsOf<Encoding::KeptValueRead>(answer);
    // Whatever else is kept under the runtime's names is no record of an activation, and is left alone.
    const auto record = read && read->bytes ? OpenedRecord(_waiting.kept, *read->bytes) : std::nullopt;
    const auto isServed = [&pass](const Crypto::Hash256& _intent)
    { return std::ranges::any_of(pass.intents, [&_intent](const ForgettingPass::Found& _found) { return _found.name == _intent; }); };
    if (const auto* activation = record ? std::get_if<ActivationRecord>(&*record) : nullptr;
        activation != nullptr && ActivationRecordName(activation->intent) == _waiting.kept &&
        MayGo(*activation, pass.bySeconds, isServed(activation->intent)) && !isInUse(activation->intent))
    {
      if (pass.values.size() == Encoding::FORGOTTEN_NAMES_MAX)
      {
        // The served intent that is this activation's answer stays with it until both can go in one record: without it
        // the record would read as one that sent a write and was never answered, and would stay for good.
        pass.isCutShort = true;
        std::erase_if(pass.intents, [activation](const ForgettingPass::Found& _found) { return _found.name == activation->intent; });
      }
      else
      {
        pass.values.push_back({.name = _waiting.kept, .endSeconds = EndSecondsOf(activation->endsAtNanoseconds)});
      }
    }
    if (pass.readCount == 0)
    {
      if (pass.isListedToTheEnd || pass.values.size() == Encoding::FORGOTTEN_NAMES_MAX)
      {
        ForgetWhatWasFound();
      }
      else
      {
        ListKeptToForget(pass.listedThrough);
      }
    }
    return true;
  }
  // What::Forget
  const auto forgotten = DoneResultsOf<Encoding::IntentsForgotten>(answer);
  if (forgotten != std::nullopt)
  {
    m_settings.forgottenThroughSeconds = std::max(m_settings.forgottenThroughSeconds, forgotten->forgottenThroughSeconds);
    m_outputs.emplace_back(ConsoleText{"the runtime forgot " + std::to_string(pass.intents.size() + pass.values.size()) +
                                       " records of calls that ended long ago"});
  }
  // Where one record of the store could not name all of it, the rest goes soon and not a day later.
  EndForgetting(forgotten != std::nullopt && pass.isCutShort ? m_settings.attemptGapNanoseconds : m_settings.forgetEveryNanoseconds);
  return true;
}

void RuntimeCore::StartForgetting() noexcept
{
  m_forgetAtNanoseconds = Ipc::NO_DEADLINE;
  if (m_forgetting || !m_isMarkRead || !m_brokersTime)
  {
    return;
  }
  // A record stays for the skew, in which a copy of the request may still be started somewhere, and then for as long as
  // a lookup is to be told what happened and not that nobody knows any more.
  const std::uint64_t nowSeconds = TimeNanoseconds() / SECOND_NANOSECONDS;
  const std::uint64_t staysSeconds = Plus(m_settings.skewSeconds, m_settings.keepRecordsSeconds);
  if (nowSeconds <= staysSeconds)
  {
    EndForgetting(m_settings.forgetEveryNanoseconds);
    return;
  }
  m_forgetting = ForgettingPass{};
  m_forgetting->bySeconds = nowSeconds - staysSeconds;
  ListServedToForget(std::nullopt);
}

void RuntimeCore::ListServedToForget(const std::optional<Crypto::Hash256>& _after) noexcept
{
  if (m_forgetting)
  {
    Ask(Neighbor::Store, 0,
        Encoding::WriteRuntimeToStore(Encoding::ListServedIntents{.endedBySeconds = m_forgetting->bySeconds, .after = _after}),
        Ipc::NO_DEADLINE, {.what = What::ForgetListServed, .serving = 0, .kept = {}});
  }
}

void RuntimeCore::ListKeptToForget(const Crypto::Hash256& _after) noexcept
{
  Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(Encoding::ListKeptValues{.after = _after}), Ipc::NO_DEADLINE,
      {.what = What::ForgetListKept, .serving = 0, .kept = {}});
}

void RuntimeCore::ForgetWhatWasFound() noexcept
{
  if (!m_forgetting || (m_forgetting->intents.empty() && m_forgetting->values.empty()))
  {
    EndForgetting(m_settings.forgetEveryNanoseconds);
    return;
  }
  ForgettingPass& pass = *m_forgetting;
  Encoding::ForgetIntents forget;
  for (const ForgettingPass::Found& found : pass.intents)
  {
    forget.intents.push_back(found.name);
    forget.forgottenThroughSeconds = std::max(forget.forgottenThroughSeconds, found.endSeconds);
  }
  for (const ForgettingPass::Found& found : pass.values)
  {
    forget.values.push_back(found.name);
    forget.forgottenThroughSeconds = std::max(forget.forgottenThroughSeconds, found.endSeconds);
  }
  std::ranges::sort(forget.intents);
  std::ranges::sort(forget.values);
  // The mark is the latest end of what goes, and so always further back than the skew and the time records stay. It is
  // raised here before the store is asked: from now on nothing that ended by it is started, whether the store has
  // forgotten yet or not. The store keeps it in the record that forgets, so neither is there without the other.
  m_settings.forgottenThroughSeconds = std::max(m_settings.forgottenThroughSeconds, forget.forgottenThroughSeconds);
  Ask(Neighbor::Store, 0, Encoding::WriteRuntimeToStore(std::move(forget)), Ipc::NO_DEADLINE,
      {.what = What::Forget, .serving = 0, .kept = {}});
}

void RuntimeCore::EndForgetting(std::uint64_t _nextAfterNanoseconds) noexcept
{
  m_forgetting.reset();
  m_forgetAtNanoseconds = Plus(m_now.monotonicNanoseconds, _nextAfterNanoseconds);
}

} // namespace Neuron::RuntimeServiceCore
