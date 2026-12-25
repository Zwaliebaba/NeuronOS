// RuntimeServiceCore/AppHistory.h
//
// What the store holds of one app: its versions, what each follows, and which of them count (ADR-096), and the content
// of a version, one chunk at a time.
//
// It takes the store's word for nothing: what the store hands over is followed by hash from the app's name, the broker
// says which changes count, and a chunk is opened under the key and the writer that its version names. Neither class
// touches anything. Each gives one question at a time, to the store or to the broker, and takes the answer.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Manifest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "PCode/Outcome.h"
#include "RuntimeServiceCore/AppVersions.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <cstddef>
#include <cstdint>
#include <expected>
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

/// Why an app does not start or is not read, as its caller is told. None of these did anything.
/// R8: a public aggregate, so plain fields.
struct AppRefusal
{
  PCode::Outcome outcome = PCode::Outcome::Rejected;
  PCode::Detail detail = PCode::Detail::None;
};

/// R8: a public aggregate, so plain fields.
struct StoredAppVersion
{
  AppVersion place;                 // what it is and what it follows
  bool isOfThisApp = false;         // the change writes this app and no other object
  bool isUndecided = false;         // this device can't judge it yet
  bool isAsSigned = false;          // and the manifest beside it is the one it names
  std::uint32_t contentVersion = 0; // zero where this build can't read the manifest
  std::vector<Encoding::ManifestChunk> chunks;
};

class AppHistory
{
public:
  explicit AppHistory(const Crypto::Hash256& _app) noexcept;

  /// The next question. Nothing while one is open, and nothing once it ended.
  [[nodiscard]] std::optional<AppAsk> Next() noexcept;
  /// The answer to the open question, or that none came.
  void Take(std::span<const std::uint8_t> _record) noexcept;
  void TakeEnd() noexcept;

  [[nodiscard]] bool HasEnded() const noexcept;
  /// Why it ended without having read them all.
  [[nodiscard]] const std::optional<AppRefusal>& Refusal() const noexcept;

  /// Whether nobody ever wrote a version of it, as far as is known here.
  [[nodiscard]] bool IsWithoutVersion() const noexcept;

  /// In the store's order, in which each comes after those it follows.
  [[nodiscard]] std::span<const StoredAppVersion> Versions() const noexcept;
  [[nodiscard]] std::vector<AppVersion> Places() const noexcept;
  /// Whether there is one that this device can't judge yet, and that may count later.
  [[nodiscard]] bool IsUndecided() const noexcept;
  /// Whether one that counts comes after one that this device can't judge yet, so that the order of those that count is not
  /// known. One that stands beside them says nothing of them, and may never be judged: a device that was taken over can
  /// write a change that names a certificate nobody ever made.
  [[nodiscard]] bool RestsOnUndecided() const noexcept;

private:
  enum class Step : std::uint8_t
  {
    Creation,
    Changes,
    Verdicts,
    Ended
  };

  void TakeCreation(std::span<const std::uint8_t> _record) noexcept;
  void TakeChanges(std::span<const std::uint8_t> _record) noexcept;
  void TakeVerdicts(std::span<const std::uint8_t> _record) noexcept;
  void Refuse(PCode::Outcome _outcome, PCode::Detail _detail = PCode::Detail::None) noexcept;

  Crypto::Hash256 m_app;
  Step m_step = Step::Creation;
  bool m_isWaiting = false;
  std::uint64_t m_changeCount = 0;
  std::vector<StoredAppVersion> m_versions;
  std::map<Crypto::Hash256, std::size_t> m_places;
  std::vector<std::vector<std::uint8_t>> m_toJudge; // the changes of the last of them
  bool m_isUndecided = false;
  bool m_isWithoutVersion = false;
  std::optional<AppRefusal> m_refusal;
};

/// Reads chunks of an app's versions. The keys the broker gives are kept in `_keys`, which outlives it.
class AppChunkReader
{
public:
  AppChunkReader(const Crypto::Hash256& _app, EpochKeys& _keys) noexcept;

  /// What to ask to get this chunk. It is asked again until an answer brought content.
  [[nodiscard]] AppAsk AskFor(const Encoding::ManifestChunk& _chunk) noexcept;
  /// The content of the chunk that was asked for, nothing where the answer was only its key, or why there is none.
  [[nodiscard]] std::expected<std::optional<std::vector<std::uint8_t>>, AppRefusal> Take(std::span<const std::uint8_t> _record) noexcept;

private:
  Crypto::Hash256 m_app;
  EpochKeys* m_keys;
  Encoding::ManifestChunk m_asked;
  bool m_isKeyAsked = false; // what is asked for is the key of its epoch, of the broker (ADR-072)
};

} // namespace Neuron::RuntimeServiceCore
