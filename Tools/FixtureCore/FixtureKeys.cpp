// Tools/FixtureCore/FixtureKeys.cpp
#include "pch.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <array>
#include <vector>

namespace Neuron::FixtureCore
{

namespace
{

constexpr std::string_view FIXTURE_KEY_SENTENCE = "NeuronCore fixture key, which protects nothing";

} // namespace

Crypto::Hash256 FixtureSecret(FixtureSeed _seed, std::string_view _purpose) noexcept
{
  std::vector<std::uint8_t> bytes(FIXTURE_KEY_SENTENCE.begin(), FIXTURE_KEY_SENTENCE.end());
  std::array<std::uint8_t, sizeof(FixtureSeed)> seed{};
  CoreLibrary::StoreLe64(seed.data(), _seed);
  bytes.insert(bytes.end(), seed.begin(), seed.end());
  bytes.insert(bytes.end(), _purpose.begin(), _purpose.end());
  return Crypto::HashOf(Crypto::HashKind::KeyGroup, bytes);
}

} // namespace Neuron::FixtureCore
