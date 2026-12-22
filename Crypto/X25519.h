// Crypto/X25519.h
//
// The key agreement X25519 (RFC 7748). On its own it does not hold against a quantum computer, so nothing outside this
// project calls it: what is wrapped goes through Crypto/KeyWrap.h, and the session has a handshake of its own
// (ADR-039, ADR-040).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t X25519_KEY_BYTES = 32;

/// Writes the shared secret of a private key and somebody's public key. Any 32 bytes are a private key. False when the
/// result is all zeros, which happens only for a public key that no honest party has: one of the few points of small
/// order (RFC 7748 section 6.1). The result is written either way, because what combines two schemes has to go on.
[[nodiscard]] bool X25519(std::span<const std::uint8_t, X25519_KEY_BYTES> _privateKey,
                          std::span<const std::uint8_t, X25519_KEY_BYTES> _publicKey,
                          std::span<std::uint8_t, X25519_KEY_BYTES> _outShared) noexcept;

/// Writes the public key of a private key.
void X25519PublicKey(std::span<const std::uint8_t, X25519_KEY_BYTES> _privateKey,
                     std::span<std::uint8_t, X25519_KEY_BYTES> _outPublicKey) noexcept;

} // namespace Neuron::Crypto
