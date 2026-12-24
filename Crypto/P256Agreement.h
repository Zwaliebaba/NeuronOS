// Crypto/P256Agreement.h
//
// Multiplying a point of the curve P-256 by a secret number: the agreement of SP 800-56A revision 3 section 5.7.1.2
// (ECC CDH, whose cofactor is one here), and the blinding that keeps the PIN lock's point from the process that asks
// the chip (ADR-146). The chip agrees with P-256 and with little else, which is why this curve is here at all.
//
// On its own this does not hold against a quantum computer, and a blinded agreement is this design's own use of a
// known technique (RFC 9497 blinds in the same way), which the independent expert has yet to read. Nothing outside
// this project and its tests calls it but the identity broker, for a lock of kind 1 (ADR-144).
//
// Everything here takes the same steps whatever it is given (AGENTS.md R15), also when it refuses. The one thing a
// caller, and so the clock, learns about a secret is whether it was taken or refused.
#pragma once

#include "Crypto/SecretBytes.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// A number is 32 bytes, big-endian. It is a scalar when it is at least 1 and below the group's order n.
inline constexpr std::size_t P256_SCALAR_BYTES = 32;
/// A point is SEC 1's uncompressed form: 0x04, then x and y, 32 bytes each, big-endian (ADR-103).
inline constexpr std::size_t P256_POINT_BYTES = 65;
/// What two sides agree on is the x of a point, 32 bytes, big-endian, as SP 800-56A's Z is.
inline constexpr std::size_t P256_SHARED_BYTES = 32;

/// Whether `_number` is a scalar. All but about one in 2^32 of random 32 bytes are, so who needs a random scalar draws
/// 32 bytes from the platform's generator and draws again while this says no. That gives every scalar the same chance,
/// which reducing a number modulo n would not.
[[nodiscard]] bool IsP256Scalar(std::span<const std::uint8_t, P256_SCALAR_BYTES> _number) noexcept;

/// Writes the point that `_scalar` times the base point is: the public key of a private one. False, and zeros, when
/// `_scalar` is no scalar.
[[nodiscard]] bool P256PublicKey(std::span<const std::uint8_t, P256_SCALAR_BYTES> _scalar,
                                 std::span<std::uint8_t, P256_POINT_BYTES> _outPublicKey) noexcept;

/// Writes the x of `_scalar` times `_publicKey`. False, and zeros, when `_scalar` is no scalar, or when `_publicKey`
/// is not a point of the curve in the form above: the first byte, both coordinates below p, and the curve's equation
/// are checked (SP 800-56A section 5.6.2.3.3; P-256's cofactor is one, so a point of the curve is in the group).
[[nodiscard]] bool P256Agree(std::span<const std::uint8_t, P256_SCALAR_BYTES> _scalar,
                             std::span<const std::uint8_t, P256_POINT_BYTES> _publicKey,
                             SecretBytes<P256_SHARED_BYTES>& _outShared) noexcept;

/// Writes `_blinding` times `_point`, as a whole point. With a blinding drawn as IsP256Scalar describes, new for each
/// use, the result is a point chosen evenly from all of them and says nothing about `_point`. False, and zeros, when
/// `_blinding` is no scalar or `_point` is not a point of the curve, checked as P256Agree checks a public key. The
/// point is treated as a secret too.
[[nodiscard]] bool P256Blind(std::span<const std::uint8_t, P256_POINT_BYTES> _point,
                             std::span<const std::uint8_t, P256_SCALAR_BYTES> _blinding,
                             std::span<std::uint8_t, P256_POINT_BYTES> _outBlinded) noexcept;

/// Takes the blinding off again. `_blindedShared` is what somebody's agreement with the blinded point gave, an x, and
/// `_blinding` is the number that P256Blind was given. Writes what the same agreement with the point itself would have
/// given: for a private key k, P256Unblind(P256Agree(k, P256Blind(P, r)), r) is P256Agree(k, P). An x belongs to a
/// point and to its negative, and both lead to the same answer.
///
/// False, and zeros, when `_blinding` is no scalar, or when `_blindedShared` is not below p or is the x of no point of
/// the curve. Whoever answered then did not agree with the blinded point, and must not be asked again with the same
/// blinding. An x that does belong to the curve is taken, whoever made it, and says nothing about the answer.
///
/// Whoever answers can choose the result among the ones it knows: the blinded point's own x comes back as the x of the
/// point itself. So the result may open what is there, a record that only the right secret opens, and nothing new is
/// ever sealed under it. And a blinding is used for one question: a second answer under the same blinding is refused
/// by the caller, not here.
[[nodiscard]] bool P256Unblind(std::span<const std::uint8_t, P256_SHARED_BYTES> _blindedShared,
                               std::span<const std::uint8_t, P256_SCALAR_BYTES> _blinding,
                               SecretBytes<P256_SHARED_BYTES>& _outShared) noexcept;

} // namespace Neuron::Crypto
