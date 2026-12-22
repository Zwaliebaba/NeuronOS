// Crypto/HashBasedSigningKey.cpp
#include "pch.h"
#include "Crypto/HashBasedSigningKey.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SlhDsa.h"

#include <algorithm>

namespace Neuron::Crypto
{

namespace
{

static_assert(HASH_BASED_SECRET_BYTES == 3 * SLHDSA_SEED_BYTES);
static_assert(HASH_BASED_PUBLIC_KEY_BYTES == SLHDSA_PUBLIC_KEY_BYTES);

// The seeds are copied out for the call and wiped after it, by the holder of this object.
class Seeds
{
public:
  explicit Seeds(std::span<const std::uint8_t, HASH_BASED_SECRET_BYTES> _secret) noexcept
  {
    std::ranges::copy(_secret.subspan<0, SLHDSA_SEED_BYTES>(), m_seeds.secretSeed.begin());
    std::ranges::copy(_secret.subspan<SLHDSA_SEED_BYTES, SLHDSA_SEED_BYTES>(), m_seeds.secretPrf.begin());
    std::ranges::copy(_secret.subspan<2 * SLHDSA_SEED_BYTES, SLHDSA_SEED_BYTES>(), m_seeds.publicSeed.begin());
  }

  ~Seeds()
  {
    SecureWipeObject(m_seeds);
  }

  Seeds(const Seeds&) = delete;
  Seeds& operator=(const Seeds&) = delete;

  [[nodiscard]] const SlhDsaSeeds& Get() const noexcept
  {
    return m_seeds;
  }

private:
  SlhDsaSeeds m_seeds;
};

} // namespace

HashBasedSigningKey::HashBasedSigningKey(std::span<const std::uint8_t, HASH_BASED_SECRET_BYTES> _secret) noexcept
{
  std::ranges::copy(_secret, m_secret.begin());
  const Seeds seeds(_secret);
  MakeSlhDsaPublicKey(seeds.Get(), m_publicKey);
}

HashBasedSigningKey::~HashBasedSigningKey()
{
  SecureWipeObject(m_secret);
}

SignatureAlgorithm HashBasedSigningKey::Algorithm() const noexcept
{
  return SignatureAlgorithm::SlhDsaSha2Small128;
}

PublicKeyView HashBasedSigningKey::PublicKey() const noexcept
{
  return {.algorithm = Algorithm(), .bytes = m_publicKey};
}

std::size_t HashBasedSigningKey::SignatureBytes() const noexcept
{
  return SLHDSA_SIGNATURE_BYTES;
}

// FIPS 205's slh_sign with an empty context and its deterministic variant: what is signed is a hash that says its kind
// already (R28), and the same event signed again from paper gives the same bytes.
bool HashBasedSigningKey::Sign(const Hash256& _hash, std::span<std::uint8_t> _outSignature) const noexcept
{
  if (_outSignature.size() != SLHDSA_SIGNATURE_BYTES)
  {
    return false;
  }
  const Seeds seeds(m_secret);
  return SignSlhDsa(seeds.Get(), m_publicKey, _hash, {}, {}, _outSignature.first<SLHDSA_SIGNATURE_BYTES>());
}

} // namespace Neuron::Crypto
