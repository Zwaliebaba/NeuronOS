// Encoding/StandingCertificate.h
//
// How a locked device shows the other end of a session who it is (ADR-144). A locked broker has no working key. At each
// unlock it made a standing key, and the working key signed a standing certificate for it, for 30 days at most. Locked,
// the standing key signs for the session key, in a certificate of a kind of its own.
//
// So the proof of a locked device has one link more than a device's (Encoding/SessionCertificate.h): the machine's keys
// sign for the working key, the working key for the standing key, the standing key for the session key. It is a record
// of its own, and stands where a device's proof stands: in the handshake's introduction. The two are told apart by the
// version they begin with, and no reader takes the one for the other.
//
// The three hashes are of three kinds (Crypto/HashKind.h), and the two that are new here are accepted by nothing but a
// session: a signature of a standing key is never one over a change, a call, a token or a key event.
#pragma once

#include "Crypto/Handshake.h"
#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t STANDING_CERTIFICATE_VERSION = 1;
inline constexpr std::size_t STANDING_CERTIFICATE_BYTES_MAX = std::size_t{16} * 1024;
inline constexpr std::uint16_t LOCKED_SESSION_CERTIFICATE_VERSION = 1;
/// Not SESSION_PROOF_VERSION, by which a reader tells the two proofs apart.
inline constexpr std::uint16_t LOCKED_SESSION_PROOF_VERSION = 2;
static_assert(LOCKED_SESSION_PROOF_VERSION != SESSION_PROOF_VERSION);

/// What the working key signs for a standing key. Its name is HashOf(HashKind::StandingCertificate, its bytes).
struct StandingCertificate
{
  SigningDevice signer; // the device, and the certificate of the working key that signs this
  KeyGroup standingKeys;
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const StandingCertificate&) const = default;
};

/// What the standing key signs for a session key. Its name is HashOf(HashKind::LockedSessionCertificate, its bytes).
struct LockedSessionCertificate
{
  Crypto::Hash256 device{};
  Crypto::Hash256 standingCertificate{}; // the name of the certificate of the standing key that signs this
  Crypto::SessionPublicKey sessionKey{};
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const LockedSessionCertificate&) const = default;
};

struct LockedSessionProof
{
  KeyGroup machineKeys; // the device's signing keys, as in a SessionProof
  std::vector<std::uint8_t> workingKeyCertificate;
  std::vector<std::uint8_t> workingKeySignatures; // the SignatureRecord of the machine keys
  std::vector<std::uint8_t> standingCertificate;
  std::vector<std::uint8_t> standingSignatures; // the SignatureRecord of the working key
  std::vector<std::uint8_t> sessionCertificate; // a LockedSessionCertificate
  std::vector<std::uint8_t> sessionSignatures;  // the SignatureRecord of the standing key

  bool operator==(const LockedSessionProof&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteStandingCertificate(const StandingCertificate& _certificate) noexcept;
[[nodiscard]] std::expected<StandingCertificate, EncodingFault> ReadStandingCertificate(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteLockedSessionCertificate(const LockedSessionCertificate& _certificate) noexcept;
[[nodiscard]] std::expected<LockedSessionCertificate, EncodingFault>
ReadLockedSessionCertificate(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockedSessionProof(const LockedSessionProof& _proof) noexcept;
[[nodiscard]] std::expected<LockedSessionProof, EncodingFault> ReadLockedSessionProof(std::span<const std::uint8_t> _bytes) noexcept;

/// Whether what an introduction holds begins as the proof of a locked device does. Nothing else of it is looked at.
[[nodiscard]] bool IsLockedSessionProof(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
