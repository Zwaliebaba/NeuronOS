// BrokerCore/SyncScopeFinder.h
//
// What this device and another may both have, which the stores go by when they sync (ADR-050, ADR-111). Two home devices
// share everything. A node shares what it hosts or once hosted, and has to know the creation of a few objects more.
#pragma once

#include "BrokerCore/Authority.h"
#include "BrokerCore/LocalIdentity.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

enum class ScopeFault : std::uint8_t
{
  CreationMissing, // Creations::TakeMissing says which
  TooLarge         // more than SYNC_SCOPE_OBJECTS_MAX objects. A part of them would look like all of them
};

/// What a sync message to another device names.
struct SyncLeaving
{
  std::span<const Crypto::Hash256> objects;   // whose content it carries, or asks for
  std::span<const Crypto::Hash256> described; // of which it carries the creation alone
  bool isQuestion = false;                    // it carries names and no content
};

class SyncScopeFinder
{
public:
  using Reaches = std::map<Crypto::Hash256, Encoding::ScopeReach>;

  /// The identity outlives the finder.
  explicit SyncScopeFinder(const LocalIdentity& _identity) noexcept;

  /// For a device that is yours and accepted, and not this one. When `_isLast` is true a creation that is missing is not
  /// here, and what can't be checked without it is left out.
  [[nodiscard]] std::expected<Encoding::SyncScope, ScopeFault> Find(const Crypto::Hash256& _device, bool _isLast) const noexcept;

  /// The scope that names these objects, or a refusal when there are too many of them.
  [[nodiscard]] static std::expected<Encoding::SyncScope, ScopeFault> ScopeOf(const Reaches& _reaches) noexcept;

  /// Whether a message may leave for a device: the egress check of sync (Design/Execution.md, "Egress"). A node gets
  /// content of what it hosts now and of nothing else, and may be asked for what it once hosted.
  [[nodiscard]] std::expected<bool, ScopeFault> MayLeave(const Crypto::Hash256& _device, const SyncLeaving& _leaving,
                                                         bool _isLast) const noexcept;

private:
  [[nodiscard]] bool IsNode(const Crypto::Hash256& _device) const noexcept;
  /// What a node hosts, as Content, and what it once hosted, as Withheld.
  [[nodiscard]] Reaches HostedBy(const Crypto::Hash256& _node, bool& _outIsCreationMissing) const noexcept;
  /// Adds the objects that a host of the others has to know the creation of: their tasks, and what they hold tokens for.
  void Describe(Reaches& _reaches, bool& _outIsCreationMissing) const noexcept;

  const LocalIdentity& m_identity;
};

} // namespace Neuron::BrokerCore
