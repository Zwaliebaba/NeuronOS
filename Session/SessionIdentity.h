// Session/SessionIdentity.h
//
// Who this machine is in a session, and who the other one is (ADR-074). The session knows neither the key-event log nor a
// signing key, so whoever owns it answers both questions: the identity broker, and in the tests a made-up household.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/Handshake.h"
#include "Crypto/SecretBytes.h"
#include "Session/PeerName.h"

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

/// Which end of a handshake this machine is. Some peers are only ever dialed, and some only ever answered.
enum class HandshakeRole : std::uint8_t
{
  Starter = 1, // this machine sent the hello, to an address it chose
  Answerer = 2 // it was sent one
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

  /// Whom the proof shows this session key to belong to, or none when it shows nothing. The other end holds the private
  /// half: the handshake has proved that. Whether that is a peer is for the session to ask. The kind is the answerer's to
  /// say: a proof never names its own, and one machine is of one kind at most (ADR-124).
  [[nodiscard]] virtual std::optional<PeerName> OwnerOf(HandshakeRole _role, const Crypto::SessionPublicKey& _sessionKey,
                                                        std::span<const std::uint8_t> _proof) noexcept = 0;

  /// The same for the reply to a dial of this machine's own, which asked for `_dialled`. A machine dials for more than
  /// one reason at a time, and what a reply shows may count for one dial and not for another: so whoever judges it is
  /// told which dial it answers (ADR-131). Unless it is said otherwise, every dial is judged alike.
  [[nodiscard]] virtual std::optional<PeerName> AnswererOf(const PeerName& /*_dialled*/, const Crypto::SessionPublicKey& _sessionKey,
                                                           std::span<const std::uint8_t> _proof) noexcept
  {
    return OwnerOf(HandshakeRole::Starter, _sessionKey, _proof);
  }

  /// Whether what OwnerOf took as this peer's still stands. That it has run out since is no reason to say no: a session
  /// ends by its own clock. That the peer withdrew the key in it is, and so is
  /// that it is of another kind now.
  [[nodiscard]] virtual bool StillStands(const PeerName& _peer, std::span<const std::uint8_t> _proof) noexcept = 0;
};

} // namespace Neuron::Session
