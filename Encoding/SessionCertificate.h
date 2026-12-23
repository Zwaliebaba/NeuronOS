// Encoding/SessionCertificate.h
//
// How a device shows the other end of a session who it is (ADR-074). The handshake of Crypto/Handshake.h proves that the
// other end holds a session key. The session certificate says whose key that is: a device's working key signed it. Its
// name is HashOf(HashKind::SessionCertificate, its bytes).
//
// A machine that is in no key-event log the reader has is known by its key alone (ADR-124). So the proof also carries the
// keys the machine is known by, which for a device are the keys it was added with. A machine that is no device of
// anyone's has no working key: its own keys sign for its session key, in a certificate of another kind, whose name is
// HashOf(HashKind::MachineSessionCertificate, its bytes).
//
// None of this lies on the network in the clear: it is what the handshake's second and third message carry, encrypted.
#pragma once

#include "Crypto/Handshake.h"
#include "Encoding/Datagram.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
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

/// What a machine without a working key signs for its session key, with the keys it is known by (ADR-124). It has no device
/// and no certificate to name, so it names those keys. It differs from a SessionCertificate in the kind of its hash too, so
/// a signature over the one is never one over the other.
struct MachineSessionCertificate
{
  Crypto::Hash256 machine{}; // NameOf the key group that signs this, and whose session key it is
  Crypto::SessionPublicKey sessionKey{};
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const MachineSessionCertificate&) const = default;
};

/// The session certificate, and the working key's own. A machine that has not heard of a renewed working key yet has to be
/// able to make a session, because it is a session that will tell it.
///
/// Where the two fields of the working key are empty, both of them, the machine keys signed for the session key
/// themselves: the certificate is a MachineSessionCertificate, and its signatures are those keys'.
struct SessionProof
{
  /// The keys that signed the working key's certificate, or the session's where there is none: a device's signing keys.
  /// Whoever has the machine in its log reads them there and holds these against them. Anyone else knows the machine
  /// by these and by nothing else.
  KeyGroup machineKeys;
  std::vector<std::uint8_t> workingKeyCertificate;
  std::vector<std::uint8_t> workingKeySignatures; // the SignatureRecord of the machine keys
  std::vector<std::uint8_t> sessionCertificate;
  std::vector<std::uint8_t> sessionSignatures; // the SignatureRecord of the working key, or of the machine keys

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

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteMachineSessionCertificate(const MachineSessionCertificate& _certificate) noexcept;
[[nodiscard]] std::expected<MachineSessionCertificate, EncodingFault>
ReadMachineSessionCertificate(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionProof(const SessionProof& _proof) noexcept;
[[nodiscard]] std::expected<SessionProof, EncodingFault> ReadSessionProof(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteSessionIntroduction(const SessionIntroduction& _introduction) noexcept;
[[nodiscard]] std::expected<SessionIntroduction, EncodingFault> ReadSessionIntroduction(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
