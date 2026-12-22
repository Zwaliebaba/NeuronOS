// BrokerCore/SessionProofs.h
//
// How this device shows in a session who it is, and how it is shown who the other one is (ADR-074). It draws the session
// keys, has the working key sign for them, and checks the proof of another device against the key-event log.
//
// A session key is in this process's memory and nowhere else. So there is none to steal from a disk or a backup, and a
// broker that starts again draws another.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/TrustedClock.h"
#include "Crypto/Hash256.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Platform/Port.h"
#include "Session/SessionIdentity.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

/// How long a session key is used to begin sessions with.
inline constexpr std::uint64_t SESSION_KEY_NANOSECONDS = NANOSECONDS_PER_SECOND * 3600 * 24;
/// How long the other end takes it: for as long as it is used, and as much longer as two clocks may differ.
inline constexpr std::uint64_t SESSION_CERTIFICATE_NANOSECONDS = SESSION_KEY_NANOSECONDS + FRESHNESS_NANOSECONDS;

class SessionProofs final : public Session::SessionIdentity
{
public:
  /// Both outlive this. The identity has its signer.
  SessionProofs(Platform::Port& _port, const LocalIdentity& _identity) noexcept;

  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> OwnKey() noexcept override;
  /// Goes by the log, the clock and the proof alone. It does not ask that everything the working key's certificate cites is
  /// here, and keeps nothing of what it was shown: the key events and the certificate come by sync, over this session.
  [[nodiscard]] std::optional<Crypto::Hash256> OwnerOf(const Crypto::SessionPublicKey& _sessionKey,
                                                       std::span<const std::uint8_t> _proof) noexcept override;
  /// Goes by the log alone. A suspension and its lift may come together, and then the device counts all the time, and the
  /// working key it had before them does not.
  [[nodiscard]] bool StillStands(const Crypto::Hash256& _device, std::span<const std::uint8_t> _proof) noexcept override;

private:
  /// Whether the log lets the device speak with the working key that this certificate names.
  [[nodiscard]] bool IsKeyAccepted(const Encoding::WorkingKeyCertificate& _certificate) const noexcept;
  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> MakeKey(std::uint64_t _issuedAtNanoseconds) const noexcept;
  /// Whether something that was signed for a time counts now.
  [[nodiscard]] bool IsInForce(std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds) const noexcept;

  Platform::Port& m_port;
  const LocalIdentity& m_identity;
  std::shared_ptr<const Session::OwnSessionKey> m_key;
  std::uint64_t m_madeNanoseconds = 0;     // by the monotonic clock
  std::uint64_t m_issuedAtNanoseconds = 0; // by the device's time
};

} // namespace Neuron::BrokerCore
