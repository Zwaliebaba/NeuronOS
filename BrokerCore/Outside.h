// BrokerCore/Outside.h
//
// The way to a machine that is not yours (Design/Execution.md, "Egress"; ADR-088). The identity broker is the one
// component that hands anything to it, and does so in two places and no third: where the device that decides a task
// carries out an effect from the task's journal (BrokerCore/EffectsJournal.h), and where a device sends data that an
// export decision lets leave (BrokerCore/CallSending.h).
//
// The product has no way out yet, so a broker that is made without one sends nothing and says so. The tests put a
// stand-in here, and whatever speaks to real systems will be put here (P30).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Effect.h"
#include "PCode/Outcome.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

struct OutsideSend
{
  Crypto::Hash256 destination{};
  /// Of an effect: the key the destination is to know it again by. Data that is only sent has none.
  std::optional<Crypto::Hash256> intent;
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  std::vector<Encoding::OrderField> fields;
  std::uint64_t costMicrocentsMax = 0;
  std::uint64_t deadlineNanoseconds = 0; // on the monotonic clock
};

struct OutsideAnswer
{
  /// What became of it, as the destination or the way to it says. *Needs checking* where that is not known.
  PCode::Outcome outcome = PCode::Outcome::NeedsChecking;
  std::uint32_t detail = 0;
  std::uint64_t spentMicrocents = 0;
  std::vector<std::uint8_t> receipt;
};

class Outside
{
public:
  using OnAnswer = std::function<void(OutsideAnswer&&)>;

  Outside() = default;
  Outside(const Outside&) = delete;
  Outside& operator=(const Outside&) = delete;
  virtual ~Outside() = default;

  /// The region the destination is in now, as far as whoever reaches it can tell, or none where it reaches no such
  /// destination. Never zero.
  [[nodiscard]] virtual std::optional<std::uint32_t> RegionOf(const Crypto::Hash256& _destination) const noexcept = 0;
  /// Whether the destination does what it is sent under one intent once, however often it is sent.
  [[nodiscard]] virtual bool HonorsIntentKey(const Crypto::Hash256& _destination) const noexcept = 0;
  /// Sends it. The answer comes in one call of the continuation, during a turn of the broker and no later than the
  /// deadline.
  virtual void Send(OutsideSend&& _send, OnAnswer&& _onAnswer) noexcept = 0;
};

} // namespace Neuron::BrokerCore
