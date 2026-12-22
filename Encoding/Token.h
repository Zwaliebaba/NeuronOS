// Encoding/Token.h
//
// A capability as it goes from one machine to another (Design/Identity.md, "Capabilities"): who hands what to whom,
// narrowed how, and until when. Its name is HashOf(HashKind::Token, its bytes). A token that was made from another
// names that one, and the names lead back to a device, whose authority is its membership in the key-event log.
//
// The reader says that a token is well-formed. That it is narrower than the one it came from, that its holder is the
// one presenting it and that it has not expired are for the identity broker.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t TOKEN_VERSION = 1;
inline constexpr std::size_t TOKEN_BYTES_MAX = std::size_t{16} * 1024;
inline constexpr std::size_t CAVEATS_MAX = 32;

enum class PrincipalKind : std::uint8_t
{
  Device = 1,
  Agent = 2,
  ActiveObject = 3
};

/// Who holds or hands on a capability. An agent and an active object are named by their object and have no key: the
/// device they run on signs for them.
struct Principal
{
  PrincipalKind kind = PrincipalKind::Device;
  Crypto::Hash256 name{};

  bool operator==(const Principal&) const = default;
};

enum class TargetKind : std::uint8_t
{
  Object = 1,
  Component = 2
};

struct TokenTarget
{
  TargetKind kind = TargetKind::Object;
  Crypto::Hash256 name{};

  bool operator==(const TokenTarget&) const = default;
};

inline constexpr std::uint32_t RIGHT_READ = 1;
inline constexpr std::uint32_t RIGHT_WRITE = 2;
inline constexpr std::uint32_t RIGHT_INVOKE = 4;
inline constexpr std::uint32_t RIGHTS_ALL = RIGHT_READ | RIGHT_WRITE | RIGHT_INVOKE;

/// Ends the token when this object is switched off.
struct RevokerCaveat
{
  Crypto::Hash256 revoker{};

  bool operator==(const RevokerCaveat&) const = default;
};

struct BudgetCaveat
{
  std::uint64_t costMicrocentsMax = 0;

  bool operator==(const BudgetCaveat&) const = default;
};

/// The holder is handed nothing of a sensitive task.
struct NotSensitiveCaveat
{
  bool operator==(const NotSensitiveCaveat&) const = default;
};

/// A caveat only ever takes away, so one that is not in this list can't be passed over: it needs a new version.
using Caveat = std::variant<RevokerCaveat, BudgetCaveat, NotSensitiveCaveat>;

struct Token
{
  Principal issuer;
  SigningDevice signer; // the issuer itself where that is a device, and else the device that signs for it
  LogPosition position;
  std::optional<Delegation> authority; // what the issuer held; none for a device that hands on its own authority
  Principal holder;
  TokenTarget target;
  std::uint32_t rights = 0;
  std::vector<Caveat> caveats; // in the order of their kinds, and revokers in ascending order of their names
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const Token&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteToken(const Token& _token) noexcept;
[[nodiscard]] std::expected<Token, EncodingFault> ReadToken(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
