// Crypto/AuthenticatorData.h
//
// What the readers of a security key's answers share: the byte of flags in its authenticator data. The flags' names are
// those of Web Authentication, "Authenticator Data". Nothing outside this project includes this.
#pragma once

#include "Crypto/SecurityKeySignature.h"

#include <cstddef>
#include <cstdint>

namespace Neuron::Crypto
{

/// Behind the hash of the name the key was made for.
inline constexpr std::size_t AUTHENTICATOR_FLAGS_OFFSET = 32;

inline constexpr std::uint8_t FLAG_USER_PRESENT = 0x01;
inline constexpr std::uint8_t FLAG_USER_VERIFIED = 0x04;
inline constexpr std::uint8_t FLAG_BACKUP_ELIGIBLE = 0x08;
inline constexpr std::uint8_t FLAG_BACKUP_STATE = 0x10;
inline constexpr std::uint8_t FLAG_ATTESTED_CREDENTIAL = 0x40;
inline constexpr std::uint8_t FLAG_EXTENSIONS = 0x80;

[[nodiscard]] constexpr bool IsFlagSet(std::uint8_t _flags, std::uint8_t _flag) noexcept
{
  return (_flags & _flag) != 0;
}

/// Whether the flags say that a key is copied and also that it can't be.
[[nodiscard]] constexpr bool IsCopyContradicted(std::uint8_t _flags) noexcept
{
  return IsFlagSet(_flags, FLAG_BACKUP_STATE) && !IsFlagSet(_flags, FLAG_BACKUP_ELIGIBLE);
}

[[nodiscard]] constexpr SecurityKeyUse UseOf(std::uint8_t _flags) noexcept
{
  return {.isTouched = IsFlagSet(_flags, FLAG_USER_PRESENT),
          .isUserVerified = IsFlagSet(_flags, FLAG_USER_VERIFIED),
          .isCopyable = IsFlagSet(_flags, FLAG_BACKUP_ELIGIBLE)};
}

} // namespace Neuron::Crypto
