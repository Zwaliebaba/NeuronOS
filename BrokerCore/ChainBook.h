// BrokerCore/ChainBook.h
//
// The signing chain of each of your devices, this one's included, as far as it is held without a gap
// (Design/Identity.md, "Device lifecycle"; ADR-050). A chain grows here only up to a link that a working key of its
// device signed, so whoever passes one on can add nothing to it.
#pragma once

#include "BrokerCore/KeyLog.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/SigningChain.h"
#include "Rules/Admission.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The links held over all devices (AGENTS.md R16): 32 bytes each, so 128 MiB. A chain that would pass it is held no
/// further, and what stands above that is not judged. When a device reaches it is open (ADR-050).
inline constexpr std::size_t CHAIN_LINKS_MAX = std::size_t{4} * 1024 * 1024;

class ChainBook
{
public:
  /// The log outlives the book.
  explicit ChainBook(const KeyLog& _log) noexcept;

  /// Takes a stretch that starts at or below the end of what is held. Links that are held already have to be the same:
  /// the first of two branches is the one that stays, unless a root key's cut names a link of the other
  /// (Design/Identity.md, "Device lifecycle"), which then replaces it from where the two part. Returns the last number
  /// of the stretch that a signature covers, or zero for a stretch of a branch that is not taken. The chain of a device
  /// that the log does not hold is not taken, unless `_isShelvedTaken` says that a device whose addition is on the
  /// shelf will do (ADR-148): a broker says so for its own chain alone, when it starts.
  std::uint64_t Take(const Crypto::Hash256& _device, const Encoding::ChainStretch& _stretch,
                     std::span<const std::vector<std::uint8_t>> _signatures, bool _isShelvedTaken = false) noexcept;

  /// Adds the link this device has made and signed itself, which follows the end.
  void Append(const Crypto::Hash256& _device, const Crypto::Hash256& _certificate, const Encoding::ItemLink& _link) noexcept;

  /// The last link held, or the place before the first.
  [[nodiscard]] Encoding::ItemLink EndOf(const Crypto::Hash256& _device) const noexcept;
  /// The link with a number, or none when the chain is not held that far.
  [[nodiscard]] std::optional<Crypto::Hash256> LinkAt(const Crypto::Hash256& _device, std::uint64_t _number) const noexcept;
  /// The highest link that a working key signed, by its certificate, or zero.
  [[nodiscard]] std::uint64_t SignedUpTo(const Crypto::Hash256& _device, const Crypto::Hash256& _certificate) const noexcept;

  /// The chain as Rules reads it. It is made for a device with a cut alone, because only a cut makes the rules look.
  [[nodiscard]] std::vector<Rules::ChainItem> ItemsOf(const Crypto::Hash256& _device) const noexcept;

private:
  /// Whether a cut that a root key signed names a link of these, at or above the number where they part from what is held.
  [[nodiscard]] bool NamesBranch(const Crypto::Hash256& _device, std::uint64_t _forkNumber, std::uint64_t _startNumber,
                                 std::span<const Crypto::Hash256> _links) const noexcept;

  struct Chain
  {
    std::vector<Crypto::Hash256> links;                  // of the numbers from 1 on
    std::map<Crypto::Hash256, std::uint64_t> signedUpTo; // by certificate
  };

  const KeyLog& m_log;
  std::map<Crypto::Hash256, Chain> m_chains;
  std::size_t m_linkCount = 0;
};

} // namespace Neuron::BrokerCore
