// Encoding/SessionCertificate.h
//
// How a device shows the other end of a session who it is (ADR-074). The handshake of Crypto/Handshake.h proves that the
// other end holds a session key. The session certificate says whose key that is: a device's working key signed it. Its
// name is HashOf(HashKind::SessionCertificate, its bytes).
//
// None of this lies on the network in the clear: it is what the handshake's second and third message carry, encrypted.
#pragma once

#include "Crypto/Handshake.h"
#include "Encoding/Datagram.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The two bytes in front of each message of the handshake, little-endian. Version 1 was the first stage's greeting, which
/// had no encryption. No build that has a handshake reads it.
inline constexpr std::uint16_t SESSION_HANDSHAKE_VERSION = 2;
inline constexpr std::size_t SESSION_HANDSHAKE_VERSION_BYTES = 2;

inline constexpr std::uint16_t SESSION_CERTIFICATE_VERSION = 1;
inline constexpr std::size_t SESSION_CERTIFICATE_BYTES_MAX = 128;
inline constexpr std::uint16_t SESSION_PROOF_VERSION = 1;
inline constexpr std::uint16_t SESSION_INTRODUCTION_VERSION = 1;

/// The largest introduction with which the larger of the two messages, the reply, still fits into its pieces.
inline constexpr std::size_t SESSION_INTRODUCTION_BYTES_MAX =
  REPLY_PIECES_MAX * REPLY_PIECE_BYTES - SESSION_HANDSHAKE_VERSION_BYTES - Crypto::REPLY_OVERHEAD_BYTES;
/// Beside the proof: a version, the two IDs and the proof's length.
inline constexpr std::size_t SESSION_PROOF_BYTES_MAX = SESSION_INTRODUCTION_BYTES_MAX - 2 - 8 - 8 - 4;

struct SessionCertificate
{
  SigningDevice signer; // whose working key signs this, and whose session key it is
  Crypto::SessionPublicKey sessionKey{};
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const SessionCertificate&) const = default;
};

/// The session certificate, and the working key's own. A machine that has not heard of a renewed working key yet has to be
/// able to make a session, because it is a session that will tell it.
struct SessionProof
{
  std::vector<std::uint8_t> workingKeyCertificate;
  std::vector<std::uint8_t> workingKeySignatures; // the SignatureRecord of the device key
  std::vector<std::uint8_t> sessionCertificate;
  std::vector<std::uint8_t> sessionSignatures; // the SignatureRecord of the working key

  bool operator==(const SessionProof&) const = default;
};

/// What an end says of itself in the handshake. The IDs are those of the datagrams' heads, which nothing else in the
/// handshake authenticates.
struct SessionIntroduction
{
  ConnectionId starterId = 0;
  ConnectionId answererId = 0;
  std::vector<std::uint8_t> proof;

  bool operator==(const SessionIntroduction&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteSessionCertificate(const SessionCertificate& _certificate) noexcept;
[[nodiscard]] std::expected<SessionCertificate, EncodingFault> ReadSessionCertificate(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionProof(const SessionProof& _proof) noexcept;
[[nodiscard]] std::expected<SessionProof, EncodingFault> ReadSessionProof(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteSessionIntroduction(const SessionIntroduction& _introduction) noexcept;
[[nodiscard]] std::expected<SessionIntroduction, EncodingFault> ReadSessionIntroduction(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
