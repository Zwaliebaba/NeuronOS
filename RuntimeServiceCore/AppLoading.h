// RuntimeServiceCore/AppLoading.h
//
// Finds the app a component belongs to, and says whether it may run (Design/Execution.md, "Components"; ADR-096 and
// ADR-097): which publication counts, that you signed it, that every link holds, and that each component that is to run
// is the one it names. It is asked for each activation, so a publication that no longer counts stops the next one.
//
// A component is bytes to it, which it holds against their hash and passes on. That each is what the manifest says of it
// is for the instance to check, which has nothing that a component could take (ADR-142).
//
// It takes the store's word for nothing that runs: what the store hands over is followed by hash from the app's name and
// the changes you signed to every byte. It touches nothing itself. It gives one question at a time, to the store or to the broker, and takes the answer.
#pragma once

#include "AppPackage/AppPublication.h"
#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "PCode/ComponentShape.h"
#include "PCode/Outcome.h"
#include "RuntimeServiceCore/AppHistory.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// An app that may run.
/// R8: a public aggregate, so plain fields.
struct LoadedApp
{
  Encoding::AppManifest manifest;
  /// The components that run in one instance, as indexes in the manifest: first the one that was asked for, and then
  /// what fused links lead to from it.
  std::vector<std::uint32_t> members;
  std::vector<std::vector<std::uint8_t>> files; // of each member, for this build's version of P-code
};

/// How far an app is read.
enum class LoadUntil : std::uint8_t
{
  Everything, // so that it may run
  Manifest    // of the publication that counts. Its links are not checked, so nothing may run by it
};

class AppLoading
{
public:
  /// `_component` is any build of the component to run, and `_known` the interfaces NeuronCore stands behind. The keys it
  /// is given by the broker are kept in `_keys`, which outlives it. `_known` is not used for a manifest alone.
  AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _component, std::vector<PCode::InterfaceShape> _known, EpochKeys& _keys,
             LoadUntil _until = LoadUntil::Everything) noexcept;

  /// Which component is to run, by the manifest of the version that counts. None where that has none.
  using ChooseComponent = std::function<std::optional<std::uint32_t>(const Encoding::AppManifest&)>;
  /// Loads what `_choose` says, of the version `_change` alone. Where another counts here by now it answers *busy*, since
  /// what was looked at before is no longer what would run.
  AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _change, ChooseComponent _choose,
             std::vector<PCode::InterfaceShape> _known, EpochKeys& _keys) noexcept;

  /// The next question. Nothing while one is open, and nothing once it ended.
  [[nodiscard]] std::optional<AppAsk> Next() noexcept;

  /// The answer to the open question, or that none came.
  void Take(std::span<const std::uint8_t> _record) noexcept;
  void TakeEnd() noexcept;

  /// One of the two is there once it ended.
  [[nodiscard]] const LoadedApp* Loaded() const noexcept;
  [[nodiscard]] const std::optional<AppRefusal>& Refusal() const noexcept;

private:
  enum class Step : std::uint8_t
  {
    History,
    Publication,
    Builds,
    Ended
  };

  void TakePublication(std::span<const std::uint8_t> _content) noexcept;
  void TakePiece(std::span<const std::uint8_t> _content) noexcept;
  void NextVersion() noexcept;
  void Refuse(PCode::Outcome _outcome, PCode::Detail _detail = PCode::Detail::None) noexcept;

  Crypto::Hash256 m_component{};
  ChooseComponent m_choose;
  Crypto::Hash256 m_change{}; // the version it chooses in
  std::vector<PCode::InterfaceShape> m_known;
  LoadUntil m_until;

  Step m_step = Step::History;
  bool m_isWaiting = false;
  AppHistory m_history;
  AppChunkReader m_chunks;

  std::vector<std::size_t> m_line;              // the versions that may be chosen, the newest last
  std::vector<AppPackage::BuildPlace> m_wanted; // the builds to read, one for each member
  std::size_t m_nextPiece = 0;                  // of the build being read
  LoadedApp m_loaded;
  std::optional<AppRefusal> m_refusal;
};

} // namespace Neuron::RuntimeServiceCore
