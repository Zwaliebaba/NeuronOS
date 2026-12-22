// Crypto/MlKem768.h
//
// ML-KEM-768 (FIPS 203): a key encapsulation believed to hold against a quantum computer. Whoever has the public key
// makes a shared secret and a ciphertext, and the private key gets the same secret back out of the ciphertext. It is
// young, so it never stands alone here: Crypto/XWing.h puts X25519 beside it (ADR-039).
#pragma once

#include "Crypto/SecretBytes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t MLKEM768_SEED_BYTES = 64;
inline constexpr std::size_t MLKEM768_PUBLIC_KEY_BYTES = 1184;
inline constexpr std::size_t MLKEM768_CIPHERTEXT_BYTES = 1088;
inline constexpr std::size_t MLKEM768_RANDOM_BYTES = 32;
inline constexpr std::size_t MLKEM768_SHARED_BYTES = 32;

/// A private key, worked out from its seed: the 32 bytes d and the 32 bytes z of FIPS 203 section 7.1, from the
/// platform's generator. The seed is the form a private key is kept in. The long form of the standard is never read,
/// so there is none to check.
class MlKem768PrivateKey
{
public:
  explicit MlKem768PrivateKey(std::span<const std::uint8_t, MLKEM768_SEED_BYTES> _seed) noexcept;
  ~MlKem768PrivateKey();

  MlKem768PrivateKey(const MlKem768PrivateKey&) = delete;
  MlKem768PrivateKey& operator=(const MlKem768PrivateKey&) = delete;

  [[nodiscard]] std::span<const std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> PublicKey() const noexcept;

  /// The secret inside `_ciphertext`. It can't fail: a ciphertext that nobody made with this key gives a secret that
  /// only the private key could work out, so whatever is encrypted under it does not open.
  void Decapsulate(std::span<const std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> _ciphertext,
                   std::span<std::uint8_t, MLKEM768_SHARED_BYTES> _outShared) const noexcept;

private:
  static constexpr std::size_t SECRET_COEFFICIENT_COUNT = 768;

  // The vector s of section 5.1, as the transform leaves it.
  std::array<std::uint16_t, SECRET_COEFFICIENT_COUNT> m_secret{};
  SecretBytes<32> m_rejectionSecret;
  std::array<std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> m_publicKey{};
  std::array<std::uint8_t, 32> m_publicKeyHash{};
};

/// Makes a secret for whoever holds the private key of `_publicKey`, from 32 bytes of the platform's generator that
/// are used for nothing else. False, with nothing written, when `_publicKey` is not one (section 7.2).
[[nodiscard]] bool MlKem768Encapsulate(std::span<const std::uint8_t, MLKEM768_PUBLIC_KEY_BYTES> _publicKey,
                                       std::span<const std::uint8_t, MLKEM768_RANDOM_BYTES> _random,
                                       std::span<std::uint8_t, MLKEM768_CIPHERTEXT_BYTES> _outCiphertext,
                                       std::span<std::uint8_t, MLKEM768_SHARED_BYTES> _outShared) noexcept;

} // namespace Neuron::Crypto
