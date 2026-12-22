// Crypto/FieldElement25519.h
//
// Arithmetic modulo p = 2^255 - 19, the field Curve25519 and edwards25519 are defined over (RFC 7748 section 4.1). It
// knows no curve, so a scheme on either can stand on it.
//
// An element is ten limbs, alternately 26 and 25 bits wide: limb i stands at bit 0, 26, 51, 77, 102, 128, 153, 179,
// 204 or 230. Everything is unsigned. What each routine takes and returns is a carried element: every limb is below
// 2^26 + 2^18. The value is then not always below p; only ToBytes gives the one canonical form.
//
// Any element may be secret. Nothing here branches on one, indexes memory with one, or divides (AGENTS.md R15).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t FIELD_ELEMENT_BYTES = 32;

struct FieldElement25519
{
  std::array<std::uint64_t, 10> limbs{};
};

inline constexpr FieldElement25519 FIELD_ZERO{};
inline constexpr FieldElement25519 FIELD_ONE{{1, 0, 0, 0, 0, 0, 0, 0, 0, 0}};

/// Reads 255 bits, little-endian. The top bit of the last byte is not part of the number and is ignored. A number from
/// p to 2^255 - 1 is taken for what it is modulo p: a caller that must refuse one compares with ToBytes.
[[nodiscard]] FieldElement25519 FieldFromBytes(std::span<const std::uint8_t, FIELD_ELEMENT_BYTES> _bytes) noexcept;

/// The one encoding of an element: the number below p, little-endian, with the top bit of the last byte zero.
[[nodiscard]] std::array<std::uint8_t, FIELD_ELEMENT_BYTES> FieldToBytes(const FieldElement25519& _a) noexcept;

[[nodiscard]] FieldElement25519 FieldAdd(const FieldElement25519& _a, const FieldElement25519& _b) noexcept;
[[nodiscard]] FieldElement25519 FieldSubtract(const FieldElement25519& _a, const FieldElement25519& _b) noexcept;
[[nodiscard]] FieldElement25519 FieldMultiply(const FieldElement25519& _a, const FieldElement25519& _b) noexcept;
[[nodiscard]] FieldElement25519 FieldSquare(const FieldElement25519& _a) noexcept;

/// `_a` times a small public number, which is below 2^20.
[[nodiscard]] FieldElement25519 FieldMultiplySmall(const FieldElement25519& _a, std::uint32_t _factor) noexcept;

/// `_a` to the power p - 2, which is its inverse. Zero gives zero.
[[nodiscard]] FieldElement25519 FieldInvert(const FieldElement25519& _a) noexcept;

/// `_a` to the power (p - 5) / 8, from which a square root is made (RFC 8032 section 5.1.3).
[[nodiscard]] FieldElement25519 FieldPowerForRoot(const FieldElement25519& _a) noexcept;

/// `_whenOne` if `_choice` is 1 and `_whenZero` if it is 0, without a branch.
[[nodiscard]] FieldElement25519 FieldSelect(std::uint64_t _choice, const FieldElement25519& _whenOne,
                                            const FieldElement25519& _whenZero) noexcept;

/// Swaps the two if `_choice` is 1 and leaves them if it is 0, without a branch.
void FieldConditionalSwap(std::uint64_t _choice, FieldElement25519& _a, FieldElement25519& _b) noexcept;

/// True when the two are the same modulo p. The time does not depend on them.
[[nodiscard]] bool FieldEqual(const FieldElement25519& _a, const FieldElement25519& _b) noexcept;

} // namespace Neuron::Crypto
