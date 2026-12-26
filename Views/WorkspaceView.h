// Views/WorkspaceView.h
//
// The workspace as a person sees it and works with it (Design/Workspace.md; ADR-107): the tasks at the side, and beside
// them one task with its objects, or the names, or the devices. How something stands is said on the thing itself.
//
// It holds what is open, what is typed and where the keys go, and none of the workspace. What the person wants done
// comes out as a wish, which the caller carries out and shows again.
#pragma once

#include "Encoding/RuntimeScreenCalls.h"
#include "Views/ListMaker.h"
#include "Views/QuestionView.h"
#include "Views/ShownWorkspace.h"
#include "Views/TypedSecret.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::Views
{

// ── What the person wants ──

struct CreateTaskWish
{
  std::string goal;
  bool operator==(const CreateTaskWish&) const = default;
};
struct SetGoalWish
{
  Crypto::Hash256 task{};
  std::string goal;
  bool operator==(const SetGoalWish&) const = default;
};
struct FinishWish
{
  Crypto::Hash256 task{};
  bool isFinished = false;
  bool operator==(const FinishWish&) const = default;
};
struct GiveNameWish
{
  std::string name;
  Crypto::Hash256 target{};
  bool operator==(const GiveNameWish&) const = default;
};
struct ClearNameWish
{
  std::string name;
  bool operator==(const ClearNameWish&) const = default;
};
struct MarkSensitiveWish
{
  Crypto::Hash256 task{};
  bool isSensitive = true;
  bool operator==(const MarkSensitiveWish&) const = default;
};
struct HostWish
{
  Crypto::Hash256 task{};
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};
  bool operator==(const HostWish&) const = default;
};
struct StopHostingWish
{
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};
  bool operator==(const StopHostingWish&) const = default;
};
struct SuspendWish
{
  Crypto::Hash256 device{};
  bool operator==(const SuspendWish&) const = default;
};
struct LiftWish
{
  Crypto::Hash256 device{};
  bool isWorkAccepted = false; // what it did while it was suspended
  bool operator==(const LiftWish&) const = default;
};
struct RemoveWish
{
  Crypto::Hash256 device{};
  bool operator==(const RemoveWish&) const = default;
};

struct BackUpNowWish
{
  bool operator==(const BackUpNowWish&) const = default;
};
struct ForgetNodeWish
{
  Crypto::Hash256 node{};
  bool operator==(const ForgetNodeWish&) const = default;
};
/// Add the storage node at that address, with the number its screen shows (ADR-131).
struct IntroduceNodeWish
{
  Encoding::AskIntroduceNode asked;
  bool operator==(const IntroduceNodeWish&) const = default;
};
struct ConfirmNodeWish
{
  std::uint32_t confirmation = 0;
  bool operator==(const ConfirmNodeWish&) const = default;
};
/// The person typed back the numbers of these: the identity, and storage nodes by the names of their keys.
struct NumbersCheckedWish
{
  std::vector<WorkspaceCore::WrittenDown> things;
  bool operator==(const NumbersCheckedWish&) const = default;
};
struct StopAddingWish
{
  bool operator==(const StopAddingWish&) const = default;
};

// At a machine that is no device of anyone's (ADR-125, ADR-131).

struct OpenServingWish
{
  bool operator==(const OpenServingWish&) const = default;
};
struct TypeDeviceCodeWish
{
  std::uint32_t code = 0;
  bool operator==(const TypeDeviceCodeWish&) const = default;
};
struct GiveRoomWish
{
  std::uint64_t roomBytes = 0;
  bool operator==(const GiveRoomWish&) const = default;
};
struct EndServingWish
{
  bool operator==(const EndServingWish&) const = default;
};
struct StopServingWish
{
  Crypto::Hash256 machine{};
  bool operator==(const StopServingWish&) const = default;
};

/// Ask a device to add this machine, with the number its screen shows (ADR-076): the device at that address, or the
/// one on this network that shows the number, and then the address says nothing (ADR-153).
struct JoinWish
{
  Encoding::AskJoin asked;
  bool isOnThisNetwork = false;
  bool operator==(const JoinWish&) const = default;
};
struct ConfirmJoinWish
{
  std::uint32_t confirmation = 0;
  bool operator==(const ConfirmJoinWish&) const = default;
};
struct StopJoiningWish
{
  bool operator==(const StopJoiningWish&) const = default;
};
/// It comes as another machine from then on.
struct MakeNewKeysWish
{
  bool operator==(const MakeNewKeysWish&) const = default;
};

// Coming back after every device was lost (ADR-083, ADR-131).

/// Look for these storage nodes.
struct ComeBackWish
{
  Encoding::AskBeginRecovery asked;
  bool operator==(const ComeBackWish&) const = default;
};
/// Ask for the root key's word that this machine may read what they hold, and then for its word that it is a device.
struct LetReadWish
{
  bool operator==(const LetReadWish&) const = default;
};
struct BecomeDeviceWish
{
  bool operator==(const BecomeDeviceWish&) const = default;
};
struct StopComingBackWish
{
  bool operator==(const StopComingBackWish&) const = default;
};

// At the device that adds it.

struct OpenPairingWish
{
  bool operator==(const OpenPairingWish&) const = default;
};
struct TypeJoinCodeWish
{
  std::uint32_t code = 0;
  bool operator==(const TypeJoinCodeWish&) const = default;
};
/// Add the machine whose code matched, as this.
struct AddDeviceWish
{
  Encoding::DeviceRole role = Encoding::DeviceRole::Home;
  std::optional<Encoding::NodePlace> nodePlace; // of a node
  bool operator==(const AddDeviceWish&) const = default;
};
struct EndPairingWish
{
  bool operator==(const EndPairingWish&) const = default;
};

/// Write on this device again, whatever of the backup came back.
struct ContinueFromBackupWish
{
  bool operator==(const ContinueFromBackupWish&) const = default;
};

// The recovery key, each asked again as a question.

struct OpenRecoveryKeyWish
{
  Crypto::Hash256 rootKey{};
  bool operator==(const OpenRecoveryKeyWish&) const = default;
};
struct LockRecoveryKeyWish
{
  Crypto::Hash256 rootKey{};
  bool operator==(const LockRecoveryKeyWish&) const = default;
};
/// At once: it takes nothing away that a root key doesn't give back.
struct CloseRecoveryKeyWish
{
  bool operator==(const CloseRecoveryKeyWish&) const = default;
};

// A root key that another one takes the place of (ADR-041).

/// Look up what rests on it.
struct LookAtRootKeyWish
{
  Crypto::Hash256 rootKey{};
  bool operator==(const LookAtRootKeyWish&) const = default;
};
/// Make a new one, and then ask whether it takes the place of this one.
struct MakeRootKeyWish
{
  Crypto::Hash256 replaced{};
  bool isUnsureAllowed = false; // even where it may be on the security key of another one
  bool operator==(const MakeRootKeyWish&) const = default;
};
/// Ask that about the one that was made already.
struct ReplaceRootKeyWish
{
  Crypto::Hash256 replaced{};
  bool operator==(const ReplaceRootKeyWish&) const = default;
};
/// Approve with another root key what rests on this one, so that it doesn't stop when the key is replaced. Without a
/// host it is that the task `what` is not sensitive, else that the host runs the object `what`.
struct ApproveFirstWish
{
  Crypto::Hash256 rootKey{};
  Crypto::Hash256 what{};
  std::optional<Crypto::Hash256> host;
  bool operator==(const ApproveFirstWish&) const = default;
};
struct GoOnWithKeyWish
{
  bool operator==(const GoOnWithKeyWish&) const = default;
};
/// Let another root key sign from now on than the one that is being asked.
struct UseOtherKeyWish
{
  bool operator==(const UseOtherKeyWish&) const = default;
};
struct GiveUpKeyWish
{
  bool operator==(const GiveUpKeyWish&) const = default;
};

// An app that comes in (ADR-142).

/// Open the door for one package, in this task.
struct BringInAppWish
{
  Crypto::Hash256 task{};
  bool operator==(const BringInAppWish&) const = default;
};
struct DropPackageWish
{
  bool operator==(const DropPackageWish&) const = default;
};
/// The question about it.
struct LookAtPackageWish
{
  bool operator==(const LookAtPackageWish&) const = default;
};
struct PickAppWish
{
  std::optional<Crypto::Hash256> app; // none for a new one
  bool operator==(const PickAppWish&) const = default;
};
/// Publish a version that is here once more. A question follows.
struct OfferVersionWish
{
  Crypto::Hash256 app{};
  Crypto::Hash256 change{};
  Crypto::Hash256 task{};
  bool operator==(const OfferVersionWish&) const = default;
};

/// What a view is handed for one interface, in this task and until NeuronCore stops.
struct PickForViewWish
{
  Crypto::Hash256 task{};
  Crypto::Hash256 app{};
  Crypto::Hash256 object{};
  bool operator==(const PickForViewWish&) const = default;
};
/// Make an object of the app itself, which its view needs.
struct MakeForViewWish
{
  Crypto::Hash256 task{};
  Crypto::Hash256 app{};
  Crypto::Hash256 interfaceHash{};
  bool operator==(const MakeForViewWish&) const = default;
};

/// The machine that an object's work goes to where it may, or none to leave it to NeuronCore.
struct PreferWish
{
  Crypto::Hash256 object{};
  std::optional<Crypto::Hash256> machine;
  bool operator==(const PreferWish&) const = default;
};
/// What a person says of a machine. One of the three at a time.
struct DescribeWish
{
  Crypto::Hash256 machine{};
  std::optional<Encoding::RegionName> region;
  std::optional<std::uint64_t> costMicrocentsPerHour;
  std::optional<Encoding::EnergyState> energy;
  bool operator==(const DescribeWish&) const = default;
};
struct SetWeightsWish
{
  std::optional<Encoding::RankingWeights> weights; // none for the usual ones
  bool operator==(const SetWeightsWish&) const = default;
};

/// Open the lock of this device by one way in (ADR-144). Whoever takes the wish wipes what was typed.
struct UnlockWish
{
  Encoding::DeviceLockKind kind = Encoding::DeviceLockKind::StandIn;
  TypedSecret typed;
  bool operator==(const UnlockWish&) const = default;
};
/// Lock this device now: everything on it ends and starts again locked.
struct LockWish
{
  bool operator==(const LockWish&) const = default;
};

// The switch to new root keys, after one was stolen or an event was forged (ADR-078, ADR-148).

/// Ask what there is to choose from. Nothing is changed until a switch is handed in.
struct BeginSwitchWish
{
  bool operator==(const BeginSwitchWish&) const = default;
};
struct StopSwitchWish
{
  bool operator==(const StopSwitchWish&) const = default;
};
/// That root key was not yours, or was after all.
struct SwitchKeyWish
{
  Crypto::Hash256 rootKey{};
  bool isNotYours = false;
  bool operator==(const SwitchKeyWish&) const = default;
};
/// The same of one event that a root key signed.
struct SwitchEventWish
{
  Crypto::Hash256 event{};
  bool isNotYours = false;
  bool operator==(const SwitchEventWish&) const = default;
};
/// The same of everything that root key signed of which nothing was said yet.
struct SwitchRestWish
{
  Crypto::Hash256 rootKey{};
  bool isNotYours = false;
  bool operator==(const SwitchRestWish&) const = default;
};
/// That root key is one of yours after the switch, or is not.
struct SwitchKeepWish
{
  Crypto::Hash256 rootKey{};
  bool stays = false;
  bool operator==(const SwitchKeepWish&) const = default;
};
/// Make a new root key that is one of yours after the switch.
struct SwitchNewKeyWish
{
  bool isUnsureAllowed = false; // even where it may be on the security key of another one
  bool operator==(const SwitchNewKeyWish&) const = default;
};
/// A device that was removed or suspended when a forged event took it away comes back all the same, or does not.
struct SwitchBringBackWish
{
  Crypto::Hash256 device{};
  bool comesBack = false;
  bool operator==(const SwitchBringBackWish&) const = default;
};
/// Type the fallback key in, write the next one down, and have the broker say what the switch would do.
struct PrepareSwitchWish
{
  bool operator==(const PrepareSwitchWish&) const = default;
};
/// Ask about the switch that was prepared, sign it and hand it in.
struct SignSwitchWish
{
  bool operator==(const SignSwitchWish&) const = default;
};

using WorkspaceWish =
  std::variant<CreateTaskWish, SetGoalWish, FinishWish, GiveNameWish, ClearNameWish, MarkSensitiveWish, HostWish, StopHostingWish,
               SuspendWish, LiftWish, RemoveWish, BackUpNowWish, ForgetNodeWish, IntroduceNodeWish, ConfirmNodeWish, StopAddingWish,
               OpenServingWish, TypeDeviceCodeWish, GiveRoomWish, EndServingWish, StopServingWish, JoinWish, ConfirmJoinWish,
               StopJoiningWish, MakeNewKeysWish, OpenPairingWish, TypeJoinCodeWish, AddDeviceWish, EndPairingWish, ContinueFromBackupWish,
               OpenRecoveryKeyWish, LockRecoveryKeyWish, CloseRecoveryKeyWish, LookAtRootKeyWish, MakeRootKeyWish, ReplaceRootKeyWish,
               ApproveFirstWish, GoOnWithKeyWish, GiveUpKeyWish, UseOtherKeyWish, BringInAppWish, DropPackageWish, LookAtPackageWish,
               PickAppWish, OfferVersionWish, PickForViewWish, MakeForViewWish, PreferWish, DescribeWish, SetWeightsWish,
               NumbersCheckedWish, ComeBackWish, LetReadWish, BecomeDeviceWish, StopComingBackWish, BeginSwitchWish, StopSwitchWish,
               SwitchKeyWish, SwitchEventWish, SwitchRestWish, SwitchKeepWish, SwitchNewKeyWish, SwitchBringBackWish, PrepareSwitchWish,
               SignSwitchWish, UnlockWish, LockWish>;

struct WorkspacePicture
{
  std::vector<std::uint8_t> list;
  std::optional<std::uint32_t> frameItem; // where an app goes, if one is open
  std::optional<Crypto::Hash256> app;     // which one
  Crypto::Hash256 task{};                 // and in which task it was opened
  Room frame;                             // its size
};

class WorkspaceView
{
public:
  void SetRoom(const Room& _room) noexcept;

  [[nodiscard]] std::optional<WorkspacePicture> Draw(const ShownWorkspace& _workspace) noexcept;

  /// True when it has to be drawn again.
  [[nodiscard]] bool Take(const Encoding::ScreenInput& _input, const ShownWorkspace& _workspace) noexcept;
  /// What the person asked for by it. Taken once.
  [[nodiscard]] std::optional<WorkspaceWish> TakeWish() noexcept;

  /// Says at the bottom what became of a wish, until the next one. Empty for nothing.
  void Say(std::string _words, bool _isBad) noexcept;

  /// Closes the frame of the app that is open, as when the app ended.
  void CloseApp() noexcept;

  /// Shows the backup of this device, as after a node was added.
  void OpenBackup() noexcept;
  /// Shows what to write down, as after a node was added.
  void OpenNumbers() noexcept;

  /// Opens a task, as after it was made. It may not be in the workspace yet.
  void OpenTask(const Crypto::Hash256& _task) noexcept;

private:
  enum class Page : std::uint8_t
  {
    Task,
    Names,
    Devices,
    Description, // of one of them
    Backup,      // of this device
    AddNode,
    Numbers, // what to write down
    AddDevice,
    RecoveryKey,
    RootKey, // that is being replaced
    Restore, // of this device from a backup
    Machine, // the only one where this machine is no device
    Lock,    // the only one where this device is locked
    Switch   // to new root keys
  };
  struct Scroll
  {
    std::int32_t at = 0;
    std::int32_t content = 0;
    std::int32_t visible = 0;
    std::int32_t top = 0; // of the panel, in the window
  };

  // ── Drawing ──
  void DrawSide(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  void DrawMain(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _left, WorkspacePicture& _outPicture) noexcept;
  [[nodiscard]] std::int32_t DrawTask(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task, std::int32_t _width,
                                      WorkspacePicture& _outPicture) noexcept;
  [[nodiscard]] std::int32_t DrawObject(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task,
                                        const ShownObject& _object, std::int32_t _y, std::int32_t _width) noexcept;
  /// The apps of a task, and the one that is being brought into it.
  [[nodiscard]] std::int32_t DrawApps(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task, std::int32_t _y,
                                      std::int32_t _width) noexcept;
  /// What the view of an app lacks here, or could have instead.
  [[nodiscard]] static std::int32_t DrawNeeds(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task,
                                              const ShownView& _view, std::int32_t _y, std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawVersions(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownApp& _app, std::int32_t _y,
                                                 std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawPackage(ListMaker& _maker, const ShownWorkspace& _workspace, const Crypto::Hash256& _task,
                                                std::int32_t _y, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawNames(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawDevices(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  /// Why the last call went where it did, and the machine you prefer. Returns the first line below.
  [[nodiscard]] static std::int32_t DrawPlacement(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownObject& _object,
                                                  std::int32_t _y, std::int32_t _inside) noexcept;
  [[nodiscard]] std::int32_t DrawDescription(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownDevice& _device,
                                             std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawWeights(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _y,
                                                std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawBackup(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawAddNode(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawMachine(ListMaker& _maker, const ShownMachine& _machine, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawLock(ListMaker& _maker, const ShownLock& _lock, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawServing(ListMaker& _maker, const ShownServing& _serving, std::int32_t _y, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawJoining(ListMaker& _maker, const ShownMachine& _machine, std::int32_t _y, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawNumbers(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawComingBack(ListMaker& _maker, const ShownMachine& _machine, std::int32_t _y, std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawAddDevice(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawRestore(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawRecoveryKey(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept;
  /// `_eventsAt` is the first of the events that are listed, in the order of the page.
  [[nodiscard]] static std::int32_t DrawSwitch(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownSwitch& _switch,
                                               std::size_t _eventsAt, std::int32_t _width) noexcept;
  [[nodiscard]] static std::int32_t DrawRootKey(ListMaker& _maker, const ShownWorkspace& _workspace, const Crypto::Hash256& _rootKey,
                                                std::int32_t _width) noexcept;
  /// A field with its hint, and the first line below it.
  [[nodiscard]] std::int32_t DrawField(ListMaker& _maker, Control _control, std::string_view _hint, std::int32_t _y,
                                       std::int32_t _width) noexcept;
  [[nodiscard]] std::int32_t DrawNaming(ListMaker& _maker, const ShownWorkspace& _workspace, const Crypto::Hash256& _target,
                                        std::int32_t _y, std::int32_t _width) noexcept;

  // ── Input ──
  [[nodiscard]] bool TakeKey(const Encoding::KeyPressed& _key, const ShownWorkspace& _workspace) noexcept;
  [[nodiscard]] bool TakeText(const std::vector<std::uint8_t>& _text) noexcept;
  /// What is pressed on the pages for joining and for adding a device. False when it is none of that.
  [[nodiscard]] bool ActOnJoining(Control _control, const ShownWorkspace& _workspace) noexcept;
  /// The same for the lock of this device.
  [[nodiscard]] bool ActOnLock(const Target& _target) noexcept;
  /// The same for coming back after a loss, and for what is written down for it.
  [[nodiscard]] bool ActOnComingBack(Control _control, const ShownWorkspace& _workspace) noexcept;
  /// Holds what was typed back against what it has to be.
  void ComparePaper(const ShownBackup& _backup) noexcept;
  /// Takes what was typed to come back as a wish. False, once it was said, where a part of it can't be right.
  [[nodiscard]] bool ReadWrittenDown() noexcept;
  /// The same for an app that is brought in.
  [[nodiscard]] bool ActOnPackage(const Target& _target) noexcept;
  /// The same for where work runs.
  [[nodiscard]] bool ActOnPlacement(const Target& _target, const ShownWorkspace& _workspace) noexcept;
  /// The same for a root key that is being replaced, and for the security key that something waits for.
  [[nodiscard]] bool ActOnRootKey(const Target& _target) noexcept;
  [[nodiscard]] bool ActOnSwitch(const Target& _target) noexcept;
  void Act(const Target& _target, const ShownWorkspace& _workspace) noexcept;
  void MoveFocus(bool _isBack) noexcept;
  void Focus(const Target& _target) noexcept;
  void StopTyping() noexcept;
  [[nodiscard]] TextField* FocusedField() noexcept;
  [[nodiscard]] Scroll& ScrollOf(std::uint32_t _panel) noexcept;

  /// A number for a name or a goal that stays with it, so that a press is on what was read and not on what has come to
  /// its place in the list since.
  [[nodiscard]] std::uint32_t NumberOfText(const std::string& _text) noexcept;
  [[nodiscard]] const std::string* TextOf(std::uint32_t _number) const noexcept;

  Room m_room;
  ItemNumbers m_numbers;
  std::vector<std::string> m_texts;
  Page m_page = Page::Task;
  std::optional<Crypto::Hash256> m_task;
  bool m_isTaskAwaited = false;               // it was opened before the workspace had it
  std::optional<Crypto::Hash256> m_app;       // in the frame of the open task
  std::optional<Crypto::Hash256> m_described; // the machine whose description is open
  std::optional<Crypto::Hash256> m_rootKey;   // the one that is being replaced
  std::size_t m_switchEventsAt = 0;           // the first event that the switch's page lists
  std::optional<Crypto::Hash256> m_naming;    // what a name is being typed for
  bool m_isChangingGoal = false;
  Encoding::NodeRole m_nodeUse = Encoding::NodeRole::Backup; // of the storage node that is being added
  std::optional<Control> m_newDeviceUse;                     // of the device that is being added, once it was said
  bool m_isRestoreSeen = false;                              // its page came up by itself once
  bool m_isCheckingNumbers = false;                          // they are typed back, and so not shown
  bool m_isComingBack = false;                               // the page for it is open, at a machine that is no device
  bool m_isAskingToJoin = false;                             // the page for it is open, at a machine that is no device
  TypedSecret m_typedForLock;                                // in no field: it is a secret
  bool m_isLockSeen = false;                                 // what is typed went to its page by itself once
  std::map<Target, TextField> m_fields;
  std::optional<Target> m_focus;
  std::optional<Target> m_pointed;
  std::optional<Target> m_pressed;
  std::vector<ListMaker::Stop> m_stops;
  Scroll m_side;
  Scroll m_main;
  std::string m_words;
  bool m_isBadNews = false;
  std::optional<WorkspaceWish> m_wish;
};

} // namespace Neuron::Views
