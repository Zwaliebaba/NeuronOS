// BrokerCore/LiftCarrier.h
//
// A lift that arrives by itself (ADR-124, "A device whose suspension was lifted").
//
// Nobody speaks with a suspended device, so a device that was suspended and then lifted never hears of the lift: its
// working key is from before, and every device refuses it. This hands it the lift. A device that holds a lift which
// asks another device for a new working key dials that device, as a peer of a kind of its own, and sends it the lift
// and the events the lift rests on. Nothing else is sent, and nothing is taken: the kind is on no list of messages.
// The lifted device makes a new working key (BrokerCore/KeyRenewal.h), starts again, and is a device like any other.
//
// The same class is the other end: it takes key events that a device sends, as it takes one that a person hands in at
// the screen. They are root-signed, and are checked as every key event is.
//
// A switch is handed over the same way (ADR-148): a device that a forgery made void holds the forger's log, in which it
// is no device and speaks with nobody. A device that holds a switch which counts sends it, with what it names, to every
// device of yours once after each start, as the device that the other end takes it for. A device that holds it
// already answers and keeps nothing twice.
//
// It tries again for as long as the lift stands and the device has not been heard as a device, further apart each
// time. What it has handed over is kept in memory only, so a restart hands it over once more.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How many key events of its store a device reads to find a lift and what it rests on. A log that is longer hands no
/// lift over by itself yet: the lifted device is then told at its own screen.
inline constexpr std::size_t CARRIED_LOG_EVENTS_MAX = 4096;
inline constexpr std::size_t CARRIED_LOG_BYTES_MAX = std::size_t{16} * 1024 * 1024;
/// From how many devices a void device takes a switch: those of the lowest names among the additions it kept.
inline constexpr std::size_t SWITCHED_DEVICES_MAX = 64;
/// How many names a void device remembers of what switches by the fallback key named, across the messages of those
/// who hand them over. Past that it forgets them all and starts again.
inline constexpr std::size_t SWITCH_NAMED_MAX = 8192;
inline constexpr std::uint64_t LIFT_FIRST_WAIT_NANOSECONDS = std::uint64_t{60} * 1'000'000'000;
inline constexpr std::uint64_t LIFT_LAST_WAIT_NANOSECONDS = std::uint64_t{15} * 60 * 1'000'000'000;

class LiftCarrier
{
public:
  using OnDone = std::function<void()>;
  /// Takes one key event as the owner's door takes one that was submitted, and says when that is over.
  using Submit = std::function<void(Encoding::SignedRecord&&, OnDone&&)>;

  /// The parts outlive this.
  LiftCarrier(ServingParts& _parts, Submit&& _submit) noexcept;

  LiftCarrier(const LiftCarrier&) = delete;
  LiftCarrier& operator=(const LiftCarrier&) = delete;

  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

  /// Key events that another device sent. `_onDone` is called once, when each was looked at.
  ///
  /// `_isOfASwitch`: the sender is a machine that this void device only kept the addition of (PeerKind::Switched),
  /// and that may be the forger's. Of what it sends only a switch is looked at that the fallback key signed, which a
  /// forger does not hold, and the events that such a switch names (ADR-148).
  void Receive(Encoding::PeerKeyEvents&& _sent, bool _isOfASwitch, OnDone&& _onDone) noexcept;

private:
  struct Carried
  {
    Encoding::LogPosition lifts;     // what the device has to hear of
    Encoding::LogPosition delivered; // what it was handed
    std::uint64_t tryAtNanoseconds = 0;
    std::uint64_t waitNanoseconds = LIFT_FIRST_WAIT_NANOSECONDS;
    bool isBusy = false;
  };
  /// What is carried: a lift to a lifted device, or the switches to a device of yours.
  enum class Load : std::uint8_t
  {
    Lift,
    Switch
  };
  void FindLifted() noexcept;
  void FindSwitched() noexcept;
  [[nodiscard]] std::map<Crypto::Hash256, Carried>& DevicesOf(Load _load) noexcept;
  void Read(Load _load, const Crypto::Hash256& _device) noexcept;
  void Send(Load _load, const Crypto::Hash256& _device, std::deque<Encoding::PeerKeyEvents>&& _messages) noexcept;
  void End(Load _load, const Crypto::Hash256& _device, bool _isDelivered) noexcept;
  void SubmitNext(const std::shared_ptr<std::deque<Encoding::SignedRecord>>& _events, const std::shared_ptr<OnDone>& _onDone) noexcept;

  ServingParts& m_parts;
  Submit m_submit;
  std::map<Crypto::Hash256, Carried> m_devices;
  std::map<Crypto::Hash256, Carried> m_switched; // `lifts` holds the switches and what they name
  std::set<Crypto::Hash256> m_namedBySwitches;   // by switches that the fallback key signed, while this device is void
  std::uint64_t m_revision = 0;
  bool m_hasLooked = false;
};

/// The lift and what it rests on, out of all the events of a store in the store's order: each after those it rests on,
/// with no suspension and no inception among them, in messages of at most Encoding::PAIRING_EVENTS_MAX.
[[nodiscard]] std::deque<Encoding::PeerKeyEvents> LiftMessages(std::span<const Encoding::SignedRecord> _log,
                                                               std::span<const Crypto::Hash256> _lifts) noexcept;

} // namespace Neuron::BrokerCore
