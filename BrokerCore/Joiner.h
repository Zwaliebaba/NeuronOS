// BrokerCore/Joiner.h
//
// How a machine that is no device of anyone's becomes one (ADR-076, "Pairing by code"; ADR-125). It is the joining
// device's part of BrokerCore/Pairing.h, and what follows it.
//
// It begins only when a person asks at this machine, with the address of the device that approves and the number that
// device shows. It never begins by itself, and not again after a restart: a machine that dialled without being asked
// would show its keys to whoever answers. Then it sends the three messages and shows the code on its console.
//
// It asks for no key events yet. Whoever answered it may be anybody, and a machine that took what it was handed would
// become a device of that somebody's identity. So it waits for the person to bring the number that the approving
// device shows when the code matched there (BrokerCore/Pairing.h, PairingConfirmationOf). Then it asks for the key
// events until it is handed them or the five minutes have passed.
//
// What it is handed, it judges by itself: the events have to be of the identity that the code was of, and an event
// that counts among them has to add a device with this machine's keys. Then it draws a working key, signs its first
// certificate with the keys it was added with, and commits the events, the certificate and its keys as a device's in
// one commit. The broker starts again and finds an identity.
#pragma once

#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/TrustedClock.h"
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

/// How long the first certificate of a working key is in force. The device renews it as any other.
inline constexpr std::uint64_t FIRST_CERTIFICATE_SECONDS = std::uint64_t{365} * 24 * 60 * 60;
/// How much of a log goes into one commit of the store, which holds 64 entries: an event and its signatures are two.
inline constexpr std::size_t COMMIT_PART_EVENTS_MAX = 30;
inline constexpr std::size_t COMMIT_PART_BYTES_MAX = std::size_t{2} * 1024 * 1024;

class Joiner
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;

  /// All of them outlive this.
  Joiner(Platform::Port& _port, Neighbor& _store, PeerSessions& _sessions, const TrustedClock& _clock,
         const MachineSigner& _signer) noexcept;

  Joiner(const Joiner&) = delete;
  Joiner& operator=(const Joiner&) = delete;

  /// What the person asks at this machine, as the runtime hands it on. The answer is given once.
  void Ask(std::span<const std::uint8_t> _request, OnAnswer&& _onAnswer) noexcept;

  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;
  /// The store was asked to keep this machine as a device. Kept or not, the broker starts again and reads what is there.
  [[nodiscard]] bool HasEnded() const noexcept;

private:
  enum class Stage : std::uint8_t
  {
    Committing,
    Opening,
    Confirming, // it has shown its code, and waits for the person to bring the other device's number
    Fetching,
    Adopting
  };
  /// What the handed log comes to, once it was judged here.
  struct Adoption
  {
    Crypto::Hash256 identity{};
    Crypto::Hash256 device{};                          // this machine, by the event that adds it
    Encoding::LogPosition position;                    // the lifts that its first certificate names
    std::optional<std::vector<std::uint8_t>> withheld; // the record of the devices it was told are suspended
    std::vector<Encoding::SignedRecord> events;        // what the store has yet to keep, in the order it takes them
  };
  struct Attempt
  {
    PairingJoiner pairing;
    std::uint32_t number = 0;
    std::uint64_t endsAtNanoseconds = 0;
    Stage stage = Stage::Committing;
    std::vector<Encoding::SignedRecord> events;
    std::size_t eventBytes = 0;
    std::uint64_t sendAtNanoseconds = 0; // when the next message goes, while none is on its way
    std::uint64_t waitNanoseconds = 0;   // how long after a message that was lost
    bool isAsking = false;
    std::optional<Adoption> adoption;
  };

  [[nodiscard]] bool Begin(const Encoding::AskJoin& _join) noexcept;
  [[nodiscard]] std::optional<Encoding::PairingResult> Confirm(const Encoding::AskConfirmJoin& _confirm) noexcept;
  void Send() noexcept;
  void OnEnded(std::uint64_t _attempt, Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) noexcept;
  /// False when the answer is not one this stage may get: then the join is over.
  [[nodiscard]] bool Take(Encoding::PeerAnswer&& _answer) noexcept;
  void Adopt() noexcept;
  void CommitPart() noexcept;
  void ReadKeys() noexcept;
  void Finish(const Encoding::MachineKeys& _keys) noexcept;
  void GiveUp(std::string_view _why) noexcept;

  Platform::Port& m_port;
  Neighbor& m_store;
  PeerSessions& m_sessions;
  const TrustedClock& m_clock;
  const MachineSigner& m_signer;
  std::optional<Attempt> m_attempt;
  std::uint64_t m_attemptNumber = 0; // so that what an earlier attempt asked is not taken for this one's
  bool m_hasEnded = false;
};

} // namespace Neuron::BrokerCore
