// RuntimeServiceCore/PlacementPlan.h
//
// What placement is asked about the machines that host an active object (Design/Execution.md, "Placement"; ADR-094), and
// the reading that takes: which of them have the object's data already, and what the object's component needs, which the
// manifest of its app says (ADR-096). It touches nothing itself. It gives one question at a time, to the store or to the
// broker, and takes the answer.
//
// A question that gets no answer leaves something unknown and stops nothing.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/AppLoading.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/PlacementKnowledge.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>

namespace Neuron::RuntimeServiceCore
{

/// Memory that placement asks no machine for by name, because every machine that runs NeuronCore is taken to have it.
/// Most components stay below it, so that a machine nobody described can still run them.
inline constexpr std::uint64_t MEMORY_EVERY_MACHINE_HAS_BYTES = std::uint64_t{256} * 1024 * 1024;

/// The manifests of apps that were read lately, each as the version that counted then. Placement goes by them and nothing
/// that runs does: an activation reads its app itself (ADR-097).
class KnownManifests
{
public:
  static constexpr std::size_t APPS_MAX = 64;
  /// What was published on this device itself is announced to nobody, so what is known is read again after this.
  static constexpr std::uint64_t KEPT_NANOSECONDS = std::uint64_t{60} * 1'000'000'000;

  void Keep(const Crypto::Hash256& _app, const Encoding::AppManifest& _manifest, std::uint64_t _nowNanoseconds) noexcept;
  void Forget(const Crypto::Hash256& _app) noexcept;
  void ForgetAll() noexcept;
  [[nodiscard]] const Encoding::AppManifest* Find(const Crypto::Hash256& _app, std::uint64_t _nowNanoseconds) const noexcept;

private:
  struct Entry
  {
    Encoding::AppManifest manifest;
    std::uint64_t atNanoseconds = 0;
  };
  std::map<Crypto::Hash256, Entry> m_apps;
};

class PlacementPlan
{
public:
  /// `_binding` is the object's own where it is known already. The keys the broker gives are kept in `_keys` and the
  /// manifests that are read in `_manifests`, and both outlive this.
  PlacementPlan(const Crypto::Hash256& _object, Encoding::HostsFound _found, const std::optional<Encoding::ActiveBinding>& _binding,
                EpochKeys& _keys, KnownManifests& _manifests) noexcept;

  /// The next question. Nothing while one is open, and nothing once all there is to know is known.
  [[nodiscard]] std::optional<AppAsk> Next(std::uint64_t _nowNanoseconds) noexcept;
  /// The answer to the open question, or, with no bytes, that none came.
  void Take(std::span<const std::uint8_t> _record, std::uint64_t _nowNanoseconds) noexcept;

  /// What placement is asked, by what is known here now.
  [[nodiscard]] Encoding::RankHosts Ranking(const PlacementKnowledge& _knowledge) const noexcept;
  /// The answer as it is kept, with what the machines were ranked without.
  [[nodiscard]] PlacementExplained Explain(Encoding::HostsRanked _ranked, const PlacementKnowledge& _knowledge) const noexcept;

private:
  enum class Step : std::uint8_t
  {
    SyncState,
    Object,
    App,
    Ended
  };

  void TakeSyncState(std::span<const std::uint8_t> _record) noexcept;
  void TakeObject(std::span<const std::uint8_t> _record) noexcept;
  void TakeNeeds(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _component) noexcept;

  Crypto::Hash256 m_object;
  Encoding::HostsFound m_found;
  std::map<Crypto::Hash256, Encoding::Fact> m_holdsData; // of the machines something is known of
  std::optional<Encoding::ActiveBinding> m_binding;
  std::optional<AppLoading> m_loading;
  std::optional<ComponentNeeds> m_needs;
  EpochKeys* m_keys;
  KnownManifests* m_manifests;
  Step m_step = Step::SyncState;
  bool m_isWaiting = false;
};

} // namespace Neuron::RuntimeServiceCore
