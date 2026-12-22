// Crypto/Handshake.h
//
// How two machines agree the keys of a session (ADR-040, Design/Vision.md, "Networking and peer sessions"). It is the
// Noise Protocol Framework (revision 34), pattern XX with the extension for hybrid forward secrecy:
// Noise_XXhfs_25519+MLKEM768_ChaChaPoly_BLAKE2b, in three messages:
//
//   hello   starter to answerer   an X25519 key and an ML-KEM-768 key, both made for this session
//   reply   answerer to starter   the same from the other side, its session key and a payload, encrypted
//   finish  starter to answerer   the starter's session key and a payload, encrypted
//
// The handshake shows that the other end holds the private half of the session key it sent. It does not know whose key
// that is. The payload is where each end proves it, with a certificate the caller made and the caller checks: the
// starter before it sends the finish, the answerer before it believes anything the session carries.
#pragma once

#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/MlKem768.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/X25519.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t HANDSHAKE_HASH_BYTES = 64;
/// What one end needs of the platform's generator for one handshake.
inline constexpr std::size_t HANDSHAKE_RANDOM_BYTES = X25519_KEY_BYTES + MLKEM768_SEED_BYTES;
inline constexpr std::size_t HELLO_BYTES = X25519_KEY_BYTES + MLKEM768_PUBLIC_KEY_BYTES;
/// The sizes of the reply and the finish without their payloads.
inline constexpr std::size_t REPLY_OVERHEAD_BYTES = 2 * X25519_KEY_BYTES + MLKEM768_CIPHERTEXT_BYTES + 3 * AEAD_TAG_BYTES;
inline constexpr std::size_t FINISH_OVERHEAD_BYTES = X25519_KEY_BYTES + 2 * AEAD_TAG_BYTES;

using SessionPublicKey = std::array<std::uint8_t, X25519_KEY_BYTES>;

enum class HandshakeRole
{
  Starter,
  Answerer
};

/// What a finished handshake gives.
struct SessionKeys
{
  SecretBytes<AEAD_KEY_BYTES> sendKey;
  SecretBytes<AEAD_KEY_BYTES> receiveKey;
  /// Names this session, the same at both ends and for no other session. It is not a secret.
  std::array<std::uint8_t, HANDSHAKE_HASH_BYTES> sessionHash{};
};

/// One end of one handshake. Its functions are called in the order of the messages, and each once. A call out of order,
/// a size that does not fit and a message that is not authentic all return false, and end the handshake: every secret
/// is wiped, every later call returns false, and a new handshake has to be started.
class Handshake
{
public:
  /// `_privateKey` is this end's session key, which outlives the handshake. `_prologue` is what both ends have to agree
  /// on beforehand, the version of the protocol for one: if they differ, the reply does not open. `_random` comes from
  /// the platform's generator and is used for this handshake and nothing else.
  Handshake(HandshakeRole _role, const SecretBytes<X25519_KEY_BYTES>& _privateKey, std::span<const std::uint8_t> _prologue,
            std::span<const std::uint8_t, HANDSHAKE_RANDOM_BYTES> _random) noexcept;
  ~Handshake();

  /// A copy where this one is now, with its secrets, to read a message on that may turn out not to be authentic: the copy
  /// ends then, and this one waits for the next. At most one copy of a starter writes a finish, and the others are not used
  /// after that. Two that answered one reply with two payloads would use one key and one nonce twice.
  explicit Handshake(const Handshake& _other) noexcept;
  Handshake& operator=(const Handshake&) = delete;

  // The starter's side.
  [[nodiscard]] bool WriteHello(std::span<std::uint8_t, HELLO_BYTES> _outHello) noexcept;
  /// `_outPayload` is REPLY_OVERHEAD_BYTES smaller than `_reply`. Afterwards PeerKey is known.
  [[nodiscard]] bool ReadReply(std::span<const std::uint8_t> _reply, std::span<std::uint8_t> _outPayload) noexcept;
  /// `_outFinish` is FINISH_OVERHEAD_BYTES larger than `_payload`.
  [[nodiscard]] bool WriteFinish(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outFinish) noexcept;

  // The answerer's side.
  [[nodiscard]] bool ReadHello(std::span<const std::uint8_t, HELLO_BYTES> _hello) noexcept;
  /// `_outReply` is REPLY_OVERHEAD_BYTES larger than `_payload`. Whoever sent the hello can read the payload, whoever
  /// it is.
  [[nodiscard]] bool WriteReply(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outReply) noexcept;
  /// `_outPayload` is FINISH_OVERHEAD_BYTES smaller than `_finish`. Afterwards PeerKey is known.
  [[nodiscard]] bool ReadFinish(std::span<const std::uint8_t> _finish, std::span<std::uint8_t> _outPayload) noexcept;

  /// The other end's session key, once its message has been read, and nothing before that or after a failure.
  [[nodiscard]] std::optional<SessionPublicKey> PeerKey() const noexcept;

  /// The keys of the session, once: after WriteFinish or ReadFinish.
  [[nodiscard]] std::optional<SessionKeys> TakeKeys() noexcept;

private:
  enum class Step
  {
    WriteHello,
    ReadReply,
    WriteFinish,
    ReadHello,
    WriteReply,
    ReadFinish,
    Done,
    Over
  };

  // The framework's SymmetricState: the hash of everything so far, the chaining key, and the key of the cipher with its
  // counter, which lives no longer than the handshake.
  void MixHash(std::span<const std::uint8_t> _data) noexcept;
  void MixKey(std::span<const std::uint8_t> _inputKey) noexcept;
  void DeriveTwoKeys(std::span<const std::uint8_t> _inputKey, SecretBytes<2 * HANDSHAKE_HASH_BYTES>& _outKeys) const noexcept;
  [[nodiscard]] bool EncryptAndHash(std::span<const std::uint8_t> _plaintext, std::span<std::uint8_t> _outSealed) noexcept;
  [[nodiscard]] bool DecryptAndHash(std::span<const std::uint8_t> _sealed, std::span<std::uint8_t> _outPlaintext) noexcept;
  [[nodiscard]] bool MixAgreement(const SecretBytes<X25519_KEY_BYTES>& _privateKey, const SessionPublicKey& _publicKey) noexcept;

  [[nodiscard]] bool DoWriteReply(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outReply) noexcept;
  [[nodiscard]] bool DoReadReply(std::span<const std::uint8_t> _reply, std::span<std::uint8_t> _outPayload) noexcept;
  [[nodiscard]] bool DoWriteFinish(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outFinish) noexcept;
  [[nodiscard]] bool DoReadFinish(std::span<const std::uint8_t> _finish, std::span<std::uint8_t> _outPayload) noexcept;

  [[nodiscard]] bool Advance(bool _isDone, Step _next) noexcept;
  void WipeSecrets() noexcept;

  Step m_step;
  HandshakeRole m_role;
  bool m_isPeerKnown = false;
  std::array<std::uint8_t, HANDSHAKE_HASH_BYTES> m_hash{};
  SecretBytes<HANDSHAKE_HASH_BYTES> m_chainingKey;
  SecretBytes<AEAD_KEY_BYTES> m_cipherKey;
  std::uint64_t m_cipherCounter = 0;
  SecretBytes<X25519_KEY_BYTES> m_privateKey;
  SecretBytes<X25519_KEY_BYTES> m_ephemeralKey;
  // The seed of the starter's ML-KEM key. The answerer uses the first half of it to encapsulate.
  SecretBytes<MLKEM768_SEED_BYTES> m_kemRandom;
  SessionPublicKey m_publicKey{};
  SessionPublicKey m_ephemeralPublicKey{};
  SessionPublicKey m_peerKey{};
  SessionPublicKey m_peerEphemeralKey{};
  std::array<std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> m_peerKemKey{};
};

} // namespace Neuron::Crypto
