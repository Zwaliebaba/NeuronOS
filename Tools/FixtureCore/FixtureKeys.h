// Tools/FixtureCore/FixtureKeys.h
//
// Every key of a fixture comes from one small number, so that the same number always gives the same identity
// (ADR-066). THESE ARE NOT SECRETS. Whoever knows or guesses the number has every private key of the identity, and
// the number is meant to be guessed: a fixture is for tests, and nothing real is ever put into one.
#pragma once

#include "Crypto/Hash256.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Neuron::FixtureCore
{

/// The number every key of a fixture starts with.
using FixtureSeed = std::uint64_t;

/// The 32 bytes a fixture key is made from: a hash of the number and of what the key is for. It borrows the hash of a
/// key group, which no encoded key group can collide with: what is hashed starts with a sentence, and a group starts
/// with its count of at most KEY_GROUP_KEYS_MAX.
[[nodiscard]] Crypto::Hash256 FixtureSecret(FixtureSeed _seed, std::string_view _purpose) noexcept;

/// The purposes of the stand-in secrets that the recovery key's private half is locked under in a fixture, one for each
/// root key (ADR-136): FixtureSecret of the seed and one of these opens the lock of that root key. A stand-in says
/// that it is one (Encoding::LockSecretKind::StandIn), and a broker takes it only where its keys are fixture keys.
inline constexpr std::string_view LOCK_SECRET_OF_ROOT_KEY_ONE = "recovery key lock secret, root key one";
inline constexpr std::string_view LOCK_SECRET_OF_ROOT_KEY_TWO = "recovery key lock secret, root key two";
inline constexpr std::string_view LOCK_SECRET_OF_ROOT_KEY_THREE = "recovery key lock secret, root key three"; // for no lock yet

/// The fallback key of every fixture identity (ADR-078): one key, whatever the number, because making a hash-based key
/// costs seconds in an unoptimized build and a fixture is made in most tests. The secret half is here, in the open,
/// and so is the public half that follows from it, which FixtureCoreTests holds to the secret half.
inline constexpr std::size_t FIXTURE_FALLBACK_SECRET_BYTES = 48;
inline constexpr std::size_t FIXTURE_FALLBACK_PUBLIC_KEY_BYTES = 32;
inline constexpr std::array<std::uint8_t, FIXTURE_FALLBACK_SECRET_BYTES> FIXTURE_FALLBACK_SECRET = {
  0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
  0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20,
  0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30};
inline constexpr std::array<std::uint8_t, FIXTURE_FALLBACK_PUBLIC_KEY_BYTES> FIXTURE_FALLBACK_PUBLIC_KEY = {
  0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30,
  0x67, 0x8B, 0x50, 0x43, 0xFE, 0x6B, 0x4C, 0xFB, 0xE8, 0xB8, 0xC7, 0xB5, 0xDF, 0x14, 0x74, 0x4E};

} // namespace Neuron::FixtureCore
