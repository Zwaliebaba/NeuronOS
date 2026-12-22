// Tests/PlacementCoreTests/Candidates.h
//
// Machines for the suite to rank, each named by one number, and a check of how they were ranked.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

namespace Neuron::PlacementCoreTests
{

inline Crypto::Hash256 Name(std::uint8_t _number)
{
  Crypto::Hash256 name{};
  name[0] = _number;
  return name;
}

inline Encoding::HostCandidate Candidate(std::uint8_t _number, bool _isThisDevice, bool _isReachable)
{
  return {.device = Name(_number), .isThisDevice = _isThisDevice, .isReachable = _isReachable};
}

inline void ExpectRanked(const std::vector<Encoding::RankedHost>& _ranked,
                         std::initializer_list<std::pair<std::uint8_t, Encoding::PlacementReason>> _expected)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::AreEqual(_expected.size(), _ranked.size());
  std::size_t index = 0;
  for (const auto& [number, reason] : _expected)
  {
    Assert::IsTrue(_ranked[index].device == Name(number));
    Assert::IsTrue(_ranked[index].reason == reason);
    ++index;
  }
}

} // namespace Neuron::PlacementCoreTests
