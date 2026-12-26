// BrokerCore/PairingDesk.h
//
// The approving device's part in pairing a device by a code (ADR-076, "Pairing by code"): what the person asks at its
// screen, and the three messages of the machine that asks to join, with the key events that machine is handed at the end.
//
// A pairing is open only once the person opened it here, for five minutes, and there is one at a time. Opening it gives
// a number, which the person types at the joining machine with this device's address. Whoever dials meanwhile is a
// peer of the pairing kind and may send the pairing's messages (BrokerCore/TakenMessages.h), and the first that sends a
// commitment with that number is the one this pairing is with. A stranger does not have the number, so it can't take
// the pairing's place, and what it sends ends its connection. A wrong code is the person's to type, three times at most.
//
// A code that matches admits nothing by itself: the screen shows the keys, and a root key signs the event that adds
// them, as it signs any other (BrokerCore/IdentityDesk.h). Once that event counts, the joining machine is handed the
// key events, for as long as the pairing lasts.
#pragma once

#include "BrokerCore/OwnerDoor.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerMessages.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The device that a log names with a machine's keys, and how it stands.
struct KeysOwner
{
  Crypto::Hash256 device{};
  Encoding::KeysStanding standing = Encoding::KeysStanding::New;
  /// Both groups of keys are that device's. With the signing keys alone it is the same machine, and no honest one:
  /// the two are drawn together.
  bool hasBoth = false;
};

/// What a log says of a machine's keys before anybody signs for them. An accepted device with these signing keys comes
/// first: a root key signed for them already. Then a suspended device, then a removed one, and for those either group of
/// keys is enough. A machine that comes back with its signing keys and other unwrapping keys is still that machine.
/// Nothing when no device has them, or when the event that added it was dropped as spent (ADR-033).
[[nodiscard]] std::optional<KeysOwner> OwnerOfKeys(const KeyLog& _log, const Encoding::KeyGroup& _signingKeys,
                                                   const Encoding::KeyGroup& _unwrappingKeys) noexcept;

class PairingDesk
{
public:
  /// An answer for the joining machine, or none: then the connection the message came over is ended.
  using OnReceived = std::function<void(std::optional<Encoding::PeerAnswer>&&)>;

  /// The parts outlive the desk.
  explicit PairingDesk(ServingParts& _parts) noexcept;

  PairingDesk(const PairingDesk&) = delete;
  PairingDesk& operator=(const PairingDesk&) = delete;

  /// What the person asks, as the owner's door hands it on. The answer is given once.
  void Serve(std::span<const std::uint8_t> _body, OwnerDoor::OnAnswer&& _onAnswer) noexcept;
  /// A pairing message from the peer of that name. The answer is given once, at once or when the store has answered.
  void Receive(const Crypto::Hash256& _joiner, Encoding::PeerRequest&& _request, OnReceived&& _onReceived) noexcept;

  /// Whether the person has a pairing open here. A device opens one or asks a storage node to store for it, never both
  /// at once (ADR-131).
  [[nodiscard]] bool IsOpen() const noexcept;
  /// Ends a pairing whose time is up.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Open
  {
    std::uint32_t number = 0;
    std::uint64_t endsAtNanoseconds = 0;
    Crypto::Hash256 joiner{};                // whom the pairing is with, once there is an approver
    std::optional<PairingApprover> approver; // from the first commitment that came with the number
    /// What the joining machine is handed: the store's key events, read once the machine was added.
    std::optional<std::vector<Encoding::SignedRecord>> log;
    bool isReadingLog = false;
  };
  [[nodiscard]] static Encoding::PairingLog PartOf(std::span<const Encoding::SignedRecord> _log, std::uint64_t _start) noexcept;

  [[nodiscard]] std::optional<Encoding::PeerAnswer> Take(Open& _pairing, const Crypto::Hash256& _joiner,
                                                         const Encoding::PairingCommit& _commit) noexcept;
  [[nodiscard]] std::optional<Encoding::PeerAnswer> Take(Open& _pairing, const Crypto::Hash256& _joiner,
                                                         const Encoding::PairingOpen& _open) noexcept;
  void Fetch(Open& _pairing, const Crypto::Hash256& _joiner, const Encoding::PairingFetch& _fetch, OnReceived&& _onReceived) noexcept;
  [[nodiscard]] Encoding::PairingResult TypeCode(Open& _pairing, std::uint32_t _code) noexcept;
  [[nodiscard]] Encoding::PairingResult OpenOne() noexcept;
  /// The device that an event that counts adds with exactly the keys that were admitted, where it is accepted.
  [[nodiscard]] std::optional<Crypto::Hash256> AddedAs(const PairingOpening& _opening) const noexcept;
  [[nodiscard]] std::optional<Crypto::Hash256> Identity() const noexcept;
  /// Whether this device may approve a pairing as the log stands now: yours, not suspended, and somebody sits at it.
  [[nodiscard]] bool MayApprove() const noexcept;
  [[nodiscard]] std::optional<Crypto::Hash256> OwnKeys() const noexcept;
  void Close() noexcept;
  /// Has the gate wait at the pairing's place on the local network, or leave it. Nobody waits for its answer.
  void TellGate(const Encoding::BrokerToGate& _asked) noexcept;

  ServingParts& m_parts;
  std::optional<Open> m_open;
};

} // namespace Neuron::BrokerCore
