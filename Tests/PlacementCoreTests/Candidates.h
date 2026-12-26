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

/// A home device of yours that passes every constraint of work that asks for nothing special, and of which nothing has
/// been measured. It holds the data.
inline Encoding::PlacementCandidate Candidate(std::uint8_t _number, bool _isThisDevice, bool _isReachable)
{
  return {.host = {.device = Name(_number),
                   .role = Encoding::DeviceRole::Home,
                   .nodePlace = {},
                   .isThisDevice = _isThisDevice,
                   .isReachable = _isReachable},
          .measured = {},
          .reachesObjects = Encoding::Fact::Yes,
          .isCleared = Encoding::Fact::Yes,
          .hasCapabilities = Encoding::Fact::Yes,
          .holdsData = Encoding::Fact::Yes,
          .isYours = Encoding::Fact::Yes};
}

inline Encoding::PlacementCandidate Node(std::uint8_t _number, Encoding::NodePlace _place)
{
  Encoding::PlacementCandidate node = Candidate(_number, false, true);
  node.host.role = Encoding::DeviceRole::Node;
  node.host.nodePlace = _place;
  return node;
}

/// Work that is not sensitive, is not limited to regions and needs nothing special.
inline Encoding::WorkNeeds PlainNeeds()
{
  Encoding::WorkNeeds needs;
  needs.isSensitive = Encoding::Fact::No;
  needs.isRegionLimited = Encoding::Fact::No;
  return needs;
}

inline Encoding::RankHosts Request(std::vector<Encoding::PlacementCandidate> _hosts)
{
  Encoding::RankHosts request;
  request.object = Name(200);
  request.needs = PlainNeeds();
  request.hosts = std::move(_hosts);
  return request;
}

/// One line of an expected ranking. Not a std::pair, whose constructor takes a literal as an int and then narrows it,
/// which MSVC refuses.
struct Expected
{
  std::uint8_t number;
  Encoding::PlacementReason reason;
};

inline void ExpectRanked(const Encoding::HostsRanked& _ranked, std::initializer_list<Expected> _expected)
{
  using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::AreEqual(_expected.size(), _ranked.hosts.size());
  std::size_t index = 0;
  for (const auto& [number, reason] : _expected)
  {
    Assert::IsTrue(_ranked.hosts[index].device == Name(number));
    Assert::IsTrue(_ranked.hosts[index].reason == reason);
    ++index;
  }
}

} // namespace Neuron::PlacementCoreTests
