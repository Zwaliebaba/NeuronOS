// Tests/RuntimeServiceCoreTests/World.h
//
// Everything around the runtime's service, as a model: an object store, an identity broker with one other machine
// behind it, a placement scheduler, a launcher and its instances. What a real installation keeps through a crash is
// kept here, and nothing else is. It answers the records of ADR-111, so the same model stands behind a RuntimeCore
// that a test drives by hand and behind a RuntimeProgram on the simulated platform.
//
// The app an instance runs is a function of the test's, not P-code: the interpreter is InstanceCore's to test.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Encoding/RootKeyDesk.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/Manifest.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/Token.h"
#include "PCode/ComponentShape.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCoreTests
{

/// A name that is made of two numbers, and of nothing else.
[[nodiscard]] inline Crypto::Hash256 NameOf(std::uint8_t _kind, std::uint8_t _number) noexcept
{
  Crypto::Hash256 name{};
  name[0] = _kind;
  name[1] = _number;
  name[31] = 1;
  return name;
}

inline const Crypto::Hash256 EDGE = NameOf(1, 1);    // this device
inline const Crypto::Hash256 CENTRAL = NameOf(1, 2); // the other machine
inline const Crypto::Hash256 TALLY_INTERFACE = NameOf(3, 1);
inline const Crypto::Hash256 LEDGER_INTERFACE = NameOf(3, 2);
inline const Crypto::Hash256 VAULT_INTERFACE = NameOf(3, 3);
inline const Crypto::Hash256 FRONT_INTERFACE = NameOf(3, 4);
inline const Crypto::Hash256 HELPER_INTERFACE = NameOf(3, 5);
inline const Crypto::Hash256 EPOCH = NameOf(4, 1);
/// The keys the broker of these tests hands out: one for the one epoch, and the device's keeping key.
inline const Encoding::SecretKeyBytes EPOCH_KEY = NameOf(4, 2);
/// The epoch that takes its place once a device was removed.
inline const Crypto::Hash256 LATER_EPOCH = NameOf(4, 4);
inline const Encoding::SecretKeyBytes LATER_EPOCH_KEY = NameOf(4, 5);
inline const Encoding::SecretKeyBytes KEEPING_KEY = NameOf(4, 3);

/// Content as the device of these tests seals it in the one epoch, and back.
[[nodiscard]] std::vector<std::uint8_t> SealedContent(std::span<const std::uint8_t> _content) noexcept;
[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenedContent(std::span<const std::uint8_t> _chunk) noexcept;
/// A record of the runtime's as the store holds it under `_name`, opened with the keeping key.
[[nodiscard]] std::expected<RuntimeServiceCore::RuntimeRecord, Encoding::EncodingFault>
OpenedRecord(const std::map<Crypto::Hash256, std::vector<std::uint8_t>>& _kept, const Crypto::Hash256& _name) noexcept;

[[nodiscard]] inline RuntimeServiceCore::ProvidedInterfaces TestInterfaces() noexcept
{
  return {.console = NameOf(5, 1),
          .counter = NameOf(5, 2),
          .value = NameOf(5, 3),
          .content = NameOf(5, 9),
          .keeper = NameOf(5, 4),
          .kept = NameOf(5, 5),
          .watch = NameOf(5, 6),
          .view = NameOf(5, 8),
          .program = NameOf(5, 7)};
}

/// The places of the handles the test components are handed, in the order they import them.
inline constexpr std::uint64_t LEDGER_HANDLE = 1;
inline constexpr std::uint64_t COUNTER_HANDLE = 2;
inline constexpr std::uint64_t KEEPER_HANDLE = 3;
inline constexpr std::uint64_t CONSOLE_HANDLE = 4;
inline constexpr std::uint64_t VALUE_HANDLE = 1; // of the vault's component
inline constexpr std::uint64_t CONTENT_HANDLE = 2;
inline constexpr std::uint64_t WATCH_HANDLE = 1; // of the caller's component, as Apps/Caller imports them
inline constexpr std::uint64_t CALLER_TALLY_HANDLE = 2;
inline constexpr std::uint64_t CALLER_CONSOLE_HANDLE = 3;

/// A component's file in these tests is one byte that says which it is.
inline constexpr std::uint8_t TALLY_COMPONENT = 'T';
inline constexpr std::uint32_t RECORD = 0;       // of the tally's own interface, and of the vault's
inline constexpr std::uint32_t TALLY_EXPORT = 4; // the places of the tally component's exports in its list
inline constexpr std::uint8_t VAULT_COMPONENT = 'V';
inline constexpr std::uint8_t WATCHER_COMPONENT = 'O'; // a program that watches two objects
inline constexpr std::uint8_t CALLER_COMPONENT = 'C';  // a program the installation starts

inline constexpr std::uint8_t LEDGER_COMPONENT = 'L'; // runs on the other machine, and is published here all the same
inline constexpr std::uint8_t FRONT_COMPONENT = 'F';  // calls the helper across a fused link
inline constexpr std::uint8_t HELPER_COMPONENT = 'H'; // which counts and posts for it, in the same instance
inline constexpr std::uint8_t VIEW_COMPONENT = 'S';   // is started when its app is opened, and calls the tally as the caller does
inline constexpr std::uint8_t WRONG_COMPONENT = 'W';  // in no app

/// The places of the handles of an instance of the front and its helper: the front's own first.
inline constexpr std::uint64_t FRONT_CONSOLE_HANDLE = 1;
inline constexpr std::uint64_t HELPER_COUNTER_HANDLE = 2;
inline constexpr std::uint64_t HELPER_LEDGER_HANDLE = 3;

/// A component is named by its hash, as a manifest names it.
[[nodiscard]] inline Crypto::Hash256 ComponentName(std::uint8_t _component) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::Component, {&_component, 1});
}

/// A change that creates an object, and the object's name, which is its hash. The objects of this world were created by
/// the other machine, so none of them is on this device's chain.
struct Creation
{
  Encoding::CreateObject created;
  std::vector<std::uint8_t> change;
  Crypto::Hash256 name{};
};

[[nodiscard]] inline Creation CreationOf(std::uint8_t _number, const Encoding::CreateObject& _created) noexcept
{
  Creation creation{.created = _created, .change = {}, .name = {}};
  creation.change = Encoding::WriteChange({.signer = {.device = CENTRAL, .certificate = NameOf(7, 2)},
                                           .place = {.number = std::uint64_t{_number} + 1, .previous = NameOf(20, _number)},
                                           .position = {NameOf(8, 1)},
                                           .delegation = std::nullopt,
                                           .intent = std::nullopt,
                                           .body = _created})
                      .value_or(std::vector<std::uint8_t>{});
  creation.name = Crypto::HashOf(Crypto::HashKind::Change, creation.change);
  return creation;
}

/// The app they all run, which this world publishes.
inline const Creation APP_CREATION = CreationOf(
  1, {.mode = Encoding::MergeMode{}, .objectType = Encoding::APP_OBJECT_TYPE, .owningTask = std::nullopt, .binding = std::nullopt});
inline const Crypto::Hash256 APP = APP_CREATION.name;

inline constexpr std::uint32_t COUNTER_TYPE = 7;

/// The task the active objects here belong to, but for one.
inline const Crypto::Hash256 TASK = NameOf(30, 1);

[[nodiscard]] inline Creation ActiveObject(std::uint8_t _number, const Encoding::ConsistencyMode& _mode,
                                           const Crypto::Hash256& _interfaceHash, std::uint8_t _component,
                                           const Crypto::Hash256& _task = TASK) noexcept
{
  return CreationOf(
    _number, {.mode = _mode,
              .objectType = COUNTER_TYPE,
              .owningTask = _task,
              .binding = Encoding::ActiveBinding{.app = APP, .component = ComponentName(_component), .exportedInterface = _interfaceHash}});
}

/// A merge active object hosted here.
inline const Creation TALLY_CREATION = ActiveObject(2, Encoding::MergeMode{}, TALLY_INTERFACE, TALLY_COMPONENT);
inline const Crypto::Hash256 TALLY = TALLY_CREATION.name;
/// An active object this device decides.
inline const Creation VAULT_CREATION = ActiveObject(3, Encoding::DecidedByOneDevice{.device = EDGE}, VAULT_INTERFACE, VAULT_COMPONENT);
inline const Crypto::Hash256 VAULT = VAULT_CREATION.name;
/// A merge active object whose component has a helper beside it.
inline const Creation FRONT_CREATION = ActiveObject(4, Encoding::MergeMode{}, FRONT_INTERFACE, FRONT_COMPONENT);
inline const Crypto::Hash256 FRONT = FRONT_CREATION.name;
/// An object the other machine decides.
inline const Creation LEDGER_CREATION =
  ActiveObject(5, Encoding::DecidedByOneDevice{.device = CENTRAL}, LEDGER_INTERFACE, LEDGER_COMPONENT);
inline const Crypto::Hash256 LEDGER = LEDGER_CREATION.name;
/// It has the ledger's interface, and is none of the app's.
inline const Creation DECOY_CREATION = ActiveObject(6, Encoding::DecidedByOneDevice{.device = CENTRAL}, LEDGER_INTERFACE, WRONG_COMPONENT);
inline const Crypto::Hash256 DECOY = DECOY_CREATION.name;

/// It has the tally's interface and component, and belongs to another task.
inline const Creation FOREIGN_CREATION = ActiveObject(7, Encoding::MergeMode{}, TALLY_INTERFACE, TALLY_COMPONENT, NameOf(30, 2));
inline const Crypto::Hash256 FOREIGN = FOREIGN_CREATION.name;

/// Stands in for Runtime::ReadComponentShape: what each component is, whatever a manifest says of it.
[[nodiscard]] inline std::optional<PCode::ComponentShape> ReadTestShape(std::span<const std::uint8_t> _file) noexcept
{
  using PCode::InterfaceShape;
  const RuntimeServiceCore::ProvidedInterfaces provided = TestInterfaces();
  const std::vector<PCode::OperationKind> writeThenRead{PCode::OperationKind::Write, PCode::OperationKind::Read};
  const std::vector<PCode::OperationKind> oneWrite{PCode::OperationKind::Write};
  PCode::ComponentShape shape{.interfaces = {}, .memoryBytes = 4096, .frameSlotCount = 64};
  if (_file.size() == 1 && _file[0] == TALLY_COMPONENT)
  {
    shape.interfaces = {
      InterfaceShape{PCode::InterfaceRole::Imported, LEDGER_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Imported, provided.counter, PCode::LinkKind::Fused, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Imported, provided.keeper, PCode::LinkKind::Fused, oneWrite},
      InterfaceShape{PCode::InterfaceRole::Imported, provided.console, PCode::LinkKind::Fused, oneWrite},
      InterfaceShape{PCode::InterfaceRole::Exported, TALLY_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Exported, provided.kept, PCode::LinkKind::Fused, oneWrite},
    };
    return shape;
  }
  if (_file.size() == 1 && _file[0] == CALLER_COMPONENT)
  {
    shape.interfaces = {
      InterfaceShape{PCode::InterfaceRole::Imported, provided.watch, PCode::LinkKind::Splittable, {PCode::OperationKind::Read}},
      InterfaceShape{PCode::InterfaceRole::Imported, TALLY_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Imported, provided.console, PCode::LinkKind::Fused, oneWrite},
      InterfaceShape{PCode::InterfaceRole::Exported, provided.program, PCode::LinkKind::Fused, oneWrite},
    };
    return shape;
  }
  if (_file.size() == 1 && _file[0] == WATCHER_COMPONENT)
  {
    const InterfaceShape watch{PCode::InterfaceRole::Imported, provided.watch, PCode::LinkKind::Splittable, {PCode::OperationKind::Read}};
    shape.interfaces = {watch, watch, InterfaceShape{PCode::InterfaceRole::Exported, provided.program, PCode::LinkKind::Fused, oneWrite}};
    return shape;
  }
  if (_file.size() == 1 && _file[0] == VIEW_COMPONENT)
  {
    shape.interfaces = {
      InterfaceShape{PCode::InterfaceRole::Imported,
                     provided.view,
                     PCode::LinkKind::Splittable,
                     {PCode::OperationKind::Read, PCode::OperationKind::Read}},
      InterfaceShape{PCode::InterfaceRole::Imported, TALLY_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Exported, provided.program, PCode::LinkKind::Fused, oneWrite},
    };
    return shape;
  }
  if (_file.size() == 1 && _file[0] == VAULT_COMPONENT)
  {
    shape.interfaces = {
      InterfaceShape{
        PCode::InterfaceRole::Imported, provided.value, PCode::LinkKind::Fused, {PCode::OperationKind::Read, PCode::OperationKind::Write}},
      InterfaceShape{PCode::InterfaceRole::Imported,
                     provided.content,
                     PCode::LinkKind::Fused,
                     {PCode::OperationKind::Read, PCode::OperationKind::Read, PCode::OperationKind::Write}},
      InterfaceShape{PCode::InterfaceRole::Exported, VAULT_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
    };
    return shape;
  }
  if (_file.size() == 1 && _file[0] == LEDGER_COMPONENT)
  {
    shape.interfaces = {InterfaceShape{PCode::InterfaceRole::Exported, LEDGER_INTERFACE, PCode::LinkKind::Splittable, writeThenRead}};
    return shape;
  }
  if (_file.size() == 1 && _file[0] == FRONT_COMPONENT)
  {
    shape.interfaces = {
      InterfaceShape{PCode::InterfaceRole::Exported, FRONT_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Imported, HELPER_INTERFACE, PCode::LinkKind::Fused, oneWrite},
      InterfaceShape{PCode::InterfaceRole::Imported, provided.console, PCode::LinkKind::Fused, oneWrite},
    };
    return shape;
  }
  if (_file.size() == 1 && _file[0] == HELPER_COMPONENT)
  {
    shape.memoryBytes = 8192;
    shape.frameSlotCount = 32;
    shape.interfaces = {
      InterfaceShape{PCode::InterfaceRole::Imported, provided.counter, PCode::LinkKind::Fused, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Imported, LEDGER_INTERFACE, PCode::LinkKind::Splittable, writeThenRead},
      InterfaceShape{PCode::InterfaceRole::Exported, HELPER_INTERFACE, PCode::LinkKind::Fused, oneWrite},
    };
    return shape;
  }
  return std::nullopt;
}

/// What an instance answers to its start: it holds each component against its shape, as InstanceCore does.
[[nodiscard]] Encoding::RuntimeToInstanceAnswer AnswerToStart(const Encoding::StartInstance& _start) noexcept;

/// The files of the app this world publishes.
[[nodiscard]] inline std::vector<std::vector<std::uint8_t>> EveryComponent()
{
  return {{TALLY_COMPONENT}, {VAULT_COMPONENT}, {CALLER_COMPONENT}, {LEDGER_COMPONENT}, {FRONT_COMPONENT}, {HELPER_COMPONENT}};
}

/// An app, before it is published: its manifest, and the file of each component in the manifest's order.
struct AppToPublish
{
  Encoding::AppManifest manifest;
  std::optional<Encoding::PublisherSignature> publisher;
  std::vector<std::vector<std::uint8_t>> files;
};

/// The app of these components, with a link for each import that one of them exports.
[[nodiscard]] AppToPublish MakeApp(const std::vector<std::vector<std::uint8_t>>& _files, std::uint64_t _version = 1);

/// For a result that changes nothing in a test whichever way it went.
template <class Result> void Disregard(const Result& /*result*/) noexcept {}

[[nodiscard]] inline std::vector<std::uint8_t> Bytes64(std::uint64_t _value) noexcept
{
  std::vector<std::uint8_t> bytes;
  for (std::uint32_t shift = 0; shift < 64; shift += 8)
  {
    bytes.push_back(static_cast<std::uint8_t>(_value >> shift));
  }
  return bytes;
}

[[nodiscard]] inline std::uint64_t Number64(std::span<const std::uint8_t> _bytes, std::size_t _offset = 0) noexcept
{
  std::uint64_t value = 0;
  for (std::size_t index = 0; index < 8 && _offset + index < _bytes.size(); ++index)
  {
    value |= static_cast<std::uint64_t>(_bytes[_offset + index]) << (8 * index);
  }
  return value;
}

// ── What an instance runs ──

/// The answer to a call an app made.
struct AppReply
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::vector<std::uint8_t> values;
};

struct AppCall
{
  std::uint64_t handle = 0;
  std::uint32_t operation = 0;
  std::vector<std::uint8_t> values;
  bool isSplittable = false;
  /// A retry asks again for the last call through its handle as the same write, and a lookup asks what became of it.
  PCode::CallAttempt attempt = PCode::CallAttempt::First;
};

struct AppReturn
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::vector<std::uint8_t> values;
};

struct AppFault
{
};

using AppStep = std::variant<AppCall, AppReturn, AppFault>;

/// An app: what it does next in an operation, given the answers it has had so far. It is asked again from the start
/// whenever the operation is entered again, and so has to be deterministic between calls, as a component has.
/// Its arguments: the place of the export that is entered in the component's list, the operation, its values, and the
/// answers so far.
using App = std::function<AppStep(std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>&)>;

/// An instance's process, as far as the runtime can tell one from the real program (InstanceCore).
struct FakeInstance
{
  std::uint8_t component = 0;
  bool isEntered = false;
  Encoding::EnterInstance entered;
  std::vector<AppReply> replies;
  std::uint64_t splittableCount = 0;
  std::map<std::uint64_t, std::uint64_t> lastNumbers; // of the last call through each handle that was no retry and no lookup
};

/// What an instance does next in the operation it is in: a call out, or the end of the operation.
using InstanceMove = std::variant<Encoding::CallOut, Encoding::InstanceEntered>;

// ── What lasts ──

struct StoredObject
{
  std::vector<std::uint8_t> creation;
  Encoding::CreateObject created;
  std::vector<Encoding::StoredVersion> versions;
  std::vector<std::optional<Crypto::Hash256>> versionIntents;
  std::vector<Crypto::Hash256> heads;
  std::uint8_t component = 0;
};

/// The other machine's object: it posts an amount once for each intent, and remembers what it answered.
struct Ledger
{
  std::int64_t total = 0;
  std::map<Crypto::Hash256, std::int64_t> posts;   // by intent: what was asked
  std::map<Crypto::Hash256, std::int64_t> answers; // and the total that was answered
  std::set<Crypto::Hash256> firstSends;            // intents that arrived unmarked
  bool sawOtherContents = false;                   // one intent with two amounts
  bool sawRetryOfUnknown = false;                  // a marked retry of an intent never seen
  bool sawWrongReceiver = false;                   // a call for an object it does not host
  bool sawPostDenied = false;                      // a component was told that a post the ledger has did not happen
};

class World
{
public:
  World() noexcept;

private:
  struct Fresh
  {
  };
  /// The world as it is before any test changed it, made once.
  explicit World(Fresh) noexcept;

public:
  // What a test turns.
  bool isLinkUp = true;
  bool placementRulesAllOut = false;                                          // it answers that no host may be given the work
  Encoding::TaskSensitivity sensitivity = Encoding::TaskSensitivity::Unknown; // what the broker says of every task
  std::vector<Encoding::RankHosts> askedRankings;                             // every one asked for, in order
  std::optional<Encoding::DevicesKnown> devices;                              // yours, for whoever reads the workspace; none asks again
  std::vector<Encoding::RootKeyRequest> rootKeyAsks; // what was asked at the desk for root keys, which answers nothing
  std::uint64_t sendCount = 0;                       // of the calls the broker was asked to send, over all runs
  std::set<std::uint64_t> lostReplies;               // which of them arrive and are served, while their answer never comes back
  std::set<std::uint64_t> downSends;                 // which of them find no way to the other machine
  std::map<std::uint64_t, AppReply> sendAnswers;     // which of them get this answer and do nothing
  std::set<std::uint64_t> lateSends;                 // which of them are answered only after the instance's own call has timed out
  std::set<std::uint64_t> conflicts;                 // which commits of a version find that the heads moved
  std::uint64_t commitCount = 0;
  std::uint64_t createdCount = 0;     // the objects this device made
  std::set<std::uint64_t> lostWrites; // which writes of the runtime's to the store are made and never answered
  std::set<std::uint64_t> lateWrites; // and which are made only long after they ended without an answer
  std::uint64_t writeCount = 0;
  // Calls the broker hands back because they are for this machine, counted as they are asked for.
  std::uint64_t localSendCount = 0;
  std::vector<std::optional<Crypto::Hash256>> localSendTasks; // the task the runtime said each of them is made in
  std::set<std::uint64_t> lostLocalReplies;                   // served, while the answer never comes back
  std::set<std::uint64_t> lateLocalSends;                     // on their way for so long that nobody waits for the answer any more
  std::vector<Encoding::ServeCall> localCalls;                // every one, in order
  std::vector<Encoding::SendCall> localSends;                 // as the runtime asked for them
  // What is asked for an agent, and from which such question on it has been stopped.
  std::vector<Encoding::ReadAsAgent> agentReads;
  std::optional<Crypto::Hash256> agentMayRead; // the one object, or every one
  bool isNextAgentReadLate = false;            // the answer to the next such question takes the rig's `lateNanoseconds`
  std::size_t agentReadsMax = std::numeric_limits<std::size_t>::max();
  std::uint32_t epochEndedCount = 0;              // how many commits of a version the broker refuses because the epoch has ended
  bool hasLaterEpoch = false;                     // objects are written under the later epoch from now on, and under the first no more
  std::uint64_t commitsBeforeLaterEpoch = 0;      // it begins at this commit of a version, where it is not zero
  std::set<Crypto::Hash256> droppedChunks;        // a cache device's store let these go, and fetches one again when it is read
  std::map<Crypto::Hash256, std::uint64_t> reads; // how often each chunk was read
  std::set<Crypto::Hash256> givenUpChunks;        // the store gave these up, as of an old version, and says so
  bool isReadKeyRefused = false;                  // the broker has no wrap of an epoch's key for this device, and nobody gives one
  std::uint64_t readKeyAskCount = 0;
  App tallyApp;
  App vaultApp;
  App callerApp; // and of the app's view
  App frontApp;
  std::map<Crypto::Hash256, Encoding::ChangeVerdict> verdicts; // of changes the broker does not admit
  bool isKeyGivenAtStart = true;                               // the runtime has its keeping key before the first call comes
  std::vector<Encoding::GrantedCapability> grantedFirst;       // to the objects here, before what they always hold

  /// What the broker takes the time to be. Whoever runs the world sets it before the broker is asked.
  std::uint64_t brokerNanoseconds = std::uint64_t{1'800'000'000} * 1'000'000'000;

  // What lasts through a crash of the runtime.
  std::map<Crypto::Hash256, std::vector<std::uint8_t>> kept;
  std::map<Crypto::Hash256, Encoding::ServedIntent> served;
  std::uint64_t forgottenThroughSeconds = 0; // the store's mark (ADR-115), which lasts as what it covers does not
  std::uint64_t forgetCount = 0;             // how often the runtime asked the store to forget
  std::map<Crypto::Hash256, StoredObject> objects;
  std::map<Crypto::Hash256, std::vector<std::uint8_t>> chunks;
  Ledger ledger;
  std::uint64_t chainNumber = 0;
  Crypto::Hash256 chainEnd{};

  // What does not.
  std::set<std::uint64_t> instances;
  std::vector<std::string> console;
  std::vector<Encoding::StartInstance> started;                // every instance, in order, as it was told to start
  Crypto::Hash256 programIntent{};                             // what the caller runs under
  std::uint64_t recordEnterCount = 0;                          // how often an instance entered the tally's Record
  std::uint64_t startingCallCount = 0;                         // how many calls came for that may start it, which a lookup may not
  std::map<std::uint64_t, std::vector<AppReply>> toldToCaller; // every answer the caller's component got, by its call's number

  /// Every process of the installation ended and started again.
  void Restart() noexcept;

  /// Publishes a version of the app that follows the changes named, or the heads the store has where none are. Answers
  /// with the change's name. Nothing is checked here: what the runtime makes of it is what is tested.
  Crypto::Hash256 Publish(const AppToPublish& _app, std::vector<Crypto::Hash256> _follows = {});
  Crypto::Hash256 PublishContents(const std::vector<std::vector<std::uint8_t>>& _contents, std::vector<Crypto::Hash256> _follows = {},
                                  std::uint32_t _contentVersion = Encoding::APP_CONTENT_VERSION);
  /// The newest version of an app once more, over the heads of this one or of another.
  void Republish(const Crypto::Hash256& _app);
  void CopyVersion(const Crypto::Hash256& _from, const Crypto::Hash256& _to);
  /// Puts an object into the store as another device made it.
  void AddObject(const Creation& _creation, std::uint8_t _component = 0) noexcept;
  /// A version of an object that no app wrote, over its heads. Answers with the change's name.
  Crypto::Hash256 WriteObject(const Crypto::Hash256& _object, std::span<const std::uint8_t> _content, std::uint32_t _contentVersion = 1);

  /// Takes every publication away, as if none had been made.
  void Unpublish() noexcept;

  /// Writes the record that has the installation start the caller, as the fixture tool does.
  void StartCaller(std::vector<Encoding::ProgramImport> _imports,
                   const Encoding::Principal& _holder = {.kind = Encoding::PrincipalKind::Device, .name = EDGE}) noexcept;
  void StartCaller() noexcept;

  /// A call the broker was asked to send that is for an object on this machine: what goes with it is made durable, and
  /// the call comes back as one to serve. Nothing where it is for another machine.
  [[nodiscard]] std::optional<Encoding::ServeCall> TakeLocalCall(const Encoding::SendCall& _send) noexcept;

  /// Answers a call of the runtime's to a service, or nothing where no answer comes before the call's deadline.
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> Serve(RuntimeServiceCore::Neighbor _to,
                                                               std::span<const std::uint8_t> _record) noexcept;

  /// Runs the instance's app as far as its next call out or its end.
  [[nodiscard]] InstanceMove NextMove(FakeInstance& _instance) noexcept;

  /// How many versions an object has beyond its creation, and how many of them belong to this intent.
  [[nodiscard]] std::size_t VersionCount(const Crypto::Hash256& _object) const noexcept;
  [[nodiscard]] std::size_t VersionCount(const Crypto::Hash256& _object, const Crypto::Hash256& _intent) const noexcept;
  /// The sum a merge counter's versions hold.
  [[nodiscard]] std::int64_t CounterValue(const Crypto::Hash256& _object) const noexcept;

private:
  Crypto::Hash256 CommitContents(const Crypto::Hash256& _object, std::uint32_t _objectType,
                                 const std::vector<std::vector<std::uint8_t>>& _contents, std::vector<Crypto::Hash256> _follows,
                                 std::uint32_t _contentVersion);
  [[nodiscard]] std::vector<std::uint8_t> ServeStore(const Encoding::RuntimeToStore& _request) noexcept;
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> ServeBroker(const Encoding::RuntimeToBroker& _request) noexcept;
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Commit(const Encoding::CommitVersion& _commit) noexcept;
  [[nodiscard]] std::optional<Encoding::RuntimeToBrokerAnswer> Send(const Encoding::SendCall& _send) noexcept;
  [[nodiscard]] std::vector<std::uint8_t> ServeLauncher(const Encoding::LauncherCall& _call) noexcept;
};

} // namespace Neuron::RuntimeServiceCoreTests
