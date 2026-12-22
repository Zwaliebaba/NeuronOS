// Encoding/SigningChain.h
//
// How an item says who signed it and where it stands (Design/Identity.md, "Device lifecycle"). A device is named by
// the hash of the key event that added it.
#pragma once

#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::Encoding
{

/// A log position is the newest events of each branch, so it is as long as the log has branches.
inline constexpr std::size_t LOG_POSITION_EVENTS_MAX = 256;

/// The newest key events a signer knew: those no other event it knew has seen. In ascending order, compared as bytes.
using LogPosition = std::vector<Crypto::Hash256>;

/// A link of a device's signing chain, as a cut or a start names it: the item's number and its hash. Number zero, with
/// a hash of zeros, is the place before the first item.
struct ItemLink
{
  std::uint64_t number = 0;
  Crypto::Hash256 hash{};

  bool operator==(const ItemLink&) const = default;
};

/// Where a new item stands on its signer's chain. The first has number 1 and a previous hash of zeros.
struct ChainPlace
{
  std::uint64_t number = 0;
  Crypto::Hash256 previous{};

  bool operator==(const ChainPlace&) const = default;
};

/// The device that signs, and the certificate of the working key it signs with.
struct SigningDevice
{
  Crypto::Hash256 device{};
  Crypto::Hash256 certificate{};

  bool operator==(const SigningDevice&) const = default;
};

/// By what a device acts for somebody else, an agent or an active object: the token that was delegated to it and, for
/// an active object, the hosting decision that lets this device act for it.
struct Delegation
{
  Crypto::Hash256 token{};
  std::optional<Crypto::Hash256> hostingDecision;

  bool operator==(const Delegation&) const = default;
};

/// Puts names in the one order a record has them in, each once.
void SortNames(std::vector<Crypto::Hash256>& _names) noexcept;

} // namespace Neuron::Encoding
