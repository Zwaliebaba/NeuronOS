// BrokerCore/Outside.h
//
// The way to a machine that is not yours (Design/Execution.md, "Egress"; ADR-088, ADR-093). The identity broker is the one
// component that hands anything to it, and does so in two places and no third: where the device that decides a task
// carries out an effect or looks one up from the task's journal (BrokerCore/EffectsJournal.h), and where a device sends
// data that an export decision lets leave (BrokerCore/CallSending.h).
//
// Behind it is BrokerCore/OutsideMachines.h, which reaches the machines a person wrote down on this device. A test may
// give the broker another. In the first design every such machine is a mock, and nothing real is reached.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Effect.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/RegionName.h"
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
  /// Of an effect: the key the destination is to know it again by, and its end. Data that is only sent has none.
  std::optional<Encoding::OutsideIntent> intent;
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  std::vector<Encoding::OrderField> fields;
  std::uint64_t costMicrocentsMax = 0;
  std::uint64_t deadlineNanoseconds = 0; // on the monotonic clock
};

/// Asks what became of an intent that was sent there. It starts nothing.
struct OutsideFind
{
  Crypto::Hash256 destination{};
  Encoding::OutsideIntent intent;
  Crypto::Hash256 interfaceHash{};
  std::uint64_t deadlineNanoseconds = 0; // on the monotonic clock
};

/// What came with an answer whose statement holds: the machine that was asked signed it, about this question, and named
/// the region and the component it should have (ADR-092). It does not say that the answer is right.
struct OutsideEvidence
{
  std::optional<Crypto::Hash256> component; // that the machine says it ran
  /// What the component was answered while it ran, by interfaces that the machine may answer for.
  std::vector<Encoding::RecordedAnswer> answers;
};

struct OutsideAnswer
{
  /// What became of it, as the destination or the way to it says. *Needs checking* where that is not known.
  PCode::Outcome outcome = PCode::Outcome::NeedsChecking;
  std::uint32_t detail = 0;
  std::uint64_t spentMicrocents = 0;
  std::vector<std::uint8_t> receipt;
  /// There exactly when the destination said this. Without it the way to the destination did.
  std::optional<OutsideEvidence> evidence;
};

class Outside
{
public:
  using OnAnswer = std::function<void(OutsideAnswer&&)>;

  Outside() = default;
  Outside(const Outside&) = delete;
  Outside& operator=(const Outside&) = delete;
  virtual ~Outside() = default;

  /// The region the destination says it is in, or none where no such destination is reached that speaks this interface and
  /// is sent things of this kind.
  [[nodiscard]] virtual std::optional<Encoding::RegionName>
  RegionOf(const Crypto::Hash256& _destination, const Crypto::Hash256& _interfaceHash, Encoding::EffectKind _kind) const noexcept = 0;
  /// Whether the destination does what it is sent under one intent once, however often it is sent before the intent's end.
  [[nodiscard]] virtual bool HonorsIntentKey(const Crypto::Hash256& _destination) const noexcept = 0;
  /// What the destination promises about looking an outcome up.
  [[nodiscard]] virtual Encoding::LookUpPromise LookUpOf(const Crypto::Hash256& _destination) const noexcept = 0;
  /// Sends it. The answer comes in one call of the continuation, during a turn of the broker and no later than the
  /// deadline.
  virtual void Send(OutsideSend&& _send, OnAnswer&& _onAnswer) noexcept = 0;
  /// The answer comes as that of Send. It is *done*, or *not committed* with the detail NeverHappened where the
  /// destination promised to close what it says that of, or that nothing is known.
  virtual void Find(OutsideFind&& _find, OnAnswer&& _onAnswer) noexcept = 0;
};

} // namespace Neuron::BrokerCore
