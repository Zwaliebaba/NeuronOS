// Tools/FixtureCore/FixtureKeys.h
//
// Every key of a fixture comes from one small number, so that the same number always gives the same identity
// (ADR-066). THESE ARE NOT SECRETS. Whoever knows or guesses the number has every private key of the identity, and
// the number is meant to be guessed: a fixture is for tests, and nothing real is ever put into one.
#pragma once

#include "Crypto/Hash256.h"

#include <array>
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

} // namespace Neuron::FixtureCore
