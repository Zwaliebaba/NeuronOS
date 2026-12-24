// Session/KeyAgreement.h
//
// One end of one handshake as the session speaks it (ADR-074): the three messages of Crypto/Handshake.h, each behind the
// version, with an introduction in the second and the third. It gives the keys only once it knows whose they are.
//
// A reply or a finish that is wrong in any way changes nothing: whoever can send one can't end the handshake with it. The
// handshake of Crypto wipes itself then, and is begun again here from what it was begun with, up to the same place.
#pragma once

#include "Crypto/Handshake.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/Datagram.h"
#include "Session/Randomness.h"
#include "Session/SessionIdentity.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Session
{

/// What an end has when its handshake is done.
struct Agreed
{
  PeerName peer;
  std::vector<std::uint8_t> proof; // that the other end showed for being that peer
  Crypto::SessionKeys keys;
  std::vector<std::uint8_t> finish; // which the starter has to send, and which is empty at the answerer
};

class KeyAgreement
{
public:
  /// The starter's end, with its hello written. Nothing without randomness or a session key. The identity outlives it.
  [[nodiscard]] static std::unique_ptr<KeyAgreement> Start(SessionIdentity& _identity, Randomness& _randomness,
                                                           Encoding::ConnectionId _starterId) noexcept;
  /// The answerer's end, with its reply written. Nothing when the hello is not one of this version, too.
  [[nodiscard]] static std::unique_ptr<KeyAgreement> Answer(SessionIdentity& _identity, Randomness& _randomness,
                                                            std::span<const std::uint8_t> _hello, Encoding::ConnectionId _starterId,
                                                            Encoding::ConnectionId _answererId) noexcept;

  /// The starter's hello, or the answerer's reply. The same bytes every time, for as often as they have to be sent.
  [[nodiscard]] const std::vector<std::uint8_t>& Message() const noexcept;

  /// Reads the reply, and writes the finish if it is from the peer that was asked for. The finish names this machine, so
  /// it is written for nobody else. Where another peer showed that the reply is its own, `_outAnother` names it.
  [[nodiscard]] std::optional<Agreed> TakeReply(std::span<const std::uint8_t> _reply, Encoding::ConnectionId _answererId,
                                                const PeerName& _askedFor, std::optional<PeerName>& _outAnother) noexcept;
  /// Reads the finish. One that is not authentic changes nothing. One that is, and shows nothing, ends the handshake.
  [[nodiscard]] std::optional<Agreed> TakeFinish(std::span<const std::uint8_t> _finish) noexcept;
  /// Whether no message can bring anything any more.
  [[nodiscard]] bool IsOver() const noexcept;

  // R16: made by the two functions above alone, each for one handshake.
  KeyAgreement(SessionIdentity& _identity, std::shared_ptr<const OwnSessionKey>&& _ownKey, Encoding::ConnectionId _starterId,
               Encoding::ConnectionId _answererId) noexcept;

private:
  struct Shown
  {
    PeerName peer;
    std::vector<std::uint8_t> proof;
  };

  [[nodiscard]] static std::unique_ptr<KeyAgreement> Make(SessionIdentity& _identity, Randomness& _randomness, Crypto::HandshakeRole _role,
                                                          std::span<const std::uint8_t> _hello, Encoding::ConnectionId _starterId,
                                                          Encoding::ConnectionId _answererId) noexcept;
  /// Takes the handshake up to where its own message is written. The hello is the one the answerer answers.
  [[nodiscard]] bool Begin(Crypto::HandshakeRole _role, const Crypto::SecretBytes<Crypto::HANDSHAKE_RANDOM_BYTES>& _random,
                           std::span<const std::uint8_t> _hello) noexcept;
  [[nodiscard]] std::vector<std::uint8_t> OwnIntroduction() const noexcept;
  /// Whose introduction it is, when it is about this connection and the proof fits the key the handshake showed. At
  /// the starter `_dialled` is whom its dial asked for, and at the answerer null.
  [[nodiscard]] std::optional<Shown> ShownBy(const PeerName* _dialled, const Crypto::Handshake& _handshake,
                                             std::span<const std::uint8_t> _introduction) const noexcept;

  SessionIdentity& m_identity;
  std::shared_ptr<const OwnSessionKey> m_ownKey;
  std::unique_ptr<Crypto::Handshake> m_handshake; // from Make on, until it has given its keys or can't any more
  Encoding::ConnectionId m_starterId;
  Encoding::ConnectionId m_answererId; // zero at the starter until the reply has come
  std::vector<std::uint8_t> m_message;
};

} // namespace Neuron::Session
