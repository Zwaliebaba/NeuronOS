// Tests/CryptoTests/SecretOperations.h
//
// Every primitive of Crypto that works on a secret, in one shape, for the two suites that ask what running it gives away
// (ADR-101): the steps it takes (SecretStepsTests.cpp) and the time it takes (TimingTests.cpp).
//
// What is public is fixed when an operation is made, because an operation may take steps that depend on it: how long a
// message is, and the matrix of an ML-KEM key, which comes from its public key.
#pragma once

#include "Tests/CryptoTests/TestBytes.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace Neuron::CryptoTests
{

struct SecretOperation
{
  std::string name;
  std::size_t secretBytes = 0;
  /// Puts a secret in place. Any bytes make a secret. What this does isn't looked at.
  std::function<void(std::span<const std::uint8_t>)> load;
  /// Works on the secret that is in place, always at the same addresses. This is what is looked at.
  std::function<void()> run;
  /// Secrets worth trying beside random ones, because an operation could treat them in another way.
  std::vector<Bytes> special;
  /// Whether the secret is the key of an HKDF, whose time follows a few bits of its key on some processors although
  /// its steps don't (ADR-101). The timing test reports that there and doesn't fail. Nothing else may claim it.
  bool keysHkdfWithItsSecret = false;
};

[[nodiscard]] std::vector<SecretOperation> MakeSecretOperations();

} // namespace Neuron::CryptoTests
