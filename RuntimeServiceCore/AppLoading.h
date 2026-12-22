// RuntimeServiceCore/AppLoading.h
//
// Finds the app a component belongs to, and says whether it may run (Design/Execution.md, "Components"; ADR-096 and
// ADR-097): which publication counts, that you signed it, that each component is the one it names and verifies, and that
// every link holds. It is asked for each activation, so a publication that no longer counts stops the next one.
//
// It touches nothing itself. It gives one question at a time, to the store or to the broker, and takes the answer.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Manifest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "PCode/Outcome.h"
#include "RuntimeServiceCore/AppPublication.h"
#include "RuntimeServiceCore/ComponentShape.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// More versions than this, those that count for nothing among them, and the app is not read.
inline constexpr std::size_t APP_VERSIONS_MAX = 4096;

using AppAsk = std::variant<Encoding::RuntimeToStore, Encoding::RuntimeToBroker>;

/// Why an app does not start, as its caller is told. None of these did anything.
/// R8: a public aggregate, so plain fields.
struct AppRefusal
{
  PCode::Outcome outcome = PCode::Outcome::Rejected;
  PCode::Detail detail = PCode::Detail::None;
};

/// An app that may run.
/// R8: a public aggregate, so plain fields.
struct LoadedApp
{
  Encoding::AppManifest manifest;
  std::uint32_t entry = 0;                           // the component that was asked for, as an index in the manifest
  std::vector<ComponentShape> shapes;                // of every component, in the manifest's order
  std::vector<std::vector<std::uint8_t>> components; // the file of each, for this build's version of P-code
};

class AppLoading
{
public:
  /// `_component` is any build of the component to run, and `_provided` the interfaces NeuronCore stands behind.
  AppLoading(const Crypto::Hash256& _app, const Crypto::Hash256& _component, ShapeReader _readShape,
             std::vector<Crypto::Hash256> _provided) noexcept;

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
    Creation,
    Changes,
    Verdicts,
    Publication,
    Builds,
    Ended
  };

  struct Version
  {
    std::vector<std::size_t> follows; // earlier ones among these, and none twice
    bool isAdmitted = false;
    std::uint32_t contentVersion = 0;
    std::vector<Encoding::ManifestChunk> chunks;
  };

  void TakeCreation(std::span<const std::uint8_t> _record) noexcept;
  void TakeChanges(std::span<const std::uint8_t> _record) noexcept;
  void TakeVerdicts(std::span<const std::uint8_t> _record) noexcept;
  void TakePublication(std::span<const std::uint8_t> _content) noexcept;
  void TakePiece(std::span<const std::uint8_t> _content) noexcept;
  void ChooseVersions() noexcept;
  void NextVersion() noexcept;
  void Finish() noexcept;
  void Refuse(PCode::Outcome _outcome, PCode::Detail _detail = PCode::Detail::None) noexcept;

  Crypto::Hash256 m_app;
  Crypto::Hash256 m_component;
  ShapeReader m_readShape;
  std::vector<Crypto::Hash256> m_provided;

  Step m_step = Step::Creation;
  bool m_isWaiting = false;
  std::uint64_t m_changeCount = 0;
  std::vector<Version> m_versions; // in the store's order, in which each comes after those it follows
  std::map<Crypto::Hash256, std::size_t> m_places;
  std::vector<std::vector<std::uint8_t>> m_toJudge; // the changes of the last of them
  bool m_isUndecided = false;                       // a version was passed over that may count later

  std::vector<std::size_t> m_line; // the versions that may be chosen, the newest last
  CheckedPublication m_publication;
  std::vector<BuildPlace> m_wanted; // the builds to read, one for each component
  std::size_t m_nextPiece = 0;      // of the build being read
  LoadedApp m_loaded;
  std::optional<AppRefusal> m_refusal;
};

} // namespace Neuron::RuntimeServiceCore
