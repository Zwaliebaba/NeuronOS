// RuntimeServiceCore/WorkspaceHost.h
//
// The workspace on the screen of this device (Design/Workspace.md; ADR-106, ADR-107): it reads the workspace and what
// belongs to it, keeps the picture of it up to date, and carries out what the person asks for there.
//
// It touches no port and reads no clock, like the RuntimeCore beside it, whose calls it neither sees nor needs.
//
// Nothing here gives any authority. What the person approves is signed by a root key over bytes the broker made and the
// question was worded from, and the broker checks it like anything that comes from another device (ADR-076).
//
// A task that no workspace lists is shown too: making one can be cut off before it is listed, and nothing of yours is to
// be on a device without you seeing it.
//
// There may be more than one workspace: any device of yours can make one before it has heard of another. All are shown
// as one, and what is new is written to one that every device picks alike.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/TaskRequests.h"
#include "RuntimeServiceCore/AppFrame.h"
#include "RuntimeServiceCore/AppShelf.h"
#include "RuntimeServiceCore/CallBook.h"
#include "RuntimeServiceCore/ComingBack.h"
#include "RuntimeServiceCore/DeviceAdding.h"
#include "RuntimeServiceCore/LockSeat.h"
#include "RuntimeServiceCore/MachineDesk.h"
#include "RuntimeServiceCore/ObjectReader.h"
#include "RuntimeServiceCore/PackageDesk.h"
#include "RuntimeServiceCore/PlacementKnowledge.h"
#include "RuntimeServiceCore/RecoveryKeyDesk.h"
#include "RuntimeServiceCore/BrokerRootKeys.h"
#include "RuntimeServiceCore/FallbackKeys.h"
#include "RuntimeServiceCore/ScreenFallbackKeys.h"
#include "RuntimeServiceCore/RootKeyDesk.h"
#include "RuntimeServiceCore/Switching.h"
#include "RuntimeServiceCore/RootKeys.h"
#include "RuntimeServiceCore/RuntimeRecords.h"
#include "RuntimeServiceCore/TaskPinning.h"
#include "Views/QuestionView.h"
#include "Views/ShownWorkspace.h"
#include "Views/WorkspaceView.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

class WorkspaceHost
{
public:
  /// `_rootKeys` outlive the host, and stand in for security keys. Without them it is the broker that asks a security key.
  /// `_fallbackKeys` outlives the host too, or is null where nothing here can hold a fallback key: then no switch is made.
  explicit WorkspaceHost(RootKeys* _rootKeys = nullptr, FallbackKeys* _fallbackKeys = nullptr) noexcept;
  WorkspaceHost(const WorkspaceHost&) = delete;
  WorkspaceHost& operator=(const WorkspaceHost&) = delete;

  /// The first thing, once. The workspace is read from now on, whether anybody looks at it or not: where work runs
  /// depends on what is in it. A node reads none of it, unless it has a screen.
  void Start(const Moment& _now) noexcept;
  /// A screen is there, the first or a new one: it is shown everything.
  void OnScreen(const Moment& _now) noexcept;
  void OnScreenGone() noexcept;

  void OnScreenCall(std::uint64_t _call, std::span<const std::uint8_t> _record, const Moment& _now) noexcept;
  void OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record, const Moment& _now) noexcept;
  void OnCallEnded(std::uint64_t _tag, const Moment& _now) noexcept;

  /// What the store or the broker told the runtime, which the core answers.
  void OnNotice(Neighbor _from, std::span<const std::uint8_t> _record, const Moment& _now) noexcept;

  /// An app's work on this device wrote the object, which the store tells nobody here.
  void OnWrittenHere(const Crypto::Hash256& _object) noexcept;

  /// The intents that objects have kept on this device, all of them: they are shown on the objects they belong to.
  void OnKeptIntents(std::span<const KeptIntentRecord* const> _records) noexcept;

  /// The apps whose view can be opened on this device.
  /// What the core is to open: with it, the objects of the task as they are known now, and what the person chose.
  [[nodiscard]] ViewToOpen DescribeView(const OpenViewCommand& _command) const noexcept;
  void OnViewShown(ViewShown _shown) noexcept;
  void OnViewEnded(const ViewEnded& _ended) noexcept;
  /// What the core is to do with the view of an app, in order. Taken once, after TakeOutputs.
  [[nodiscard]] std::vector<ViewCommand> TakeViewCommands() noexcept;

  // ── Bringing in an app (PackageDesk.h) ──

  void BringInApp(const Crypto::Hash256& _task, const Moment& _now) noexcept;
  void DropPackage(const Moment& _now) noexcept;
  void PickAppOfPackage(const std::optional<Crypto::Hash256>& _app, const Moment& _now) noexcept;
  void ApprovePackage(const Views::PackageFacts& _asked, const Moment& _now) noexcept;
  void OfferVersion(const Crypto::Hash256& _app, const Crypto::Hash256& _change, const Crypto::Hash256& _task, const Moment& _now) noexcept;
  [[nodiscard]] const Views::ShownPackage& Package() const noexcept;

  /// The processes that it had the launcher start. Each has a number with WORKSPACE_INSTANCE in it.
  [[nodiscard]] ProcessKind WaitsFor(std::uint64_t _process) const noexcept;
  void OnProcessChannel(std::uint64_t _process, const Moment& _now) noexcept;
  void OnIntakeMessage(std::uint64_t _process, std::span<const std::uint8_t> _message, const Moment& _now) noexcept;
  void OnProcessGone(std::uint64_t _process, const Moment& _now) noexcept;

  /// What the workspace says about where work runs, each time that is something else. Taken once.
  [[nodiscard]] std::optional<PlacementKnowledge> TakePlacementKnowledge() noexcept;
  /// Looks up why the last call to each object on the screen went where it did, which `_of` answers. Null for none.
  void OnPlacements(const std::function<const PlacementExplained*(const Crypto::Hash256&)>& _of) noexcept;
  /// Writes this into the description of your machines, as a person says it, and makes one where there is none yet.
  void DescribeMachines(WorkspaceCore::Edit _edit, const Moment& _now) noexcept;
  /// Your choice of the machine that an object's work goes to, or, without one, that it is left to the ranking again.
  void ChooseMachine(const Crypto::Hash256& _object, const std::optional<Crypto::Hash256>& _machine, const Moment& _now) noexcept;
  /// Your weights, on every device of yours, or none for the scheduler's default.
  void SetWeights(const std::optional<Encoding::RankingWeights>& _weights, const Moment& _now) noexcept;
  /// How far devices are from this one, in microseconds there and back. It is written into the description of your
  /// machines where it is far from what stands there.
  void OnMeasuredLatencies(const std::map<Crypto::Hash256, std::uint64_t>& _latencies, const Moment& _now) noexcept;

  void OnTime(const Moment& _now) noexcept;
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

  [[nodiscard]] std::vector<Output> TakeOutputs() noexcept;

  /// What is on the screen, for a test.
  [[nodiscard]] const Views::ShownWorkspace& Shown() const noexcept;

private:
  using Then = std::function<void()>;
  using ThenWith = std::function<void(const Crypto::Hash256&)>;
  using OnIdentity = std::function<void(const Encoding::OwnerAnswer&, const Encoding::IdentityResult*)>;
  using OnBackup = std::function<void(const Encoding::OwnerAnswer&, const Encoding::BackupResult*)>;
  using OnTask = std::function<void(const Encoding::OwnerAnswer&, const Encoding::TaskAnswer*)>;

  struct SyncFacts
  {
    std::vector<Encoding::SyncStateRead> reads; // one at most: nothing until it was asked
    std::vector<Crypto::Hash256> devices;       // that it was asked for
    bool isAsked = false;
    bool isStale = true;
  };
  /// How many intents an object still has to complete, and how many made for it have an outcome nobody knows.
  struct KeptCounts
  {
    std::uint64_t pending = 0;
    std::uint64_t needsChecking = 0;

    bool operator==(const KeptCounts&) const = default;
  };
  struct OpenQuestion
  {
    Views::QuestionView view;
    Then onApproved;
  };

  // ── What there is ──
  void AskDevices() noexcept;
  /// Asks the store for every workspace and every task it has.
  void List() noexcept;
  void ListAfter(std::uint32_t _objectType, const std::optional<Crypto::Hash256>& _after) noexcept;
  /// Whether this device reads the workspace, as far as that is known.
  [[nodiscard]] bool IsReadHere() const noexcept;
  /// Asks for them where that was not done yet.
  void ListOnce() noexcept;
  void AskAboutTasks() noexcept;
  /// Asks what waits for another approval because its root key counts no more, and what rests on the key that is looked at.
  void AskWhatRests() noexcept;
  /// How the backup of this device stands. Nobody tells it, so it is asked again while someone may be looking.
  void AskHowBackupStands() noexcept;
  /// Whether this device came back from a backup and what was found of it, until there is nothing more to wait for.
  void AskHowRestoreStands() noexcept;
  void AskHowBackupStandsAfter(std::uint64_t _nanoseconds) noexcept;
  /// Goes on with the storage node that is being added: brings the second number if the person typed one, and otherwise
  /// asks how it stands. One question at a time, because the broker takes the same question after an end for a new try.
  void GoOnIntroducing() noexcept;
  void AskSyncOf(const Crypto::Hash256& _object) noexcept;
  /// The same where it is shown already and something about it is new.
  void AskSyncAgain(const Crypto::Hash256& _object) noexcept;
  void OnObject(const Crypto::Hash256& _object) noexcept;
  /// Opens what the documents name, drops what they no longer do, and puts together what is shown.
  void Gather() noexcept;
  /// The workspace itself, and every task of these that is not finished, with all it takes to go on with it here. Nothing
  /// while no workspace was read. The bodies are those of each task.
  [[nodiscard]] std::vector<TaskToPin> ToPin(const Views::ShownWorkspace& _shown,
                                             const std::map<Crypto::Hash256, std::vector<Crypto::Hash256>>& _bodies) const noexcept;
  /// Whether an unfinished task could be gone on with here when no other device can be reached.
  void AddOfflineState(Views::ShownTask& _task, const std::vector<Crypto::Hash256>& _bodies) const noexcept;
  void AddStates(const Crypto::Hash256& _object, std::vector<Views::ShownState>& _outStates) noexcept;
  [[nodiscard]] Views::ShownObject ObjectAsShown(const Crypto::Hash256& _object) noexcept;
  /// Whether it is a device of yours that is no node. A node makes no task and no workspace for you.
  [[nodiscard]] bool IsOfYourHands(const Crypto::Hash256& _device) const noexcept;
  [[nodiscard]] const Encoding::KnownDevice* ThisDevice() const noexcept;
  /// Whether an object was made by a device of your hands, as the broker judged it.
  [[nodiscard]] bool IsMadeByYourHands(const Crypto::Hash256& _object) const noexcept;
  /// The objects on this device that were made for an app, as far as a task has them.
  void ShowPackage() noexcept;
  /// Asks the person about the package that is here.
  void AskAboutPackage() noexcept;
  [[nodiscard]] std::vector<Views::PackageObject> ObjectsOfApp(const Crypto::Hash256& _app) const noexcept;
  /// What the workspaces say of an object that is called, and why its last call went where it did.
  void AddPlacement(Views::ShownObject& _outObject, std::span<const Crypto::Hash256> _workspaces) const noexcept;
  /// What the description of your machines says of one, if it is known whole.
  [[nodiscard]] Views::ShownDescription DescriptionOf(const Crypto::Hash256& _device,
                                                      std::span<const Crypto::Hash256> _workspaces) const noexcept;
  void Describe(const Views::DescribeWish& _wish) noexcept;
  /// The active objects among those a task owns, as their creations have them.
  [[nodiscard]] std::vector<ViewObject> ActiveObjectsOf(const Views::ShownTask& _task) const noexcept;
  [[nodiscard]] const ViewChoices& ChoicesFor(const Crypto::Hash256& _task, const Crypto::Hash256& _app) const noexcept;
  /// The views that the apps of a task have.
  [[nodiscard]] std::vector<Views::ShownView> ViewsIn(const Views::ShownTask& _task) const noexcept;
  void PickForView(const Views::PickForViewWish& _wish) noexcept;
  void MakeForView(const Views::MakeForViewWish& _wish) noexcept;
  /// An app that was published here for the first time joins its task.
  void ListApp(const Crypto::Hash256& _app, const Crypto::Hash256& _task, bool _isNew) noexcept;
  /// How much of an object is known here, once it was opened.
  [[nodiscard]] KnowledgeState StateOf(const Crypto::Hash256& _object) const noexcept;
  /// The object that describes your machines, as the workspaces name it.
  [[nodiscard]] std::optional<Crypto::Hash256> MachinesObject(std::span<const Crypto::Hash256> _workspaces) const noexcept;
  void GatherPlacement(std::span<const Crypto::Hash256> _workspaces) noexcept;
  void WriteLatencies() noexcept;
  /// The workspaces that count, the one that is written to first.
  [[nodiscard]] std::vector<Crypto::Hash256> Workspaces() const noexcept;
  [[nodiscard]] std::vector<Crypto::Hash256> BodiesOf(const Crypto::Hash256& _task) const noexcept;

  // ── What the person wants ──
  void CarryOut(const Views::WorkspaceWish& _wish) noexcept;
  void WithWorkspace(ThenWith _then) noexcept;
  /// Writes what waits for the description of your machines, and makes the description where there is none. An empty one
  /// is made with the first workspace so that two are rarely made apart (ADR-095).
  void WriteDescriptions(const Crypto::Hash256& _workspace) noexcept;
  void Create(const Encoding::CreateObject& _creation, ThenWith _then, Then _otherwise = {}) noexcept;
  void Write(const Crypto::Hash256& _object, WorkspaceCore::Edit _edit, Then _then) noexcept;
  void CreateTask(const std::string& _goal) noexcept;
  /// Gives a task its body, with this in it, and lists both in the workspace.
  void CreateBody(const Crypto::Hash256& _task, WorkspaceCore::Edit _edit, Then _then) noexcept;
  /// Writes the same into every body a task has, and makes one where it has none.
  void WriteToTask(const Crypto::Hash256& _task, const std::function<bool(WorkspaceCore::Edit&)>& _write) noexcept;
  void GiveName(const std::string& _name, const std::optional<Crypto::Hash256>& _target) noexcept;
  void AskIdentity(const Encoding::IdentityRequest& _request, OnIdentity _then) noexcept;
  // ── The switch to new root keys (Switching.h) ──
  /// Has the fallback key typed in and the next one written down, and the switch prepared with them.
  void PrepareSwitch() noexcept;
  /// Asks about the switch that is prepared, and has it signed by all that sign it.
  void AskAboutSwitch() noexcept;
  /// Signs the switch with the root keys that are left of `_keys`, one after another, then with the fallback key, and
  /// hands it in. `_signed` is what the keys before them answered: the signer's first.
  void SignSwitch(std::vector<std::uint8_t> _event, std::vector<Crypto::Hash256> _keys,
                  std::vector<std::vector<std::uint8_t>> _signed) noexcept;
  void AskTask(const Encoding::TaskRequest& _request, OnTask _then) noexcept;
  void AskBackup(const Encoding::BackupRequest& _request, OnBackup _then) noexcept;
  /// The answer of one of the broker's desks, or why there is none. Its body is the desk's own.
  void AskDesk(Encoding::OwnerDesk _desk, std::vector<std::uint8_t> _body,
               std::function<void(const Encoding::OwnerAnswer&)> _then) noexcept;
  void AskPairing(const Encoding::PairingRequest& _request, MachineDesk::OnPairing _then) noexcept;
  void AskLock(const Encoding::LockRequest& _request, LockSeat::OnLock _then) noexcept;
  void TellSeat(Encoding::SeatState _seat, LockSeat::OnSeat _then) noexcept;
  void AskRootKeys(const Encoding::RootKeyRequest& _request, BrokerRootKeys::OnAnswer _then) noexcept;
  /// Has an event put into words, asked about, signed and submitted. The last is called once it counts.
  void PrepareEvent(const Encoding::KeyEventWish& _wish, Then _onDone = {}) noexcept;
  void AskAboutEvent(const Crypto::Hash256& _rootKey, const std::vector<std::uint8_t>& _event, const Encoding::WhatRestsOn* _resting,
                     Then _onDone, Then _again) noexcept;
  /// Asks for the root key's word that this machine may read the storage nodes, and hands it to the broker.
  void LetRead() noexcept;
  /// Has the permissions signed one after another. `_signed` are those that are.
  void SignPermits(Crypto::Hash256 _rootKey, std::vector<std::vector<std::uint8_t>> _permits,
                   std::vector<Encoding::NodeShowPermit> _signed) noexcept;
  /// The same for the event that makes it a device.
  void BecomeDevice() noexcept;
  /// Keeps in the workspace that the person typed the numbers of these back.
  void KeepWrittenDown(const std::vector<WorkspaceCore::WrittenDown>& _things) noexcept;
  /// Asks whether the key that was made takes the place of this one.
  void ReplaceRootKey(const Crypto::Hash256& _replaced) noexcept;
  /// `_notBy` is a root key that is about to go, so it is not asked for this.
  void Approve(const Crypto::Hash256& _task, const Encoding::ApprovalBody& _body, const Then& _then,
               const std::optional<Crypto::Hash256>& _notBy = {}) noexcept;
  /// Approves with another root key what rests on one that is about to be replaced.
  void ApproveFirst(const Views::ApproveFirstWish& _wish) noexcept;
  /// Decides anew, by the new approval, what still rests on the old one, but for what was `_done` before. The broker is
  /// asked before each: finding a key takes minutes, and what was stopped meanwhile stays stopped.
  void HostAnew(const Views::ApproveFirstWish& _wish, std::set<std::pair<Crypto::Hash256, Crypto::Hash256>> _done) noexcept;
  void HostHere(const Crypto::Hash256& _task, const Crypto::Hash256& _object, const Crypto::Hash256& _host) noexcept;
  void HostObjects(std::vector<Crypto::Hash256> _objects, const Crypto::Hash256& _host, std::uint64_t _expiresAtNanoseconds) noexcept;
  /// `_isByFallbackKey`: what is approved is also signed by the fallback key, which is said where a stand-in holds it.
  void Ask(Views::QuestionText _text, Then _onApproved, bool _isByFallbackKey = false) noexcept;
  /// The root key that signs here, or nothing after it was said that there is none. `_last` signs only where there is no
  /// other: it is the one that the signature takes away.
  [[nodiscard]] std::optional<Crypto::Hash256> RootKeyToSignWith(const std::optional<Crypto::Hash256>& _last = {}) noexcept;
  /// The root keys that count, whether they can be asked here or not: the log's, or those that the storage nodes named to a machine that comes back.
  [[nodiscard]] const std::vector<Crypto::Hash256>& CountingRootKeys() const noexcept;
  /// Asks the broker which of them it can ask, where they are others than at the last question.
  void AskWhichKeysWhereTheyChanged() noexcept;
  void AskWhichKeysAnew() noexcept;
  /// The root keys that count and can be asked here.
  [[nodiscard]] std::vector<Crypto::Hash256> UsableRootKeys() const noexcept;
  /// Whether a root key here can give the secret of a lock of the recovery key. Where none can, that is said.
  [[nodiscard]] bool CanTakeLockSecrets(std::string_view _whatWasNotDone) noexcept;
  /// Says so where it can’t be used here.
  [[nodiscard]] bool HasRootKey(const Crypto::Hash256& _rootKey) noexcept;
  void SayWrong(std::string _words) noexcept;
  void SayRefused(PCode::Outcome _outcome, std::uint32_t _detail) noexcept;

  // ── The screen ──
  void Show() noexcept;
  void TakeInput(const Encoding::TakeInput& _taken) noexcept;

  CallBook m_calls;
  bool m_areKeysTheBrokers;                                   // and no stand-ins
  std::optional<std::vector<Crypto::Hash256>> m_keysAskedFor; // the counting root keys at the last question for them
  BrokerRootKeys m_brokerKeys;                                // before whatever uses them
  RootKeyDesk m_keys;
  MachineDesk m_machine;
  LockSeat m_lock;
  ComingBack m_comingBack;
  Switching m_switching;
  ScreenFallbackKeys m_screenKeys; // the fallback key in the screen's process, where no stand-in is handed in
  FallbackKeys* m_fallbackKeys;
  DeviceAdding m_adding;
  PackageDesk m_packages;
  AppShelf m_shelf;
  ObjectReader m_reader;
  TaskPinning m_pinning;
  Views::WorkspaceView m_view;
  AppFrame m_app;
  std::map<Crypto::Hash256, Views::ShownPlacement> m_placements; // of the objects on the screen
  /// What the person chose for the view of an app, by the task and the app. It is kept until the runtime ends (ADR-128).
  std::map<std::pair<Crypto::Hash256, Crypto::Hash256>, ViewChoices> m_viewChoices;
  /// The task, the app and the interface of each object that is being made for a view, until one is there.
  std::set<std::tuple<Crypto::Hash256, Crypto::Hash256, Crypto::Hash256>> m_madeForViews;
  Views::ShownWorkspace m_shown;
  Views::Room m_room;

  bool m_hasStarted = false;
  bool m_hasScreen = false;
  bool m_isDirty = true;       // what is on the screen is not what there is
  bool m_isPictureOut = false; // and the screen has not answered it yet
  std::uint64_t m_lastPicture = 0;
  std::uint64_t m_inputSince = 0; // the first picture without the last question: what was meant for that one goes nowhere
  std::uint64_t m_lastQuestion = 0;
  std::optional<OpenQuestion> m_question;

  bool m_isListed = false; // the store was asked for both, to the end
  bool m_isListing = false;
  bool m_hasUnlisted = false;             // something came that may be another
  std::set<Crypto::Hash256> m_candidates; // to be a workspace
  std::set<Crypto::Hash256> m_foundTasks;
  std::optional<Encoding::DevicesKnown> m_devices;
  bool m_isAskingDevices = false;
  bool m_areDevicesStale = false;
  std::map<Crypto::Hash256, Encoding::KnownTask> m_tasks;
  std::vector<Encoding::KnownHosting> m_hostings;
  std::vector<Crypto::Hash256> m_askedTasks;
  bool m_isAskingTasks = false;
  bool m_areTasksStale = false;
  Views::WhatStops m_waiting;                     // for another approval, because its root key counts no more
  std::optional<Crypto::Hash256> m_lookedAtKey;   // the root key whose page was opened last
  std::optional<Views::ShownResting> m_resting;   // on it
  std::optional<Crypto::Hash256> m_signingKey;    // the one that the person has at hand, until the runtime ends
  std::optional<Encoding::KeyGroup> m_newRootKey; // made here, and none of the identity's yet
  std::map<Crypto::Hash256, SyncFacts> m_sync;
  std::map<Crypto::Hash256, KeptCounts> m_keptCounts; // by the object they are shown on
  PlacementKnowledge m_placement;
  bool m_isPlacementNew = false;
  std::vector<WorkspaceCore::Edit> m_descriptions; // for the description of your machines, while there is none to write to
  bool m_isMakingMachines = false;
  std::optional<Crypto::Hash256> m_madeMachines;        // the description this program made, which no workspace it read may name yet
  std::map<Crypto::Hash256, std::uint64_t> m_latencies; // the last one measured, by device
  std::map<Crypto::Hash256, std::uint64_t> m_latencyWrittenUntil; // when the next one of a device may be written
  std::optional<Encoding::BackupState> m_backup;
  bool m_isAskingBackup = false;
  std::uint64_t m_backupAtNanoseconds = 0; // when it is asked again; zero for not by itself
  std::optional<Encoding::RecoveryState> m_restore;
  bool m_isAskingRestore = false;
  std::uint64_t m_restoreAtNanoseconds = 0;
  RecoveryKeyDesk m_recoveryKey;
  std::optional<Views::ShownIntroduction> m_introduction;
  std::optional<std::uint32_t> m_confirmation; // typed, and not yet asked about
  std::uint32_t m_introductionCount = 0;       // so that an answer about an earlier one is not taken for this one's
  bool m_isIntroducing = false;                // a question about it is under way
  std::uint64_t m_introduceAtNanoseconds = 0;
  std::uint64_t m_retryAtNanoseconds = 0;
  bool m_isOfflineStateNew = false; // a task stands another way than what is shown
};

} // namespace Neuron::RuntimeServiceCore
