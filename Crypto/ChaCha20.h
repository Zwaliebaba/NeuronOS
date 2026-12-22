// Crypto/ChaCha20.h
//
// The stream cipher ChaCha20 (RFC 8439 section 2.4), and XChaCha20, the same cipher with a nonce of 24 bytes
// (draft-irtf-cfrg-xchacha-03). Neither authenticates anything. Nothing outside this project calls them: what is
// stored goes through Crypto/ContentCipher.h, and what is sent through Crypto/ChaCha20Poly1305.h.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t CHACHA20_KEY_BYTES = 32;
inline constexpr std::size_t CHACHA20_NONCE_BYTES = 12;
inline constexpr std::size_t XCHACHA20_NONCE_BYTES = 24;
inline constexpr std::size_t CHACHA20_BLOCK_BYTES = 64;

/// Combines `_input` with the key stream that starts at block `_firstBlock`, into `_output`, which has the same size
/// and is either the same memory or memory that does not overlap. Encrypting and decrypting are the same thing. False,
/// with nothing written, when the sizes differ or the 32-bit block counter would wrap.
[[nodiscard]] bool ChaCha20Xor(std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key,
                               std::span<const std::uint8_t, CHACHA20_NONCE_BYTES> _nonce, std::uint32_t _firstBlock,
                               std::span<const std::uint8_t> _input, std::span<std::uint8_t> _output) noexcept;

/// The same with XChaCha20.
[[nodiscard]] bool XChaCha20Xor(std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key,
                                std::span<const std::uint8_t, XCHACHA20_NONCE_BYTES> _nonce, std::uint32_t _firstBlock,
                                std::span<const std::uint8_t> _input, std::span<std::uint8_t> _output) noexcept;

/// The key that XChaCha20 works under: HChaCha20 of the key and the first 16 bytes of the nonce (section 2.2 of the
/// draft). It is here for its known answer.
void HChaCha20(std::span<const std::uint8_t, CHACHA20_KEY_BYTES> _key, std::span<const std::uint8_t, 16> _nonce,
               std::span<std::uint8_t, CHACHA20_KEY_BYTES> _outKey) noexcept;

} // namespace Neuron::Crypto
