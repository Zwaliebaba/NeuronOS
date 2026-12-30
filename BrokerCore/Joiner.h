// BrokerCore/Joiner.h
//
// How a machine that is no device of anyone's becomes one (ADR-076, "Pairing by code"; ADR-125). It is the joining
// device's part of BrokerCore/Pairing.h, and what follows it.
//
// It begins only when a person asks at this machine, with the number that the approving device shows, and with that
// device's address or without. Without one it asks the gate to look for the device on the local network, at the place
// that the number names (ADR-153, "By numbers, with no address"). It then waits a moment for a second machine to answer
// there, and where two do it asks neither: one of them is not the device the person sat at. It never begins by itself, and not again after a restart: a machine that dialled without being asked
// would show its keys to whoever answers. Then it sends the three messages and shows the code on its console.
//
// It asks for no key events yet. Whoever answered it may be anybody, and a machine that took what it was handed would
// become a device of that somebody's identity. So it waits for the person to bring the number that the approving
// device shows when the code matched there (BrokerCore/Pairing.h, PairingConfirmationOf). Then it asks for the key
// events until it is handed them or the five minutes have passed.
//
// What it is handed, it judges by itself: the events have to be of the identity that the code was of, and an event
// that counts among them has to add a device with this machine's keys. Then it keeps the log and becomes a device, in
// the way BrokerCore/Adopting.h says, which a machine that comes back from a backup goes too. The broker starts again
// and finds an identity.
#pragma once

#include "BrokerCore/Adopting.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/TrustedClock.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/SigningChain.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::BrokerCore
{

class Joiner
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;

  /// All of them outlive this.
  Joiner(Platform::Port& _port, Neighbor& _gate, Neighbor& _store, PeerSessions& _sessions, const TrustedClock& _clock,
         const MachineSigner& _signer, const KeyLock& _lock) noexcept;

  Joiner(const Joiner&) = delete;
  Joiner& operator=(const Joiner&) = delete;

  /// What the person asks at this machine, as the runtime hands it on. The answer is given once.
  void Ask(std::span<const std::uint8_t> _request, OnAnswer&& _onAnswer) noexcept;

  /// The gate says that a machine at this address waits at this place. The address is a claim.
  void OnPlaceAnswered(const Encoding::PlaceAnswered& _answered) noexcept;

  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;
  /// The store was asked to keep this machine as a device. Kept or not, the broker starts again and reads what is there.
  [[nodiscard]] bool HasEnded() const noexcept;
  /// A join was begun and has not ended or run out. Nothing else that makes this machine a device may begin meanwhile.
  [[nodiscard]] bool IsUnderWay() const noexcept;
  /// Ends an asking whose second number was not right yet, for a machine that is to get new keys. False where the
  /// number was right or the store was asked already: from then on a root key may be signing for the keys it has.
  [[nodiscard]] bool EndUndecided() noexcept;

private:
  enum class Stage : std::uint8_t
  {
    Finding, // no address was typed: the gate asks on the local network, and nothing was sent to anybody yet
    Committing,
    Opening,
    Confirming, // it has shown its code, and waits for the person to bring the other device's number
    Fetching,
    Adopting
  };
  struct Attempt
  {
    PairingJoiner pairing;
    std::uint32_t number = 0;
    Encoding::PeerAddress address; // where the device that is asked is: as typed, or as it was found
    /// While it is looked for: the first address that answered, and when. A second one ends the asking.
    std::optional<Encoding::PeerAddress> found;
    std::uint64_t foundAtNanoseconds = 0;
    std::uint64_t endsAtNanoseconds = 0;
    Stage stage = Stage::Committing;
    std::vector<Encoding::SignedRecord> events;
    std::size_t eventBytes = 0;
    std::uint64_t sendAtNanoseconds = 0; // when the next message goes, while none is on its way
    std::uint64_t waitNanoseconds = 0;   // how long after a message that was lost
    bool isAsking = false;
  };

  /// With an address the device is asked there, and without one it is looked for on the local network.
  [[nodiscard]] bool Begin(std::uint32_t _number, const std::optional<Encoding::PeerAddress>& _address) noexcept;
  /// The gate is told to ask for a place, or to stop. Nobody waits for its answer.
  void TellGate(const Encoding::BrokerToGate& _asked) noexcept;
  [[nodiscard]] Encoding::JoinState State() noexcept;
  [[nodiscard]] std::optional<Encoding::PairingResult> Confirm(const Encoding::AskConfirmJoin& _confirm) noexcept;
  void Send() noexcept;
  void OnEnded(std::uint64_t _attempt, Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) noexcept;
  /// False when the answer is not one this stage may get: then the join is over.
  [[nodiscard]] bool Take(Encoding::PeerAnswer&& _answer) noexcept;
  void Adopt() noexcept;
  void GiveUp(std::string_view _why) noexcept;

  Platform::Port& m_port;
  Neighbor& m_gate;
  PeerSessions& m_sessions;
  const MachineSigner& m_signer;
  Adopting m_adopting;
  std::optional<Attempt> m_attempt;
  std::uint64_t m_attemptNumber = 0; // so that what an earlier attempt asked is not taken for this one's
  bool m_hasEnded = false;
  bool m_hasGivenUp = false;      // the last asking ended and added nothing, and none was begun since
  bool m_haveTwoAnswered = false; // and it ended because two machines answered at the place
};

} // namespace Neuron::BrokerCore
