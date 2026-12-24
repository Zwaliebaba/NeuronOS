// RuntimeServiceCore/PackageDesk.cpp
#include "pch.h"
#include "RuntimeServiceCore/PackageDesk.h"

#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "RuntimeServiceCore/AppLinks.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

using AppPackage::DoorOutcome;
using AppPackage::DoorWord;
using Views::PackageEnd;
using Views::PackageStep;

constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
/// What an import of a component that is only held against its shape takes. No call is made through one.
constexpr std::uint64_t MESSAGE_BYTES_MAX = 1024;

template <class Results, class Answer> [[nodiscard]] Results* DoneIn(std::optional<Answer>& _answer) noexcept
{
  return _answer && _answer->outcome == PCode::Outcome::Done && _answer->results ? std::get_if<Results>(&*_answer->results) : nullptr;
}

[[nodiscard]] PackageEnd EndFor(DoorWord _word) noexcept
{
  switch (_word)
  {
  case DoorWord::TooLarge:
    return PackageEnd::TooLarge;
  case DoorWord::NotAPackage:
    return PackageEnd::NotAPackage;
  case DoorWord::ForLaterVersion:
    return PackageEnd::ForLaterVersion;
  case DoorWord::WrongSignature:
    return PackageEnd::WrongSignature;
  case DoorWord::WrongComponent:
    return PackageEnd::WrongComponent;
  case DoorWord::Whole:
  case DoorWord::TooLate:
    break; // no reason to refuse a package that came
  }
  return PackageEnd::Broken;
}

[[nodiscard]] PackageEnd EndFor(const std::optional<Encoding::LauncherAnswer>& _answer) noexcept
{
  using Encoding::LauncherAnswer;
  switch (_answer.value_or(LauncherAnswer::NotStarted))
  {
  case LauncherAnswer::NoDoor:
    return PackageEnd::NotHere;
  case LauncherAnswer::TooSoon:
    return PackageEnd::TooSoon;
  case LauncherAnswer::NameTaken:
    return PackageEnd::NameTaken;
  default:
    return PackageEnd::NotStarted;
  }
}

/// An instance of one component alone, whose imports all lead to the runtime.
[[nodiscard]] Encoding::StartInstance InstanceOf(std::span<const std::uint8_t> _build, const PCode::ComponentShape& _shape) noexcept
{
  Encoding::StartInstance start;
  Encoding::InstanceMember member{.component = {_build.begin(), _build.end()}, .shape = _shape, .imports = {}};
  for (const PCode::InterfaceShape& entry : _shape.interfaces)
  {
    if (entry.role == PCode::InterfaceRole::Imported)
    {
      const auto index = static_cast<std::uint32_t>(start.provided.size());
      member.imports.emplace_back(Encoding::ProvidedImport{.providedIndex = index, .handle = std::uint64_t{index} + 1});
      start.provided.push_back({.interfaceHash = entry.hash, .messageBytesMax = MESSAGE_BYTES_MAX});
    }
  }
  start.members.push_back(std::move(member));
  start.memoryBytesMax = _shape.memoryBytes;
  start.frameSlotCountMax = _shape.frameSlotCount;
  return start;
}

} // namespace

PackageDesk::PackageDesk(CallBook& _calls, Host _host) noexcept
  : m_calls(_calls),
    m_host(std::move(_host)),
    m_known(KnownInterfaces(StandardInterfaces())),
    m_survey(_calls, m_keys)
{
}

const Views::ShownPackage& PackageDesk::Shown() const noexcept
{
  return m_shown;
}

std::function<bool()> PackageDesk::Still() noexcept
{
  return [this, run = m_run] { return run == m_run; };
}

/// What came before is over: its answers are nobody's, its process is ended and its package is gone.
void PackageDesk::Reset(PackageStep _step, PackageEnd _end) noexcept
{
  ++m_run;
  EndProcess();
  m_survey.Drop();
  m_receiver = {};
  m_isReported = false;
  m_stored.reset();
  m_builds.clear();
  m_shapes.clear();
  m_contents.clear();
  m_commit = {};
  m_held.reset();
  m_judgeAtNanoseconds = 0;
  m_shown = {.task = m_shown.task, .step = _step, .end = _end, .facts = {}, .isAskedAgain = false, .trouble = {}};
}

// ── The door ──

void PackageDesk::Open(const Crypto::Hash256& _task) noexcept
{
  if (m_shown.step == PackageStep::Publishing || m_shown.step == PackageStep::Opening || m_shown.step == PackageStep::Open)
  {
    return;
  }
  m_shown.task = _task;
  if (!m_host.mayPublish())
  {
    Reset(PackageStep::Shut, PackageEnd::NotHere);
  }
  else
  {
    Reset(PackageStep::Opening, PackageEnd::None);
    Launch(ProcessKind::Intake);
  }
  m_host.onChanged();
}

void PackageDesk::Drop() noexcept
{
  if (m_shown.step != PackageStep::Publishing)
  {
    Reset(PackageStep::Shut, PackageEnd::None);
    m_host.onChanged();
  }
}

void PackageDesk::Launch(ProcessKind _kind) noexcept
{
  const std::uint64_t number = ++m_lastProcess;
  m_process = std::make_unique<Process>(Process{.number = number, .kind = _kind});
  const Encoding::LauncherCall call = _kind == ProcessKind::Intake ? Encoding::LauncherCall{Encoding::LaunchIntake{.instance = number}}
                                                                   : Encoding::LauncherCall{Encoding::LaunchInstance{.instance = number}};
  m_calls.AskLauncher(call,
                      [this, number, _kind](std::optional<Encoding::LauncherAnswer>&& _answer)
                      {
                        if (!m_process || m_process->number != number)
                        {
                          return;
                        }
                        if (_answer == Encoding::LauncherAnswer::Done)
                        {
                          m_process->isLaunched = true;
                          if (_kind == ProcessKind::Instance)
                          {
                            StartIfReady();
                          }
                          else if (m_shown.step == PackageStep::Opening)
                          {
                            m_shown.step = PackageStep::Open;
                            m_host.onChanged();
                          }
                          return;
                        }
                        if (_answer)
                        {
                          m_process.reset(); // nothing is left of it
                        }
                        if (_kind == ProcessKind::Intake)
                        {
                          Reset(PackageStep::Shut, EndFor(_answer));
                          m_host.onChanged();
                        }
                        else
                        {
                          Trouble(PCode::Outcome::Busy, 0);
                        }
                      });
}

void PackageDesk::EndProcess() noexcept
{
  if (m_process)
  {
    const std::uint64_t number = m_process->number;
    m_process.reset();
    m_calls.DropInstance(number);
    m_calls.AskLauncher(Encoding::EndInstance{.instance = number}, [](std::optional<Encoding::LauncherAnswer>&&) {});
  }
}

ProcessKind PackageDesk::WaitsFor(std::uint64_t _process) const noexcept
{
  return m_process && m_process->number == _process && !m_process->hasChannel ? m_process->kind : ProcessKind::None;
}

void PackageDesk::OnChannel(std::uint64_t _process) noexcept
{
  if (WaitsFor(_process) == ProcessKind::None)
  {
    return;
  }
  m_process->hasChannel = true;
  if (m_process->kind == ProcessKind::Instance)
  {
    StartIfReady();
  }
}

void PackageDesk::OnGone(std::uint64_t _process) noexcept
{
  if (!m_process || m_process->number != _process)
  {
    return;
  }
  const Process process = *std::exchange(m_process, nullptr);
  if (process.kind == ProcessKind::Intake)
  {
    // It leaves only after the runtime did, so it broke down, or was ended because it stayed too long.
    Reset(PackageStep::Shut, PackageEnd::Broken);
    m_host.onChanged();
  }
  else if (!process.isStarted)
  {
    Trouble(PCode::Outcome::Busy, 0);
  }
  // What it was started with has an answer, or an end, of its own.
}

void PackageDesk::OnIntakeMessage(std::uint64_t _process, std::span<const std::uint8_t> _message) noexcept
{
  if (!m_process || m_process->number != _process || m_process->kind != ProcessKind::Intake)
  {
    return;
  }
  if (!std::exchange(m_isReported, true))
  {
    if (const auto report = AppPackage::ReadIntakeReport(_message))
    {
      OnReport(*report);
      return;
    }
  }
  else
  {
    switch (m_receiver.Take(_message))
    {
    case AppPackage::TransferState::Under:
      return;
    case AppPackage::TransferState::Whole:
      TakePackage(m_receiver.TakeBytes(), {.task = m_shown.task, .picked = {}, .storedIn = {}});
      return;
    case AppPackage::TransferState::TooLarge:
    case AppPackage::TransferState::Broken:
      break;
    }
  }
  Reset(PackageStep::Shut, PackageEnd::Broken);
  m_host.onChanged();
}

void PackageDesk::OnReport(const AppPackage::IntakeReport& _report) noexcept
{
  if (_report.outcome == DoorOutcome::Handed)
  {
    m_shown.step = PackageStep::Reading;
    m_host.onChanged();
    return;
  }
  // It still has a word to say at the door, and ends by itself once its channel is closed here.
  m_calls.DropInstance(m_process->number);
  m_process.reset();
  PackageEnd end = PackageEnd::NobodyCame;
  if (_report.outcome != DoorOutcome::NobodyCame)
  {
    end = _report.outcome == DoorOutcome::NothingWhole ? PackageEnd::NothingWhole : EndFor(_report.word);
  }
  Reset(PackageStep::Shut, end);
  m_host.onChanged();
}

// ── The package ──

void PackageDesk::TakePackage(std::vector<std::uint8_t> _bytes, const PackageWish& _wish) noexcept
{
  if (m_process)
  {
    m_calls.DropInstance(m_process->number);
    m_process.reset();
  }
  auto package = AppPackage::ReadPackage(_bytes);
  // Intake let it through, so it holds unless Intake lied. A link and an import is for the runtime alone to judge.
  const PackageEnd fault = package ? FaultOf(*package, m_known) : (_wish.storedIn ? PackageEnd::NotInStore : PackageEnd::Broken);
  Reset(fault == PackageEnd::None ? PackageStep::Reading : PackageStep::Shut, fault);
  if (package && fault == PackageEnd::None)
  {
    m_held = std::make_unique<Held>(Held{.bytes = std::move(_bytes),
                                         .package = *std::move(package),
                                         .wish = _wish,
                                         .untilNanoseconds = m_calls.Now().monotonicNanoseconds + PACKAGE_KEPT_NANOSECONDS,
                                         .madeApp = {}});
    Judge([this](std::expected<Views::PackageFacts, PackageEnd>&& _facts) { AskPerson(std::move(_facts), false); });
  }
  m_host.onChanged();
}

void PackageDesk::Judge(std::function<void(std::expected<Views::PackageFacts, PackageEnd>&&)> _then) noexcept
{
  m_judgeAtNanoseconds = 0;
  m_afterJudging = std::move(_then);
  m_survey.Run(
    [this](std::optional<SurveyedApps>&& _apps)
    {
      if (!_apps)
      {
        m_judgeAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
        return;
      }
      if (m_held->wasCommitAsked &&
          std::ranges::any_of(_apps->apps, [this](const SurveyedApp& _app)
                              { return _app.app == m_commit.object && HasAsNewest(_app, m_held->package.number); }))
      {
        Finish(); // no answer had come, and it was written all the same
        return;
      }
      auto facts = FactsOf(m_held->package, m_held->wish, *_apps, m_known, m_host.objectsOf);
      const auto then = std::move(m_afterJudging);
      then(std::move(facts));
    });
}

void PackageDesk::AskPerson(std::expected<Views::PackageFacts, PackageEnd>&& _facts, bool _isAgain) noexcept
{
  if (!_facts)
  {
    Reset(PackageStep::Shut, _facts.error());
  }
  else
  {
    m_shown.step = PackageStep::Arrived;
    m_shown.facts = *std::move(_facts);
    m_shown.isAskedAgain = _isAgain;
  }
  m_host.onChanged();
}

void PackageDesk::Pick(const std::optional<Crypto::Hash256>& _app) noexcept
{
  if (m_shown.step != PackageStep::Arrived || m_held->wish.storedIn)
  {
    return;
  }
  m_held->wish.picked = _app;
  m_shown.step = PackageStep::Reading;
  Judge([this](std::expected<Views::PackageFacts, PackageEnd>&& _facts) { AskPerson(std::move(_facts), false); });
  m_host.onChanged();
}

// ── One that the store has ──

void PackageDesk::OfferStored(const Crypto::Hash256& _app, const Crypto::Hash256& _change, const Crypto::Hash256& _task) noexcept
{
  if (m_shown.step == PackageStep::Publishing)
  {
    return;
  }
  m_shown.task = _task;
  Reset(m_host.mayPublish() ? PackageStep::Reading : PackageStep::Shut, m_host.mayPublish() ? PackageEnd::None : PackageEnd::NotHere);
  if (m_shown.step == PackageStep::Reading)
  {
    m_survey.Run([this, _app, _change, _task](std::optional<SurveyedApps>&& _apps)
                 { ReadStored(_apps.value_or(SurveyedApps{}), _app, _change, _task); });
  }
  m_host.onChanged();
}

void PackageDesk::ReadStored(const SurveyedApps& _apps, const Crypto::Hash256& _app, const Crypto::Hash256& _change,
                             const Crypto::Hash256& _task) noexcept
{
  const auto app = std::ranges::find(_apps.apps, _app, &SurveyedApp::app);
  const SurveyedVersion* version = nullptr;
  if (app != _apps.apps.end())
  {
    const auto found = std::ranges::find(app->versions, _change, &SurveyedVersion::change);
    version = found != app->versions.end() && app->origin == OriginOf(found->manifest) ? &*found : nullptr;
  }
  if (version == nullptr)
  {
    Reset(PackageStep::Shut, PackageEnd::NotInStore);
    m_host.onChanged();
    return;
  }
  m_stored = std::make_unique<Stored>(Stored{.reader = AppChunkReader(_app, m_keys),
                                             .chunks = version->chunks,
                                             .contents = {},
                                             .wish = {.task = _task, .picked = {}, .storedIn = _app}});
  ReadStoredChunk();
}

void PackageDesk::ReadStoredChunk() noexcept
{
  if (m_stored->contents.size() < m_stored->chunks.size())
  {
    m_calls.AskRaw(m_stored->reader.AskFor(m_stored->chunks[m_stored->contents.size()]),
                   [this, still = Still()](std::span<const std::uint8_t> _record)
                   {
                     if (!still())
                     {
                       return;
                     }
                     const auto content = m_stored->reader.Take(_record);
                     std::size_t sizeBytes = 0;
                     if (content && *content)
                     {
                       m_stored->contents.push_back(**content);
                     }
                     for (const std::vector<std::uint8_t>& read : m_stored->contents)
                     {
                       sizeBytes += read.size();
                     }
                     if (!content || sizeBytes > AppPackage::PACKAGE_BYTES_MAX)
                     {
                       Reset(PackageStep::Shut, PackageEnd::NotInStore);
                       m_host.onChanged();
                       return;
                     }
                     ReadStoredChunk();
                   });
    return;
  }
  // As a package has them.
  const std::unique_ptr<Stored> stored = std::move(m_stored);
  TakePackage(AppPackage::PackageOf(stored->contents), stored->wish);
}

// ── After the yes ──

void PackageDesk::Approve(const Views::PackageFacts& _asked) noexcept
{
  if (m_shown.step != PackageStep::Arrived || m_shown.facts != _asked)
  {
    return;
  }
  m_shown.step = PackageStep::Publishing;
  m_shown.isAskedAgain = false;
  m_shown.trouble.reset();
  m_builds.clear();
  m_shapes.clear();
  m_nextBuild = 0;
  const AppPackage::Package& package = m_held->package;
  for (std::size_t index = 0; index < package.builds.size(); ++index)
  {
    const AppPackage::BuildPlace& place = package.checked.builds[index];
    const Encoding::AppComponent& component = package.checked.manifest.components[place.componentIndex];
    // One for another version of P-code can't be read by this build, and doesn't run on this device.
    if (const auto* const build = BuildToRun(component); build != nullptr && *build == place.build)
    {
      m_builds.push_back(package.builds[index]);
      m_shapes.push_back(ShapeOf(component, *build));
    }
  }
  CheckNextBuild();
  m_host.onChanged();
}

void PackageDesk::Trouble(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  EndProcess();
  m_contents.clear();
  m_shown.step = PackageStep::Reading;
  m_shown.trouble = Views::PackageTrouble{.outcome = static_cast<std::uint32_t>(_outcome), .detail = _detail};
  // It is asked once more over what is so now: it may even have been written.
  Judge([this](std::expected<Views::PackageFacts, PackageEnd>&& _facts) { AskPerson(std::move(_facts), false); });
  m_host.onChanged();
}

void PackageDesk::CheckNextBuild() noexcept
{
  if (m_nextBuild < m_builds.size())
  {
    Launch(ProcessKind::Instance); // a new one for each, so that none can answer for another
  }
  else
  {
    JudgeAgain();
  }
}

void PackageDesk::StartIfReady() noexcept
{
  if (!m_process || !m_process->isLaunched || !m_process->hasChannel || std::exchange(m_process->isStarted, true))
  {
    return;
  }
  m_calls.StartInstance(m_process->number, InstanceOf(m_builds[m_nextBuild], m_shapes[m_nextBuild]),
                        [this, still = Still()](std::optional<Encoding::RuntimeToInstanceAnswer>&& _answer)
                        {
                          if (!still())
                          {
                            return;
                          }
                          EndProcess();
                          if (DoneIn<Encoding::InstanceStarted>(_answer) == nullptr)
                          {
                            // It says that the component is not as the manifest has it, or the component broke it.
                            Reset(PackageStep::Shut, PackageEnd::ComponentRefused);
                            m_host.onChanged();
                            return;
                          }
                          ++m_nextBuild;
                          CheckNextBuild();
                        });
}

void PackageDesk::JudgeAgain() noexcept
{
  Judge(
    [this](std::expected<Views::PackageFacts, PackageEnd>&& _facts)
    {
      if (!_facts || *_facts != m_shown.facts)
      {
        AskPerson(std::move(_facts), true);
        return;
      }
      if (!_facts->app)
      {
        MakeApp();
        return;
      }
      if (_facts->follows.size() > Encoding::FOLLOWED_CHANGES_MAX)
      {
        Trouble(PCode::Outcome::Rejected, 0);
        return;
      }
      m_commit = {};
      m_commit.follows = _facts->follows;
      Seal(*_facts->app);
    });
}

void PackageDesk::MakeApp() noexcept
{
  m_commit = {};
  if (m_held->madeApp)
  {
    m_commit.follows = {*m_held->madeApp};
    Seal(*m_held->madeApp);
    return;
  }
  m_calls.AskBroker(Encoding::CommitCreation{.creation = {.mode = Encoding::MergeMode{},
                                                          .objectType = Encoding::APP_OBJECT_TYPE,
                                                          .owningTask = m_held->wish.task,
                                                          .binding = std::nullopt},
                                             .kept = {}},
                    [this, still = Still()](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                    {
                      if (!still())
                      {
                        return;
                      }
                      const auto* const created = DoneIn<Encoding::ObjectCreated>(_answer);
                      if (created == nullptr || !created->change)
                      {
                        Trouble(_answer ? _answer->outcome : PCode::Outcome::TimedOut, _answer ? _answer->detail : 0);
                        return;
                      }
                      m_held->madeApp = created->change->hash;
                      m_commit.follows = {created->change->hash};
                      Seal(created->change->hash);
                    });
}

void PackageDesk::Seal(const Crypto::Hash256& _app) noexcept
{
  m_commit.object = _app;
  m_commit.objectType = Encoding::APP_OBJECT_TYPE;
  m_commit.contentVersion = Encoding::APP_CONTENT_VERSION;
  m_commit.chunks.clear();
  m_contents = AppPackage::ChunksOf(m_held->package);
  m_calls.AskBroker(Encoding::FindEpoch{.object = _app, .epoch = std::nullopt},
                    [this, still = Still()](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                    {
                      auto* const epoch = DoneIn<Encoding::EpochFound>(_answer);
                      const bool isWanted = still();
                      if (epoch != nullptr)
                      {
                        if (isWanted)
                        {
                          m_keys.Keep(epoch->epoch, epoch->key);
                          m_epoch = epoch->epoch;
                          m_writer = epoch->writer;
                        }
                        Crypto::SecureWipeObject(epoch->key);
                      }
                      if (!isWanted)
                      {
                        return;
                      }
                      if (epoch == nullptr)
                      {
                        Trouble(_answer ? _answer->outcome : PCode::Outcome::TimedOut, _answer ? _answer->detail : 0);
                        return;
                      }
                      KeepNext();
                    });
}

/// Seals one chunk after the other, so that no more than one of them is there twice.
void PackageDesk::KeepNext() noexcept
{
  if (m_commit.chunks.size() == m_contents.size())
  {
    Commit();
    return;
  }
  const EpochKey* const key = m_keys.Find(m_epoch);
  auto chunk = key != nullptr ? SealContent(*key, m_epoch, m_writer, m_contents[m_commit.chunks.size()]) : std::nullopt;
  if (!chunk)
  {
    Trouble(PCode::Outcome::Rejected, 0);
    return;
  }
  const Crypto::Hash256 address = Crypto::HashOf(Crypto::HashKind::Chunk, *chunk);
  m_calls.AskStore(Encoding::KeepChunk{.object = m_commit.object, .chunk = *std::move(chunk)},
                   [this, address, still = Still()](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     if (!still())
                     {
                       return;
                     }
                     const auto* const kept = DoneIn<Encoding::ChunkKept>(_answer);
                     if (kept == nullptr || kept->name != address)
                     {
                       Trouble(_answer ? _answer->outcome : PCode::Outcome::TimedOut, _answer ? _answer->detail : 0);
                       return;
                     }
                     m_commit.chunks.push_back({.address = address, .epoch = m_epoch, .writer = m_writer});
                     KeepNext();
                   });
}

void PackageDesk::Commit() noexcept
{
  m_held->wasCommitAsked = true;
  m_calls.AskBroker(m_commit,
                    [this, still = Still()](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                    {
                      if (!still())
                      {
                        return;
                      }
                      const auto* const committed = DoneIn<Encoding::VersionCommitted>(_answer);
                      if (committed != nullptr && committed->change)
                      {
                        Finish();
                      }
                      else
                      {
                        // Also where the epoch ended meanwhile: a reader was removed, which you may want to know first.
                        Trouble(_answer ? _answer->outcome : PCode::Outcome::TimedOut, _answer ? _answer->detail : 0);
                      }
                    });
}

void PackageDesk::Finish() noexcept
{
  const Crypto::Hash256 app = m_commit.object;
  const bool isNew = m_held->madeApp == app;
  const Crypto::Hash256 task = m_held->wish.task;
  Reset(PackageStep::Published, PackageEnd::None);
  m_host.onPublished(app, task, isNew);
  m_host.onChanged();
}

// ── Time ──

void PackageDesk::OnTime() noexcept
{
  const std::uint64_t now = m_calls.Now().monotonicNanoseconds;
  if (m_held && m_held->untilNanoseconds <= now && m_shown.step != PackageStep::Publishing)
  {
    Reset(PackageStep::Shut, PackageEnd::Expired);
    m_host.onChanged();
  }
  else if (m_judgeAtNanoseconds != 0 && m_judgeAtNanoseconds <= now)
  {
    Judge(std::move(m_afterJudging));
  }
}

std::uint64_t PackageDesk::NextNanoseconds() const noexcept
{
  const std::uint64_t kept = m_held && m_shown.step != PackageStep::Publishing ? m_held->untilNanoseconds : 0;
  return kept == 0 || m_judgeAtNanoseconds == 0 ? kept + m_judgeAtNanoseconds : std::min(kept, m_judgeAtNanoseconds);
}

} // namespace Neuron::RuntimeServiceCore
