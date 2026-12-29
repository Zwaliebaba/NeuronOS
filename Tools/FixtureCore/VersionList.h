// Tools/FixtureCore/VersionList.h
//
// What a stopped installation's object store says of the versions of the objects whose old versions may go (ADR-130), for
// the run with short days (Design/Demonstrator.md): which are given up, and which stood long.
#pragma once

#include "Crypto/Hash256.h"
#include "Platform/Port.h"
#include "Tools/FixtureCore/FixtureFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <vector>

namespace Neuron::FixtureCore
{

struct ListedVersion
{
  Crypto::Hash256 name{};
  std::uint64_t number = 0;  // its place in its signer's chain
  bool isGivenUp = false;    // its content is no longer here
  bool hasStoodLong = false; // it was the value for the period, here or by a device's word, so it stays

  bool operator==(const ListedVersion&) const = default;
};

struct VersionList
{
  std::vector<ListedVersion> versions; // in the order they were signed, for the fixture's one such object, which one device signs
  std::size_t droppedChunkCount = 0;   // that went with the versions given up
};

[[nodiscard]] std::expected<VersionList, FixtureFault> ReadVersionList(Platform::Port& _port, std::uint64_t _timeoutNanoseconds) noexcept;

} // namespace Neuron::FixtureCore
