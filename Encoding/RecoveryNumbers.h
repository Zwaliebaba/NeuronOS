// Encoding/RecoveryNumbers.h
//
// What a person writes down for the day every device is lost (ADR-131): one number for the identity, and one for each
// storage node, beside its address. None of them is a secret, and nothing is let in on one alone. They tell a machine
// that has nothing else that the node that answers is the person's, and that the identity it holds is theirs.
//
// Each is the front of a hash of a kind of its own. On paper it is letters and digits, five bits each, the last of
// which catches a slip of the pen.
#pragma once

#include "Crypto/Hash256.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Neuron::Encoding
{

/// 120 bits of the hash over the name of the identity. Whoever wants another identity with this number has to hit one
/// that was fixed before any node knew it.
inline constexpr std::size_t IDENTITY_NUMBER_BYTES = 15;
/// 95 bits of the hash over the name of a node's keys, in twelve bytes of which the last bit is zero. It only has to stop
/// somebody other than the node at that address.
inline constexpr std::size_t NODE_NUMBER_BYTES = 12;
inline constexpr std::size_t NODE_NUMBER_BITS = 95;
/// As written: 25 and 20 signs, and a space or a dash between groups of five where the person likes.
inline constexpr std::size_t IDENTITY_NUMBER_SIGNS = 25;
inline constexpr std::size_t NODE_NUMBER_SIGNS = 20;
inline constexpr std::size_t NUMBER_TEXT_BYTES_MAX = 64;

struct IdentityNumber
{
  std::array<std::uint8_t, IDENTITY_NUMBER_BYTES> bytes{};

  bool operator==(const IdentityNumber&) const = default;
};

struct NodeNumber
{
  std::array<std::uint8_t, NODE_NUMBER_BYTES> bytes{};

  bool operator==(const NodeNumber&) const = default;
};

[[nodiscard]] IdentityNumber IdentityNumberOf(const Crypto::Hash256& _identity) noexcept;
/// Of the name of the node's signing keys (Encoding/Keys.h, NameOf).
[[nodiscard]] NodeNumber NodeNumberOf(const Crypto::Hash256& _nodeKeys) noexcept;

/// What a machine sends a node to show that it was given the identity number, without sending the number: a hash over
/// the number, the name of the node's keys and the name of its own. A node takes it only from a session that those
/// two keys name, so it is of no use to anyone it is passed on to.
[[nodiscard]] Crypto::Hash256 RecoveryProofOf(const IdentityNumber& _number, const Crypto::Hash256& _nodeKeys,
                                              const Crypto::Hash256& _readerKeys) noexcept;

/// In groups of five signs with a space between. The signs are the digits and the capitals without I, L, O and U.
[[nodiscard]] std::string WriteNumberText(const IdentityNumber& _number) noexcept;
[[nodiscard]] std::string WriteNumberText(const NodeNumber& _number) noexcept;
/// Capitals don't matter, an I or L is read as 1 and an O as 0, and spaces and dashes are passed over. Nothing where a
/// sign is none of them, the count is wrong, or the last sign does not fit the others: a single wrong sign and two
/// neighbors that changed places are always caught.
[[nodiscard]] std::optional<IdentityNumber> ReadIdentityNumberText(std::string_view _text) noexcept;
[[nodiscard]] std::optional<NodeNumber> ReadNodeNumberText(std::string_view _text) noexcept;

} // namespace Neuron::Encoding
