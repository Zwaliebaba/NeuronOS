// RuntimeServiceCore/PackageDesk.h
//
// Bringing in an app at this device (ADR-142): from the press that opens the door, by way of the question, to the
// version that is written after the yes.
//
// `Intake` read the package and may have been taken over by it, so the runtime takes its word for nothing. It reads the
// manifest and the signature again, and takes no component apart. After the yes a new instance holds each component
// against what the manifest says of it, and is ended without ever being entered. Then the apps are read anew, and where
// anything that the question said is no longer so, nothing is published and it is asked again.
//
// The package is in memory alone, one at a time and for an hour at most. Before the yes nothing of it is written.
#pragma once

#include "AppPackage/IntakeReport.h"
#include "AppPackage/PackageFile.h"
#include "AppPackage/PackageTransfer.h"
#include "Crypto/Hash256.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "PCode/ComponentShape.h"
#include "PCode/Outcome.h"
#include "RuntimeServiceCore/AppHistory.h"
#include "RuntimeServiceCore/AppSurvey.h"
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/PackageFacts.h"
#include "Views/ShownPackage.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// How long a package waits for you.
inline constexpr std::uint64_t PACKAGE_KEPT_NANOSECONDS = std::uint64_t{3600} * 1'000'000'000;

/// What a channel is that the launcher hands over for a process the workspace asked for.
enum class ProcessKind : std::uint8_t
{
  None, // nobody waits for it
  Intake,
  Instance
};

class PackageDesk
{
public:
  /// What it needs of its host, which outlives it.
  struct Host
  {
    std::function<bool()> mayPublish; // whether this is a home device that somebody sits at
    ObjectsOf objectsOf;
    std::function<void()> onChanged;
    /// The app a version of which was published, the task it was brought into, and whether the app is a new one.
    std::function<void(const Crypto::Hash256&, const Crypto::Hash256&, bool)> onPublished;
  };

  /// `_calls` outlives it.
  PackageDesk(CallBook& _calls, Host _host) noexcept;
  PackageDesk(const PackageDesk&) = delete;
  PackageDesk& operator=(const PackageDesk&) = delete;

  [[nodiscard]] const Views::ShownPackage& Shown() const noexcept;

  // ── What the person does ──

  /// Opens the door for one package, which a new app would be made of in this task. What waited is dropped.
  void Open(const Crypto::Hash256& _task) noexcept;
  /// Shuts the door, or says no to what came through it. What is being published can't be stopped.
  void Drop() noexcept;
  /// For a package that nobody signed, or that is a version of several of your apps: which one, or a new app.
  void Pick(const std::optional<Crypto::Hash256>& _app) noexcept;
  /// The yes, to exactly this. Where it is not what stands here, nothing happens.
  void Approve(const Views::PackageFacts& _asked) noexcept;
  /// Offers a version that the store has, to be published once more: the one before, or one of two that were published
  /// apart. The same question follows. Only one by the hand that made the app is offered.
  void OfferStored(const Crypto::Hash256& _app, const Crypto::Hash256& _change, const Crypto::Hash256& _task) noexcept;

  // ── The processes ──

  [[nodiscard]] ProcessKind WaitsFor(std::uint64_t _process) const noexcept;
  void OnChannel(std::uint64_t _process) noexcept;
  void OnIntakeMessage(std::uint64_t _process, std::span<const std::uint8_t> _message) noexcept;
  void OnGone(std::uint64_t _process) noexcept;

  void OnTime() noexcept;
  /// Zero for none.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

private:
  /// A package, whose parts are views of its bytes. Moving it leaves the bytes where they are.
  struct Held
  {
    std::vector<std::uint8_t> bytes;
    AppPackage::Package package;
    PackageWish wish;
    std::uint64_t untilNanoseconds = 0;
    /// The app that was made for it, where the version did not follow. The next try takes it.
    std::optional<Crypto::Hash256> madeApp;
    bool wasCommitAsked = false;
  };
  struct Process
  {
    std::uint64_t number = 0;
    ProcessKind kind = ProcessKind::None;
    bool isLaunched = false;
    bool hasChannel = false;
    bool isStarted = false; // an instance was given its component
  };

  void Reset(Views::PackageStep _step, Views::PackageEnd _end) noexcept;
  void Launch(ProcessKind _kind) noexcept;
  void EndProcess() noexcept;
  void OnReport(const AppPackage::IntakeReport& _report) noexcept;
  void TakePackage(std::vector<std::uint8_t> _bytes, const PackageWish& _wish) noexcept;
  void ReadStored(const SurveyedApps& _apps, const Crypto::Hash256& _app, const Crypto::Hash256& _change,
                  const Crypto::Hash256& _task) noexcept;
  void ReadStoredChunk() noexcept;

  /// Reads the apps, and says of the package that is held what is so now.
  void Judge(std::function<void(std::expected<Views::PackageFacts, Views::PackageEnd>&&)> _then) noexcept;
  void AskPerson(std::expected<Views::PackageFacts, Views::PackageEnd>&& _facts, bool _isAgain) noexcept;
  void Trouble(PCode::Outcome _outcome, std::uint32_t _detail) noexcept;

  void CheckNextBuild() noexcept;
  void StartIfReady() noexcept;
  void JudgeAgain() noexcept;
  void MakeApp() noexcept;
  void Seal(const Crypto::Hash256& _app) noexcept;
  void KeepNext() noexcept;
  void Commit() noexcept;
  void Finish() noexcept;

  /// Whether an answer still has somebody who waits for it.
  [[nodiscard]] std::function<bool()> Still() noexcept;

  CallBook& m_calls;
  Host m_host;
  std::vector<PCode::InterfaceShape> m_known;
  EpochKeys m_keys;
  AppSurvey m_survey;
  Views::ShownPackage m_shown;
  std::uint64_t m_run = 0; // counted up whenever what came before is over
  std::uint64_t m_lastProcess = WORKSPACE_INSTANCE;

  std::unique_ptr<Process> m_process;
  bool m_isReported = false; // Intake said how it went, and the package is on its way
  AppPackage::PackageReceiver m_receiver;
  std::unique_ptr<Held> m_held;
  std::function<void(std::expected<Views::PackageFacts, Views::PackageEnd>&&)> m_afterJudging;
  std::uint64_t m_judgeAtNanoseconds = 0; // where the store did not say what apps there are

  // ── While a stored version is read ──
  struct Stored
  {
    AppChunkReader reader;
    std::vector<Encoding::ManifestChunk> chunks;
    std::vector<std::vector<std::uint8_t>> contents;
    PackageWish wish;
  };
  std::unique_ptr<Stored> m_stored;

  // ── While it is published ──
  std::vector<std::span<const std::uint8_t>> m_builds; // those this device could run
  std::vector<PCode::ComponentShape> m_shapes;
  std::size_t m_nextBuild = 0;
  std::vector<std::span<const std::uint8_t>> m_contents;
  Encoding::CommitVersion m_commit;
  Crypto::Hash256 m_epoch{};
  Crypto::Hash256 m_writer{}; // this device
};

} // namespace Neuron::RuntimeServiceCore
