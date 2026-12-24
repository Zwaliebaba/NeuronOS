// RuntimeServiceCore/CallBook.h
//
// The calls that the runtime makes for its view of the workspace, each with what is done with its answer (ADR-107). A
// RuntimeCore numbers its own calls, and these numbers are beside them: they have a bit that no number of a core's has.
#pragma once

#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Ipc/CallEvent.h"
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

class CallBook
{
public:
  /// Nothing where the call ended without an answer, or with one that does not read.
  using OnStoreAnswer = std::function<void(std::optional<Encoding::RuntimeToStoreAnswer>&&)>;
  using OnBrokerAnswer = std::function<void(std::optional<Encoding::RuntimeToBrokerAnswer>&&)>;
  using OnScreenAnswer = std::function<void(std::optional<Encoding::RuntimeToScreenAnswer>&&)>;

  void SetNow(const Moment& _now) noexcept;
  [[nodiscard]] const Moment& Now() const noexcept;

  void AskStore(const Encoding::RuntimeToStore& _request, OnStoreAnswer _onAnswer) noexcept;
  void AskBroker(const Encoding::RuntimeToBroker& _request, OnBrokerAnswer _onAnswer) noexcept;
  void AskScreen(const Encoding::RuntimeToScreen& _request, OnScreenAnswer _onAnswer) noexcept;
  void Answer(Neighbor _to, std::uint64_t _call, std::vector<std::uint8_t> _record) noexcept;

  void OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept;
  void OnCallEnded(std::uint64_t _tag) noexcept;

  [[nodiscard]] std::vector<Output> TakeOutputs() noexcept;

private:
  /// An empty record is an end without an answer.
  using OnRecord = std::function<void(std::span<const std::uint8_t>)>;

  void Ask(Neighbor _to, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record, OnRecord _onRecord) noexcept;
  void End(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept;

  Moment m_now;
  std::uint64_t m_lastTag = WORKSPACE_TAG;
  std::map<std::uint64_t, OnRecord> m_waiting;
  std::vector<std::uint64_t> m_unsendable;
  std::vector<Output> m_outputs;
};

} // namespace Neuron::RuntimeServiceCore
