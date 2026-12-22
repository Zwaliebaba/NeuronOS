// Tests/CryptoTests/SecureWipeTests.cpp
//
// These check that the bytes are zero afterwards, and that nothing beside them is touched. That an optimizer keeps a
// wipe nobody reads is a property of the build, and this suite does not show it (AGENTS.md R15).
#include "pch.h"
#include "Crypto/SecureWipe.h"

#include <array>
#include <cstdint>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

template <typename T>
concept Wipeable = requires(T& _object) { Crypto::SecureWipeObject(_object); };

} // namespace

TEST_CLASS(SecureWipeTests)
{
public:
  TEST_METHOD(ExactlyTheBytesAskedForAreZero)
  {
    std::array<std::uint8_t, 8> bytes{1, 2, 3, 4, 5, 6, 7, 8};
    Crypto::SecureWipe(bytes.data() + 2, 4);
    Assert::IsTrue(bytes == std::array<std::uint8_t, 8>{1, 2, 0, 0, 0, 0, 7, 8});
    Crypto::SecureWipe(bytes.data(), 0);
    Assert::IsTrue(bytes == std::array<std::uint8_t, 8>{1, 2, 0, 0, 0, 0, 7, 8});
  }

  TEST_METHOD(AnObjectIsWipedWhole)
  {
    std::array<std::uint64_t, 5> words{1, 2, 3, 4, ~std::uint64_t{0}};
    Crypto::SecureWipeObject(words);
    Assert::IsTrue(words == std::array<std::uint64_t, 5>{});
  }

  TEST_METHOD(WhatPointsAtASecretIsNotTheSecret)
  {
    static_assert(Wipeable<std::array<std::uint8_t, 32>>);
    static_assert(!Wipeable<std::span<std::uint8_t>>);
    static_assert(!Wipeable<std::uint8_t*>);
  }
};

} // namespace Neuron::CryptoTests
