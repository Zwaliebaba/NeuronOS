// Encoding/KeptCalls.h
//
// The calls by which a service reads what it has the object store keep for it (ADR-111). The runtime and the identity
// broker both make them, each for its own values: which service asks is known by its channel.
#pragma once

#include "Crypto/Hash256.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::Encoding
{

struct ReadKeptValue
{
  Crypto::Hash256 name{};

  bool operator==(const ReadKeptValue&) const = default;
};

/// The names of the asker's values, in ascending order.
struct ListKeptValues
{
  Crypto::Hash256 after{}; // those above this one; zeros for the first

  bool operator==(const ListKeptValues&) const = default;
};

struct KeptValueRead
{
  std::optional<std::vector<std::uint8_t>> bytes; // none where there is no such value

  bool operator==(const KeptValueRead&) const = default;
};

struct KeptValuesListed
{
  std::vector<Crypto::Hash256> names; // in ascending order
  bool isLast = false;

  bool operator==(const KeptValuesListed&) const = default;
};

} // namespace Neuron::Encoding
