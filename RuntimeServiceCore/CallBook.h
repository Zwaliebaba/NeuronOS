// RuntimeServiceCore/CallBook.h
//
// The calls that the runtime makes for its view of the workspace, each with what is done with its answer (ADR-107). A
// RuntimeCore numbers its own calls, and these numbers are beside them: they have a bit that no number of a core's has.
#pragma once

#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Ipc/CallEvent.h"
#include "RuntimeServiceCore/AppHistory.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// Set in the tag of every call of a CallBook, and in none of a RuntimeCore's.
inline constexpr std::uint64_t WORKSPACE_TAG = std::uint64_t{1} << 63u;

/// Set in the number of every process that the workspace has the launcher start, and in none of a RuntimeCore's, which
/// would have to start that many before it had one.
inline constexpr std::uint64_t WORKSPACE_INSTANCE = std::uint64_t{1} << 62u;
static_assert((WORKSPACE_INSTANCE << 1u) - 1 == Encoding::INSTANCE_NUMBER_MAX);

class CallBook
{
public:
  /// Nothing where the call ended without an answer, or with one that does not read.
  using OnStoreAnswer = std::function<void(std::optional<Encoding::RuntimeToStoreAnswer>&&)>;
  using OnBrokerAnswer = std::function<void(std::optional<Encoding::RuntimeToBrokerAnswer>&&)>;
  using OnScreenAnswer = std::function<void(std::optional<Encoding::RuntimeToScreenAnswer>&&)>;

  using OnLauncherAnswer = std::function<void(std::optional<Encoding::LauncherAnswer>&&)>;
  using OnInstanceAnswer = std::function<void(std::optional<Encoding::RuntimeToInstanceAnswer>&&)>;
  /// The answer's own bytes, and none where the call ended without one.
  using OnRecord = std::function<void(std::span<const std::uint8_t>)>;

  void SetNow(const Moment& _now) noexcept;
  [[nodiscard]] const Moment& Now() const noexcept;

  void AskStore(const Encoding::RuntimeToStore& _request, OnStoreAnswer _onAnswer) noexcept;
  void AskBroker(const Encoding::RuntimeToBroker& _request, OnBrokerAnswer _onAnswer) noexcept;
  /// The same for what a person takes a while over, as a security key that is plugged in and touched: the call waits
  /// that long for its answer and no longer.
  void AskBrokerFor(std::uint64_t _waitNanoseconds, const Encoding::RuntimeToBroker& _request, OnBrokerAnswer _onAnswer) noexcept;
  void AskScreen(const Encoding::RuntimeToScreen& _request, OnScreenAnswer _onAnswer) noexcept;
  void AskLauncher(const Encoding::LauncherCall& _request, OnLauncherAnswer _onAnswer) noexcept;
  void StartInstance(std::uint64_t _instance, const Encoding::StartInstance& _request, OnInstanceAnswer _onAnswer) noexcept;
  void AskRaw(const AppAsk& _ask, OnRecord _onRecord) noexcept;
  /// The channel of a process that the launcher started is closed from here.
  void DropInstance(std::uint64_t _instance) noexcept;
  void Answer(Neighbor _to, std::uint64_t _call, std::vector<std::uint8_t> _record) noexcept;

  void OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept;
  void OnCallEnded(std::uint64_t _tag) noexcept;

  [[nodiscard]] std::vector<Output> TakeOutputs() noexcept;

private:
  void Ask(Neighbor _to, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record, OnRecord _onRecord,
           std::uint64_t _instance = 0, std::uint64_t _waitNanoseconds = 0) noexcept;
  void End(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept;

  Moment m_now;
  std::uint64_t m_lastTag = WORKSPACE_TAG;
  std::map<std::uint64_t, OnRecord> m_waiting;
  std::vector<std::uint64_t> m_unsendable;
  std::vector<Output> m_outputs;
};

} // namespace Neuron::RuntimeServiceCore
