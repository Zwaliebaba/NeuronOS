// BrokerCore/SessionProofs.h
//
// How this machine shows in a session who it is, and how it is shown who the other one is (ADR-074, ADR-124). It draws
// the session keys, has them signed for, and checks the proof of another machine: against the key-event log where the log
// names that machine's keys, and otherwise against the keys this machine was told.
//
// A session key is in this process's memory and nowhere else. So there is none to steal from a disk or a backup, and a
// broker that starts again draws another.
//
// One machine is of one kind. The keys of a device that was ever added are judged by the log and by nothing else: a
// device that was removed or suspended is no peer, whoever was told its keys.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/TrustedClock.h"
#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Platform/Port.h"
#include "Session/PeerName.h"
#include "Session/SessionIdentity.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long a session key is used to begin sessions with.
inline constexpr std::uint64_t SESSION_KEY_NANOSECONDS = NANOSECONDS_PER_SECOND * 3600 * 24;
/// How long the other end takes it: for as long as it is used, and as much longer as two clocks may differ.
inline constexpr std::uint64_t SESSION_CERTIFICATE_NANOSECONDS = SESSION_KEY_NANOSECONDS + FRESHNESS_NANOSECONDS;

/// Who this machine is in its sessions: a device of an identity, or a machine with keys and nothing else. Exactly one of
/// the two is there, and outlives whoever is given this.
struct SessionSelf
{
  const LocalIdentity* identity = nullptr; // it has its signer
  const MachineSigner* machine = nullptr;
  const TrustedClock* clock = nullptr; // the identity's own where there is one

  /// As the session names this machine to itself.
  [[nodiscard]] Session::PeerName Name() const noexcept
  {
    return identity != nullptr ? Session::PeerName{.kind = Session::PeerKind::Device, .name = identity->Self()}
                               : Session::PeerName{.kind = Session::PeerKind::Machine, .name = machine->Name()};
  }
};

class SessionProofs final : public Session::SessionIdentity
{
public:
  /// The port and what `_self` points to outlive this.
  SessionProofs(Platform::Port& _port, const SessionSelf& _self) noexcept;

  /// The machines that are known by their keys from here on. One whose keys do not encode is left out.
  void SetMachines(std::span<const Encoding::KeyGroup> _machines) noexcept;
  /// Those of them that are peers now, by name: the ones whose keys the log does not name as a device's.
  [[nodiscard]] std::vector<Crypto::Hash256> Machines() const noexcept;

  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> OwnKey() noexcept override;
  /// Goes by the log or the keys this machine was told, the clock and the proof alone. It does not ask that everything the
  /// working key's certificate cites is here, and keeps nothing of what it was shown: the key events and the certificate
  /// come by sync, over this session.
  [[nodiscard]] std::optional<Session::PeerName> OwnerOf(const Crypto::SessionPublicKey& _sessionKey,
                                                         std::span<const std::uint8_t> _proof) noexcept override;
  /// Goes by the log and the keys this machine was told. A suspension and its lift may come together, and then the device
  /// counts all the time, and the working key it had before them does not.
  [[nodiscard]] bool StillStands(const Session::PeerName& _peer, std::span<const std::uint8_t> _proof) noexcept override;

private:
  /// Whether the log names these keys as a device's, whatever became of that device.
  [[nodiscard]] bool IsOfTheLog(const Crypto::Hash256& _machineKeys) const noexcept;
  /// Whether the log lets the device speak with the working key that this certificate names.
  [[nodiscard]] bool IsKeyAccepted(const Encoding::WorkingKeyCertificate& _certificate) const noexcept;
  /// Whether the keys signed for the session key, themselves or by way of a working key. Where they did it by a working
  /// key, its certificate is written to `_outCertificate`.
  [[nodiscard]] bool ShowsKey(const Encoding::SessionProof& _proof, const Crypto::Hash256& _machineKeys,
                              const Crypto::SessionPublicKey& _sessionKey,
                              std::optional<Encoding::WorkingKeyCertificate>& _outCertificate) const noexcept;
  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> MakeKey(std::uint64_t _issuedAtNanoseconds) const noexcept;
  /// Whether something that was signed for a time counts now.
  [[nodiscard]] bool IsInForce(std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds) const noexcept;

  Platform::Port& m_port;
  SessionSelf m_self;
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_machines; // by name; bounded by whoever sets them
  std::shared_ptr<const Session::OwnSessionKey> m_key;
  std::uint64_t m_madeNanoseconds = 0;     // by the monotonic clock
  std::uint64_t m_issuedAtNanoseconds = 0; // by the machine's time
};

} // namespace Neuron::BrokerCore
