// Session/SessionIdentity.h
//
// Who this machine is in a session, and who the other one is (ADR-074). The session knows neither the key-event log nor a
// signing key, so whoever owns it answers both questions: the identity broker, and in the tests a made-up household.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/Handshake.h"
#include "Crypto/SecretBytes.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Session
{

/// R8: a public aggregate, so plain fields.
struct OwnSessionKey
{
  Crypto::SecretBytes<Crypto::X25519_KEY_BYTES> privateKey;
  std::vector<std::uint8_t> proof; // that the public half is this device's
};

class SessionIdentity
{
public:
  SessionIdentity() = default;
  virtual ~SessionIdentity() = default;
  SessionIdentity(const SessionIdentity&) = delete;
  SessionIdentity& operator=(const SessionIdentity&) = delete;

  /// The key to begin a handshake with now, or none when there is none, and then no session is made. A handshake under way
  /// keeps the key it began with when a later call gives another.
  [[nodiscard]] virtual std::shared_ptr<const OwnSessionKey> OwnKey() noexcept = 0;

  /// The device that the proof shows this session key to belong to, or none when it shows nothing. The other end holds the
  /// private half: the handshake has proved that. Whether the device is a peer is for the session to ask.
  [[nodiscard]] virtual std::optional<Crypto::Hash256> OwnerOf(const Crypto::SessionPublicKey& _sessionKey,
                                                               std::span<const std::uint8_t> _proof) noexcept = 0;

  /// Whether what OwnerOf took as this device's still stands. That it has run out since is no reason to say no: a session
  /// ends by its own clock. That the device withdrew the key in it is.
  [[nodiscard]] virtual bool StillStands(const Crypto::Hash256& _device, std::span<const std::uint8_t> _proof) noexcept = 0;
};

} // namespace Neuron::Session
