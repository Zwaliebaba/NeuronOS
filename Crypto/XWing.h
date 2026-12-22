// Crypto/XWing.h
//
// X-Wing: X25519 and ML-KEM-768 as one key encapsulation (draft-connolly-cfrg-xwing-kem-11, ADR-039). Getting the
// secret out without the private key takes breaking both. Keys are wrapped through Crypto/KeyWrap.h, which stands on
// this.
#pragma once

#include "Crypto/MlKem768.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/X25519.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t XWING_SEED_BYTES = 32;
inline constexpr std::size_t XWING_PUBLIC_KEY_BYTES = MLKEM768_PUBLIC_KEY_BYTES + X25519_KEY_BYTES;
inline constexpr std::size_t XWING_CIPHERTEXT_BYTES = MLKEM768_CIPHERTEXT_BYTES + X25519_KEY_BYTES;
inline constexpr std::size_t XWING_RANDOM_BYTES = MLKEM768_RANDOM_BYTES + X25519_KEY_BYTES;
inline constexpr std::size_t XWING_SHARED_BYTES = 32;

/// A private key, worked out from its seed: 32 bytes of the platform's generator, which are the form a private key is
/// kept in.
class XWingPrivateKey
{
public:
  explicit XWingPrivateKey(std::span<const std::uint8_t, XWING_SEED_BYTES> _seed) noexcept;

  [[nodiscard]] std::span<const std::uint8_t, XWING_PUBLIC_KEY_BYTES> PublicKey() const noexcept;

  /// The secret inside `_ciphertext`. It can't fail, as ML-KEM's can't: a ciphertext nobody made with this key gives a
  /// secret that nothing was encrypted under.
  void Decapsulate(std::span<const std::uint8_t, XWING_CIPHERTEXT_BYTES> _ciphertext,
                   std::span<std::uint8_t, XWING_SHARED_BYTES> _outShared) const noexcept;

private:
  // The seed of each half: 64 bytes for ML-KEM-768, then the private key of X25519.
  using ExpandedSeed = SecretBytes<MLKEM768_SEED_BYTES + X25519_KEY_BYTES>;

  static ExpandedSeed Expand(std::span<const std::uint8_t, XWING_SEED_BYTES> _seed) noexcept;
  explicit XWingPrivateKey(const ExpandedSeed& _expanded) noexcept;

  MlKem768PrivateKey m_mlKem;
  SecretBytes<X25519_KEY_BYTES> m_x25519;
  std::array<std::uint8_t, XWING_PUBLIC_KEY_BYTES> m_publicKey{};
};

/// Makes a secret for whoever holds the private key of `_publicKey`, from 64 bytes of the platform's generator that are
/// used for nothing else. False, with nothing written, when `_publicKey` is not one.
[[nodiscard]] bool XWingEncapsulate(std::span<const std::uint8_t, XWING_PUBLIC_KEY_BYTES> _publicKey,
                                    std::span<const std::uint8_t, XWING_RANDOM_BYTES> _random,
                                    std::span<std::uint8_t, XWING_CIPHERTEXT_BYTES> _outCiphertext,
                                    std::span<std::uint8_t, XWING_SHARED_BYTES> _outShared) noexcept;

} // namespace Neuron::Crypto
