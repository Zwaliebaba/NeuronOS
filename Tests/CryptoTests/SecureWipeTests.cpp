// Tests/CryptoTests/SecureWipeTests.cpp
//
// These check that the bytes are zero afterwards, and that nothing beside them is touched. That an optimizer keeps a
// wipe nobody reads is a property of the build, which the last test shows of the build it runs in: CI runs it in Release
// as well (ADR-101).
#include "pch.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

template <typename T>
concept Wipeable = requires(T& _object) { Crypto::SecureWipeObject(_object); };

#if defined(NDEBUG)

constexpr std::uint8_t SECRET_BYTE = 0x5A;

// Where a secret was. Whoever gets a secret's address might read it, so the compiler has to write the secret there. It
// need not write anything there once the secret is about to end.
const std::uint8_t* volatile g_place = nullptr;

void NotePlace(std::span<std::uint8_t> _secret)
{
  g_place = _secret.data();
}

void (*volatile g_use)(std::span<std::uint8_t>) = NotePlace;

void HoldSecretBytes()
{
  Crypto::SecretBytes<32> secret;
  std::ranges::fill(secret.Fill(), SECRET_BYTE);
  g_use(secret.Fill());
}

void HoldAndFillWithZeros()
{
  std::array<std::uint8_t, 32> secret{};
  secret.fill(SECRET_BYTE);
  g_use(secret);
  secret.fill(0);
}

// How many of 32 bytes a function leaves on the stack behind it. This reads where nothing lives any more, which only a
// test of what the optimizer did has any reason to do.
std::size_t CountLeft(void (*_hold)())
{
  void (*const volatile hold)() = _hold;
  hold();
  const volatile std::uint8_t* left = g_place;
  std::size_t count = 0;
  for (std::size_t index = 0; index < 32; ++index)
  {
    count += left[index] == SECRET_BYTE ? 1 : 0;
  }
  return count;
}

#endif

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

#if defined(NDEBUG)
  TEST_METHOD(TheOptimizerKeepsAWipeThatNobodyReads)
  {
    // What it does to an ordinary fill is for the record. It may keep one, so nothing is asked of that.
    Logger::WriteMessage(std::format("An ordinary fill leaves {} of 32 bytes\n", CountLeft(HoldAndFillWithZeros)).c_str());
    Assert::AreEqual(std::size_t{0}, CountLeft(HoldSecretBytes));
  }
#endif

  TEST_METHOD(WhatPointsAtASecretIsNotTheSecret)
  {
    static_assert(Wipeable<std::array<std::uint8_t, 32>>);
    static_assert(!Wipeable<std::span<std::uint8_t>>);
    static_assert(!Wipeable<std::uint8_t*>);
  }
};

} // namespace Neuron::CryptoTests
