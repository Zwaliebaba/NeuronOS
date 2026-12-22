// Tests/CryptoTests/RandomInputs.h
//
// Inputs that are new in every run, and can be had again: a suite says which seed it drew, and a failure is repeated by
// putting that number in REPEATED_SEED. No test relies on them being hard to guess.
#pragma once

#include "Tests/CryptoTests/TestBytes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <random>
#include <string>
#include <string_view>

namespace Neuron::CryptoTests
{

/// Zero for a new seed in every run.
inline constexpr std::uint64_t REPEATED_SEED = 0;

class RandomInputs
{
public:
  RandomInputs()
    : m_seed(REPEATED_SEED != 0 ? REPEATED_SEED : NewSeed()),
      m_generator(m_seed)
  {
  }

  /// What a failed check says, so that the run can be repeated.
  [[nodiscard]] std::wstring Describe(std::wstring_view _what) const
  {
    return std::format(L"{}, with the seed {:#x}", _what, m_seed);
  }

  [[nodiscard]] std::size_t Below(std::size_t _limit)
  {
    return static_cast<std::size_t>(m_generator() % _limit);
  }

  [[nodiscard]] Bytes Draw(std::size_t _byteCount)
  {
    Bytes bytes(_byteCount);
    for (std::uint8_t& byte : bytes)
    {
      byte = static_cast<std::uint8_t>(m_generator() & 0xFFu);
    }
    return bytes;
  }

  template <std::size_t Count> [[nodiscard]] std::array<std::uint8_t, Count> DrawArray()
  {
    std::array<std::uint8_t, Count> bytes{};
    for (std::uint8_t& byte : bytes)
    {
      byte = static_cast<std::uint8_t>(m_generator() & 0xFFu);
    }
    return bytes;
  }

private:
  static std::uint64_t NewSeed()
  {
    std::random_device device;
    return (std::uint64_t{device()} << 32u) | device();
  }

  std::uint64_t m_seed;
  std::mt19937_64 m_generator;
};

} // namespace Neuron::CryptoTests
