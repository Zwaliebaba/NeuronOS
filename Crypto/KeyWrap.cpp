// Crypto/KeyWrap.cpp
//
// Written from draft-ietf-hpke-hpke, "Labeled Derivation Functions" and "Creating the Encryption Context", for a KDF of
// one stage, and draft-ietf-hpke-pq for the KDF. Only the first message of a context is ever made, so its nonce is the
// base nonce itself, and there is no counter here.
#include "pch.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/Keccak.h"
#include "Crypto/SecureWipe.h"

#include <array>

namespace Neuron::Crypto
{

namespace
{

// "HPKE-v1", and the suite's name: "HPKE", X-Wing (0x647A), SHAKE256 (0x0011) and ChaCha20-Poly1305 (0x0003), each
// number big-endian.
constexpr std::array<std::uint8_t, 7> VERSION{'H', 'P', 'K', 'E', '-', 'v', '1'};
constexpr std::array<std::uint8_t, 10> SUITE{'H', 'P', 'K', 'E', 0x64, 0x7A, 0x00, 0x11, 0x00, 0x03};
constexpr std::array<std::uint8_t, 6> SECRET_LABEL{'s', 'e', 'c', 'r', 'e', 't'};
constexpr std::uint8_t MODE_BASE = 0;
// Nh of SHAKE256 in HPKE: the exporter's secret, which nothing here uses but which is part of what is derived.
constexpr std::size_t EXPORTER_BYTES = 64;
constexpr std::size_t DERIVED_BYTES = AEAD_KEY_BYTES + AEAD_NONCE_BYTES + EXPORTER_BYTES;

void AddNumber(Keccak& _kdf, std::size_t _number) noexcept
{
  _kdf.Add(std::array{static_cast<std::uint8_t>((_number >> 8u) & 0xFFu), static_cast<std::uint8_t>(_number & 0xFFu)});
}

void AddWithLength(Keccak& _kdf, std::span<const std::uint8_t> _bytes) noexcept
{
  AddNumber(_kdf, _bytes.size());
  _kdf.Add(_bytes);
}

// CombineSecrets_OneStage with no pre-shared key, through LabeledDerive.
void DeriveSecrets(const SecretBytes<XWING_SHARED_BYTES>& _shared, std::span<const std::uint8_t> _info,
                   SecretBytes<DERIVED_BYTES>& _outDerived) noexcept
{
  Keccak kdf(KeccakFunction::Shake256);
  // The input key: the pre-shared key, which is empty, and the shared secret.
  AddWithLength(kdf, {});
  AddWithLength(kdf, _shared.View());
  // What it is derived for.
  kdf.Add(VERSION);
  kdf.Add(SUITE);
  AddWithLength(kdf, SECRET_LABEL);
  AddNumber(kdf, DERIVED_BYTES);
  // The context: the mode, the name of the pre-shared key, which is empty, and the info.
  kdf.Add(std::array{MODE_BASE});
  AddWithLength(kdf, {});
  AddWithLength(kdf, _info);
  kdf.Squeeze(_outDerived.Fill());
}

} // namespace

bool WrapFor(std::span<const std::uint8_t, XWING_PUBLIC_KEY_BYTES> _reader, std::span<const std::uint8_t> _info,
             std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _plaintext,
             std::span<const std::uint8_t, XWING_RANDOM_BYTES> _random, std::span<std::uint8_t> _outWrapped) noexcept
{
  if (_info.size() > WRAP_MAX_INFO_BYTES || _outWrapped.size() < WRAP_OVERHEAD_BYTES ||
      _outWrapped.size() - WRAP_OVERHEAD_BYTES != _plaintext.size())
  {
    return false;
  }
  SecretBytes<XWING_SHARED_BYTES> shared;
  if (!XWingEncapsulate(_reader, _random, _outWrapped.first<XWING_CIPHERTEXT_BYTES>(), shared.Fill()))
  {
    return false;
  }
  SecretBytes<DERIVED_BYTES> derived;
  DeriveSecrets(shared, _info, derived);
  return AeadSeal(derived.View().first<AEAD_KEY_BYTES>(), derived.View().subspan<AEAD_KEY_BYTES, AEAD_NONCE_BYTES>(), _associated,
                  _plaintext, _outWrapped.subspan(XWING_CIPHERTEXT_BYTES));
}

bool Unwrap(const XWingPrivateKey& _reader, std::span<const std::uint8_t> _info, std::span<const std::uint8_t> _associated,
            std::span<const std::uint8_t> _wrapped, std::span<std::uint8_t> _outPlaintext) noexcept
{
  SecureWipe(_outPlaintext.data(), _outPlaintext.size());
  if (_info.size() > WRAP_MAX_INFO_BYTES || _wrapped.size() < WRAP_OVERHEAD_BYTES ||
      _wrapped.size() - WRAP_OVERHEAD_BYTES != _outPlaintext.size())
  {
    return false;
  }
  SecretBytes<XWING_SHARED_BYTES> shared;
  _reader.Decapsulate(_wrapped.first<XWING_CIPHERTEXT_BYTES>(), shared.Fill());
  SecretBytes<DERIVED_BYTES> derived;
  DeriveSecrets(shared, _info, derived);
  return AeadOpen(derived.View().first<AEAD_KEY_BYTES>(), derived.View().subspan<AEAD_KEY_BYTES, AEAD_NONCE_BYTES>(), _associated,
                  _wrapped.subspan(XWING_CIPHERTEXT_BYTES), _outPlaintext);
}

} // namespace Neuron::Crypto
