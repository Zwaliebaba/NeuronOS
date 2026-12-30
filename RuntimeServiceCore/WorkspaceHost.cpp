// RuntimeServiceCore/WorkspaceHost.cpp
#include "pch.h"
#include "RuntimeServiceCore/WorkspaceHost.h"

#include "Crypto/HashKind.h"
#include "Crypto/SecureWipe.h"
#include "Drawing/Geometry.h"
#include "Drawing/Utf8.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Ipc/Frame.h"
#include "PCode/Outcome.h"
#include "Views/SigningText.h"
#include "Views/WhatStops.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Machines.h"
#include "WorkspaceCore/Names.h"
#include "WorkspaceCore/PlacementChoices.h"
#include "WorkspaceCore/Tasks.h"
#include "WorkspaceCore/WrittenDown.h"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <string>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Views::ShownState;
using Views::StateKind;

constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
/// How soon the backup is asked about again: while one is made, after the person asked for something, and otherwise.
constexpr std::uint64_t BACKUP_RUNNING_NANOSECONDS = 2'000'000'000;
constexpr std::uint64_t BACKUP_SOON_NANOSECONDS = 500'000'000;
constexpr std::uint64_t BACKUP_RESTING_NANOSECONDS = 60'000'000'000;
/// How soon the storage node that is being added is asked about again.
constexpr std::uint64_t INTRODUCING_NANOSECONDS = 1'000'000'000;
constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;
constexpr std::uint64_t DAY_NANOSECONDS = std::uint64_t{24} * 3600 * 1'000'000'000;
/// How long after a latency of a machine was written the next may be.
constexpr std::uint64_t LATENCY_PAUSE_NANOSECONDS = std::uint64_t{3600} * 1'000'000'000;
/// How long an object may run on a device by one decision, or on a node by one approval. The person sees the day.
constexpr std::uint64_t HOSTED_NANOSECONDS = 30 * DAY_NANOSECONDS;
/// What one screen shows and keeps up to date (AGENTS.md R16).
constexpr std::size_t SHOWN_OBJECTS_MAX = 4096;

template <class Results, class Answer> [[nodiscard]] Results* DoneIn(std::optional<Answer>& _answer) noexcept
{
  return _answer && _answer->outcome == PCode::Outcome::Done && _answer->results ? std::get_if<Results>(&*_answer->results) : nullptr;
}

/// What a desk of the broker answered, or why there is no answer of it.
[[nodiscard]] Encoding::OwnerAnswer OwnerAnswerOf(std::optional<Encoding::RuntimeToBrokerAnswer>& _answer) noexcept
{
  const auto* carried = DoneIn<Encoding::OwnerAnswered>(_answer);
  auto answer = carried != nullptr ? Encoding::ReadOwnerAnswer(carried->answer) : std::unexpected(Encoding::EncodingFault::Truncated);
  return answer ? std::move(*answer)
                : Encoding::OwnerAnswer{
                    .outcome = _answer ? _answer->outcome : PCode::Outcome::TimedOut, .detail = _answer ? _answer->detail : 0, .body = {}};
}

/// Why something was not done, for a person.
[[nodiscard]] std::string RefusalWords(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  using Encoding::ServiceDetail;
  switch (static_cast<ServiceDetail>(_detail))
  {
  case ServiceDetail::ViewNotFresh:
    return "This device has not heard from your other devices lately. Let it sync first.";
  case ServiceDetail::NobodySitsHere:
    return "Only a device that someone sits at may do that.";
  case ServiceDetail::IdentityContested:
    return "Your root keys contradict each other. Settle that first: nothing either of them signs counts now.";
  case ServiceDetail::NotDecidedHere:
    return "Another device of yours decides that. Do it there.";
  case ServiceDetail::ApprovalNeeded:
    return "That takes an approval with a root key.";
  case ServiceDetail::TaskSensitive:
    return "The task is sensitive, and a rented machine never works on one.";
  case ServiceDetail::AlreadyEnded:
    return "That was ended for good. Ask for it anew.";
  case ServiceDetail::EventSpent:
    return "Something else was decided about that device meanwhile. Look at how it stands now.";
  case ServiceDetail::NotHere:
    return "That is not on this device.";
  case ServiceDetail::DeviceUnknown:
    return "That is none of your devices.";
  case ServiceDetail::NoRoom:
    return "There is no room left on this device.";
  case ServiceDetail::LogTooLongToJoin:
    return "Too much was decided about your devices for a new machine to take over in one go.";
  case ServiceDetail::ServesMachines:
    return "This machine stores for others. Stop serving them first.";
  case ServiceDetail::RecoveryKeyNotOpened:
    return "That key opens no lock that is here. The recovery key stays locked.";
  case ServiceDetail::RecoveryKeyShut:
    return "The recovery key is locked again. Open it first.";
  case ServiceDetail::DeviceIsSuspended:
    return "These are the keys of a device that is suspended. End the suspension instead.";
  case ServiceDetail::DeviceWasRemoved:
    return "These are the keys of a device that was removed, and it can’t come back with them.";
  case ServiceDetail::DeviceHasTheseKeys:
    return "That machine is one of your devices already.";
  case ServiceDetail::NoWrap:
    return "One of your devices has no key that this can be encrypted for.";
  case ServiceDetail::DeviceLocked:
    return "This device is locked. Unlock it first.";
  case ServiceDetail::WrongLockSecret:
    return "That does not unlock this device.";
  case ServiceDetail::NoMoreTries:
    return "Too many wrong tries. Wait before you try again.";
  case ServiceDetail::KeyIsNoRootKey:
    return "That key was replaced already. Look at your root keys as they are now.";
  default:
    break;
  }
  if (_outcome == PCode::Outcome::Busy)
  {
    return "This device is busy with that now. Try again in a moment.";
  }
  if (_outcome == PCode::Outcome::TimedOut)
  {
    return "No answer came. Look whether it was done before you ask again.";
  }
  return Views::Filled("It was refused ({}, {}).", {std::to_string(static_cast<std::uint32_t>(_outcome)), std::to_string(_detail)});
}

[[nodiscard]] std::vector<Views::KnownInterface> InterfacesInWords() noexcept
{
  using Views::InterfaceUse;
  const ProvidedInterfaces provided = StandardInterfaces();
  return {{.hash = provided.console, .use = InterfaceUse::Console}, {.hash = provided.counter, .use = InterfaceUse::Counter},
          {.hash = provided.value, .use = InterfaceUse::Value},     {.hash = provided.keeper, .use = InterfaceUse::Keeper},
          {.hash = provided.watch, .use = InterfaceUse::Watch},     {.hash = provided.view, .use = InterfaceUse::View}};
}

/// One record of the signatures that several records hold over one subject, in the order of the groups' names. Nothing
/// where one can't be read, or where they are not all over the same.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> TogetherSigned(std::span<const std::vector<std::uint8_t>> _records) noexcept
{
  Encoding::SignatureRecord together;
  for (const std::vector<std::uint8_t>& bytes : _records)
  {
    auto record = Encoding::ReadSignatureRecord(bytes);
    if (!record || (!together.groups.empty() && record->subject != together.subject))
    {
      return std::nullopt;
    }
    together.subject = record->subject;
    std::ranges::move(record->groups, std::back_inserter(together.groups));
  }
  std::ranges::sort(together.groups, {}, &Encoding::GroupSignature::keyGroup);
  auto written = Encoding::WriteSignatureRecord(together);
  return written ? std::optional(std::move(*written)) : std::nullopt;
}

} // namespace

WorkspaceHost::WorkspaceHost(RootKeys* _rootKeys, FallbackKeys* _fallbackKeys) noexcept
  : m_areKeysTheBrokers(_rootKeys == nullptr),
    m_brokerKeys(
      {.ask = [this](const Encoding::RootKeyRequest& _request, BrokerRootKeys::OnAnswer _then) { AskRootKeys(_request, std::move(_then)); },
       .nowNanoseconds = [this] { return m_calls.Now().monotonicNanoseconds; },
       .onKeysChanged = [this] { Gather(); }}),
    m_keys({.onChanged = [this] { Gather(); },
            .say =
              [this](std::string _words, bool _isBad)
            {
              m_view.Say(std::move(_words), _isBad);
              m_isDirty = true;
            }},
           _rootKeys != nullptr ? _rootKeys : &m_brokerKeys),
    m_machine({.ask = [this](const Encoding::BackupRequest& _request, OnBackup _then) { AskBackup(_request, std::move(_then)); },
               .askPairing = [this](const Encoding::PairingRequest& _request, MachineDesk::OnPairing _then)
               { AskPairing(_request, std::move(_then)); },
               .isSeen = [this] { return m_hasScreen; },
               .askWhatThisIs = [this] { AskDevices(); },
               .nowNanoseconds = [this] { return m_calls.Now().monotonicNanoseconds; },
               .onChanged = [this] { Gather(); },
               .sayWrong = [this](std::string _words) { SayWrong(std::move(_words)); },
               .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { SayRefused(_answer.outcome, _answer.detail); }}),
    m_lock({.ask = [this](const Encoding::LockRequest& _request, LockSeat::OnLock _then) { AskLock(_request, std::move(_then)); },
            .tellSeat = [this](Encoding::SeatState _seat, LockSeat::OnSeat _then) { TellSeat(_seat, std::move(_then)); },
            .askWhatThisIs = [this] { AskDevices(); },
            .nowNanoseconds = [this] { return m_calls.Now().monotonicNanoseconds; },
            .onChanged = [this] { Gather(); },
            .say =
              [this](std::string _words, bool _isBad)
            {
              m_view.Say(std::move(_words), _isBad);
              m_isDirty = true;
            },
            .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { SayRefused(_answer.outcome, _answer.detail); }}),
    m_comingBack({.ask = [this](const Encoding::BackupRequest& _request, OnBackup _then) { AskBackup(_request, std::move(_then)); },
                  .nowNanoseconds = [this] { return m_calls.Now().monotonicNanoseconds; },
                  .onChanged = [this] { Gather(); },
                  .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { SayRefused(_answer.outcome, _answer.detail); }}),
    m_switching({.ask = [this](const Encoding::IdentityRequest& _request, OnIdentity _then) { AskIdentity(_request, std::move(_then)); },
                 .keysHere = [this] { return m_keys.Keys(); },
                 .onChanged = [this] { Gather(); },
                 .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { SayRefused(_answer.outcome, _answer.detail); },
                 .onTaken =
                   [this]
                 {
                   if (m_fallbackKeys != nullptr)
                   {
                     m_fallbackKeys->GiveUp(); // the sitting is over: what signed is spent, and nothing of it is held
                   }
                 }}),
    m_screenKeys(
      [this](const Encoding::RuntimeToScreen& _request, ScreenFallbackKeys::OnHeard _onHeard)
      {
        m_calls.AskScreen(_request, [onHeard = std::move(_onHeard)](std::optional<Encoding::RuntimeToScreenAnswer>&& _answer)
                          { onHeard(_answer && _answer->outcome == PCode::Outcome::Done); });
      },
      // Typing the fallback key takes minutes in which the runtime hears nothing. It counts as somebody being here when
      // the key is typed, and not while the window is open: a sitting that nobody ends would hold the device open.
      [this] { m_lock.OnInput(); }),
    m_fallbackKeys(_fallbackKeys != nullptr ? _fallbackKeys : &m_screenKeys),
    m_adding(
      {.ask = [this](const Encoding::PairingRequest& _request, DeviceAdding::OnAnswer _then) { AskPairing(_request, std::move(_then)); },
       .nowNanoseconds = [this] { return m_calls.Now().monotonicNanoseconds; },
       .onChanged = [this] { Gather(); },
       .sayWrong = [this](std::string _words) { SayWrong(std::move(_words)); },
       .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { SayRefused(_answer.outcome, _answer.detail); }}),
    m_packages(m_calls, {.mayPublish =
                           [this]
                         {
                           const Encoding::KnownDevice* const device = ThisDevice();
                           return m_hasScreen && device != nullptr && device->role == Encoding::DeviceRole::Home && device->isInteractive;
                         },
                         .objectsOf = [this](const Crypto::Hash256& _app) { return ObjectsOfApp(_app); },
                         .onChanged = [this] { ShowPackage(); },
                         .onPublished = [this](const Crypto::Hash256& _app, const Crypto::Hash256& _task, bool _isNew)
                         { ListApp(_app, _task, _isNew); }}),
    m_shelf(m_calls, [this] { Gather(); }),
    m_reader(m_calls, [this](const Crypto::Hash256& _object) { OnObject(_object); }),
    m_pinning(m_calls, [this](const Crypto::Hash256&) { m_isOfflineStateNew = true; }),
    m_recoveryKey({.ask = [this](const Encoding::BackupRequest& _request, OnBackup _then) { AskBackup(_request, std::move(_then)); },
                   .nowNanoseconds = [this] { return m_calls.Now().monotonicNanoseconds; },
                   .onChanged = [this] { Gather(); },
                   .onKeysFound = [this] { m_reader.OnKeysFound(); },
                   .say =
                     [this](std::string _words, bool _isBad)
                   {
                     m_view.Say(std::move(_words), _isBad);
                     m_isDirty = true;
                   },
                   .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { SayRefused(_answer.outcome, _answer.detail); }},
                  _rootKeys)
{
}

const Views::ShownWorkspace& WorkspaceHost::Shown() const noexcept
{
  return m_shown;
}

// ── What comes in ──

void WorkspaceHost::Start(const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  if (!std::exchange(m_hasStarted, true))
  {
    AskDevices();
  }
}

void WorkspaceHost::OnScreen(const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_hasScreen = true;
  m_isPictureOut = false;
  m_isDirty = true;
  Start(_now);
  ListOnce();
  m_shelf.Begin();
  if (m_isListed)
  {
    Gather(); // what was read while nobody looked, and how it is synced, which was not asked
  }
  AskHowBackupStands();
  AskHowRestoreStands();
  if (!m_machine.Shown())
  {
    m_recoveryKey.Begin();
  }
}

void WorkspaceHost::OnScreenGone() noexcept
{
  m_hasScreen = false;
  m_backupAtNanoseconds = 0;
  m_recoveryKey.Rest();
  m_shelf.Rest();
  // Nobody can see it any more, so it is not answered.
  m_question.reset();
  m_keys.GiveUp();
  m_screenKeys.OnScreenGone(); // the fallback key was in its process, and is gone with it
  m_view.CloseApp();
  m_app.Follow(std::nullopt, {}, {}, m_lastPicture + 1);
  m_packages.Drop(); // nor pressed on, and no door stays open where nobody sees that it is
}

void WorkspaceHost::OnScreenCall(std::uint64_t _call, std::span<const std::uint8_t> _record, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  const auto request = Encoding::ReadScreenToRuntime(_record);
  const auto* taken = request ? std::get_if<Encoding::TakeInput>(&*request) : nullptr;
  Encoding::ScreenToRuntimeAnswer answer{.outcome = PCode::Outcome::Rejected, .detail = 0, .results = std::nullopt};
  if (request)
  {
    answer = {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::InputTaken{}};
  }
  m_calls.Answer(Neighbor::Screen, _call, Encoding::WriteScreenToRuntimeAnswer(answer).value_or(std::vector<std::uint8_t>{}));
  if (taken != nullptr)
  {
    TakeInput(*taken);
  }
  else if (request)
  {
    m_screenKeys.OnSaid(*request); // what came of a sitting with the fallback key
  }
}

void WorkspaceHost::OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_calls.OnAnswer(_tag, _record);
}

void WorkspaceHost::OnCallEnded(std::uint64_t _tag, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_calls.OnCallEnded(_tag);
}

void WorkspaceHost::OnNotice(Neighbor _from, std::span<const std::uint8_t> _record, const Moment& _now) noexcept
{
  if (!m_hasStarted)
  {
    return;
  }
  m_calls.SetNow(_now);
  if (_from == Neighbor::Broker)
  {
    // The body of a call is not read for this. The core does that.
    const auto request = Encoding::ReadBrokerToRuntime(_record);
    if (request && std::holds_alternative<Encoding::ViewChanged>(*request))
    {
      AskDevices();
      AskAboutTasks();
      m_reader.OnViewChanged();
    }
    return;
  }
  const auto request = Encoding::ReadStoreToRuntime(_record);
  if (!request)
  {
    return;
  }
  if (const auto* offline = std::get_if<Encoding::OfflineStateChanged>(&*request))
  {
    m_pinning.OnOfflineStateChanged(offline->task);
    return;
  }
  const auto* changed = std::get_if<Encoding::ObjectChanged>(&*request);
  const auto* synced = std::get_if<Encoding::SyncStateChanged>(&*request);
  if (changed == nullptr && synced == nullptr)
  {
    return;
  }
  const Crypto::Hash256 object = changed != nullptr ? changed->object : synced->object;
  if (changed != nullptr && !m_reader.IsOpen(object) && IsReadHere())
  {
    List(); // it may be another one, made while the devices were apart
  }
  if (changed != nullptr)
  {
    OnWrittenHere(object);
  }
  else
  {
    AskSyncAgain(object);
    m_pinning.OnDeviceHeard(); // only another device's word changes who has what
    m_reader.OnDeviceHeard();
  }
}

void WorkspaceHost::OnWrittenHere(const Crypto::Hash256& _object) noexcept
{
  AskSyncAgain(_object);
  m_reader.OnObjectChanged(_object); // nothing, unless it is one that is read here
  m_shelf.OnWritten(_object);
}

void WorkspaceHost::OnKeptIntents(std::span<const KeptIntentRecord* const> _records) noexcept
{
  std::map<Crypto::Hash256, KeptCounts> counts;
  for (const KeptIntentRecord* record : _records)
  {
    if (record->state == KeptState::Pending)
    {
      ++counts[record->object].pending;
    }
    else if (record->state == KeptState::Resolved && record->outcome == PCode::Outcome::NeedsChecking)
    {
      ++counts[record->capability.object].needsChecking;
    }
  }
  if (counts == m_keptCounts)
  {
    return;
  }
  m_keptCounts = std::move(counts);
  if (m_hasStarted)
  {
    Gather();
  }
}

ViewToOpen WorkspaceHost::DescribeView(const OpenViewCommand& _command) const noexcept
{
  ViewToOpen view{.app = _command.app,
                  .task = _command.task,
                  .version = {},
                  .device = {},
                  .isNode = false,
                  .objects = {},
                  .chosen = ChoicesFor(_command.task, _command.app),
                  .widthSteps = _command.widthSteps,
                  .heightSteps = _command.heightSteps};
  if (const RunningVersion* const running = m_shelf.RunningOf(_command.app))
  {
    view.version = running->change;
  }
  if (const Encoding::KnownDevice* const self = ThisDevice())
  {
    view.device = self->device;
    view.isNode = self->role == Encoding::DeviceRole::Node;
  }
  if (const Views::ShownTask* const task = Views::FindTask(m_shown, _command.task))
  {
    view.objects = ActiveObjectsOf(*task);
  }
  return view;
}

std::vector<ViewObject> WorkspaceHost::ActiveObjectsOf(const Views::ShownTask& _task) const noexcept
{
  std::vector<ViewObject> objects;
  for (const Views::ShownObject& object : _task.objects)
  {
    const ReadObjectState* const state = m_reader.StateOf(object.object);
    // A list of yours can name any object. The object's own creation says whose it is, and that is what counts.
    if (state != nullptr && state->creation && state->creation->binding && state->creation->owningTask == _task.task &&
        state->creationVerdict == Encoding::ChangeVerdict::Admitted)
    {
      objects.push_back({.object = object.object, .binding = *state->creation->binding});
    }
  }
  return objects;
}

const ViewChoices& WorkspaceHost::ChoicesFor(const Crypto::Hash256& _task, const Crypto::Hash256& _app) const noexcept
{
  static const ViewChoices NONE;
  const auto found = m_viewChoices.find({_task, _app});
  return found != m_viewChoices.end() ? found->second : NONE;
}

std::vector<Views::ShownView> WorkspaceHost::ViewsIn(const Views::ShownTask& _task) const noexcept
{
  std::vector<Views::ShownView> views;
  const ProvidedInterfaces interfaces = StandardInterfaces();
  const Encoding::KnownDevice* const self = ThisDevice();
  const std::vector<ViewObject> objects = ActiveObjectsOf(_task);
  for (const Crypto::Hash256& app : _task.apps)
  {
    const RunningVersion* const running = m_shelf.RunningOf(app);
    const Encoding::AppManifest* const manifest = running != nullptr ? &running->manifest : nullptr;
    const auto plan = manifest != nullptr ? PlanView(*manifest, app, objects, ChoicesFor(_task.task, app), interfaces) : std::nullopt;
    if (!plan)
    {
      continue;
    }
    Views::ShownView view{.app = app, .isFit = plan->isFit, .needs = {}};
    for (const ViewNeed& need : plan->needs)
    {
      std::vector<Views::ShownFit> fitting;
      for (const ViewObject& object : objects)
      {
        if (std::ranges::contains(need.fitting, object.object))
        {
          fitting.push_back({.object = object.object, .app = object.binding.app});
        }
      }
      const std::optional<std::uint32_t> exporter = need.exporter;
      const bool canBeMade = exporter && self != nullptr && _task.isDecidedHere &&
                             ObjectFor(*manifest, app, *exporter, need.shape.hash, _task.task, self->device, interfaces);
      view.needs.push_back({.shape = need.shape,
                            .isOwn = exporter.has_value(),
                            .canBeMade = canBeMade,
                            .isBeingMade = m_madeForViews.contains({_task.task, app, need.shape.hash}),
                            .fitting = std::move(fitting),
                            .object = need.object});
    }
    views.push_back(std::move(view));
  }
  return views;
}

void WorkspaceHost::PickForView(const Views::PickForViewWish& _wish) noexcept
{
  const Views::ShownTask* const task = Views::FindTask(m_shown, _wish.task);
  if (task == nullptr)
  {
    return;
  }
  const std::vector<ViewObject> objects = ActiveObjectsOf(*task);
  if (const auto found = std::ranges::find(objects, _wish.object, &ViewObject::object); found != objects.end())
  {
    m_viewChoices[{_wish.task, _wish.app}].insert_or_assign(found->binding.exportedInterface, _wish.object);
    Gather();
  }
}

void WorkspaceHost::MakeForView(const Views::MakeForViewWish& _wish) noexcept
{
  const RunningVersion* const running = m_shelf.RunningOf(_wish.app);
  const Encoding::AppManifest* const manifest = running != nullptr ? &running->manifest : nullptr;
  const ProvidedInterfaces interfaces = StandardInterfaces();
  const Encoding::KnownDevice* const self = ThisDevice();
  const auto plan = manifest != nullptr ? PlanView(*manifest, _wish.app, {}, {}, interfaces) : std::nullopt;
  const Views::ShownTask* const task = Views::FindTask(m_shown, _wish.task);
  if (!plan || self == nullptr || task == nullptr || !task->isDecidedHere)
  {
    return;
  }
  const auto need = std::ranges::find(plan->needs, _wish.interfaceHash, [](const ViewNeed& _need) { return _need.shape.hash; });
  const auto creation = need != plan->needs.end() && need->exporter
                          ? ObjectFor(*manifest, _wish.app, *need->exporter, _wish.interfaceHash, _wish.task, self->device, interfaces)
                          : std::nullopt;
  if (!creation)
  {
    SayWrong("That can’t be made here.");
    return;
  }
  // Whoever decides an object runs it, and one that merges runs on each of your devices, which have what it holds anyway.
  std::vector<Crypto::Hash256> hosts;
  for (const Views::ShownDevice& device : m_shown.devices)
  {
    const bool isYours = device.role == Encoding::DeviceRole::Home && !device.isRemoved && !device.isSuspended;
    if (isYours && (device.isThisDevice || std::holds_alternative<Encoding::MergeMode>(creation->mode)))
    {
      hosts.push_back(device.device);
    }
  }
  const std::tuple making(_wish.task, _wish.app, _wish.interfaceHash);
  if (!m_madeForViews.insert(making).second)
  {
    return;
  }
  Create(
    *creation,
    [this, task = _wish.task, hosts = std::move(hosts)](const Crypto::Hash256& _object)
    {
      WriteToTask(task,
                  [&_object](WorkspaceCore::Edit& _edit)
                  {
                    WorkspaceCore::AddOwnedObject(_edit, _object);
                    return true;
                  });
      for (const Crypto::Hash256& host : hosts)
      {
        HostObjects({_object}, host, static_cast<std::uint64_t>(m_calls.Now().wallNanoseconds) + HOSTED_NANOSECONDS);
      }
    },
    [this, making]
    {
      m_madeForViews.erase(making);
      Gather();
    });
  Gather();
}

void WorkspaceHost::OnViewShown(ViewShown _shown) noexcept
{
  m_isDirty = m_app.OnShown(std::move(_shown)) || m_isDirty;
}

void WorkspaceHost::OnViewEnded(const ViewEnded& _ended) noexcept
{
  if (m_app.OnEnded(_ended))
  {
    m_view.CloseApp();
    if (_ended.outcome == PCode::Outcome::Done)
    {
      m_view.Say("The app ended by itself.", false);
    }
    else
    {
      m_view.Say(Views::Filled("The app does not run now. {}", {RefusalWords(_ended.outcome, _ended.detail)}), true);
    }
    m_isDirty = true;
  }
}

std::vector<ViewCommand> WorkspaceHost::TakeViewCommands() noexcept
{
  return m_app.TakeCommands();
}

void WorkspaceHost::OnTime(const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_reader.OnTime();
  m_pinning.OnTime();
  m_machine.OnTime();
  m_lock.OnTime();
  m_comingBack.OnTime();
  m_adding.OnTime();
  m_recoveryKey.OnTime();
  m_brokerKeys.OnTime();
  m_packages.OnTime();
  m_shelf.OnTime();
  if (m_restoreAtNanoseconds != 0 && m_restoreAtNanoseconds <= _now.monotonicNanoseconds)
  {
    AskHowRestoreStands();
  }
  if (m_introduceAtNanoseconds != 0 && m_introduceAtNanoseconds <= _now.monotonicNanoseconds)
  {
    GoOnIntroducing();
  }
  if (m_backupAtNanoseconds != 0 && m_backupAtNanoseconds <= _now.monotonicNanoseconds)
  {
    AskHowBackupStands();
  }
  if (m_retryAtNanoseconds != 0 && m_retryAtNanoseconds <= _now.monotonicNanoseconds)
  {
    m_retryAtNanoseconds = 0;
    AskDevices();
    AskAboutTasks();
    ListOnce();
    for (auto& [object, sync] : m_sync)
    {
      AskSyncOf(object);
    }
  }
}

std::uint64_t WorkspaceHost::NextDeadlineNanoseconds() const noexcept
{
  std::uint64_t next = std::min(m_reader.NextDeadlineNanoseconds(), m_pinning.NextDeadlineNanoseconds());
  for (const std::uint64_t at :
       {m_retryAtNanoseconds, m_backupAtNanoseconds, m_introduceAtNanoseconds, m_machine.NextNanoseconds(), m_lock.NextNanoseconds(),
        m_comingBack.NextNanoseconds(), m_adding.NextNanoseconds(), m_packages.NextNanoseconds(), m_shelf.NextNanoseconds(),
        m_restoreAtNanoseconds, m_recoveryKey.NextNanoseconds(), m_brokerKeys.NextNanoseconds()})
  {
    next = at == 0 ? next : std::min(next, at);
  }
  return next;
}

std::vector<Output> WorkspaceHost::TakeOutputs() noexcept
{
  if (std::exchange(m_isOfflineStateNew, false))
  {
    Gather();
  }
  Show();
  return m_calls.TakeOutputs();
}

// ── Bringing in an app ──

void WorkspaceHost::BringInApp(const Crypto::Hash256& _task, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.Open(_task);
}

void WorkspaceHost::DropPackage(const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.Drop();
}

void WorkspaceHost::PickAppOfPackage(const std::optional<Crypto::Hash256>& _app, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.Pick(_app);
}

void WorkspaceHost::ApprovePackage(const Views::PackageFacts& _asked, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.Approve(_asked);
}

void WorkspaceHost::OfferVersion(const Crypto::Hash256& _app, const Crypto::Hash256& _change, const Crypto::Hash256& _task,
                                 const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.OfferStored(_app, _change, _task);
}

const Views::ShownPackage& WorkspaceHost::Package() const noexcept
{
  return m_packages.Shown();
}

ProcessKind WorkspaceHost::WaitsFor(std::uint64_t _process) const noexcept
{
  return m_packages.WaitsFor(_process);
}

void WorkspaceHost::OnProcessChannel(std::uint64_t _process, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.OnChannel(_process);
}

void WorkspaceHost::OnIntakeMessage(std::uint64_t _process, std::span<const std::uint8_t> _message, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.OnIntakeMessage(_process, _message);
}

void WorkspaceHost::OnProcessGone(std::uint64_t _process, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  m_packages.OnGone(_process);
}

void WorkspaceHost::ShowPackage() noexcept
{
  m_shown.package = m_packages.Shown();
  const std::optional<Views::PackageTrouble>& trouble = m_shown.package.trouble;
  m_shown.packageTrouble = trouble ? RefusalWords(static_cast<PCode::Outcome>(trouble->outcome), trouble->detail) : std::string();
  m_isDirty = true;
}

void WorkspaceHost::AskAboutPackage() noexcept
{
  const Views::ShownPackage& package = m_packages.Shown();
  if (package.step != Views::PackageStep::Arrived || !package.facts)
  {
    return;
  }
  auto text = Views::TextOfPackage(*package.facts, m_shown);
  if (!text)
  {
    SayWrong("This app asks for something that this version of NeuronCore can’t put in words, so it can’t be approved.");
    return;
  }
  Ask(*std::move(text),
      [this, facts = *package.facts]
      {
        m_packages.Approve(facts);
        if (m_packages.Shown().step != Views::PackageStep::Publishing)
        {
          SayWrong("That is not what waits here any more. Nothing was done.");
        }
      });
}

std::vector<Views::PackageObject> WorkspaceHost::ObjectsOfApp(const Crypto::Hash256& _app) const noexcept
{
  std::vector<Views::PackageObject> objects;
  for (const Views::ShownTask& task : m_shown.tasks)
  {
    for (const Views::ShownObject& object : task.objects)
    {
      const ReadObjectState* const state = m_reader.StateOf(object.object);
      const bool isRead = state != nullptr && state->creation.has_value();
      if (object.ownedBy || (isRead && (!state->creation->binding || state->creation->binding->app != _app)))
      {
        continue; // one that a task only refers to is named in its own
      }
      objects.push_back({.object = object.object,
                         .task = task.task,
                         .isTaskSensitive = task.isSensitive,
                         .mayRunOnNode = std::ranges::any_of(object.hostings, &Views::ShownHosting::isByApproval),
                         .isRead = isRead});
    }
  }
  return objects;
}

void WorkspaceHost::ListApp(const Crypto::Hash256& _app, const Crypto::Hash256& _task, bool _isNew) noexcept
{
  m_shelf.OnWritten(_app); // the store tells nobody of what the runtime itself wrote
  if (_isNew)
  {
    WriteToTask(_task,
                [&_app](WorkspaceCore::Edit& _edit)
                {
                  WorkspaceCore::AddOwnedObject(_edit, _app);
                  WorkspaceCore::AddApp(_edit, _app);
                  return true;
                });
  }
}

// ── What there is ──

void WorkspaceHost::AskDesk(Encoding::OwnerDesk _desk, std::vector<std::uint8_t> _body,
                            std::function<void(const Encoding::OwnerAnswer&)> _then) noexcept
{
  const auto request = Encoding::WriteOwnerRequest({.desk = _desk, .body = std::move(_body)});
  m_calls.AskBroker(Encoding::OwnerAsks{.request = request.value_or(std::vector<std::uint8_t>{})},
                    [then = std::move(_then)](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer) { then(OwnerAnswerOf(_answer)); });
}

void WorkspaceHost::AskIdentity(const Encoding::IdentityRequest& _request, OnIdentity _then) noexcept
{
  AskDesk(Encoding::OwnerDesk::Identity, Encoding::WriteIdentityRequest(_request).value_or(std::vector<std::uint8_t>{}),
          [then = std::move(_then)](const Encoding::OwnerAnswer& _answer)
          {
            const auto result = Encoding::ReadIdentityResult(_answer.body);
            then(_answer, _answer.outcome == PCode::Outcome::Done && result ? &*result : nullptr);
          });
}

void WorkspaceHost::AskTask(const Encoding::TaskRequest& _request, OnTask _then) noexcept
{
  AskDesk(Encoding::OwnerDesk::Tasks, Encoding::WriteTaskRequest(_request).value_or(std::vector<std::uint8_t>{}),
          [then = std::move(_then)](const Encoding::OwnerAnswer& _answer)
          {
            const auto result = Encoding::ReadTaskAnswer(_answer.body);
            then(_answer, _answer.outcome == PCode::Outcome::Done && result ? &*result : nullptr);
          });
}

void WorkspaceHost::AskBackup(const Encoding::BackupRequest& _request, OnBackup _then) noexcept
{
  AskDesk(Encoding::OwnerDesk::Backup, Encoding::WriteBackupRequest(_request).value_or(std::vector<std::uint8_t>{}),
          [then = std::move(_then)](const Encoding::OwnerAnswer& _answer)
          {
            const auto result = Encoding::ReadBackupResult(_answer.body);
            then(_answer, _answer.outcome == PCode::Outcome::Done && result ? &*result : nullptr);
          });
}

void WorkspaceHost::AskRootKeys(const Encoding::RootKeyRequest& _request, BrokerRootKeys::OnAnswer _then) noexcept
{
  AskDesk(Encoding::OwnerDesk::RootKeys, Encoding::WriteRootKeyRequest(_request).value_or(std::vector<std::uint8_t>{}),
          [then = std::move(_then)](const Encoding::OwnerAnswer& _answer)
          {
            const auto result = Encoding::ReadRootKeyResult(_answer.body);
            then(_answer, _answer.outcome == PCode::Outcome::Done && result ? &*result : nullptr);
          });
}

void WorkspaceHost::AskPairing(const Encoding::PairingRequest& _request, MachineDesk::OnPairing _then) noexcept
{
  AskDesk(Encoding::OwnerDesk::Pairing, Encoding::WritePairingRequest(_request).value_or(std::vector<std::uint8_t>{}),
          [then = std::move(_then)](const Encoding::OwnerAnswer& _answer)
          {
            const auto result = Encoding::ReadPairingResult(_answer.body);
            then(_answer, _answer.outcome == PCode::Outcome::Done && result ? &*result : nullptr);
          });
}

void WorkspaceHost::AskLock(const Encoding::LockRequest& _request, LockSeat::OnLock _then) noexcept
{
  // What a person typed may be in it, so each copy that is made here is wiped once the next is written, and the broker
  // wipes what it reads. What waits to be sent is the call book's and the channel's, and is not wiped (ADR-144).
  Encoding::OwnerRequest owner{.desk = Encoding::OwnerDesk::Lock, .body = {}};
  if (auto body = Encoding::WriteLockRequest(_request))
  {
    owner.body = std::move(*body);
  }
  Encoding::OwnerAsks asks{.request = {}};
  if (auto written = Encoding::WriteOwnerRequest(owner))
  {
    asks.request = std::move(*written);
  }
  Crypto::SecureWipe(owner.body.data(), owner.body.size());
  Encoding::RuntimeToBroker asked{std::move(asks)};
  // A person plugs a security key in, types its PIN into Windows's window and touches it: that takes longer than a call.
  const auto* unlock = std::get_if<Encoding::AskUnlock>(&_request);
  const bool isOfSecurityKey = unlock != nullptr && unlock->kind == Encoding::DeviceLockKind::SecurityKeyAfterPin;
  m_calls.AskBrokerFor(isOfSecurityKey ? SECURITY_KEY_UNLOCK_NANOSECONDS : 0, asked,
                       [then = std::move(_then)](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                       {
                         const Encoding::OwnerAnswer answer = OwnerAnswerOf(_answer);
                         const auto result = Encoding::ReadLockResult(answer.body);
                         then(answer, answer.outcome == PCode::Outcome::Done && result ? &*result : nullptr);
                       });
  if (auto* sent = std::get_if<Encoding::OwnerAsks>(&asked))
  {
    Crypto::SecureWipe(sent->request.data(), sent->request.size());
  }
}

void WorkspaceHost::TellSeat(Encoding::SeatState _seat, LockSeat::OnSeat _then) noexcept
{
  m_calls.AskBroker(Encoding::TellSeat{.seat = _seat},
                    [then = std::move(_then)](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                    {
                      const auto* told = DoneIn<Encoding::SeatTold>(_answer);
                      then(told != nullptr ? std::optional(told->isKept) : std::nullopt);
                    });
}

void WorkspaceHost::AskDevices() noexcept
{
  if (std::exchange(m_isAskingDevices, true))
  {
    m_areDevicesStale = true;
    return;
  }
  m_areDevicesStale = false;
  AskIdentity(Encoding::AskDevices{},
              [this](const Encoding::OwnerAnswer& _answer, const Encoding::IdentityResult* _result)
              {
                m_isAskingDevices = false;
                if (const auto* known = _result != nullptr ? std::get_if<Encoding::DevicesKnown>(_result) : nullptr)
                {
                  m_machine.Forget();
                  m_lock.Forget();
                  m_comingBack.Forget();
                  if (m_hasScreen)
                  {
                    m_recoveryKey.Begin(); // which root keys count may have changed
                  }
                  const bool isOther = m_devices != *known;
                  m_devices = *known;
                  ListOnce();
                  if (isOther)
                  {
                    for (auto& [object, sync] : m_sync)
                    {
                      sync.isStale = true;
                    }
                    Gather();
                  }
                }
                else if (_answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::NoIdentity))
                {
                  m_machine.Begin();
                }
                else if (_answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked))
                {
                  // Nothing is asked again by the clock: the broker says nothing else until somebody unlocks it here.
                  m_lock.Begin();
                }
                else
                {
                  m_retryAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
                }
                if (m_areDevicesStale)
                {
                  AskDevices();
                }
              });
}

void WorkspaceHost::AskHowBackupStandsAfter(std::uint64_t _nanoseconds) noexcept
{
  if (!m_hasScreen || m_machine.Shown())
  {
    m_backupAtNanoseconds = 0;
    return;
  }
  const std::uint64_t at = m_calls.Now().monotonicNanoseconds + _nanoseconds;
  m_backupAtNanoseconds = m_backupAtNanoseconds == 0 ? at : std::min(at, m_backupAtNanoseconds);
}

void WorkspaceHost::AskHowBackupStands() noexcept
{
  m_backupAtNanoseconds = 0;
  if (m_machine.Shown() || std::exchange(m_isAskingBackup, true))
  {
    return;
  }
  AskBackup(Encoding::AskBackupState{},
            [this](const Encoding::OwnerAnswer& /*answer*/, const Encoding::BackupResult* _result)
            {
              m_isAskingBackup = false;
              const auto* state = _result != nullptr ? std::get_if<Encoding::BackupState>(_result) : nullptr;
              if (state == nullptr)
              {
                AskHowBackupStandsAfter(RETRY_NANOSECONDS);
                return;
              }
              AskHowBackupStandsAfter(state->standing == Encoding::BackupStanding::Running ? BACKUP_RUNNING_NANOSECONDS
                                                                                           : BACKUP_RESTING_NANOSECONDS);
              if (m_backup != *state)
              {
                m_backup = *state;
                Gather();
              }
            });
}

bool WorkspaceHost::IsReadHere() const noexcept
{
  const Encoding::KnownDevice* const self = ThisDevice();
  return m_hasScreen || (self != nullptr && self->role != Encoding::DeviceRole::Node);
}

void WorkspaceHost::ListOnce() noexcept
{
  if (!m_isListed && !m_isListing && IsReadHere())
  {
    List();
  }
}

void WorkspaceHost::AskHowRestoreStands() noexcept
{
  m_restoreAtNanoseconds = 0;
  if (m_machine.Shown() || std::exchange(m_isAskingRestore, true))
  {
    return;
  }
  AskBackup(Encoding::AskRecoveryState{},
            [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
            {
              m_isAskingRestore = false;
              const auto* state = _result != nullptr ? std::get_if<Encoding::RecoveryState>(_result) : nullptr;
              if (state == nullptr)
              {
                // A device that no person sits at, or one that is no home device, has no such desk.
                m_restoreAtNanoseconds =
                  _answer.outcome == PCode::Outcome::Rejected ? 0 : m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
                return;
              }
              if (state->isReadOnly)
              {
                m_restoreAtNanoseconds = m_calls.Now().monotonicNanoseconds + BACKUP_RUNNING_NANOSECONDS;
              }
              const auto restore = state->stage == Encoding::RecoveryStage::None ? std::nullopt : std::optional(*state);
              if (m_restore != restore)
              {
                m_restore = restore;
                Gather();
              }
            });
}

void WorkspaceHost::GoOnIntroducing() noexcept
{
  using Encoding::NodeAskStage;
  using Encoding::NodeConfirmation;
  m_introduceAtNanoseconds = 0;
  if (m_isIntroducing || !m_introduction)
  {
    return;
  }
  m_isIntroducing = true;
  const auto goOnLater = [this] { m_introduceAtNanoseconds = m_calls.Now().monotonicNanoseconds + INTRODUCING_NANOSECONDS; };
  // What is under way when another one is begun is about the one before.
  const auto isStillThis = [this, count = m_introductionCount]
  {
    m_isIntroducing = false;
    if (count == m_introductionCount)
    {
      return true;
    }
    GoOnIntroducing();
    return false;
  };
  if (m_confirmation)
  {
    // Once a number was typed, only the same question says what became of it (Encoding/BackupDesk.h).
    AskBackup(
      Encoding::AskConfirmNode{.confirmation = *m_confirmation},
      [this, goOnLater, isStillThis, asked = *m_confirmation](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
      {
        if (!isStillThis())
        {
          return;
        }
        const auto* confirmed = _result != nullptr ? std::get_if<Encoding::NodeConfirmed>(_result) : nullptr;
        if (confirmed == nullptr && _answer.outcome != PCode::Outcome::Rejected)
        {
          m_introduction->isWaiting = m_introduction->isWaiting || _answer.outcome == PCode::Outcome::Busy;
          goOnLater();
          Gather();
          return;
        }
        if (m_confirmation == asked)
        {
          m_confirmation.reset();
        }
        if (confirmed == nullptr)
        {
          SayRefused(_answer.outcome, _answer.detail);
          m_introduction->standing = {.stage = NodeAskStage::Ended};
          m_introduction->isWaiting = false;
        }
        else if (confirmed->verdict == NodeConfirmation::Added)
        {
          m_introduction.reset();
          m_view.OpenNumbers();
          m_view.Say("The storage node was added. Write these down.", false);
          AskHowBackupStands();
        }
        else if (confirmed->verdict == NodeConfirmation::Wrong)
        {
          m_view.Say("That is not the number the node shows. Look again.", true);
          m_isDirty = true;
          goOnLater();
        }
        else
        {
          m_introduction->standing = {.stage = NodeAskStage::Ended};
          m_introduction->isWaiting = false;
          AskHowBackupStands(); // the answer that it was added may be the one that was lost
        }
        Gather();
      });
    return;
  }
  AskBackup(m_introduction->asked,
            [this, goOnLater, isStillThis](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
            {
              if (!isStillThis())
              {
                return;
              }
              const auto* asked = _result != nullptr ? std::get_if<Encoding::NodeAsked>(_result) : nullptr;
              if (asked == nullptr)
              {
                m_introduction.reset();
                SayRefused(_answer.outcome, _answer.detail);
              }
              else
              {
                m_introduction->standing = *asked;
                if (asked->stage == NodeAskStage::Asking || asked->stage == NodeAskStage::CodeShown)
                {
                  goOnLater();
                }
              }
              Gather();
              if (m_confirmation)
              {
                GoOnIntroducing();
              }
            });
}

void WorkspaceHost::List() noexcept
{
  if (std::exchange(m_isListing, true))
  {
    m_hasUnlisted = true;
    return;
  }
  m_hasUnlisted = false;
  ListAfter(WorkspaceCore::WORKSPACE_OBJECT_TYPE, std::nullopt);
}

void WorkspaceHost::ListAfter(std::uint32_t _objectType, const std::optional<Crypto::Hash256>& _after) noexcept
{
  m_calls.AskStore(Encoding::ListObjects{.objectType = _objectType, .after = _after},
                   [this, _objectType](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     const auto* listed = DoneIn<Encoding::ObjectsListed>(_answer);
                     if (listed == nullptr)
                     {
                       m_isListing = false;
                       m_retryAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
                       return;
                     }
                     const bool isWorkspace = _objectType == WorkspaceCore::WORKSPACE_OBJECT_TYPE;
                     std::set<Crypto::Hash256>& found = isWorkspace ? m_candidates : m_foundTasks;
                     for (const Crypto::Hash256& object : listed->objects)
                     {
                       if (found.size() < SHOWN_OBJECTS_MAX && found.insert(object).second && !m_reader.IsOpen(object))
                       {
                         m_reader.Open(object, isWorkspace ? ReadContent::Yes : ReadContent::No);
                       }
                     }
                     if (!listed->isLast && !listed->objects.empty())
                     {
                       ListAfter(_objectType, Crypto::Hash256(listed->objects.back()));
                       return;
                     }
                     if (isWorkspace)
                     {
                       ListAfter(Encoding::TASK_OBJECT_TYPE, std::nullopt);
                       return;
                     }
                     m_isListing = false;
                     m_isListed = true;
                     Gather();
                     if (m_hasUnlisted)
                     {
                       List();
                     }
                   });
}

void WorkspaceHost::AskWhatRests() noexcept
{
  if (!m_hasScreen)
  {
    return; // it changes nothing but what is shown
  }
  AskTask(Encoding::AskWhatRestsOn{},
          [this](const Encoding::OwnerAnswer& /*answer*/, const Encoding::TaskAnswer* _result)
          {
            if (const auto* resting = _result != nullptr ? std::get_if<Encoding::WhatRestsOn>(_result) : nullptr)
            {
              m_waiting = Views::WhatStopsOf(*resting);
              Gather();
            }
          });
  if (!m_lookedAtKey)
  {
    return;
  }
  AskTask(Encoding::AskWhatRestsOn{.rootKey = m_lookedAtKey},
          [this, key = *m_lookedAtKey](const Encoding::OwnerAnswer& /*answer*/, const Encoding::TaskAnswer* _result)
          {
            if (const auto* resting = _result != nullptr ? std::get_if<Encoding::WhatRestsOn>(_result) : nullptr;
                resting != nullptr && m_lookedAtKey == key)
            {
              m_resting = Views::ShownResting{.rootKey = key, .stops = Views::WhatStopsOf(*resting)};
              Gather();
            }
          });
}

void WorkspaceHost::AskAboutTasks() noexcept
{
  if (m_askedTasks.empty())
  {
    return;
  }
  if (std::exchange(m_isAskingTasks, true))
  {
    m_areTasksStale = true;
    return;
  }
  m_areTasksStale = false;
  AskWhatRests();
  AskTask(Encoding::AskTasks{.tasks = m_askedTasks},
          [this](const Encoding::OwnerAnswer& /*answer*/, const Encoding::TaskAnswer* _result)
          {
            m_isAskingTasks = false;
            if (const auto* known = _result != nullptr ? std::get_if<Encoding::TasksKnown>(_result) : nullptr)
            {
              m_tasks.clear();
              for (const Encoding::KnownTask& task : known->tasks)
              {
                m_tasks.emplace(task.task, task);
              }
              m_hostings = known->hostings;
              Gather();
            }
            else
            {
              m_retryAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
            }
            if (m_areTasksStale)
            {
              AskAboutTasks();
            }
          });
}

void WorkspaceHost::AskSyncAgain(const Crypto::Hash256& _object) noexcept
{
  if (const auto sync = m_sync.find(_object); sync != m_sync.end())
  {
    sync->second.isStale = true;
    AskSyncOf(_object);
  }
}

void WorkspaceHost::AskSyncOf(const Crypto::Hash256& _object) noexcept
{
  if (!m_hasScreen)
  {
    return; // it is only ever shown
  }
  SyncFacts& sync = m_sync[_object];
  const ReadObjectState* state = m_reader.StateOf(_object);
  if (sync.isAsked || !sync.isStale || !m_devices || state == nullptr || !state->creation)
  {
    return;
  }
  // Every home device is to have it. What a cache or a node lacks is as it should be.
  std::vector<Crypto::Hash256> devices;
  for (const Encoding::KnownDevice& device : m_devices->devices)
  {
    if (device.role == Encoding::DeviceRole::Home && !device.isRemoved && !device.isSuspended && !device.isThisDevice)
    {
      devices.push_back(device.device);
    }
  }
  sync.isStale = false;
  sync.devices = devices;
  sync.reads.clear();
  if (devices.empty())
  {
    return;
  }
  sync.isAsked = true;
  m_calls.AskStore(Encoding::ReadSyncState{.object = _object, .devices = std::move(devices)},
                   [this, _object](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     const auto found = m_sync.find(_object);
                     if (found == m_sync.end())
                     {
                       return;
                     }
                     found->second.isAsked = false;
                     if (const auto* read = DoneIn<Encoding::SyncStateRead>(_answer);
                         read != nullptr && read->missingCounts.size() == found->second.devices.size())
                     {
                       found->second.reads = {*read};
                       Gather();
                     }
                     else
                     {
                       found->second.isStale = true;
                       m_retryAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
                       return;
                     }
                     AskSyncOf(_object);
                   });
}

void WorkspaceHost::OnObject(const Crypto::Hash256& _object) noexcept
{
  m_sync[_object].isStale = true;
  Gather();
}

bool WorkspaceHost::IsOfYourHands(const Crypto::Hash256& _device) const noexcept
{
  return m_devices && std::ranges::any_of(m_devices->devices, [&_device](const Encoding::KnownDevice& _known)
                                          { return _known.device == _device && _known.role != Encoding::DeviceRole::Node; });
}

const Encoding::KnownDevice* WorkspaceHost::ThisDevice() const noexcept
{
  if (!m_devices)
  {
    return nullptr;
  }
  const auto self = std::ranges::find(m_devices->devices, true, &Encoding::KnownDevice::isThisDevice);
  return self == m_devices->devices.end() ? nullptr : &*self;
}

bool WorkspaceHost::IsMadeByYourHands(const Crypto::Hash256& _object) const noexcept
{
  const ReadObjectState* const state = m_reader.StateOf(_object);
  return state != nullptr && state->creation && state->creationVerdict == Encoding::ChangeVerdict::Admitted &&
         IsOfYourHands(state->createdBy);
}

KnowledgeState WorkspaceHost::StateOf(const Crypto::Hash256& _object) const noexcept
{
  const ReadObjectState* const state = m_reader.StateOf(_object);
  if (state == nullptr || !state->isRead)
  {
    return KnowledgeState::NotReadYet;
  }
  // What waits for a change that was not read is not in the document either.
  const WorkspaceCore::MergeDocument* const document = m_reader.DocumentOf(_object);
  const bool isWhole = document != nullptr && document->WaitingCount() == 0 && state->unreadableCount == 0 && state->missingCount == 0;
  return isWhole ? KnowledgeState::Read : KnowledgeState::NotWhole;
}

std::vector<Crypto::Hash256> WorkspaceHost::Workspaces() const noexcept
{
  struct Candidate
  {
    bool isMadeWhereNobodySits = false;
    Crypto::Hash256 object{};
    auto operator<=>(const Candidate&) const = default;
  };
  std::vector<Candidate> found;
  for (const Crypto::Hash256& object : m_candidates)
  {
    const ReadObjectState* state = m_reader.StateOf(object);
    // Whoever made it is judged first, by the broker. The order of names is the maker's to choose.
    if (state == nullptr || m_reader.DocumentOf(object) == nullptr || state->creationVerdict != Encoding::ChangeVerdict::Admitted ||
        !m_devices)
    {
      continue;
    }
    if (!IsOfYourHands(state->createdBy))
    {
      continue;
    }
    const auto maker = std::ranges::find(m_devices->devices, state->createdBy, &Encoding::KnownDevice::device);
    // One that a removed device made is still read, and nothing new goes there while there is another.
    found.push_back({.isMadeWhereNobodySits = !maker->isInteractive || maker->isRemoved || maker->isSuspended, .object = object});
  }
  std::ranges::sort(found);
  std::vector<Crypto::Hash256> workspaces;
  std::ranges::transform(found, std::back_inserter(workspaces), &Candidate::object);
  return workspaces;
}

std::vector<Crypto::Hash256> WorkspaceHost::BodiesOf(const Crypto::Hash256& _task) const noexcept
{
  std::vector<Crypto::Hash256> bodies;
  for (const Crypto::Hash256& workspace : Workspaces())
  {
    for (const WorkspaceCore::ListedTask& listed : WorkspaceCore::TasksIn(*m_reader.DocumentOf(workspace)))
    {
      if (listed.task == _task)
      {
        std::ranges::copy_if(listed.bodies, std::back_inserter(bodies),
                             [&bodies](const auto& _body) { return !std::ranges::contains(bodies, _body); });
      }
    }
  }
  return bodies;
}

std::vector<TaskToPin> WorkspaceHost::ToPin(const Views::ShownWorkspace& _shown,
                                            const std::map<Crypto::Hash256, std::vector<Crypto::Hash256>>& _bodies) const noexcept
{
  const std::vector<Crypto::Hash256> workspaces = Workspaces();
  if (workspaces.empty())
  {
    return {};
  }
  // The workspace goes first: without it no task is found. With it something is stated also when every task is finished.
  // The description of your machines goes with it: where work runs is decided from it, also while the devices are apart.
  std::vector<TaskToPin> pinned{{.task = workspaces.front(), .objects = {workspaces.begin(), workspaces.end()}}};
  if (const auto machines = MachinesObject(workspaces))
  {
    pinned.front().objects.insert(*machines);
  }
  for (const Views::ShownTask& task : _shown.tasks)
  {
    if (task.isFinished)
    {
      continue;
    }
    TaskToPin one{.task = task.task, .objects = {task.task}};
    if (const auto bodies = _bodies.find(task.task); bodies != _bodies.end())
    {
      one.objects.insert(bodies->second.begin(), bodies->second.end());
    }
    for (const Views::ShownObject& object : task.objects)
    {
      one.objects.insert(object.object);
    }
    one.objects.insert(task.apps.begin(), task.apps.end());
    pinned.push_back(std::move(one));
  }
  return pinned;
}

void WorkspaceHost::AddOfflineState(Views::ShownTask& _task, const std::vector<Crypto::Hash256>& _bodies) const noexcept
{
  const Encoding::OfflineStateRead* read = _task.isFinished ? nullptr : m_pinning.StateOf(_task.task);
  if (read == nullptr)
  {
    return;
  }
  // The store knows of the objects that were named to it. What a body names that can't be read here, nobody does.
  const bool isAllNamed = std::ranges::all_of(_bodies,
                                              [this](const Crypto::Hash256& _body)
                                              {
                                                const ReadObjectState* state = m_reader.StateOf(_body);
                                                return state != nullptr && state->isRead && state->creation &&
                                                       state->unreadableCount == 0 && state->missingCount == 0;
                                              });
  if (read->state == Encoding::OfflineState::Ready && isAllNamed)
  {
    _task.states.push_back({.kind = StateKind::ReadyOffline});
    return;
  }
  _task.states.push_back({.kind = StateKind::NotReadyOffline, .count = read->neededCount - std::min(read->neededCount, read->readyCount)});
}

void WorkspaceHost::AddStates(const Crypto::Hash256& _object, std::vector<ShownState>& _outStates) noexcept
{
  const auto add = [&_outStates](const ShownState& _state)
  {
    if (!std::ranges::contains(_outStates, _state))
    {
      _outStates.push_back(_state);
    }
  };
  if (const auto kept = m_keptCounts.find(_object); kept != m_keptCounts.end())
  {
    if (kept->second.pending != 0)
    {
      ShownState pending{.kind = StateKind::Pending, .count = kept->second.pending};
      if (m_devices)
      {
        const auto self = std::ranges::find(m_devices->devices, true, &Encoding::KnownDevice::isThisDevice);
        pending.device = self != m_devices->devices.end() ? self->device : Crypto::Hash256{};
      }
      add(pending);
    }
    if (kept->second.needsChecking != 0)
    {
      add({.kind = StateKind::NeedsChecking, .count = kept->second.needsChecking});
    }
  }
  const ReadObjectState* state = m_reader.StateOf(_object);
  if (state == nullptr || !state->isRead)
  {
    return; // it is being read, which is no state of its own
  }
  if (!state->creation || state->missingCount != 0)
  {
    add({.kind = StateKind::NotAvailableOffline, .count = state->missingCount});
  }
  if (!state->creation)
  {
    return;
  }
  if (state->heldCount != 0)
  {
    add({.kind = StateKind::HeldForReview, .count = state->heldCount});
  }
  if (state->unreadableCount != 0)
  {
    add({.kind = StateKind::Unreadable, .count = state->unreadableCount});
  }
  if (const auto sync = m_sync.find(_object); sync != m_sync.end() && !sync->second.reads.empty())
  {
    const std::vector<std::uint64_t>& missing = sync->second.reads.front().missingCounts;
    for (std::size_t index = 0; index < missing.size(); ++index)
    {
      if (missing[index] != 0)
      {
        add({.kind = StateKind::NotYetSynced, .count = missing[index], .device = sync->second.devices[index]});
      }
    }
  }
}

Views::ShownObject WorkspaceHost::ObjectAsShown(const Crypto::Hash256& _object) noexcept
{
  Views::ShownObject shown;
  shown.object = _object;
  if (const ReadObjectState* state = m_reader.StateOf(_object); state != nullptr && state->creation)
  {
    shown.objectType = state->creation->objectType;
    shown.isActive = state->creation->binding.has_value();
    shown.hasOnePlace = !std::holds_alternative<Encoding::MergeMode>(state->creation->mode);
  }
  for (const Encoding::KnownHosting& hosting : m_hostings)
  {
    if (hosting.object == _object)
    {
      Views::AddHosting(
        shown, {.host = hosting.host, .expiresAtNanoseconds = hosting.expiresAtNanoseconds, .isByApproval = hosting.approval.has_value()});
    }
  }
  AddStates(_object, shown.states);
  return shown;
}

void WorkspaceHost::AddPlacement(Views::ShownObject& _outObject, std::span<const Crypto::Hash256> _workspaces) const noexcept
{
  if (!_outObject.isActive)
  {
    return;
  }
  std::set<Crypto::Hash256> preferred;
  for (const Crypto::Hash256& workspace : _workspaces)
  {
    const auto chosen = WorkspaceCore::MachinesChosenFor(*m_reader.DocumentOf(workspace), _outObject.object);
    preferred.insert(chosen.begin(), chosen.end());
  }
  _outObject.preferred.assign(preferred.begin(), preferred.end());
  if (const auto found = m_placements.find(_outObject.object); found != m_placements.end())
  {
    _outObject.placement = found->second;
  }
}

Views::ShownDescription WorkspaceHost::DescriptionOf(const Crypto::Hash256& _device,
                                                     std::span<const Crypto::Hash256> _workspaces) const noexcept
{
  const Encoding::KnownDevice* const self = ThisDevice();
  const auto machines = MachinesObject(_workspaces);
  if (self == nullptr || !machines)
  {
    return {};
  }
  const ReadObjectState* const state = m_reader.StateOf(*machines);
  // The workspace could name anything, and what someone else's object says of your machines is nothing to go by.
  if (state == nullptr || !state->creation || state->creation->objectType != WorkspaceCore::MACHINES_OBJECT_TYPE ||
      !IsMadeByYourHands(*machines) || StateOf(*machines) != KnowledgeState::Read)
  {
    return {};
  }
  const WorkspaceCore::MergeDocument& description = *m_reader.DocumentOf(*machines);
  return {.written = WorkspaceCore::WrittenOf(description, _device),
          .latencyMicroseconds = WorkspaceCore::MeasurementsOf(description, self->device, _device).latencyMicroseconds};
}

void WorkspaceHost::OnPlacements(const std::function<const PlacementExplained*(const Crypto::Hash256&)>& _of) noexcept
{
  if (!m_hasScreen)
  {
    return;
  }
  std::map<Crypto::Hash256, Views::ShownPlacement> placements;
  for (const Views::ShownTask& task : m_shown.tasks)
  {
    for (const Views::ShownObject& object : task.objects)
    {
      if (const PlacementExplained* const explained = object.isActive ? _of(object.object) : nullptr)
      {
        placements.try_emplace(object.object, Views::ShownPlacement{.ranked = explained->ranked,
                                                                    .isDescriptionWhole = explained->machines != KnowledgeState::NotWhole,
                                                                    .areNeedsKnown = explained->areNeedsKnown});
      }
    }
  }
  if (placements != m_placements)
  {
    m_placements = std::move(placements);
    Gather();
  }
}

void WorkspaceHost::Gather() noexcept
{
  AskWhichKeysWhereTheyChanged();
  Views::ShownWorkspace shown;
  shown.machine = m_machine.Shown();
  shown.lock = m_lock.Shown();
  shown.canBeLocked = m_lock.CanBeLocked();
  shown.hasLockOfATest = m_lock.HasLockOfATest();
  if (shown.machine)
  {
    shown.machine->comingBack = m_comingBack.Shown();
  }
  shown.pairing = m_adding.Shown();
  shown.restore = m_restore;
  shown.recoveryKey = m_recoveryKey.Shown();
  if (m_newRootKey)
  {
    const auto made = Encoding::NameOf(*m_newRootKey);
    shown.newRootKey = made ? std::optional(*made) : std::nullopt;
  }
  shown.keyStep = m_keys.Shown();
  shown.isNewKeyUnsure = m_keys.IsUnsure();
  shown.resting = m_resting;
  shown.rootKeySwitch = m_switching.Shown();
  shown.waiting = m_waiting;
  const Views::WhatStops& waiting = m_waiting;
  shown.package = m_shown.package;
  shown.packageTrouble = m_shown.packageTrouble;
  shown.apps = m_shelf.Shown();
  shown.interfaces = InterfacesInWords();
  std::set<Crypto::Hash256> allApps;
  std::set<Crypto::Hash256> used = m_candidates;
  used.insert(m_foundTasks.begin(), m_foundTasks.end());
  std::map<Crypto::Hash256, ReadContent> wanted;
  const std::vector<Crypto::Hash256> workspaces = Workspaces();

  std::map<std::string, std::set<Crypto::Hash256>> names;
  std::map<Crypto::Hash256, std::vector<Crypto::Hash256>> tasks;
  for (const Crypto::Hash256& workspace : workspaces)
  {
    const WorkspaceCore::MergeDocument& document = *m_reader.DocumentOf(workspace);
    for (WorkspaceCore::NamedTargets& named : WorkspaceCore::NamesIn(document))
    {
      names[std::move(named.name)].insert(named.targets.begin(), named.targets.end());
    }
    for (const WorkspaceCore::ListedTask& listed : WorkspaceCore::TasksIn(document))
    {
      auto& bodies = tasks[listed.task];
      bodies.insert(bodies.end(), listed.bodies.begin(), listed.bodies.end());
    }
    AddStates(workspace, shown.states);
    for (const WorkspaceCore::WrittenDown& thing : WorkspaceCore::WrittenDownIn(document))
    {
      if (!std::ranges::contains(shown.writtenDown, thing))
      {
        shown.writtenDown.push_back(thing);
      }
    }
    for (const Encoding::RankingWeights& weights : WorkspaceCore::WeightsWritten(document))
    {
      if (!std::ranges::contains(shown.weights, weights))
      {
        shown.weights.push_back(weights);
      }
    }
  }
  for (const auto& [name, targets] : names)
  {
    shown.names.push_back({.name = name, .targets = {targets.begin(), targets.end()}});
  }

  for (const Crypto::Hash256& task : m_foundTasks)
  {
    const ReadObjectState* state = m_reader.StateOf(task);
    if (state != nullptr && state->creation && state->creationVerdict == Encoding::ChangeVerdict::Admitted &&
        IsOfYourHands(state->createdBy))
    {
      tasks.try_emplace(task);
    }
  }
  const auto addAll = [](auto& _set, const auto& _some) { _set.insert(_some.begin(), _some.end()); };
  std::vector<Crypto::Hash256> askedTasks;
  for (const auto& [task, bodies] : tasks)
  {
    if (askedTasks.size() == Encoding::ASKED_TASKS_MAX)
    {
      break;
    }
    askedTasks.push_back(task);
    wanted.emplace(task, ReadContent::No);
    Views::ShownTask one;
    one.task = task;
    if (const ReadObjectState* state = m_reader.StateOf(task); state != nullptr && state->creation)
    {
      if (const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&state->creation->mode))
      {
        one.decidedBy = decided->device;
      }
    }
    if (const auto known = m_tasks.find(task); known != m_tasks.end())
    {
      one.isSensitive = known->second.isSensitive;
      one.isDecidedHere = known->second.isDecidedHere;
    }
    AddStates(task, one.states);
    std::set<std::string> goals;
    std::set<Crypto::Hash256> objects;
    std::map<Crypto::Hash256, Crypto::Hash256> references;
    std::set<Crypto::Hash256> apps;
    std::size_t finished = 0;
    for (const Crypto::Hash256& body : bodies)
    {
      wanted.insert_or_assign(body, ReadContent::Yes);
      AddStates(body, one.states);
      const WorkspaceCore::MergeDocument* document = m_reader.DocumentOf(body);
      if (document == nullptr)
      {
        continue;
      }
      addAll(goals, WorkspaceCore::GoalsOf(*document));
      addAll(objects, WorkspaceCore::OwnedObjectsOf(*document));
      addAll(apps, WorkspaceCore::AppsOf(*document));
      for (const WorkspaceCore::Reference& reference : WorkspaceCore::ReferencesOf(*document))
      {
        references.emplace(reference.object, reference.owners.empty() ? Crypto::Hash256{} : reference.owners.front());
      }
      finished += WorkspaceCore::IsFinished(*document) ? 1 : 0;
    }
    one.goals.assign(goals.begin(), goals.end());
    one.isFinished = finished != 0 && finished == bodies.size();
    // What a device may run is shown whether the body lists it or not: the body is only a list for you.
    for (const Encoding::KnownHosting& hosting : m_hostings)
    {
      if (hosting.task == task)
      {
        objects.insert(hosting.object);
      }
    }
    // The same for what a node may run no more, because the root key that approved it was replaced.
    for (const Views::StoppingRun& run : waiting.runs)
    {
      if (run.task == task)
      {
        objects.insert(run.object);
      }
    }
    if (one.isSensitive && std::ranges::contains(waiting.tasks, task))
    {
      one.states.push_back({.kind = StateKind::WaitingForApproval});
    }
    if (const auto amounts = std::ranges::count(waiting.amounts, task, &Views::StoppingAmount::task); amounts != 0)
    {
      one.states.push_back({.kind = StateKind::WaitingForApproval, .count = static_cast<std::uint64_t>(amounts)});
    }
    for (const Crypto::Hash256& object : objects)
    {
      wanted.emplace(object, ReadContent::No);
      one.objects.push_back(ObjectAsShown(object));
    }
    for (const auto& [object, owner] : references)
    {
      if (!objects.contains(object))
      {
        wanted.emplace(object, ReadContent::No);
        one.objects.push_back(ObjectAsShown(object));
        one.objects.back().ownedBy = owner;
      }
    }
    for (const Views::ShownObject& object : one.objects)
    {
      if (object.objectType == Encoding::APP_OBJECT_TYPE)
      {
        apps.insert(object.object); // the task holds it, whether a body lists it as an app or not
      }
    }
    for (const Views::StoppingRun& run : waiting.runs)
    {
      const auto stopped = std::ranges::find(one.objects, run.object, &Views::ShownObject::object);
      if (run.task == task && stopped != one.objects.end() &&
          !std::ranges::contains(stopped->hostings, run.host, &Views::ShownHosting::host))
      {
        stopped->states.push_back({.kind = StateKind::WaitingForApproval, .device = run.host});
      }
    }
    for (Views::ShownObject& object : one.objects)
    {
      AddPlacement(object, workspaces);
    }
    one.apps.assign(apps.begin(), apps.end());
    AddOfflineState(one, bodies);
    one.views = ViewsIn(one);
    for (const Views::ShownView& view : one.views)
    {
      for (const Views::ShownViewNeed& need : view.needs)
      {
        if (!need.fitting.empty())
        {
          m_madeForViews.erase({task, view.app, need.shape.hash});
        }
      }
    }
    allApps.insert(apps.begin(), apps.end());
    shown.tasks.push_back(std::move(one));
  }
  // Open work first, then by its words, which is the same on every device.
  std::ranges::sort(shown.tasks,
                    [](const Views::ShownTask& _first, const Views::ShownTask& _second)
                    {
                      return std::tuple(_first.isFinished, Views::TaskWords(_first), _first.task) <
                             std::tuple(_second.isFinished, Views::TaskWords(_second), _second.task);
                    });

  if (m_devices)
  {
    for (const Encoding::KnownDevice& device : m_devices->devices)
    {
      Views::ShownDevice one{.device = device.device,
                             .role = device.role,
                             .isInteractive = device.isInteractive,
                             .isThisDevice = device.isThisDevice,
                             .isRemoved = device.isRemoved,
                             .isSuspended = device.isSuspended,
                             .description = DescriptionOf(device.device, workspaces),
                             .states = {}};
      if (device.isRemoved)
      {
        one.states.push_back({.kind = StateKind::Removed});
      }
      else if (device.isSuspended)
      {
        one.states.push_back({.kind = StateKind::Suspended});
      }
      if (device.isThisDevice)
      {
        shown.introduction = m_introduction;
      }
      if (const auto restored = m_restore ? Views::RestoreStateOf(m_restore->verdict) : std::nullopt; restored && device.isThisDevice)
      {
        one.states.push_back({.kind = *restored});
      }
      if (device.isThisDevice && device.role == Encoding::DeviceRole::Home && !device.isRemoved && m_backup)
      {
        one.states.push_back({.kind = StateKind::BackupAge, .timeNanoseconds = m_backup->doneAtNanoseconds});
        if (m_backup->standing == Encoding::BackupStanding::Failed)
        {
          one.states.push_back({.kind = StateKind::BackupFailed});
        }
        shown.backup = Views::ShownBackup{.identity = m_backup->identity,
                                          .nodes = {},
                                          .standing = m_backup->standing,
                                          .trouble = m_backup->trouble,
                                          .doneAtNanoseconds = m_backup->doneAtNanoseconds};
        for (const Encoding::NamedNode& node : m_backup->nodes)
        {
          shown.backup->nodes.push_back(
            {.node = Encoding::NameOf(node.keys).value_or(Crypto::Hash256{}), .role = node.role, .address = node.address});
        }
      }
      shown.devices.push_back(std::move(one));
    }
    shown.rootKeys = m_devices->rootKeys;
    if (m_devices->isContested)
    {
      shown.identityStates.push_back({.kind = StateKind::Contested});
    }
  }
  const bool isEveryBodyRead = std::ranges::all_of(wanted,
                                                   [this](const auto& _wanted)
                                                   {
                                                     const ReadObjectState* state = m_reader.StateOf(_wanted.first);
                                                     return _wanted.second == ReadContent::No || (state != nullptr && state->isRead);
                                                   });
  const bool isEveryCandidateRead = std::ranges::all_of(m_candidates,
                                                        [this](const auto& _object)
                                                        {
                                                          const ReadObjectState* state = m_reader.StateOf(_object);
                                                          return state != nullptr && state->isRead;
                                                        });
  if (const auto machines = MachinesObject(workspaces))
  {
    wanted.insert_or_assign(*machines, ReadContent::Yes);
  }
  shown.isLoaded = m_shown.isLoaded || (m_isListed && m_devices && isEveryCandidateRead && isEveryBodyRead);
  if (shown.isLoaded)
  {
    m_pinning.OnTasks(ToPin(shown, tasks));
  }
  if (shown != m_shown)
  {
    m_shown = std::move(shown);
    m_isDirty = true;
  }

  // What was just named is opened now that everything above is done with the documents: opening may come back here.
  for (const auto& [object, content] : wanted)
  {
    used.insert(object);
  }
  m_shelf.OnApps(allApps);
  if (askedTasks != m_askedTasks)
  {
    m_askedTasks = std::move(askedTasks);
    AskAboutTasks();
  }
  m_reader.KeepOnly(used);
  std::erase_if(m_sync, [&used](const auto& _sync) { return !used.contains(_sync.first); });
  std::size_t opened = 0;
  for (const auto& [object, content] : wanted)
  {
    if (++opened <= SHOWN_OBJECTS_MAX && !m_reader.IsOpen(object))
    {
      m_reader.Open(object, content);
    }
  }
  for (const Crypto::Hash256& object : used)
  {
    if (m_reader.IsOpen(object))
    {
      AskSyncOf(object);
    }
  }
  GatherPlacement(workspaces);
  WriteLatencies();
}

// ── Where work runs ──

std::optional<Crypto::Hash256> WorkspaceHost::MachinesObject(std::span<const Crypto::Hash256> _workspaces) const noexcept
{
  // One that a workspace names, the workspace that is written to first. Where that names none another may.
  for (const Crypto::Hash256& workspace : _workspaces)
  {
    if (const auto machines = WorkspaceCore::MachinesObjectOf(*m_reader.DocumentOf(workspace)))
    {
      return machines;
    }
  }
  return std::nullopt;
}

void WorkspaceHost::GatherPlacement(std::span<const Crypto::Hash256> _workspaces) noexcept
{
  PlacementKnowledge knowledge;
  const Encoding::KnownDevice* const self = ThisDevice();
  if (self != nullptr && m_isListed)
  {
    const auto machines = MachinesObject(_workspaces);
    knowledge.choices = _workspaces.empty() ? KnowledgeState::None : KnowledgeState::Read;
    for (const Crypto::Hash256& candidate : m_candidates)
    {
      // One whose maker does not count is no workspace, however little of it can be read.
      const ReadObjectState* const state = m_reader.StateOf(candidate);
      if (state == nullptr || !state->isRead)
      {
        knowledge.choices = KnowledgeState::NotReadYet;
        break;
      }
      if (IsMadeByYourHands(candidate) && StateOf(candidate) != KnowledgeState::Read)
      {
        knowledge.choices = KnowledgeState::NotWhole;
      }
    }
    if (!machines)
    {
      knowledge.machines = knowledge.choices == KnowledgeState::Read ? KnowledgeState::None : knowledge.choices;
    }
    else
    {
      knowledge.machines = StateOf(*machines);
      const ReadObjectState* const state = m_reader.StateOf(*machines);
      if (knowledge.machines == KnowledgeState::Read &&
          (!IsMadeByYourHands(*machines) || !state->creation || state->creation->objectType != WorkspaceCore::MACHINES_OBJECT_TYPE))
      {
        knowledge.machines = KnowledgeState::None; // the workspace names something else
      }
    }
    if (machines && m_devices && knowledge.machines == KnowledgeState::Read)
    {
      const WorkspaceCore::MergeDocument& description = *m_reader.DocumentOf(*machines);
      for (const Encoding::KnownDevice& device : m_devices->devices)
      {
        if (!device.isRemoved)
        {
          knowledge.measured.emplace(device.device, WorkspaceCore::MeasurementsOf(description, self->device, device.device));
        }
      }
      knowledge.energyHere = knowledge.measured[self->device].energy;
    }
    if (knowledge.choices == KnowledgeState::Read)
    {
      std::vector<const WorkspaceCore::MergeDocument*> documents;
      std::ranges::transform(_workspaces, std::back_inserter(documents),
                             [this](const Crypto::Hash256& _workspace) { return m_reader.DocumentOf(_workspace); });
      AddChoices(documents, knowledge);
    }
  }
  if (knowledge != m_placement)
  {
    m_placement = std::move(knowledge);
    m_isPlacementNew = true;
  }
}

std::optional<PlacementKnowledge> WorkspaceHost::TakePlacementKnowledge() noexcept
{
  return std::exchange(m_isPlacementNew, false) ? std::optional(m_placement) : std::nullopt;
}

void WorkspaceHost::DescribeMachines(WorkspaceCore::Edit _edit, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  WithWorkspace(
    [this, edit = std::move(_edit)](const Crypto::Hash256& _workspace)
    {
      m_descriptions.push_back(edit);
      WriteDescriptions(_workspace);
    });
}

void WorkspaceHost::ChooseMachine(const Crypto::Hash256& _object, const std::optional<Crypto::Hash256>& _machine,
                                  const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  WithWorkspace(
    [this, _object, _machine](const Crypto::Hash256& _workspace)
    {
      WorkspaceCore::Edit choice;
      if (_machine && WorkspaceCore::ChooseMachine(choice, _object, *_machine))
      {
        Write(_workspace, std::move(choice), {});
      }
      // It is the only one from then on, in every workspace there is.
      for (const Crypto::Hash256& workspace : Workspaces())
      {
        if ((workspace != _workspace || !_machine) && !WorkspaceCore::MachinesChosenFor(*m_reader.DocumentOf(workspace), _object).empty())
        {
          WorkspaceCore::Edit edit;
          WorkspaceCore::LeaveToTheRanking(edit, _object);
          Write(workspace, std::move(edit), {});
        }
      }
    });
}

void WorkspaceHost::SetWeights(const std::optional<Encoding::RankingWeights>& _weights, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  WithWorkspace(
    [this, _weights](const Crypto::Hash256& _workspace)
    {
      WorkspaceCore::Edit chosen;
      if (_weights && WorkspaceCore::SetRankingWeights(chosen, std::nullopt, *_weights))
      {
        Write(_workspace, std::move(chosen), {});
      }
      // They are the only ones from then on, in every workspace there is.
      for (const Crypto::Hash256& workspace : Workspaces())
      {
        if ((workspace != _workspace || !_weights) && !WorkspaceCore::WeightsWritten(*m_reader.DocumentOf(workspace)).empty())
        {
          WorkspaceCore::Edit edit;
          WorkspaceCore::LeaveWeightsToTheDefault(edit);
          Write(workspace, std::move(edit), {});
        }
      }
    });
}

void WorkspaceHost::Describe(const Views::DescribeWish& _wish) noexcept
{
  WorkspaceCore::Edit edit;
  const bool isRight = (!_wish.region || WorkspaceCore::SetRegion(edit, _wish.machine, *_wish.region)) &&
                       (!_wish.costMicrocentsPerHour || WorkspaceCore::SetCost(edit, _wish.machine, *_wish.costMicrocentsPerHour)) &&
                       (!_wish.energy || WorkspaceCore::SetEnergy(edit, _wish.machine, *_wish.energy));
  if (!isRight || edit.IsEmpty())
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  DescribeMachines(std::move(edit), m_calls.Now());
}

void WorkspaceHost::OnMeasuredLatencies(const std::map<Crypto::Hash256, std::uint64_t>& _latencies, const Moment& _now) noexcept
{
  m_calls.SetNow(_now);
  for (const auto& [device, latency] : _latencies)
  {
    m_latencies[device] = latency;
  }
  WriteLatencies();
}

void WorkspaceHost::WriteLatencies() noexcept
{
  if (m_placement.machines != KnowledgeState::Read)
  {
    return; // it is tried again with whatever is read next
  }
  const std::uint64_t now = m_calls.Now().monotonicNanoseconds;
  const Crypto::Hash256 self = ThisDevice()->device;
  WorkspaceCore::Edit edit;
  bool isAny = false;
  for (const auto& [device, latency] : m_latencies)
  {
    const auto written = m_placement.measured.find(device);
    if (written == m_placement.measured.end() || !WorkspaceCore::IsLatencyWorthWriting(written->second.latencyMicroseconds, latency) ||
        m_latencyWrittenUntil[device] > now)
    {
      continue;
    }
    // Every version of the object stays, so a line that comes and goes does not write one each time.
    m_latencyWrittenUntil[device] = now + LATENCY_PAUSE_NANOSECONDS;
    isAny = WorkspaceCore::SetLatency(edit, self, device, latency) || isAny;
  }
  if (const auto machines = isAny ? MachinesObject(Workspaces()) : std::nullopt)
  {
    // Nobody asked for it, so nobody hears when it fails. The next one measured is written instead.
    m_reader.Write(*machines, std::move(edit), [](PCode::Outcome /*outcome*/, std::uint32_t /*detail*/) {});
  }
}

// ── What the person wants ──

void WorkspaceHost::SayWrong(std::string _words) noexcept
{
  m_view.Say(std::move(_words), true);
  m_isDirty = true;
}

void WorkspaceHost::SayRefused(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  const bool isReading = m_restore && m_restore->isReadOnly && _detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::ViewNotFresh);
  m_view.Say(isReading ? "This device only reads until it is settled what came back from the backup." : RefusalWords(_outcome, _detail),
             true);
  m_isDirty = true;
}

void WorkspaceHost::Create(const Encoding::CreateObject& _creation, ThenWith _then, Then _otherwise) noexcept
{
  m_calls.AskBroker(
    Encoding::CommitCreation{.creation = _creation, .kept = {}},
    [this, then = std::move(_then), otherwise = std::move(_otherwise)](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
    {
      const auto* created = DoneIn<Encoding::ObjectCreated>(_answer);
      if (created == nullptr || !created->change)
      {
        SayRefused(_answer ? _answer->outcome : PCode::Outcome::TimedOut, _answer ? _answer->detail : 0);
        if (otherwise)
        {
          otherwise();
        }
        return;
      }
      then(created->change->hash);
    });
}

void WorkspaceHost::Write(const Crypto::Hash256& _object, WorkspaceCore::Edit _edit, Then _then) noexcept
{
  m_reader.Write(_object, std::move(_edit),
                 [this, then = std::move(_then)](PCode::Outcome _outcome, std::uint32_t _detail)
                 {
                   if (_outcome != PCode::Outcome::Done)
                   {
                     SayRefused(_outcome, _detail);
                   }
                   else if (then)
                   {
                     then();
                   }
                 });
}

void WorkspaceHost::WithWorkspace(ThenWith _then) noexcept
{
  if (const auto workspaces = Workspaces(); !workspaces.empty())
  {
    _then(workspaces.front());
    return;
  }
  if (!m_isListed || !m_shown.isLoaded)
  {
    // There may be one that has not been read, and a second would be made beside it.
    m_view.Say("Your workspace is still being read. Try again in a moment.", true);
    m_isDirty = true;
    return;
  }
  Create({.mode = Encoding::MergeMode{},
          .objectType = WorkspaceCore::WORKSPACE_OBJECT_TYPE,
          .owningTask = std::nullopt,
          .binding = std::nullopt},
         [this, then = std::move(_then)](const Crypto::Hash256& _workspace)
         {
           m_candidates.insert(_workspace);
           m_reader.Open(_workspace, ReadContent::Yes);
           then(_workspace);
           WriteDescriptions(_workspace);
         });
}

void WorkspaceHost::WriteDescriptions(const Crypto::Hash256& _workspace) noexcept
{
  const auto named = MachinesObject(Workspaces());
  if (const auto machines = named ? named : m_madeMachines)
  {
    for (WorkspaceCore::Edit& edit : std::exchange(m_descriptions, {}))
    {
      Write(*machines, std::move(edit), {});
    }
    return;
  }
  if (std::exchange(m_isMakingMachines, true))
  {
    return; // a second one made beside it would hold what the first does not
  }
  Create(
    {.mode = Encoding::MergeMode{}, .objectType = WorkspaceCore::MACHINES_OBJECT_TYPE, .owningTask = std::nullopt, .binding = std::nullopt},
    [this, _workspace](const Crypto::Hash256& _machines)
    {
      m_isMakingMachines = false;
      m_madeMachines = _machines;
      WriteDescriptions(_workspace);
      WorkspaceCore::Edit listing;
      static_cast<void>(WorkspaceCore::SetMachinesObject(listing, _machines));
      Write(_workspace, std::move(listing), {});
    },
    [this]
    {
      m_isMakingMachines = false;
      m_descriptions.clear(); // it was said that they were refused
    });
}

void WorkspaceHost::CreateTask(const std::string& _goal) noexcept
{
  WorkspaceCore::Edit edit;
  const auto self = m_devices ? std::ranges::find(m_devices->devices, true, &Encoding::KnownDevice::isThisDevice)
                              : std::vector<Encoding::KnownDevice>::const_iterator{};
  if (!m_devices || self == m_devices->devices.end() || !WorkspaceCore::SetGoal(edit, _goal))
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  // The workspace first, so that one which can't be made leaves nothing behind.
  WithWorkspace(
    [this, device = self->device, edit](const Crypto::Hash256& /*workspace*/)
    {
      Create({.mode = Encoding::DecidedByOneDevice{.device = device},
              .objectType = Encoding::TASK_OBJECT_TYPE,
              .owningTask = std::nullopt,
              .binding = std::nullopt},
             [this, edit](const Crypto::Hash256& _task)
             {
               CreateBody(_task, edit,
                          [this, _task]
                          {
                            m_view.OpenTask(_task);
                            m_isDirty = true;
                          });
             });
    });
}

void WorkspaceHost::CreateBody(const Crypto::Hash256& _task, WorkspaceCore::Edit _edit, Then _then) noexcept
{
  WithWorkspace(
    [this, _task, edit = std::move(_edit), then = std::move(_then)](const Crypto::Hash256& _workspace)
    {
      Create(
        {.mode = Encoding::MergeMode{}, .objectType = WorkspaceCore::TASK_BODY_OBJECT_TYPE, .owningTask = _task, .binding = std::nullopt},
        [this, _task, _workspace, edit, then](const Crypto::Hash256& _body)
        {
          // It is listed once something is in it, so that no device shows a task without its goal.
          Write(_body, edit,
                [this, _task, _workspace, _body, then]
                {
                  WorkspaceCore::Edit listing;
                  static_cast<void>(WorkspaceCore::ListTask(listing, _task, _body));
                  Write(_workspace, std::move(listing), then);
                });
        });
    });
}

void WorkspaceHost::WriteToTask(const Crypto::Hash256& _task, const std::function<bool(WorkspaceCore::Edit&)>& _write) noexcept
{
  WorkspaceCore::Edit edit;
  if (!_write(edit))
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  const std::vector<Crypto::Hash256> bodies = BodiesOf(_task);
  if (bodies.empty())
  {
    CreateBody(_task, std::move(edit), {});
    return;
  }
  for (const Crypto::Hash256& body : bodies)
  {
    Write(body, edit, {});
  }
}

/// A name leads to the target alone from then on, in every workspace there is; without a target it is gone.
void WorkspaceHost::GiveName(const std::string& _name, const std::optional<Crypto::Hash256>& _target) noexcept
{
  const auto clearElsewhere = [this, _name](const std::optional<Crypto::Hash256>& _but)
  {
    for (const Crypto::Hash256& workspace : Workspaces())
    {
      if (workspace != _but && !WorkspaceCore::TargetsOf(*m_reader.DocumentOf(workspace), _name).empty())
      {
        WorkspaceCore::Edit edit;
        WorkspaceCore::ClearName(edit, _name);
        Write(workspace, std::move(edit), {});
      }
    }
  };
  if (!_target)
  {
    clearElsewhere(std::nullopt);
    return;
  }
  WithWorkspace(
    [this, _name, target = *_target, clearElsewhere](const Crypto::Hash256& _workspace)
    {
      WorkspaceCore::Edit edit;
      if (!WorkspaceCore::SetName(edit, _name, target))
      {
        SayRefused(PCode::Outcome::Rejected, 0);
        return;
      }
      Write(_workspace, std::move(edit), [clearElsewhere, _workspace] { clearElsewhere(_workspace); });
    });
}

void WorkspaceHost::Ask(Views::QuestionText _text, Then _onApproved, bool _isByFallbackKey) noexcept
{
  if (m_question)
  {
    // What a security key took its time for comes when it comes, and the person may be reading another question by then.
    m_view.Say("Something else was asked meanwhile. Nothing was done with the rest: ask for it again.", true);
    m_isDirty = true;
    return;
  }
  std::string note;
  if (_text.isSigned && m_keys.IsStandIn())
  {
    note = "A key in software stands in for your security key here. Whoever runs this program could sign without you.";
  }
  if (_isByFallbackKey && m_fallbackKeys != nullptr && m_fallbackKeys->IsStandIn())
  {
    note += note.empty() ? "" : " ";
    note += "A key in software stands in for your fallback key too.";
  }
  m_question.emplace(OpenQuestion{.view = Views::QuestionView(std::move(_text), std::move(note), ++m_lastQuestion, m_room),
                                  .onApproved = std::move(_onApproved)});
  m_app.LosePresses(); // it is covered now
  m_isDirty = true;
}

const std::vector<Crypto::Hash256>& WorkspaceHost::CountingRootKeys() const noexcept
{
  return m_devices ? m_devices->rootKeys : m_comingBack.RootKeys();
}

void WorkspaceHost::AskWhichKeysWhereTheyChanged() noexcept
{
  // The broker names those of the log's root keys that it can ask, or of those that the storage nodes named to a machine
  // that comes back. So it is asked whenever those are others than at the last question.
  const std::vector<Crypto::Hash256>& counting = CountingRootKeys();
  if (m_areKeysTheBrokers && !counting.empty() && m_keysAskedFor != counting)
  {
    m_keysAskedFor = counting;
    m_brokerKeys.AskWhichKeys();
  }
}

void WorkspaceHost::AskWhichKeysAnew() noexcept
{
  if (m_areKeysTheBrokers)
  {
    m_brokerKeys.AskWhichKeys();
  }
}

std::vector<Crypto::Hash256> WorkspaceHost::UsableRootKeys() const noexcept
{
  std::vector<Crypto::Hash256> keys = m_keys.Keys();
  const std::vector<Crypto::Hash256>& counting = CountingRootKeys();
  std::erase_if(keys, [&counting](const Crypto::Hash256& _key) { return !std::ranges::contains(counting, _key); });
  return keys;
}

std::optional<Crypto::Hash256> WorkspaceHost::RootKeyToSignWith(const std::optional<Crypto::Hash256>& _last) noexcept
{
  if (!m_keys.IsReady())
  {
    return std::nullopt;
  }
  const std::vector<Crypto::Hash256> keys = UsableRootKeys();
  if (keys.empty())
  {
    m_view.Say("None of your root keys can be asked here.", true);
    m_isDirty = true;
    AskWhichKeysAnew(); // the broker may not have answered the last time
    return std::nullopt;
  }
  if (m_signingKey && m_signingKey != _last && std::ranges::contains(keys, *m_signingKey))
  {
    return m_signingKey;
  }
  const auto other = std::ranges::find_if(keys, [&_last](const Crypto::Hash256& _key) { return _key != _last; });
  return other != keys.end() ? *other : keys.front();
}

bool WorkspaceHost::CanTakeLockSecrets(std::string_view _whatWasNotDone) noexcept
{
  // The broker asks a security key for a signature, and nothing asks one yet for the secret of a lock (ADR-146). So it is
  // said before any question, and not after a yes that nothing could follow.
  if (m_areKeysTheBrokers)
  {
    m_view.Say(std::string("This build can’t use a security key for the recovery key’s locks yet. ").append(_whatWasNotDone), true);
    m_isDirty = true;
  }
  return !m_areKeysTheBrokers;
}

bool WorkspaceHost::HasRootKey(const Crypto::Hash256& _rootKey) noexcept
{
  if (!m_keys.IsReady())
  {
    return false;
  }
  if (std::ranges::contains(m_keys.Keys(), _rootKey))
  {
    return true;
  }
  m_view.Say("That root key is not here.", true);
  m_isDirty = true;
  return false;
}

void WorkspaceHost::PrepareEvent(const Encoding::KeyEventWish& _wish, Then _onDone) noexcept
{
  const auto* const replacement = std::get_if<Encoding::ReplaceRootKey>(&_wish);
  const auto rootKey = RootKeyToSignWith(replacement != nullptr ? std::optional(replacement->removedKey) : std::nullopt);
  if (!rootKey)
  {
    return;
  }
  Then again = [this, _wish, _onDone] { PrepareEvent(_wish, _onDone); };
  AskIdentity(
    Encoding::AskPrepare{.rootKey = *rootKey, .wish = _wish},
    [this, key = *rootKey, onDone = std::move(_onDone), again = std::move(again)](const Encoding::OwnerAnswer& _answer,
                                                                                  const Encoding::IdentityResult* _result)
    {
      const auto* prepared = _result != nullptr ? std::get_if<Encoding::EventPrepared>(_result) : nullptr;
      if (prepared == nullptr)
      {
        SayRefused(_answer.outcome, _answer.detail);
        return;
      }
      const auto event = Encoding::ReadKeyEvent(prepared->event);
      const auto* replaced = event ? std::get_if<Encoding::ReplaceRootKey>(&event->body) : nullptr;
      if (replaced == nullptr)
      {
        AskAboutEvent(key, prepared->event, nullptr, onDone, again);
        return;
      }
      // What stops with the key that the event itself names, as it is now.
      AskTask(Encoding::AskWhatRestsOn{.rootKey = replaced->removedKey},
              [this, key, record = prepared->event, onDone, again](const Encoding::OwnerAnswer& _told, const Encoding::TaskAnswer* _what)
              {
                if (const auto* resting = _what != nullptr ? std::get_if<Encoding::WhatRestsOn>(_what) : nullptr)
                {
                  AskAboutEvent(key, record, resting, onDone, again);
                  return;
                }
                SayRefused(_told.outcome, _told.detail);
              });
    });
}

void WorkspaceHost::AskAboutEvent(const Crypto::Hash256& _rootKey, const std::vector<std::uint8_t>& _event,
                                  const Encoding::WhatRestsOn* _resting, Then _onDone, Then _again) noexcept
{
  auto text = Views::TextOfKeyEvent(_event, _rootKey, m_shown, _resting);
  if (!text)
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  const auto onSubmitted =
    [this, onDone = std::move(_onDone)](const Encoding::OwnerAnswer& _answer, const Encoding::IdentityResult* _result)
  {
    const auto* taken = _result != nullptr ? std::get_if<Encoding::EventSubmitted>(_result) : nullptr;
    if (taken == nullptr || !taken->counts)
    {
      SayRefused(_answer.outcome == PCode::Outcome::Done ? PCode::Outcome::Rejected : _answer.outcome, _answer.detail);
      return;
    }
    m_view.Say("Done. Your other devices hear of it as they sync.", false);
    m_isDirty = true;
    if (onDone)
    {
      onDone();
    }
    AskDevices();
  };
  Ask(*std::move(text),
      [this, _rootKey, isReplacement = _resting != nullptr, event = _event, onSubmitted, again = std::move(_again)]
      {
        m_keys.Sign(
          {.rootKey = _rootKey, .kind = SignedKind::KeyEvent, .hasOther = !isReplacement && UsableRootKeys().size() > 1}, event,
          [this, event, onSubmitted](const std::vector<std::uint8_t>& _signatures)
          { AskIdentity(Encoding::AskSubmit{.event = {.record = event, .signatures = _signatures}}, onSubmitted); }, again);
      });
}

void WorkspaceHost::LetRead() noexcept
{
  if (m_comingBack.Permits().empty() || !m_keys.IsReady())
  {
    return;
  }
  if (UsableRootKeys().empty())
  {
    SayWrong("The storage node names no root key that can be asked here. The node may be at fault, and not your key.");
    AskWhichKeysAnew(); // the broker may not have answered the last time
    return;
  }
  const auto rootKey = RootKeyToSignWith();
  if (!rootKey)
  {
    return;
  }
  // What is signed later is what the question was made from, whatever is asked for meanwhile.
  const std::vector<std::vector<std::uint8_t>> permits = m_comingBack.Permits();
  auto text = Views::TextOfPermits(permits);
  if (!text)
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  Ask(*std::move(text), [this, key = *rootKey, permits] { SignPermits(key, permits, {}); });
}

/// By value, since what the last touch handed over may be gone while the next one is asked for.
void WorkspaceHost::SignPermits(Crypto::Hash256 _rootKey, std::vector<std::vector<std::uint8_t>> _permits,
                                std::vector<Encoding::NodeShowPermit> _signed) noexcept
{
  if (_signed.size() >= _permits.size())
  {
    m_comingBack.Read(std::move(_signed));
    return;
  }
  const std::vector<std::uint8_t> permit = _permits[_signed.size()];
  // Whoever comes back may not know which of their root keys they still have.
  const RootKeyDesk::Signing signing{
    .rootKey = _rootKey, .kind = SignedKind::BackupPermit, .hasOther = false, .isAnyRight = _signed.empty()};
  m_keys.Sign(signing, permit,
              [this, permits = std::move(_permits), done = std::move(_signed)](const std::vector<std::uint8_t>& _signatures)
              {
                const auto signer = m_comingBack.SignerIn(_signatures);
                if (!signer)
                {
                  SayWrong("What signed is none of the root keys that the storage node names. Nothing was read.");
                  return;
                }
                std::vector<Encoding::NodeShowPermit> more = done;
                more.push_back({.permit = permits[done.size()], .signatures = _signatures});
                SignPermits(*signer, permits, std::move(more));
              });
}

void WorkspaceHost::BecomeDevice() noexcept
{
  const std::vector<std::uint8_t> event = m_comingBack.AddDevice();
  const Crypto::Hash256 rootKey = m_comingBack.SignedWith();
  if (event.empty() || !HasRootKey(rootKey))
  {
    return;
  }
  auto text = Views::TextOfAddingThisMachine(event, m_comingBack.Identity(), rootKey);
  if (!text)
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  Ask(*std::move(text),
      [this, rootKey, event]
      {
        m_keys.Sign({.rootKey = rootKey, .kind = SignedKind::KeyEvent, .hasOther = false}, event,
                    [this, event](const std::vector<std::uint8_t>& _signatures)
                    { m_comingBack.Become({.record = event, .signatures = _signatures}); });
      });
}

void WorkspaceHost::KeepWrittenDown(const std::vector<WorkspaceCore::WrittenDown>& _things) noexcept
{
  WithWorkspace(
    [this, _things](const Crypto::Hash256& _workspace)
    {
      WorkspaceCore::Edit edit;
      const bool isRight = std::ranges::all_of(_things, [&edit](const WorkspaceCore::WrittenDown& _thing)
                                               { return WorkspaceCore::MarkWrittenDown(edit, _thing); });
      if (!isRight || edit.IsEmpty())
      {
        SayRefused(PCode::Outcome::Rejected, 0);
        return;
      }
      Write(_workspace, std::move(edit),
            [this]
            {
              m_view.Say("What is on your paper is right.", false);
              m_isDirty = true;
            });
    });
}

void WorkspaceHost::PrepareSwitch() noexcept
{
  if (m_fallbackKeys == nullptr || !m_switching.CanPrepare())
  {
    m_view.Say("Say first which two root keys are yours after the switch. One of your root keys has to be here to sign it.", true);
    m_isDirty = true;
    return;
  }
  // The key that was written down first: where it is no key, nothing new is made to be written down for nothing.
  m_fallbackKeys->Open(m_switching.FallbackCommitments(),
                       [this](const Encoding::KeyGroup* _fallbackKey)
                       {
                         if (_fallbackKey == nullptr || m_fallbackKeys == nullptr)
                         {
                           m_view.Say("Nothing was done: the fallback key was not taken.", true);
                           m_isDirty = true;
                           return;
                         }
                         m_fallbackKeys->MakeNext(
                           [this, fallbackKey = *_fallbackKey](const Crypto::Hash256* _next)
                           {
                             if (_next == nullptr)
                             {
                               if (m_fallbackKeys != nullptr)
                               {
                                 m_fallbackKeys->GiveUp(); // the one that was opened is held no longer
                               }
                               m_view.Say("Nothing was done: the next fallback key was not written down.", true);
                               m_isDirty = true;
                               return;
                             }
                             m_switching.Prepare(fallbackKey, *_next);
                           });
                       });
}

void WorkspaceHost::AskAboutSwitch() noexcept
{
  const std::optional<Views::ShownSwitch>& shown = m_switching.Shown();
  if (!shown || shown->isAsking || !shown->prepared || m_switching.Event().empty() || !m_keys.IsReady())
  {
    return;
  }
  auto text = Views::TextOfSwitch(*shown->prepared, m_switching.Signer(), m_shown);
  if (!text)
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  // What is signed is what the question was about, whatever is prepared by the time the person says yes.
  std::vector<Crypto::Hash256> keys{m_switching.Signer()};
  std::ranges::copy(m_switching.ToShow(), std::back_inserter(keys));
  Ask(*std::move(text), [this, event = m_switching.Event(), keys = std::move(keys)] { SignSwitch(event, keys, {}); }, true);
}

void WorkspaceHost::SignSwitch(std::vector<std::uint8_t> _event, std::vector<Crypto::Hash256> _keys,
                               std::vector<std::vector<std::uint8_t>> _signed) noexcept
{
  if (m_switching.Event() != _event || m_fallbackKeys == nullptr)
  {
    m_view.Say("Nothing was done: the switch was changed meanwhile. Ask for it again.", true);
    m_isDirty = true;
    return;
  }
  if (_signed.size() < _keys.size())
  {
    const Crypto::Hash256 rootKey = _keys[_signed.size()];
    m_keys.Sign({.rootKey = rootKey, .kind = SignedKind::KeyEvent, .hasOther = false}, _event,
                [this, _event, _keys, _signed](const std::vector<std::uint8_t>& _signatures) mutable
                {
                  _signed.push_back(_signatures);
                  SignSwitch(std::move(_event), std::move(_keys), std::move(_signed));
                });
    return;
  }
  // The fallback key last: it signs once, and is spent whether or not the switch is taken.
  m_fallbackKeys->Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, _event),
                       [this, _event, _signed](const std::vector<std::uint8_t>* _byFallbackKey)
                       {
                         if (_byFallbackKey == nullptr || _signed.empty() || m_switching.Event() != _event)
                         {
                           m_view.Say("Nothing was done: the fallback key did not sign.", true);
                           m_isDirty = true;
                           return;
                         }
                         // The signer's and the fallback key's go with the event. The others' only show that those keys
                         // are held (ADR-078).
                         const std::vector<std::vector<std::uint8_t>> withEvent{_signed.front(), *_byFallbackKey};
                         auto signatures = TogetherSigned(withEvent);
                         auto shown =
                           _signed.size() > 1 ? TogetherSigned(std::span(_signed).subspan(1)) : std::optional(std::vector<std::uint8_t>{});
                         if (!signatures || !shown)
                         {
                           SayRefused(PCode::Outcome::Rejected, 0);
                           return;
                         }
                         m_switching.Submit(std::move(*signatures), std::move(*shown));
                       });
}

void WorkspaceHost::Approve(const Crypto::Hash256& _task, const Encoding::ApprovalBody& _body, const Then& _then,
                            const std::optional<Crypto::Hash256>& _notBy) noexcept
{
  const auto rootKey = RootKeyToSignWith(_notBy);
  if (!rootKey)
  {
    return;
  }
  if (rootKey == _notBy)
  {
    m_view.Say("None of your other root keys can be asked here.", true);
    m_isDirty = true;
    return;
  }
  // The one other key there may be is the one that is about to go.
  const bool hasOther = !_notBy && UsableRootKeys().size() > 1;
  AskTask(Encoding::DraftApproval{.task = _task, .rootKey = *rootKey, .body = _body},
          [this, key = *rootKey, hasOther, then = _then,
           again = Then([this, _task, _body, _then, _notBy] { Approve(_task, _body, _then, _notBy); })](
            const Encoding::OwnerAnswer& _answer, const Encoding::TaskAnswer* _result)
          {
            const auto* drafted = _result != nullptr ? std::get_if<Encoding::ApprovalDrafted>(_result) : nullptr;
            if (drafted == nullptr)
            {
              SayRefused(_answer.outcome, _answer.detail);
              return;
            }
            auto text = Views::TextOfApproval(drafted->approval, m_shown);
            if (!text)
            {
              SayRefused(PCode::Outcome::Rejected, 0);
              return;
            }
            Ask(*std::move(text),
                [this, key, hasOther, approval = drafted->approval, then, again]
                {
                  m_keys.Sign(
                    {.rootKey = key, .kind = SignedKind::Approval, .hasOther = hasOther}, approval,
                    [this, approval, then](const std::vector<std::uint8_t>& _signatures)
                    {
                      AskTask(Encoding::GiveApproval{.approval = approval, .signatures = _signatures},
                              [this, then](const Encoding::OwnerAnswer& _given, const Encoding::TaskAnswer* _what)
                              {
                                if (_what == nullptr)
                                {
                                  SayRefused(_given.outcome, _given.detail);
                                  return;
                                }
                                AskAboutTasks();
                                then();
                              });
                    },
                    again);
                });
          });
}

void WorkspaceHost::ApproveFirst(const Views::ApproveFirstWish& _wish) noexcept
{
  if (!m_resting || m_resting->rootKey != _wish.rootKey)
  {
    return; // another key is looked at by now
  }
  const auto hostAnew = [this, _wish] { HostAnew(_wish, {}); };
  if (!_wish.host)
  {
    Approve(_wish.what, Encoding::MarkNotSensitive{}, hostAnew, _wish.rootKey);
    return;
  }
  const std::vector<Views::StoppingRun>& runs = m_resting->stops.runs;
  const auto run =
    std::ranges::find_if(runs, [&_wish](const Views::StoppingRun& _run) { return _run.object == _wish.what && _run.host == _wish.host; });
  const Views::ShownTask* const task = run != runs.end() ? Views::FindTask(m_shown, run->task) : nullptr;
  if (task == nullptr)
  {
    return;
  }
  if (!task->isSensitive && !std::ranges::contains(m_resting->stops.tasks, run->task))
  {
    hostAnew(); // another key lets the whole task go to your nodes already
    return;
  }
  // Longer than what rests on the key that goes: a decision goes by the approval that lasts longest, and that must be
  // the new one. None that there is may outlast a new one.
  const std::uint64_t expiresAt = std::max(static_cast<std::uint64_t>(m_calls.Now().wallNanoseconds) + HOSTED_NANOSECONDS,
                                           run->expiresAtNanoseconds + SECOND_NANOSECONDS);
  Approve(run->task, Encoding::AllowHosting{.host = run->host, .objects = {run->object}, .expiresAtNanoseconds = expiresAt}, hostAnew,
          _wish.rootKey);
}

void WorkspaceHost::HostAnew(const Views::ApproveFirstWish& _wish, std::set<std::pair<Crypto::Hash256, Crypto::Hash256>> _done) noexcept
{
  AskTask(Encoding::AskWhatRestsOn{.rootKey = _wish.rootKey},
          [this, _wish, done = std::move(_done)](const Encoding::OwnerAnswer& _told, const Encoding::TaskAnswer* _what)
          {
            const auto* resting = _what != nullptr ? std::get_if<Encoding::WhatRestsOn>(_what) : nullptr;
            if (resting == nullptr)
            {
              SayRefused(_told.outcome, _told.detail);
              AskAboutTasks(); // an approval may have been given before this was refused, and the lists show it
              return;
            }
            const auto next = std::ranges::find_if(resting->hostings,
                                                   [&](const Encoding::KnownHosting& _hosting)
                                                   {
                                                     const bool isMeant = _wish.host
                                                                            ? _hosting.object == _wish.what && _hosting.host == _wish.host
                                                                            : _hosting.task == _wish.what;
                                                     return isMeant && !done.contains({_hosting.object, _hosting.host});
                                                   });
            if (next == resting->hostings.end())
            {
              m_view.Say("It goes on when the key is replaced.", false);
              m_isDirty = true;
              AskAboutTasks();
              return;
            }
            const std::uint64_t now = static_cast<std::uint64_t>(m_calls.Now().wallNanoseconds);
            auto all = done;
            all.emplace(next->object, next->host);
            AskTask(
              Encoding::HostObject{
                .object = next->object, .host = next->host, .issuedAtNanoseconds = now, .expiresAtNanoseconds = now + HOSTED_NANOSECONDS},
              [this, _wish, all](const Encoding::OwnerAnswer& _answer, const Encoding::TaskAnswer* _result)
              {
                if (_result == nullptr)
                {
                  SayRefused(_answer.outcome, _answer.detail);
                  AskAboutTasks(); // what is left is still on the list, and can be asked for again
                  return;
                }
                HostAnew(_wish, all);
              });
          });
}

void WorkspaceHost::ReplaceRootKey(const Crypto::Hash256& _replaced) noexcept
{
  if (!m_newRootKey)
  {
    return;
  }
  PrepareEvent(Encoding::ReplaceRootKey{.removedKey = _replaced, .addedKey = *m_newRootKey},
               [this]
               {
                 m_newRootKey.reset();
                 AskAboutTasks();
                 Gather();
               });
}

void WorkspaceHost::HostObjects(std::vector<Crypto::Hash256> _objects, const Crypto::Hash256& _host,
                                std::uint64_t _expiresAtNanoseconds) noexcept
{
  if (_objects.empty())
  {
    m_view.Say("It may run there now.", false);
    m_isDirty = true;
    AskAboutTasks();
    return;
  }
  const Encoding::HostObject request{.object = _objects.back(),
                                     .host = _host,
                                     .issuedAtNanoseconds = static_cast<std::uint64_t>(m_calls.Now().wallNanoseconds),
                                     .expiresAtNanoseconds = _expiresAtNanoseconds};
  _objects.pop_back();
  AskTask(request,
          [this, rest = std::move(_objects), _host, _expiresAtNanoseconds](const Encoding::OwnerAnswer& _answer,
                                                                           const Encoding::TaskAnswer* _result)
          {
            if (_result == nullptr)
            {
              SayRefused(_answer.outcome, _answer.detail);
              return;
            }
            HostObjects(rest, _host, _expiresAtNanoseconds);
          });
}

void WorkspaceHost::HostHere(const Crypto::Hash256& _task, const Crypto::Hash256& _object, const Crypto::Hash256& _host) noexcept
{
  const Views::ShownTask* task = Views::FindTask(m_shown, _task);
  const Views::ShownDevice* device = Views::FindDevice(m_shown, _host);
  const ReadObjectState* state = m_reader.StateOf(_object);
  if (task == nullptr || device == nullptr || state == nullptr || !state->creation || !state->creation->binding)
  {
    SayRefused(PCode::Outcome::Rejected, 0);
    return;
  }
  const std::uint64_t expiresAt = static_cast<std::uint64_t>(m_calls.Now().wallNanoseconds) + HOSTED_NANOSECONDS;
  if (device->role != Encoding::DeviceRole::Node || !task->isSensitive)
  {
    HostObjects({_object}, _host, expiresAt);
    return;
  }
  // A node on a sensitive task: you approve it with a root key, for this object and nothing beside it.
  Approve(_task, Encoding::AllowHosting{.host = _host, .objects = {_object}, .expiresAtNanoseconds = expiresAt},
          [this, _object, _host, expiresAt] { HostObjects({_object}, _host, expiresAt); });
}

void WorkspaceHost::CarryOut(const Views::WorkspaceWish& _wish) noexcept
{
  const auto finishTask = [this](std::string _words)
  {
    return [this, words = std::move(_words)](const Encoding::OwnerAnswer& _answer, const Encoding::TaskAnswer* _result)
    {
      if (_result == nullptr)
      {
        SayRefused(_answer.outcome, _answer.detail);
        return;
      }
      m_view.Say(words, false);
      m_isDirty = true;
      AskAboutTasks();
    };
  };
  const auto finishBackup = [this](std::string _words)
  {
    return [this, words = std::move(_words)](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
    {
      if (_result == nullptr)
      {
        SayRefused(_answer.outcome, _answer.detail);
      }
      else
      {
        m_view.Say(words, false);
        m_isDirty = true;
      }
      // Either way: what was refused may be so because it stands otherwise by now.
      // A backup begins a moment after it was asked for.
      AskHowBackupStandsAfter(BACKUP_SOON_NANOSECONDS);
    };
  };
  if (const auto* create = std::get_if<Views::CreateTaskWish>(&_wish))
  {
    CreateTask(create->goal);
  }
  else if (const auto* goal = std::get_if<Views::SetGoalWish>(&_wish))
  {
    // In every body the task has, so that one goal is left.
    WriteToTask(goal->task, [goal](WorkspaceCore::Edit& _edit) { return WorkspaceCore::SetGoal(_edit, goal->goal); });
  }
  else if (const auto* finish = std::get_if<Views::FinishWish>(&_wish))
  {
    WriteToTask(finish->task,
                [finish](WorkspaceCore::Edit& _edit)
                {
                  WorkspaceCore::SetFinished(_edit, finish->isFinished);
                  return true;
                });
  }
  else if (const auto* given = std::get_if<Views::GiveNameWish>(&_wish))
  {
    GiveName(given->name, given->target);
  }
  else if (const auto* cleared = std::get_if<Views::ClearNameWish>(&_wish))
  {
    GiveName(cleared->name, std::nullopt);
  }
  else if (const auto* mark = std::get_if<Views::MarkSensitiveWish>(&_wish))
  {
    if (!mark->isSensitive)
    {
      Approve(mark->task, Encoding::MarkNotSensitive{},
              [this]
              {
                m_view.Say("The task is not sensitive any more.", false);
                m_isDirty = true;
              });
      return;
    }
    const Encoding::MarkSensitive request{.task = mark->task};
    Ask(Views::TextOfMarking(request, m_shown),
        [this, request, finishTask] { AskTask(request, finishTask("The task is sensitive now.")); });
  }
  else if (const auto* host = std::get_if<Views::HostWish>(&_wish))
  {
    HostHere(host->task, host->object, host->host);
  }
  else if (const auto* stop = std::get_if<Views::StopHostingWish>(&_wish))
  {
    const Encoding::StopHosting request{.object = stop->object, .host = stop->host};
    Ask(Views::TextOfStop(request, m_shown),
        [this, request, finishTask] { AskTask(request, finishTask("It does not run there any more.")); });
  }
  else if (const auto* suspend = std::get_if<Views::SuspendWish>(&_wish))
  {
    const Encoding::AskSuspend request{.device = suspend->device};
    Ask(Views::TextOfSuspension(request, m_shown),
        [this, request]
        {
          AskIdentity(request,
                      [this](const Encoding::OwnerAnswer& _answer, const Encoding::IdentityResult* _result)
                      {
                        if (_result == nullptr)
                        {
                          SayRefused(_answer.outcome, _answer.detail);
                          return;
                        }
                        m_view.Say("The device is suspended.", false);
                        m_isDirty = true;
                        AskDevices();
                      });
        });
  }
  else if (const auto* lift = std::get_if<Views::LiftWish>(&_wish))
  {
    if (lift->isWorkAccepted)
    {
      PrepareEvent(Encoding::LiftWish{.device = lift->device, .accepted = Encoding::AcceptEverything{}});
    }
    else
    {
      PrepareEvent(Encoding::LiftWish{.device = lift->device, .accepted = Encoding::AcceptNothing{}});
    }
  }
  else if (const auto* remove = std::get_if<Views::RemoveWish>(&_wish))
  {
    PrepareEvent(Encoding::RemoveWish{.device = remove->device, .isInherited = true, .keeps = {}});
  }
  else if (std::holds_alternative<Views::BackUpNowWish>(_wish))
  {
    AskBackup(Encoding::AskBackUpNow{}, finishBackup("A backup begins now."));
  }
  else if (const auto* open = std::get_if<Views::OpenRecoveryKeyWish>(&_wish))
  {
    if (CanTakeLockSecrets("Nothing was opened.") && HasRootKey(open->rootKey))
    {
      Ask(Views::TextOfOpeningRecoveryKey(open->rootKey), [this, rootKey = open->rootKey] { m_recoveryKey.Open(rootKey); });
    }
  }
  else if (const auto* lock = std::get_if<Views::LockRecoveryKeyWish>(&_wish))
  {
    if (CanTakeLockSecrets("No lock was made.") && HasRootKey(lock->rootKey))
    {
      Ask(Views::TextOfLockingRecoveryKey(lock->rootKey, m_shown), [this, rootKey = lock->rootKey] { m_recoveryKey.Lock(rootKey); });
    }
  }
  else if (const auto* looked = std::get_if<Views::LookAtRootKeyWish>(&_wish))
  {
    m_lookedAtKey = looked->rootKey;
    AskWhatRests();
  }
  else if (const auto* made = std::get_if<Views::MakeRootKeyWish>(&_wish))
  {
    // A new root key is signed in by one that stands. Where none can be asked here, that is said before any touch.
    if (!RootKeyToSignWith(made->replaced))
    {
      return;
    }
    m_keys.Make(made->isUnsureAllowed,
                [this, replaced = made->replaced](const Encoding::KeyGroup& _made)
                {
                  m_newRootKey = _made;
                  Gather();
                  ReplaceRootKey(replaced);
                });
  }
  else if (const auto* replacing = std::get_if<Views::ReplaceRootKeyWish>(&_wish))
  {
    ReplaceRootKey(replacing->replaced);
  }
  else if (const auto* first = std::get_if<Views::ApproveFirstWish>(&_wish))
  {
    ApproveFirst(*first);
  }
  else if (std::holds_alternative<Views::BeginSwitchWish>(_wish))
  {
    if (m_fallbackKeys == nullptr)
    {
      m_view.Say("Nothing here can take your fallback key yet, so a switch can't be made at this screen.", true);
      m_isDirty = true;
      return;
    }
    m_switching.Begin();
  }
  else if (std::holds_alternative<Views::StopSwitchWish>(_wish))
  {
    if (m_fallbackKeys != nullptr)
    {
      m_fallbackKeys->GiveUp();
    }
    m_switching.Stop();
  }
  else if (const auto* ofKey = std::get_if<Views::SwitchKeyWish>(&_wish))
  {
    m_switching.SayOfKey(ofKey->rootKey, ofKey->isNotYours);
  }
  else if (const auto* ofEvent = std::get_if<Views::SwitchEventWish>(&_wish))
  {
    m_switching.SayOfEvent(ofEvent->event, ofEvent->isNotYours);
  }
  else if (const auto* ofRest = std::get_if<Views::SwitchRestWish>(&_wish))
  {
    m_switching.SayOfRest(ofRest->rootKey, ofRest->isNotYours);
  }
  else if (const auto* kept = std::get_if<Views::SwitchKeepWish>(&_wish))
  {
    m_switching.Keep(kept->rootKey, kept->stays);
  }
  else if (const auto* newKey = std::get_if<Views::SwitchNewKeyWish>(&_wish))
  {
    if (m_switching.Shown())
    {
      m_keys.Make(newKey->isUnsureAllowed, [this](const Encoding::KeyGroup& _made) { m_switching.AddNew(_made); });
    }
  }
  else if (const auto* back = std::get_if<Views::SwitchBringBackWish>(&_wish))
  {
    m_switching.BringBack(back->device, back->comesBack);
  }
  else if (std::holds_alternative<Views::PrepareSwitchWish>(_wish))
  {
    PrepareSwitch();
  }
  else if (std::holds_alternative<Views::SignSwitchWish>(_wish))
  {
    AskAboutSwitch();
  }
  else if (std::holds_alternative<Views::GoOnWithKeyWish>(_wish))
  {
    m_keys.GoOn();
  }
  else if (std::holds_alternative<Views::UseOtherKeyWish>(_wish) && m_keys.Shown())
  {
    // What is signed names its key, so it has to be prepared anew, with a question of its own.
    const std::vector<Crypto::Hash256> keys = UsableRootKeys();
    const auto other = std::ranges::find_if(keys, [asked = m_keys.Shown()->rootKey](const Crypto::Hash256& _key) { return _key != asked; });
    m_keys.GiveUp();
    if (other != keys.end())
    {
      m_signingKey = *other;
      m_view.Say("Nothing was done yet. Ask for it again: your other root key signs from now on.", false);
    }
  }
  else if (std::holds_alternative<Views::GiveUpKeyWish>(_wish))
  {
    m_keys.GiveUp();
  }
  else if (std::holds_alternative<Views::CloseRecoveryKeyWish>(_wish))
  {
    m_recoveryKey.Close();
  }
  else if (std::holds_alternative<Views::ContinueFromBackupWish>(_wish) && m_restore)
  {
    Ask(Views::TextOfContinuing(*m_restore),
        [this]
        {
          AskBackup(Encoding::AskContinueFromBackup{},
                    [this](const Encoding::OwnerAnswer& _answer, const Encoding::BackupResult* _result)
                    {
                      if (_result == nullptr)
                      {
                        SayRefused(_answer.outcome, _answer.detail);
                      }
                      else
                      {
                        m_view.Say("This device writes again.", false);
                        m_isDirty = true;
                      }
                      AskHowRestoreStands();
                    });
        });
  }
  else if (const auto* introduce = std::get_if<Views::IntroduceNodeWish>(&_wish))
  {
    m_introduction = Views::ShownIntroduction{.asked = introduce->asked, .nodesBefore = std::nullopt};
    if (m_shown.backup)
    {
      std::ranges::transform(m_shown.backup->nodes, std::back_inserter(m_introduction->nodesBefore.emplace()), &Views::ShownNode::node);
    }
    m_confirmation.reset();
    ++m_introductionCount;
    GoOnIntroducing();
    Gather();
  }
  else if (const auto* confirm = std::get_if<Views::ConfirmNodeWish>(&_wish))
  {
    m_confirmation = confirm->confirmation;
    GoOnIntroducing();
  }
  else if (std::holds_alternative<Views::StopAddingWish>(_wish))
  {
    // The broker goes on until its five minutes are over, and puts nothing in the book without the second number.
    m_introduction.reset();
    m_confirmation.reset();
    m_introduceAtNanoseconds = 0;
    ++m_introductionCount;
    Gather();
  }
  else if (std::holds_alternative<Views::OpenServingWish>(_wish))
  {
    m_machine.Open();
  }
  else if (const auto* unlock = std::get_if<Views::UnlockWish>(&_wish))
  {
    m_lock.Unlock(unlock->kind, unlock->typed);
  }
  else if (std::holds_alternative<Views::LockWish>(_wish))
  {
    m_lock.LockNow(); // without a question: whoever may lock it may unlock it
  }
  else if (const auto* typed = std::get_if<Views::TypeDeviceCodeWish>(&_wish))
  {
    m_machine.TypeCode(typed->code);
  }
  else if (const auto* room = std::get_if<Views::GiveRoomWish>(&_wish))
  {
    m_machine.GiveRoom(room->roomBytes);
  }
  else if (const auto* join = std::get_if<Views::JoinWish>(&_wish))
  {
    m_machine.Join(join->isOnThisNetwork ? Encoding::PairingRequest{Encoding::AskJoinNear{.number = join->asked.number}}
                                         : Encoding::PairingRequest{join->asked});
  }
  else if (const auto* second = std::get_if<Views::ConfirmJoinWish>(&_wish))
  {
    m_machine.BringSecondNumber(second->confirmation);
  }
  else if (std::holds_alternative<Views::StopJoiningWish>(_wish))
  {
    m_machine.StopJoining();
  }
  else if (const auto* checked = std::get_if<Views::NumbersCheckedWish>(&_wish))
  {
    KeepWrittenDown(checked->things);
  }
  else if (const auto* come = std::get_if<Views::ComeBackWish>(&_wish))
  {
    m_comingBack.Begin(come->asked);
  }
  else if (std::holds_alternative<Views::LetReadWish>(_wish))
  {
    LetRead();
  }
  else if (std::holds_alternative<Views::BecomeDeviceWish>(_wish))
  {
    BecomeDevice();
  }
  else if (std::holds_alternative<Views::StopComingBackWish>(_wish))
  {
    m_keys.GiveUp(); // what it would sign is for nobody any more
    m_comingBack.Stop();
  }
  else if (std::holds_alternative<Views::MakeNewKeysWish>(_wish))
  {
    m_machine.MakeNewKeys();
  }
  else if (std::holds_alternative<Views::OpenPairingWish>(_wish))
  {
    m_adding.Open();
  }
  else if (const auto* code = std::get_if<Views::TypeJoinCodeWish>(&_wish))
  {
    m_adding.TypeCode(code->code);
  }
  else if (const auto* add = std::get_if<Views::AddDeviceWish>(&_wish))
  {
    if (const Encoding::AdmittedKeys* admitted = m_adding.KeysToAdd())
    {
      PrepareEvent(Encoding::AddDevice{.role = add->role,
                                       .nodePlace = add->nodePlace,
                                       .isInteractive = add->role != Encoding::DeviceRole::Node, // the page says who sits where
                                       .signingKeys = admitted->signingKeys,
                                       .unwrappingKeys = admitted->unwrappingKeys},
                   [this, confirmation = admitted->confirmation] { m_adding.OnAdded(confirmation); });
    }
  }
  else if (std::holds_alternative<Views::EndPairingWish>(_wish))
  {
    m_adding.End();
  }
  else if (std::holds_alternative<Views::EndServingWish>(_wish))
  {
    m_machine.End();
  }
  else if (const auto* stopServing = std::get_if<Views::StopServingWish>(&_wish); stopServing != nullptr && m_shown.machine)
  {
    const Encoding::AskStopServing request{.machine = stopServing->machine};
    Ask(Views::TextOfStopServing(request, *m_shown.machine), [this, request] { m_machine.StopServing(request.machine); });
  }
  else if (const auto* bring = std::get_if<Views::BringInAppWish>(&_wish))
  {
    m_packages.Open(bring->task);
  }
  else if (std::holds_alternative<Views::DropPackageWish>(_wish))
  {
    m_packages.Drop();
  }
  else if (std::holds_alternative<Views::LookAtPackageWish>(_wish))
  {
    AskAboutPackage();
  }
  else if (const auto* pick = std::get_if<Views::PickAppWish>(&_wish))
  {
    m_packages.Pick(pick->app);
  }
  else if (const auto* preferred = std::get_if<Views::PreferWish>(&_wish))
  {
    ChooseMachine(preferred->object, preferred->machine, m_calls.Now());
  }
  else if (const auto* described = std::get_if<Views::DescribeWish>(&_wish))
  {
    Describe(*described);
  }
  else if (const auto* weighed = std::get_if<Views::SetWeightsWish>(&_wish))
  {
    SetWeights(weighed->weights, m_calls.Now());
  }
  else if (const auto* picked = std::get_if<Views::PickForViewWish>(&_wish))
  {
    PickForView(*picked);
  }
  else if (const auto* make = std::get_if<Views::MakeForViewWish>(&_wish))
  {
    MakeForView(*make);
  }
  else if (const auto* offer = std::get_if<Views::OfferVersionWish>(&_wish))
  {
    m_packages.OfferStored(offer->app, offer->change, offer->task);
  }
  else if (const auto* forget = std::get_if<Views::ForgetNodeWish>(&_wish))
  {
    const Encoding::AskForgetNode request{.node = forget->node};
    Ask(Views::TextOfForgetting(request, m_shown),
        [this, request, finishBackup] { AskBackup(request, finishBackup("Nothing new goes to that node.")); });
  }
}

// ── The screen ──

void WorkspaceHost::TakeInput(const Encoding::TakeInput& _taken) noexcept
{
  if (const auto* surface = std::get_if<Encoding::SurfaceChanged>(&_taken.input))
  {
    const Views::Room room{.width = static_cast<std::int32_t>(surface->widthSteps / Drawing::STEPS_PER_UNIT),
                           .height = static_cast<std::int32_t>(surface->heightSteps / Drawing::STEPS_PER_UNIT)};
    if (room != m_room && room.width > 0 && room.height > 0)
    {
      m_room = room;
      m_view.SetRoom(room);
      if (m_question)
      {
        m_question->view.SetRoom(room);
      }
      m_isDirty = true;
    }
    return;
  }
  const auto* key = std::get_if<Encoding::KeyPressed>(&_taken.input);
  if (!std::holds_alternative<Encoding::PressesLost>(_taken.input) && (key == nullptr || !key->isRepeated))
  {
    m_lock.OnInput(); // somebody is here, whether the workspace, an app or a question takes it
  }
  if (!m_question)
  {
    if (_taken.picture < m_inputSince && !std::holds_alternative<Encoding::PressesLost>(_taken.input))
    {
      return; // it was meant for a question that is gone
    }
    if (m_app.Take(_taken))
    {
      return;
    }
    m_isDirty = m_view.Take(_taken.input, m_shown) || m_isDirty;
    if (const auto wish = m_view.TakeWish())
    {
      CarryOut(*wish);
    }
    return;
  }
  m_isDirty = m_question->view.Take(_taken) || m_isDirty;
  if (std::holds_alternative<Encoding::PressesLost>(_taken.input))
  {
    static_cast<void>(m_view.Take(_taken.input, m_shown));
    m_app.LosePresses();
  }
  m_lastQuestion = std::max(m_lastQuestion, m_question->view.LastNumber());
  if (const auto answer = m_question->view.Answer())
  {
    const Then onApproved = std::move(m_question->onApproved);
    m_question.reset();
    m_inputSince = m_lastPicture + 1;
    m_isDirty = true;
    if (*answer == Views::QuestionAnswer::Approved)
    {
      onApproved();
    }
    else
    {
      m_view.Say("Nothing was done.", false);
    }
  }
}

void WorkspaceHost::Show() noexcept
{
  if (!m_hasScreen || !m_isDirty || m_isPictureOut)
  {
    return;
  }
  auto drawn = m_view.Draw(m_shown);
  if (!drawn)
  {
    return;
  }
  Encoding::ShowPicture picture{
    .number = ++m_lastPicture, .workspace = std::move(drawn->list), .app = std::nullopt, .request = std::nullopt};
  if (m_question)
  {
    picture.request = m_question->view.Draw(picture.number);
    if (!picture.request)
    {
      m_question.reset(); // it can't be shown, so it can't be answered
      m_view.Say("There is too much to ask in one question. Nothing was done.", true);
      drawn = m_view.Draw(m_shown);
      if (!drawn)
      {
        return;
      }
      picture.workspace = std::move(drawn->list);
    }
  }
  m_app.Follow(drawn->app, drawn->task, drawn->frame, picture.number);
  if (drawn->app && drawn->frameItem)
  {
    std::string name = Views::NamesOf(m_shown, *drawn->app);
    if (name.empty())
    {
      name = Views::Filled("App {}", {Views::ShortWords(*drawn->app)});
    }
    if (name.size() > Encoding::SHOWN_NAME_BYTES_MAX)
    {
      std::size_t end = Encoding::SHOWN_NAME_BYTES_MAX;
      while (!Drawing::IsCodePointBoundary(name, end))
      {
        --end;
      }
      name.resize(end);
    }
    picture.app = m_app.Picture(*drawn->frameItem, name);
  }
  m_isDirty = false;
  m_isPictureOut = true;
  m_calls.AskScreen(picture,
                    [this](std::optional<Encoding::RuntimeToScreenAnswer>&& _answer)
                    {
                      const auto* shown = _answer && _answer->results ? std::get_if<Encoding::PictureShown>(&*_answer->results) : nullptr;
                      if (shown != nullptr && shown->isAppLeftOut)
                      {
                        m_app.OnLeftOut();
                      }
                      // One that was refused is not sent again as it is. The next thing that happens makes another.
                      m_isPictureOut = false;
                    });
}

} // namespace Neuron::RuntimeServiceCore
