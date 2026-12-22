// Tests/RuntimeServiceCoreTests/Scenario.h
//
// The apps the tests run in an instance, and a caller on another machine that does what Design/Failure.md asks of one:
// it sends an intent once unmarked, and after anything that leaves it unsure it sends the same request again, marked.
#pragma once

#include "Tests/RuntimeServiceCoreTests/Rig.h"

namespace Neuron::RuntimeServiceCoreTests
{

inline constexpr std::uint32_t RECORD = 0; // of the tally's own interface, and of the vault's
inline constexpr std::uint32_t READ = 1;
inline constexpr std::uint32_t TALLY_EXPORT = 4; // the places of the tally component's exports in its list
inline constexpr std::uint32_t KEPT_EXPORT = 5;
inline constexpr std::uint64_t KEEP_TOKEN = 7;
inline constexpr std::int64_t RESOLVED_MARK = 1000; // what the tally adds when it is told what became of a kept intent

[[nodiscard]] inline bool IsKeepable(PCode::Outcome _outcome) noexcept
{
  return _outcome == PCode::Outcome::Unreachable || _outcome == PCode::Outcome::TimedOut || _outcome == PCode::Outcome::Busy ||
         _outcome == PCode::Outcome::NotCommitted;
}

/// Record(amount) posts the amount to the ledger on the other machine and adds it to its own counter. Where the ledger
/// gave no word, it keeps the post and counts the amount anyway. Told what became of a kept post, it adds a mark.
[[nodiscard]] inline AppStep TallyApp(std::uint32_t _exportIndex, std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                      const std::vector<AppReply>& _replies) noexcept
{
  const auto add = [](std::uint64_t _amount)
  { return AppCall{.handle = COUNTER_HANDLE, .operation = 0, .values = Bytes64(_amount), .isSplittable = false}; };
  if (_exportIndex == KEPT_EXPORT)
  {
    if (_replies.empty())
    {
      return add(static_cast<std::uint64_t>(RESOLVED_MARK));
    }
    return AppReturn{.outcome = PCode::Outcome::Done, .values = {}};
  }
  if (_operation == READ)
  {
    if (_replies.empty())
    {
      return AppCall{.handle = COUNTER_HANDLE, .operation = 1, .values = {}, .isSplittable = false};
    }
    return AppReturn{.outcome = _replies[0].outcome, .values = _replies[0].values};
  }
  if (_replies.empty())
  {
    return AppCall{.handle = LEDGER_HANDLE, .operation = 0, .values = {_values.begin(), _values.end()}, .isSplittable = true};
  }
  const AppReply& posted = _replies[0];
  const bool isPosted = posted.outcome == PCode::Outcome::Done;
  if (!isPosted && !IsKeepable(posted.outcome))
  {
    return AppReturn{.outcome = posted.outcome, .values = {}};
  }
  if (isPosted)
  {
    if (_replies.size() == 1)
    {
      return add(Number64(_values));
    }
    return AppReturn{.outcome = PCode::Outcome::Done, .values = posted.values};
  }
  if (_replies.size() == 1)
  {
    std::vector<std::uint8_t> keep = Bytes64(2 * ONE_SECOND);
    const std::vector<std::uint8_t> token = Bytes64(KEEP_TOKEN);
    keep.insert(keep.end(), token.begin(), token.end());
    return AppCall{.handle = KEEPER_HANDLE, .operation = 0, .values = std::move(keep), .isSplittable = false};
  }
  if (_replies[1].outcome != PCode::Outcome::Done)
  {
    return AppReturn{.outcome = posted.outcome, .values = {}};
  }
  if (_replies.size() == 2)
  {
    return add(Number64(_values));
  }
  return AppReturn{.outcome = PCode::Outcome::Done, .values = Bytes64(0)};
}

/// As TallyApp, but it faults once the ledger has answered.
[[nodiscard]] inline AppStep FaultAfterPost(std::uint32_t _exportIndex, std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                            const std::vector<AppReply>& _replies) noexcept
{
  if (!_replies.empty())
  {
    return AppFault{};
  }
  return TallyApp(_exportIndex, _operation, _values, _replies);
}

/// It adds to its counter, and then faults without having called anyone.
[[nodiscard]] inline AppStep FaultBeforePost(std::uint32_t, std::uint32_t, std::span<const std::uint8_t> _values,
                                             const std::vector<AppReply>& _replies) noexcept
{
  if (_replies.empty())
  {
    return AppCall{.handle = COUNTER_HANDLE, .operation = 0, .values = {_values.begin(), _values.end()}, .isSplittable = false};
  }
  return AppFault{};
}

/// The vault's Record(bytes) writes its value, and Read hands it back.
[[nodiscard]] inline AppStep VaultApp(std::uint32_t, std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                      const std::vector<AppReply>& _replies) noexcept
{
  if (_replies.empty())
  {
    if (_operation == READ)
    {
      return AppCall{.handle = VALUE_HANDLE, .operation = 0, .values = {64, 0, 0, 0}, .isSplittable = false};
    }
    return AppCall{.handle = VALUE_HANDLE, .operation = 1, .values = {_values.begin(), _values.end()}, .isSplittable = false};
  }
  return AppReturn{.outcome = _replies[0].outcome, .values = _replies[0].values};
}

[[nodiscard]] inline Encoding::ServeCall CallFor(const Crypto::Hash256& _object, const Crypto::Hash256& _interfaceHash,
                                                 std::uint32_t _operation, Encoding::CallPurpose _purpose,
                                                 std::vector<std::uint8_t> _values) noexcept
{
  Encoding::ServeCall call;
  call.callerDevice = CENTRAL;
  call.caller = {.kind = Encoding::PrincipalKind::Device, .name = CENTRAL};
  call.capability = {
    .capability = {.object = _object, .delegation = std::nullopt}, .rights = Encoding::RIGHT_INVOKE, .expiresAtNanoseconds = std::nullopt};
  call.interfaceHash = _interfaceHash;
  call.operation = _operation;
  call.purpose = std::move(_purpose);
  call.fingerprint = Crypto::HashOf(Crypto::HashKind::Request, _values);
  call.values = std::move(_values);
  return call;
}

/// What a caller saw of one intent.
struct Settled
{
  std::vector<CallerAnswer> seen;     // every answer, in order, those that left it unsure among them
  std::optional<CallerAnswer> answer; // the one it could stop at, if it got one within its attempts
};

inline constexpr std::uint32_t ATTEMPTS_MAX = 8;

/// Sends a write and asks again, marked, for as long as it is left unsure: after a call that got no answer, and after
/// *timed out*, *busy* and *unreachable*, which say nothing final about a retry.
[[nodiscard]] inline Settled CallUntilSettled(Rig& _rig, const Crypto::Hash256& _object, const Crypto::Hash256& _interfaceHash,
                                              const Crypto::Hash256& _intent, const std::vector<std::uint8_t>& _values) noexcept
{
  Settled settled;
  const std::uint64_t end = _rig.WallNanoseconds() + 3600 * ONE_SECOND;
  for (std::uint32_t attempt = 0; attempt < ATTEMPTS_MAX; ++attempt)
  {
    Encoding::CallPurpose purpose = Encoding::FirstSend{.intent = _intent, .endsAtNanoseconds = end};
    if (attempt != 0)
    {
      purpose = Encoding::Retry{.intent = _intent, .endsAtNanoseconds = end};
    }
    const std::uint64_t call = _rig.Serve(CallFor(_object, _interfaceHash, RECORD, std::move(purpose), _values), 10 * ONE_SECOND);
    _rig.Run(20 * ONE_SECOND);
    const CallerAnswer* answer = _rig.AnswerOf(call);
    if (answer == nullptr)
    {
      // A call that outlives its deadline unanswered is a fault of the runtime's, and the test that reads this says so.
      return settled;
    }
    settled.seen.push_back(*answer);
    const bool isUnsure = answer->isLost || answer->outcome == PCode::Outcome::TimedOut || answer->outcome == PCode::Outcome::Busy ||
                          answer->outcome == PCode::Outcome::Unreachable;
    if (!isUnsure)
    {
      settled.answer = *answer;
      return settled;
    }
  }
  return settled;
}

} // namespace Neuron::RuntimeServiceCoreTests
