// Crypto/Handshake.cpp
//
// Written from the Noise Protocol Framework, revision 34, sections 5.2 and 5.3, and "KEM-based Hybrid Forward Secrecy
// for Noise", revision 1. The tokens in the comments are theirs: e and s are a public key sent, ee, es and se an
// agreement of two keys, e1 the key of the KEM and ekem1 its ciphertext.
#include "pch.h"
#include "Crypto/Handshake.h"
#include "Crypto/Blake2b.h"
#include "Crypto/Hkdf.h"
#include "Crypto/SecureWipe.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <string_view>

namespace Neuron::Crypto
{

namespace
{

constexpr std::string_view PROTOCOL_NAME = "Noise_XXhfs_25519+MLKEM768_ChaChaPoly_BLAKE2b";
static_assert(PROTOCOL_NAME.size() <= HANDSHAKE_HASH_BYTES, "a longer name would have to be hashed");

constexpr std::size_t SEALED_KEY_BYTES = X25519_KEY_BYTES + AEAD_TAG_BYTES;
constexpr std::size_t SEALED_KEM_BYTES = MLKEM768_CIPHERTEXT_BYTES + AEAD_TAG_BYTES;
constexpr std::size_t REPLY_KEY_OFFSET = X25519_KEY_BYTES + SEALED_KEM_BYTES;
constexpr std::size_t REPLY_PAYLOAD_OFFSET = REPLY_KEY_OFFSET + SEALED_KEY_BYTES;
static_assert(REPLY_PAYLOAD_OFFSET + AEAD_TAG_BYTES == REPLY_OVERHEAD_BYTES);
static_assert(SEALED_KEY_BYTES + AEAD_TAG_BYTES == FINISH_OVERHEAD_BYTES);

} // namespace

Handshake::Handshake(HandshakeRole _role, const SecretBytes<X25519_KEY_BYTES>& _privateKey, std::span<const std::uint8_t> _prologue,
                     std::span<const std::uint8_t, HANDSHAKE_RANDOM_BYTES> _random) noexcept
  : m_step(_role == HandshakeRole::Starter ? Step::WriteHello : Step::ReadHello),
    m_role(_role)
{
  std::ranges::copy(_privateKey.View(), m_privateKey.Fill().begin());
  std::ranges::copy(_random.first<X25519_KEY_BYTES>(), m_ephemeralKey.Fill().begin());
  std::ranges::copy(_random.last<MLKEM768_SEED_BYTES>(), m_kemRandom.Fill().begin());
  X25519PublicKey(m_privateKey.View(), m_publicKey);
  X25519PublicKey(m_ephemeralKey.View(), m_ephemeralPublicKey);

  // InitializeSymmetric: a name that fits is filled up with zeros. Then the prologue.
  std::ranges::copy(PROTOCOL_NAME, m_hash.begin());
  std::ranges::copy(m_hash, m_chainingKey.Fill().begin());
  MixHash(_prologue);
}

Handshake::Handshake(const Handshake& _other) noexcept
  : m_step(_other.m_step),
    m_role(_other.m_role),
    m_isPeerKnown(_other.m_isPeerKnown),
    m_hash(_other.m_hash),
    m_cipherCounter(_other.m_cipherCounter),
    m_publicKey(_other.m_publicKey),
    m_ephemeralPublicKey(_other.m_ephemeralPublicKey),
    m_peerKey(_other.m_peerKey),
    m_peerEphemeralKey(_other.m_peerEphemeralKey),
    m_peerKemKey(_other.m_peerKemKey)
{
  std::ranges::copy(_other.m_chainingKey.View(), m_chainingKey.Fill().begin());
  std::ranges::copy(_other.m_cipherKey.View(), m_cipherKey.Fill().begin());
  std::ranges::copy(_other.m_privateKey.View(), m_privateKey.Fill().begin());
  std::ranges::copy(_other.m_ephemeralKey.View(), m_ephemeralKey.Fill().begin());
  std::ranges::copy(_other.m_kemRandom.View(), m_kemRandom.Fill().begin());
}

Handshake::~Handshake() = default;

void Handshake::WipeSecrets() noexcept
{
  for (const std::span<std::uint8_t> secret : {std::span<std::uint8_t>(m_chainingKey.Fill()), std::span<std::uint8_t>(m_cipherKey.Fill()),
                                               std::span<std::uint8_t>(m_privateKey.Fill()), std::span<std::uint8_t>(m_ephemeralKey.Fill()),
                                               std::span<std::uint8_t>(m_kemRandom.Fill())})
  {
    SecureWipe(secret.data(), secret.size());
  }
}

bool Handshake::Advance(bool _isDone, Step _next) noexcept
{
  m_step = _isDone ? _next : Step::Over;
  if (!_isDone)
  {
    WipeSecrets();
    m_isPeerKnown = false;
  }
  return _isDone;
}

void Handshake::MixHash(std::span<const std::uint8_t> _data) noexcept
{
  Blake2bStream stream;
  stream.Add(m_hash);
  stream.Add(_data);
  stream.Finish(m_hash);
}

// The framework's HKDF with two results: RFC 5869, with the chaining key as salt and no info.
void Handshake::DeriveTwoKeys(std::span<const std::uint8_t> _inputKey, SecretBytes<2 * HANDSHAKE_HASH_BYTES>& _outKeys) const noexcept
{
  SecretBytes<HMAC_BYTES> extracted;
  HkdfExtract(m_chainingKey.View(), _inputKey, extracted);
  // Two blocks are far below the most HKDF gives, so it can't refuse.
  static_cast<void>(HkdfExpand(extracted.View(), {}, _outKeys.Fill()));
}

void Handshake::MixKey(std::span<const std::uint8_t> _inputKey) noexcept
{
  SecretBytes<2 * HANDSHAKE_HASH_BYTES> keys;
  DeriveTwoKeys(_inputKey, keys);
  std::ranges::copy(keys.View().first<HANDSHAKE_HASH_BYTES>(), m_chainingKey.Fill().begin());
  std::ranges::copy(keys.View().subspan<HANDSHAKE_HASH_BYTES, AEAD_KEY_BYTES>(), m_cipherKey.Fill().begin());
  m_cipherCounter = 0;
}

// An agreement that gives zeros was made with a point no honest end sends, and ends the handshake.
bool Handshake::MixAgreement(const SecretBytes<X25519_KEY_BYTES>& _privateKey, const SessionPublicKey& _publicKey) noexcept
{
  SecretBytes<X25519_KEY_BYTES> shared;
  if (!X25519(_privateKey.View(), _publicKey, shared.Fill()))
  {
    return false;
  }
  MixKey(shared.View());
  return true;
}

// Only called once there is a cipher key, so there is always something to encrypt with.
bool Handshake::EncryptAndHash(std::span<const std::uint8_t> _plaintext, std::span<std::uint8_t> _outSealed) noexcept
{
  std::array<std::uint8_t, AEAD_NONCE_BYTES> nonce{};
  CoreLibrary::StoreLe64(nonce.data() + 4, m_cipherCounter);
  ++m_cipherCounter;
  if (!AeadSeal(m_cipherKey.View(), nonce, m_hash, _plaintext, _outSealed))
  {
    return false;
  }
  MixHash(_outSealed);
  return true;
}

bool Handshake::DecryptAndHash(std::span<const std::uint8_t> _sealed, std::span<std::uint8_t> _outPlaintext) noexcept
{
  std::array<std::uint8_t, AEAD_NONCE_BYTES> nonce{};
  CoreLibrary::StoreLe64(nonce.data() + 4, m_cipherCounter);
  ++m_cipherCounter;
  if (!AeadOpen(m_cipherKey.View(), nonce, m_hash, _sealed, _outPlaintext))
  {
    return false;
  }
  MixHash(_sealed);
  return true;
}

// -> e, e1. There is no key yet, so both go as they are, and so would a payload: there is none, and hashing nothing
// is the framework's last step of the message.
bool Handshake::WriteHello(std::span<std::uint8_t, HELLO_BYTES> _outHello) noexcept
{
  if (m_step != Step::WriteHello)
  {
    return Advance(false, Step::Over);
  }
  const MlKem768PrivateKey kemKey(m_kemRandom.View());
  std::ranges::copy(m_ephemeralPublicKey, _outHello.begin());
  std::ranges::copy(kemKey.PublicKey(), _outHello.last<MLKEM768_PUBLIC_KEY_BYTES>().begin());
  MixHash(m_ephemeralPublicKey);
  MixHash(kemKey.PublicKey());
  MixHash({});
  return Advance(true, Step::ReadReply);
}

bool Handshake::ReadHello(std::span<const std::uint8_t, HELLO_BYTES> _hello) noexcept
{
  if (m_step != Step::ReadHello)
  {
    return Advance(false, Step::Over);
  }
  std::ranges::copy(_hello.first<X25519_KEY_BYTES>(), m_peerEphemeralKey.begin());
  std::ranges::copy(_hello.last<MLKEM768_PUBLIC_KEY_BYTES>(), m_peerKemKey.begin());
  MixHash(m_peerEphemeralKey);
  MixHash(m_peerKemKey);
  MixHash({});
  return Advance(true, Step::WriteReply);
}

bool Handshake::WriteReply(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outReply) noexcept
{
  return Advance(m_step == Step::WriteReply && DoWriteReply(_payload, _outReply), Step::ReadFinish);
}

// <- e, ee, ekem1, s, es, and the payload.
bool Handshake::DoWriteReply(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outReply) noexcept
{
  if (_outReply.size() < REPLY_OVERHEAD_BYTES || _outReply.size() - REPLY_OVERHEAD_BYTES != _payload.size())
  {
    return false;
  }
  std::ranges::copy(m_ephemeralPublicKey, _outReply.begin());
  MixHash(m_ephemeralPublicKey);
  if (!MixAgreement(m_ephemeralKey, m_peerEphemeralKey))
  {
    return false;
  }

  std::array<std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> kemCiphertext{};
  SecretBytes<MLKEM768_SHARED_BYTES> kemShared;
  if (!MlKem768Encapsulate(m_peerKemKey, m_kemRandom.View().first<MLKEM768_RANDOM_BYTES>(), kemCiphertext, kemShared.Fill()) ||
      !EncryptAndHash(kemCiphertext, _outReply.subspan(X25519_KEY_BYTES, SEALED_KEM_BYTES)))
  {
    return false;
  }
  MixKey(kemShared.View());

  return EncryptAndHash(m_publicKey, _outReply.subspan(REPLY_KEY_OFFSET, SEALED_KEY_BYTES)) &&
         MixAgreement(m_privateKey, m_peerEphemeralKey) && EncryptAndHash(_payload, _outReply.subspan(REPLY_PAYLOAD_OFFSET));
}

bool Handshake::ReadReply(std::span<const std::uint8_t> _reply, std::span<std::uint8_t> _outPayload) noexcept
{
  return Advance(m_step == Step::ReadReply && DoReadReply(_reply, _outPayload), Step::WriteFinish);
}

bool Handshake::DoReadReply(std::span<const std::uint8_t> _reply, std::span<std::uint8_t> _outPayload) noexcept
{
  if (_reply.size() < REPLY_OVERHEAD_BYTES || _reply.size() - REPLY_OVERHEAD_BYTES != _outPayload.size())
  {
    return false;
  }
  std::ranges::copy(_reply.first<X25519_KEY_BYTES>(), m_peerEphemeralKey.begin());
  MixHash(m_peerEphemeralKey);
  if (!MixAgreement(m_ephemeralKey, m_peerEphemeralKey))
  {
    return false;
  }

  std::array<std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> kemCiphertext{};
  if (!DecryptAndHash(_reply.subspan(X25519_KEY_BYTES, SEALED_KEM_BYTES), kemCiphertext))
  {
    return false;
  }
  SecretBytes<MLKEM768_SHARED_BYTES> kemShared;
  MlKem768PrivateKey(m_kemRandom.View()).Decapsulate(kemCiphertext, kemShared.Fill());
  MixKey(kemShared.View());

  m_isPeerKnown = DecryptAndHash(_reply.subspan(REPLY_KEY_OFFSET, SEALED_KEY_BYTES), m_peerKey) &&
                  MixAgreement(m_ephemeralKey, m_peerKey) && DecryptAndHash(_reply.subspan(REPLY_PAYLOAD_OFFSET), _outPayload);
  return m_isPeerKnown;
}

bool Handshake::WriteFinish(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outFinish) noexcept
{
  return Advance(m_step == Step::WriteFinish && DoWriteFinish(_payload, _outFinish), Step::Done);
}

// -> s, se, and the payload.
bool Handshake::DoWriteFinish(std::span<const std::uint8_t> _payload, std::span<std::uint8_t> _outFinish) noexcept
{
  if (_outFinish.size() < FINISH_OVERHEAD_BYTES || _outFinish.size() - FINISH_OVERHEAD_BYTES != _payload.size())
  {
    return false;
  }
  return EncryptAndHash(m_publicKey, _outFinish.first(SEALED_KEY_BYTES)) && MixAgreement(m_privateKey, m_peerEphemeralKey) &&
         EncryptAndHash(_payload, _outFinish.subspan(SEALED_KEY_BYTES));
}

bool Handshake::ReadFinish(std::span<const std::uint8_t> _finish, std::span<std::uint8_t> _outPayload) noexcept
{
  return Advance(m_step == Step::ReadFinish && DoReadFinish(_finish, _outPayload), Step::Done);
}

bool Handshake::DoReadFinish(std::span<const std::uint8_t> _finish, std::span<std::uint8_t> _outPayload) noexcept
{
  if (_finish.size() < FINISH_OVERHEAD_BYTES || _finish.size() - FINISH_OVERHEAD_BYTES != _outPayload.size())
  {
    return false;
  }
  m_isPeerKnown = DecryptAndHash(_finish.first(SEALED_KEY_BYTES), m_peerKey) && MixAgreement(m_ephemeralKey, m_peerKey) &&
                  DecryptAndHash(_finish.subspan(SEALED_KEY_BYTES), _outPayload);
  return m_isPeerKnown;
}

std::optional<SessionPublicKey> Handshake::PeerKey() const noexcept
{
  return m_isPeerKnown ? std::optional(m_peerKey) : std::nullopt;
}

std::optional<SessionKeys> Handshake::TakeKeys() noexcept
{
  if (m_step != Step::Done)
  {
    static_cast<void>(Advance(false, Step::Over));
    return std::nullopt;
  }
  // Split: the first key is for what the starter sends.
  SecretBytes<2 * HANDSHAKE_HASH_BYTES> keys;
  DeriveTwoKeys({}, keys);
  std::optional<SessionKeys> session(std::in_place);
  const bool isStarter = m_role == HandshakeRole::Starter;
  std::ranges::copy(keys.View().first<AEAD_KEY_BYTES>(), (isStarter ? session->sendKey : session->receiveKey).Fill().begin());
  std::ranges::copy(keys.View().subspan<HANDSHAKE_HASH_BYTES, AEAD_KEY_BYTES>(),
                    (isStarter ? session->receiveKey : session->sendKey).Fill().begin());
  session->sessionHash = m_hash;
  WipeSecrets();
  m_step = Step::Over;
  return session;
}

} // namespace Neuron::Crypto
