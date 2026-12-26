// RuntimeServiceCore/RuntimeCore.h
//
// What the runtime's service decides (Design/Platform.md, "What NeuronCore is on a machine"; ADR-060, ADR-061): which
// call an activation serves, the intent it belongs to, what the instance may reach, what is committed with its answer,
// and what is sent again for an intent an object has kept.
//
// It touches no port and reads no clock. Calls and answers go in and come out as the records of ADR-111, and the time
// is handed in, so every order of answers, every lost answer and a crash at any point can be tried in a test.
// RuntimeProgram joins one to a port's channels.
//
// It keeps nothing that has to outlive it. Whatever must survive a crash is in the object store before anything rests
// on it, and a core that starts reads it back.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Change.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/StartedPrograms.h"
#include "Ipc/CallEvent.h"
#include "Ipc/Frame.h"
#include "RuntimeServiceCore/AppLoading.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/LargeContent.h"
#include "RuntimeServiceCore/PlacementKnowledge.h"
#include "RuntimeServiceCore/PlacementPlan.h"
#include "RuntimeServiceCore/ResultCheck.h"
#include "RuntimeServiceCore/RuntimeRecords.h"
#include "RuntimeServiceCore/ViewHanding.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// Who is at the other end of a channel of the runtime's.
enum class Neighbor : std::uint8_t
{
  Broker,
  Store,
  Placement,
  Launcher,
  Instance,
  Screen // the runtime's view of the workspace has its calls, and the core none
};

/// The time, as the port gave it when something happened.
/// R8: a public aggregate, so plain fields.
struct Moment
{
  std::uint64_t monotonicNanoseconds = 0;
  std::int64_t wallNanoseconds = 0;
};

/// The interfaces the runtime itself stands behind, by the hash of each one's description (ADR-061).
/// R8: a public aggregate, so plain fields.
struct ProvidedInterfaces
{
  Crypto::Hash256 console{};
  Crypto::Hash256 counter{};
  Crypto::Hash256 value{};
  Crypto::Hash256 content{};
  Crypto::Hash256 keeper{};
  Crypto::Hash256 kept{};    // exported by a component, and called by the runtime
  Crypto::Hash256 watch{};   // for a program the installation starts
  Crypto::Hash256 view{};    // for one that is started when the person opens its app
  Crypto::Hash256 program{}; // exported by such a program, and entered by the runtime
};

/// The hashes of Apps/Nc's headers as ncc writes them.
[[nodiscard]] ProvidedInterfaces StandardInterfaces() noexcept;

/// What each of them is, in the role that a component has it in. An import of one needs no link in its app's manifest.
[[nodiscard]] std::vector<PCode::InterfaceShape> KnownInterfaces(const ProvidedInterfaces& _interfaces) noexcept;

/// R8: a public aggregate, so plain fields.
struct RuntimeSettings
{
  ProvidedInterfaces interfaces = StandardInterfaces();
  std::size_t waitingCallsMax = 16; // for one object; one more is *busy*
  /// The longest end of an intent this receiver accepts, counted from now.
  std::uint64_t longestEndSeconds = std::uint64_t{7} * 24 * 3600;
  /// The skew the freshness rule allows between two of your devices. A lookup is told that an intent never happens only
  /// once this much more than its end has passed (ADR-116). The broker's freshness period is as long.
  std::uint64_t skewSeconds = std::uint64_t{24} * 3600;
  /// The latest end of any intent this device has forgotten. The store keeps it (ADR-115): the core reads it at each
  /// start before it serves a call, and takes the higher of the two.
  std::uint64_t forgottenThroughSeconds = 0;
  /// How long the record of an intent stays after its end and the skew, so that a lookup that comes late is still
  /// answered with what happened (ADR-115). Thirty days: longer than a device is usually away.
  std::uint64_t keepRecordsSeconds = std::uint64_t{30} * 24 * 3600;
  /// When records are looked through for what may be forgotten: this long after a start, and then at this interval.
  /// What goes is a month old, so nothing is lost by looking late, and a start is not made slower by it. NO_DEADLINE as
  /// the first switches forgetting off.
  std::uint64_t forgetFirstNanoseconds = std::uint64_t{2} * 3600 * 1'000'000'000;
  std::uint64_t forgetEveryNanoseconds = std::uint64_t{24} * 3600 * 1'000'000'000;
  /// Of how many intents the core remembers that a write of theirs may still arrive at the store.
  std::size_t unsettledIntentsMax = 4096;
  /// The end a kept intent is given at the first attempt that is sent.
  std::uint64_t keptEndNanoseconds = std::uint64_t{24} * 3600 * 1'000'000'000;
  /// How long one wait for a device is, and the least time between two attempts of a kept intent.
  std::uint64_t awaitNanoseconds = std::uint64_t{30} * 1'000'000'000;
  std::uint64_t attemptGapNanoseconds = 1'000'000'000;
  /// How long a view may go on once it was told that it is closed.
  std::uint64_t viewEndNanoseconds = std::uint64_t{5} * 1'000'000'000;
  /// The deadline of the call that tells an object what became of an intent it kept.
  std::uint64_t deliveryNanoseconds = std::uint64_t{30} * 1'000'000'000;
  /// The end of the intents under which a program the installation starts writes, counted from the first send of each.
  std::uint64_t programEndNanoseconds = std::uint64_t{24} * 3600 * 1'000'000'000;
  /// How much an activation's changes to a large content may take in memory before some of it is sealed and stored.
  std::uint64_t openContentBytesMax = std::uint64_t{8} * 1024 * 1024;
  /// Where a large content is cut, which only a test has otherwise.
  Crypto::CutBounds cutBounds = {};
};

/// A call the runtime makes. Its answer or its end comes back with the tag.
/// R8: a public aggregate, so plain fields.
struct OutgoingCall
{
  Neighbor to = Neighbor::Broker;
  std::uint64_t instance = 0; // for an instance, its number
  std::uint64_t tag = 0;
  std::vector<std::uint8_t> record;
  std::uint64_t deadlineNanoseconds = 0;
};

/// The answer to a call that arrived.
/// R8: a public aggregate, so plain fields.
struct OutgoingAnswer
{
  Neighbor to = Neighbor::Broker;
  std::uint64_t instance = 0;
  std::uint64_t call = 0;
  std::vector<std::uint8_t> record;
};

/// One line for the console.
struct ConsoleText
{
  std::string text;
};

/// What an app's view shows from now on, in the frame of its app.
/// R8: a public aggregate, so plain fields.
struct ViewShown
{
  Crypto::Hash256 app{};
  std::vector<std::uint8_t> list; // an app wrote it: only the confined screen reads it
};

/// A view to open: whose, in which task, and what it can be handed there (RuntimeServiceCore/ViewHanding.h).
/// R8: a public aggregate, so plain fields.
struct ViewToOpen
{
  Crypto::Hash256 app{};
  Crypto::Hash256 task{};
  Crypto::Hash256 version{}; // the change that published what was looked at. No other version is run
  Crypto::Hash256 device{};  // this one, as which it calls
  bool isNode = false;       // it calls by the tokens it holds
  std::vector<ViewObject> objects;
  ViewChoices chosen;
  std::int32_t widthSteps = 0; // of its frame
  std::int32_t heightSteps = 0;
};

/// The view that was open ended, whether it was asked to or not.
struct ViewEnded
{
  Crypto::Hash256 app{};
  PCode::Outcome outcome = PCode::Outcome::Done; // of its run
  std::uint32_t detail = 0;
};

/// The runtime has done with an instance's channel.
struct InstanceDropped
{
  std::uint64_t instance = 0;
};

using Output = std::variant<OutgoingCall, OutgoingAnswer, ConsoleText, InstanceDropped, ViewShown, ViewEnded>;

/// What NcView tells an app that the person did, by the numbers of Apps/Nc/NcView.h.
enum class ViewEventKind : std::uint32_t
{
  Room = 1,
  Pressed,
  Released,
  Scrolled,
  Key,
  Text,
  Focus,
  PressesLost,
  Refused,
  Closed
};

/// R8: a public aggregate, so plain fields.
struct ViewEvent
{
  static constexpr std::uint32_t NO_TEXT = 0xFFFF'FFFFu;
  static constexpr std::uint32_t SHIFT = 1;
  static constexpr std::uint32_t CONTROL = 2;
  static constexpr std::uint32_t ALTERNATE = 4;
  static constexpr std::uint32_t REPEATED = 8;

  ViewEventKind kind = ViewEventKind::PressesLost;
  std::uint32_t item = 0;
  std::uint32_t textOffset = NO_TEXT;
  std::uint32_t button = 0;
  std::uint32_t key = 0;
  std::uint32_t modifiers = 0;
  std::int32_t across = 0;
  std::int32_t down = 0;
  std::vector<std::uint8_t> text = {};
};

class RuntimeCore
{
public:
  explicit RuntimeCore(const RuntimeSettings& _settings = {}) noexcept;

  /// The first thing, once: reads back what an earlier run of the service kept.
  void Start(const Moment& _now) noexcept;

  /// A call from a neighbor, to be answered once.
  void OnCall(Neighbor _from, std::uint64_t _instance, std::uint64_t _call, std::uint64_t _deadlineNanoseconds,
              std::span<const std::uint8_t> _record, const Moment& _now) noexcept;
  void OnAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record, const Moment& _now) noexcept;
  void OnCallEnded(std::uint64_t _tag, Ipc::CallEnd _end, const Moment& _now) noexcept;

  /// The launcher handed over an instance's channel, or the channel closed.
  void OnInstanceChannel(std::uint64_t _instance, const Moment& _now) noexcept;
  void OnInstanceGone(std::uint64_t _instance, const Moment& _now) noexcept;

  void OnTime(const Moment& _now) noexcept;

  /// What the core wants done, in order. Taken once.
  [[nodiscard]] std::vector<Output> TakeOutputs() noexcept;

  /// When OnTime has something to do, on the monotonic clock.
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

  /// Whether a call is being served in the instance by this number. A channel for any other is nobody's.
  [[nodiscard]] bool HasInstance(std::uint64_t _instance) const noexcept;

  /// The intents objects have kept here and have not been told the end of, by the name their record has in the store. They
  /// are valid until the next call of this core.
  [[nodiscard]] std::vector<const KeptIntentRecord*> KeptIntents() const noexcept;

  /// The objects that something running here may have written since this was last asked, each once. The store announces
  /// only what came from another device.
  [[nodiscard]] std::vector<Crypto::Hash256> TakeWrittenObjects() noexcept;

  /// What the workspace says about where work runs, as it is known from now on.
  void SetPlacementKnowledge(PlacementKnowledge _knowledge) noexcept;
  /// Why the last call to this object from here went where it did, or null where there was none. Valid until the next
  /// call of this core.
  [[nodiscard]] const PlacementExplained* PlacementOf(const Crypto::Hash256& _object) const noexcept;
  /// How far other devices are, in microseconds there and back, as the broker measured it since this was last asked.
  [[nodiscard]] std::map<Crypto::Hash256, std::uint64_t> TakeMeasuredLatencies() noexcept;

  /// Opens the view of an app, in place of the one that is open. It is a new run each time.
  void OpenView(ViewToOpen _view, const Moment& _now) noexcept;
  /// Tells the open view to end, and ends it when it doesn't.
  void CloseView(const Moment& _now) noexcept;
  /// Something the person did in the frame of the view that is open.
  void OnViewEvent(ViewEvent _event, const Moment& _now) noexcept;

  /// The launcher asked the service to stop, and the answer to that is among the outputs.
  [[nodiscard]] bool IsStopping() const noexcept;

private:
  /// What an answer that is waited for is the answer to.
  enum class What : std::uint8_t
  {
    ServedIntent,
    ActivationRecord,
    Object,
    Capabilities,
    App,
    Target,
    Launch,
    InstanceStart,
    Enter,
    Changes,
    Judge,
    Chunk,
    ReadEpoch,
    RecordStart,
    Hosts,
    Plan,
    Rank,
    Send,
    Epoch,
    KeepChunk,
    Commit,
    CommitKept,
    Close,
    Ignored,
    KeepingKey,
    ListKept,
    ReadKept,
    KeptHosts,
    KeptPlan,
    KeptRank,
    KeptSend,
    KeptAwait,
    KeptResolve,
    ReadPrograms,
    WatchAllowed,
    WatchObject,
    WatchHosts,
    WatchSync,
    CheckLaunch,
    CheckStart,
    CheckEnter,
    ReadMark,
    ForgetListServed,
    ForgetListKept,
    ForgetReadKept,
    Forget,
    ReadPieceEpoch,
    ReadPiece,
    FetchPiece
  };

  struct Waiting
  {
    What what = What::Ignored;
    std::uint64_t serving = 0; // or zero
    Crypto::Hash256 kept{};    // the name of a kept intent's record, where it is one's
  };

  enum class Stage : std::uint8_t
  {
    Queued,
    Records,
    Object,
    Preparing, // the app and what its links lead to, the capabilities, the instance's process and its channel
    Starting,
    Entered,
    Sealing,
    Committing
  };

  struct ConsoleBinding
  {
  };
  struct CounterBinding
  {
  };
  struct ValueBinding
  {
  };
  struct ContentBinding
  {
  };
  struct KeeperBinding
  {
  };
  struct RemoteBinding
  {
    Encoding::RemoteCapability capability;
    Crypto::Hash256 interfaceHash{};
    std::vector<PCode::OperationKind> operations;
  };
  /// An object's state as a program was last told it (ADR-061).
  struct WatchBinding
  {
    Crypto::Hash256 object{};
    std::uint64_t version = 0; // zero until it was read once
    std::uint64_t changeCount = 0;
    bool isNotYetSynced = false;
    std::uint32_t pendingCount = 0;
  };
  /// The frame of the app, with what the person did in it and the app has not been told yet.
  struct ViewBinding
  {
    std::vector<ViewEvent> events; // never many, and a deque may throw when it is moved
  };
  using Binding =
    std::variant<ConsoleBinding, CounterBinding, ValueBinding, ContentBinding, KeeperBinding, RemoteBinding, WatchBinding, ViewBinding>;

  /// The object's content as the activation started from it.
  struct StartContent
  {
    std::int64_t counter = 0;
    std::vector<std::uint8_t> value;
    bool isLarge = false;              // it is in pieces, and `value` has nothing
    std::optional<LargeContent> large; // until the activation takes it over
  };

  /// What is being read to work a base out.
  struct ContentReading
  {
    std::uint64_t nextChange = 0;
    std::uint64_t firstChange = 0;                 // of those looked through now
    std::uint64_t endChange = 0;                   // and the one after their last
    std::vector<Encoding::StoredVersion> versions; // those read and not yet judged or summed
    std::vector<Encoding::ManifestChunk> chunks;   // of admitted versions, still to read, in order
    std::size_t nextChunk = 0;
    std::vector<Encoding::ManifestChunk> pieces; // of a large content, whose layout is the one chunk that is read
    bool isLast = false;
    StartContent base;
  };

  /// A call an instance made that the runtime has not answered yet.
  struct CallOutState
  {
    std::uint64_t call = 0; // the IPC's number for it
    std::uint64_t deadlineNanoseconds = 0;
    Encoding::CallOut request;
    std::size_t binding = 0;
    Crypto::Hash256 object{}; // the active object it leads to, where it leads to one
    Crypto::Hash256 fingerprint{};
    bool isWrite = false;
    std::optional<PlacementPlan> plan = std::nullopt; // until its hosts are ranked
    std::vector<Crypto::Hash256> candidates;
    std::size_t nextCandidate = 0;
    bool isRetrySend = false;
    std::uint64_t endsAtNanoseconds = 0; // of the intent, as the note of its first send has it
  };

  /// The last write an activation sent across a splittable link, which is what it may keep.
  struct LastWrite
  {
    std::uint64_t callNumber = 0;
    PCode::Outcome outcome = PCode::Outcome::Done;
    std::size_t binding = 0;
    std::uint32_t operation = 0;
    std::vector<std::uint8_t> values;
    std::optional<Crypto::Hash256> receiver; // where it was sent, if it was
    std::uint64_t endsAtNanoseconds = 0;     // and the end it was sent with
    bool isKept = false;
  };

  struct Serving
  {
    std::uint64_t id = 0;
    std::optional<std::uint64_t> brokerCall;         // none for a call the runtime makes itself
    std::optional<Crypto::Hash256> delivered;        // the kept intent's record this tells the object of
    std::optional<Encoding::StartedProgram> program; // where it is no call but a program the installation starts
    std::uint64_t programNumber = 0;                 // its place in the record, from 1
    std::optional<ViewToOpen> view;                  // where the program is a view, whose task is its label (ADR-088)
    bool isHanded = false;                           // it knows what its imports lead to
    std::uint64_t deadlineNanoseconds = 0;
    Encoding::ServeCall call;
    Crypto::Hash256 object{};
    std::optional<Crypto::Hash256> intent;
    std::uint64_t endsAtNanoseconds = 0;
    Stage stage = Stage::Queued;
    std::uint32_t waitingCount = 0;

    std::optional<Encoding::ServedIntent> served;
    ActivationRecord record;
    bool hasRecord = false; // the store holds one
    Encoding::CreateObject creation;
    Encoding::ActiveBinding binding; // the creation's, which an object that is served has
    std::vector<Encoding::GrantedCapability> granted;
    std::optional<AppLoading> app;
    std::vector<Crypto::Hash256> targets;                              // the objects its links may lead to, and those a program watches
    std::map<Crypto::Hash256, Encoding::ActiveBinding> targetBindings; // of those that are active objects known here
    std::size_t nextTarget = 0;
    std::optional<Crypto::Hash256> task; // of a program: the task of the objects it was handed
    bool hasTarget = false;              // one of them was found, so `task` says what the others have to be of
    std::uint64_t instance = 0;
    std::vector<ViewEvent> eventsBefore; // what a view is told first, once it is bound
    bool isLaunched = false;
    bool hasChannel = false;
    bool hasInstanceEnded = false;
    std::vector<Binding> handles;
    std::uint32_t exportIndex = 0;
    std::string consoleLine;

    bool hasSentWrite = false;
    std::optional<std::int64_t> stagedAdd;
    std::optional<std::vector<std::uint8_t>> stagedValue;
    std::vector<KeptIntentRecord> stagedKept;
    std::set<std::uint64_t> unsentCalls; // writes whose every attempt ended *unreachable*
    std::optional<LastWrite> lastWrite;
    std::optional<CallOutState> callOut;
    bool isWatchReading = false; // the state a watch waits for is being read
    bool isWatchStale = false;   // and something changed meanwhile
    std::uint64_t watchChangeCount = 0;
    std::optional<StartContent> base;
    std::optional<ContentReading> reading;
    std::optional<LargeContent> content; // once NcContent was used
    bool isContentChanged = false;
    std::optional<Encoding::ManifestChunk> wantedPiece; // of `content`, while it is being read
    std::vector<Encoding::ManifestChunk> toFetch;       // pieces of it that the store may have dropped
    bool hasFetched = false;
    StoredAnswer answer;
    Encoding::EpochFound epoch;  // the epoch and the writer the content was sealed under; never the key
    bool hasSealedAgain = false; // the epoch ended once between the sealing and the commit
  };

  /// An intent an object has kept, as the runtime sends it.
  struct Kept
  {
    KeptIntentRecord record; // as the store holds it
    bool isBusy = false;
    std::uint64_t retryAtNanoseconds = 0;
    std::optional<PlacementPlan> plan = std::nullopt; // until its hosts are ranked
    std::vector<Crypto::Hash256> candidates;
    std::size_t nextCandidate = 0;
    KeptIntentRecord sending; // the record as the attempt under way writes it
  };

  struct ObjectQueue
  {
    std::optional<std::uint64_t> active;
    std::deque<std::uint64_t> waiting;
  };

  // ── Calls and answers ──
  std::uint64_t Ask(Neighbor _to, std::uint64_t _instance, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record,
                    std::uint64_t _deadlineNanoseconds, const Waiting& _waiting) noexcept;
  void AskFor(Serving& _serving, Neighbor _to, std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> _record,
              What _what) noexcept;
  void Settle() noexcept;
  void Handle(std::uint64_t _tag, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void HandleServing(Serving& _serving, What _what, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void HandleKept(Kept& _kept, What _what, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void HandleStartup(What _what, const Crypto::Hash256& _name, std::span<const std::uint8_t> _record) noexcept;

  // Forgetting served intents and the time they are judged by (RuntimeServiceCore/Forgetting.cpp, ADR-115).
  /// The broker said what it takes the time to be.
  void TakeBrokersTime(std::uint64_t _timeNanoseconds) noexcept;
  /// The time an intent's end is judged by: what the broker said last, and the steady time since. Never behind the
  /// broker's time floor as it was then.
  [[nodiscard]] std::uint64_t TimeNanoseconds() const noexcept;
  void AskMark() noexcept;
  /// Whether an answer that came in is the forgetting's, which then took it.
  [[nodiscard]] bool TakeForForgetting(const Waiting& _waiting, std::span<const std::uint8_t> _record,
                                       std::optional<Ipc::CallEnd> _end) noexcept;
  void StartForgetting() noexcept;
  void ListServedToForget(const std::optional<Crypto::Hash256>& _after) noexcept;
  void ListKeptToForget(const Crypto::Hash256& _after) noexcept;
  void ForgetWhatWasFound() noexcept;
  void EndForgetting(std::uint64_t _nextAfterNanoseconds) noexcept;

  // ── What the store holds of the runtime's own (ADR-073) ──
  void AskKeepingKey() noexcept;
  [[nodiscard]] std::vector<std::uint8_t> SealedRecord(const Crypto::Hash256& _name, const RuntimeRecord& _record) const noexcept;
  [[nodiscard]] std::optional<RuntimeRecord> OpenedRecord(const Crypto::Hash256& _name,
                                                          std::span<const std::uint8_t> _sealed) const noexcept;
  [[nodiscard]] std::vector<std::uint8_t> SealedReply(const Crypto::Hash256& _intent, const StoredAnswer& _answer) const noexcept;

  // ── Serving a call ──
  /// Starts one, and returns the number of its serving. `_intent` is the one it runs under.
  std::uint64_t StartProgram(std::uint64_t _number, const Crypto::Hash256& _intent, Encoding::StartedProgram _program) noexcept;
  void OnServeCall(std::uint64_t _call, std::uint64_t _deadlineNanoseconds, Encoding::ServeCall _request) noexcept;
  void Enqueue(Serving _serving) noexcept;
  void Admit(Serving& _serving) noexcept;
  void Begin(Serving& _serving) noexcept;
  void JudgeRecords(Serving& _serving) noexcept;
  void AnswerFromRecord(Serving& _serving) noexcept;

  // ── Looking an outcome up (ADR-116) ──
  [[nodiscard]] static bool WritesToTheStore(const Serving& _serving, What _what) noexcept;
  void JudgeLookUp(Serving& _serving) noexcept;
  void Close(Serving& _serving) noexcept;
  void OnClosed(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void LeaveUnsettled(const Serving& _serving) noexcept;
  void LeaveUnsettledWhatIsOut(const Serving& _serving) noexcept;
  void LookUpRemote(Serving& _serving, const SentNote* _note) noexcept;
  void OnLookedUp(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail, std::vector<std::uint8_t> _values) noexcept;
  void ReadObject(Serving& _serving) noexcept;
  void Prepare(Serving& _serving) noexcept;
  [[nodiscard]] std::uint64_t NextInstanceNumber() noexcept;
  void Launch(Serving& _serving) noexcept;
  void StartInstanceIfReady(Serving& _serving) noexcept;
  void ContinueApp(Serving& _serving) noexcept;
  void ListTargets(Serving& _serving, const LoadedApp& _app) noexcept;
  void ReadNextTarget(Serving& _serving) noexcept;
  [[nodiscard]] PCode::Detail BindInstance(Serving& _serving, const LoadedApp& _app, Encoding::StartInstance& _outStart) noexcept;
  [[nodiscard]] PCode::Detail FindExport(Serving& _serving, const Encoding::AppComponent& _entry) noexcept;
  [[nodiscard]] std::expected<Binding, PCode::Detail> BindImport(const Serving& _serving, const LoadedApp& _app, std::uint32_t _component,
                                                                 const PCode::InterfaceShape& _import,
                                                                 std::size_t& _nextGranted) const noexcept;
  [[nodiscard]] std::expected<Binding, PCode::Detail> BindProgramImport(const Serving& _serving, const LoadedApp& _app,
                                                                        std::uint32_t _component, const PCode::InterfaceShape& _import,
                                                                        const Encoding::ProgramImport& _handed) const noexcept;
  [[nodiscard]] static bool LeadsTo(const Serving& _serving, const LoadedApp& _app, const Encoding::AppLink* _link,
                                    const Crypto::Hash256& _object, const Crypto::Hash256& _interfaceHash) noexcept;
  void Enter(Serving& _serving) noexcept;
  void OnEntered(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void Stopped(Serving& _serving, bool _isFault) noexcept;
  void Commit(Serving& _serving) noexcept;
  /// Whether it has a new content for its object.
  [[nodiscard]] static bool HasStaged(const Serving& _serving) noexcept;
  void Seal(Serving& _serving) noexcept;
  void SealWhole(Serving& _serving) noexcept;
  void FailToSeal(Serving& _serving) noexcept;
  void CommitVersion(Serving& _serving, std::vector<Encoding::ManifestChunk> _chunks, std::uint32_t _contentVersion) noexcept;
  void OnCommitted(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void AnswerFromStored(Serving& _serving, std::span<const std::uint8_t> _reply, const Crypto::Hash256& _fingerprint) noexcept;
  void Finish(Serving& _serving, StoredAnswer _answer) noexcept;
  void FinishNone(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail = 0) noexcept;

  // ── What an instance asks. Each interface that is handed to an app has a file of its own ──
  void OnCallOut(std::uint64_t _instance, std::uint64_t _call, std::uint64_t _deadlineNanoseconds,
                 std::span<const std::uint8_t> _record) noexcept;
  void AnswerCallOut(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail, std::vector<std::uint8_t> _values = {}) noexcept;
  void AnswerInstance(std::uint64_t _instance, std::uint64_t _call, PCode::Outcome _outcome, std::uint32_t _detail,
                      std::vector<std::uint8_t> _values) noexcept;
  void NoteThatNothingHappened(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;
  void AbandonCallOut(Serving& _serving) noexcept;
  void ContinueCallOut(Serving& _serving) noexcept;
  void ConsoleCall(Serving& _serving) noexcept;
  void WriteConsole(Serving& _serving, std::span<const std::uint8_t> _values) noexcept;
  void FlushConsole(Serving& _serving) noexcept;
  void CounterCall(Serving& _serving) noexcept;
  void ValueCall(Serving& _serving) noexcept;
  void ContentCall(Serving& _serving) noexcept;
  void ReplaceContent(Serving& _serving) noexcept;

  // ── Large content, also after the instance is done with it (RuntimeServiceCore/AppContent.cpp) ──
  /// Goes on with whatever a piece was read or a chunk was stored for.
  void ContinueContent(Serving& _serving) noexcept;
  void AskPiece(Serving& _serving, const Encoding::ManifestChunk& _named) noexcept;
  /// Asks for what the step needs. True when it needs nothing.
  [[nodiscard]] bool TakeStep(Serving& _serving, LargeContent::Step _step) noexcept;
  /// Detail 68 where the store's answer says that it gave the content up, which no waiting brings back from this device
  /// (ADR-130), and nothing of whatever else a store may say.
  [[nodiscard]] static std::uint32_t NotKeptDetailOf(std::span<const std::uint8_t> _record) noexcept;
  /// The detail says more where the store said more: that the content is of a version this device gave up (ADR-130).
  void FailContent(Serving& _serving, PCode::Outcome _outcome, std::uint32_t _detail = 0) noexcept;
  void FetchPieces(Serving& _serving) noexcept;
  void HandleContent(Serving& _serving, What _what, std::span<const std::uint8_t> _record) noexcept;
  void KeeperCall(Serving& _serving) noexcept;
  void RemoteCall(Serving& _serving) noexcept;
  void SendRemote(Serving& _serving) noexcept;

  // ── Where a call goes (PlacementPlan.h) ──
  [[nodiscard]] PlacementPlan PlanFor(const Crypto::Hash256& _object, const Encoding::HostsFound& _found,
                                      const std::optional<Encoding::ActiveBinding>& _binding) noexcept;
  /// Asks what the plan needs next, or has the hosts ranked where that is nothing.
  void Continue(PlacementPlan& _plan, std::uint64_t _deadlineNanoseconds, const Waiting& _waiting) noexcept;
  /// Keeps the answer for whoever asks why, and is done with the plan.
  void Explain(const Crypto::Hash256& _object, std::optional<PlacementPlan>& _plan,
               const std::expected<Encoding::RuntimeToPlacementAnswer, Encoding::EncodingFault>& _answer) noexcept;

  void OnRemoteAnswered(Serving& _serving, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void WatchCall(Serving& _serving) noexcept;
  void ViewCall(Serving& _serving) noexcept;
  /// Answers a wait for the next event, if one is there.
  void TellView(Serving& _serving) noexcept;
  void AddViewEvent(Serving& _serving, ViewEvent _event) noexcept;
  /// Hands the view what its manifest asks for of its task, now that both are read.
  void HandToView(Serving& _serving) noexcept;
  void RefreshWatch(Serving& _serving) noexcept;
  void ReadWatched(Serving& _serving, const WatchBinding& _watch) noexcept;
  void OnWatchAnswer(Serving& _serving, What _what, std::span<const std::uint8_t> _record) noexcept;
  void OnWatchRead(Serving& _serving, bool _isNotYetSynced) noexcept;
  void WakeWatchers(const Crypto::Hash256& _object) noexcept;
  void WakeWatchersOfKept() noexcept;
  [[nodiscard]] std::uint32_t KeptCountOf(const Crypto::Hash256& _object) const noexcept;
  void ReadBase(Serving& _serving) noexcept;
  /// Where one device decides, the last admitted version is the content, so the changes are looked through from the end.
  [[nodiscard]] static bool LookFurtherBack(ContentReading& _reading) noexcept;
  void ContinueBase(Serving& _serving) noexcept;

  // ── Running a component again, to check what another machine says it gave (ADR-092) ──
  struct Checking
  {
    std::uint64_t brokerCall = 0;
    std::uint64_t deadlineNanoseconds = 0;
    std::uint64_t instance = 0;
    bool isLaunched = false;
    bool hasChannel = false;
    bool hasInstanceEnded = false;
    ResultCheck check;
  };

  void OnCheckResult(std::uint64_t _call, std::uint64_t _deadlineNanoseconds, Encoding::CheckResult _asked) noexcept;
  void LaunchCheck(std::uint64_t _id, Checking& _checking) noexcept;
  void StartCheckIfReady(std::uint64_t _id, Checking& _checking) noexcept;
  void HandleCheck(std::uint64_t _id, What _what, std::span<const std::uint8_t> _record, std::optional<Ipc::CallEnd> _end) noexcept;
  void OnCallOutOfCheck(std::uint64_t _id, std::uint64_t _call, std::span<const std::uint8_t> _record) noexcept;
  /// Answers the broker and ends the instance. Without a verdict the check could not be made.
  void EndCheck(std::uint64_t _id, std::optional<bool> _isSame) noexcept;
  void EndLateChecks() noexcept;
  /// The number of the check that runs in this instance, or zero.
  [[nodiscard]] std::uint64_t CheckOfInstance(std::uint64_t _instance) const noexcept;

  // ── Kept intents ──
  void TakeKept(const KeptIntentRecord& _record) noexcept;
  void Pump(Kept& _kept) noexcept;
  void SendKept(Kept& _kept) noexcept;
  void ResolveKept(Kept& _kept, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;
  void Deliver(Kept& _kept) noexcept;
  void Later(Kept& _kept, std::uint64_t _afterNanoseconds) noexcept;

  /// Whether a call through this binding may wait for something to happen.
  [[nodiscard]] static bool IsWait(const Binding& _binding) noexcept;
  [[nodiscard]] Serving* ServingOf(std::uint64_t _id) noexcept;
  [[nodiscard]] Serving* ServingOfInstance(std::uint64_t _instance) noexcept;
  [[nodiscard]] std::uint64_t WallNanoseconds() const noexcept;

  RuntimeSettings m_settings;
  Moment m_now;
  std::vector<Output> m_outputs;
  std::map<std::uint64_t, Waiting> m_waiting;
  std::deque<std::uint64_t> m_unsendable; // calls that could not be written, to be ended as NotSent
  std::uint64_t m_lastTag = 0;
  std::uint64_t m_lastServing = 0;
  std::uint64_t m_lastInstance = 0;
  std::map<std::uint64_t, Serving> m_servings;
  std::map<std::uint64_t, Checking> m_checks;         // by numbers of the same count as the servings
  std::map<std::uint64_t, std::uint64_t> m_instances; // an instance's number, and the call it serves or the check
  std::map<Crypto::Hash256, ObjectQueue> m_objects;
  std::map<Crypto::Hash256, Kept> m_kept;        // by the name of its record
  std::vector<Crypto::Hash256> m_writtenObjects; // for `TakeWrittenObjects`
  std::uint64_t m_openView = 0;                  // the serving of the one that is open, or zero
  bool m_isStopping = false;
  std::optional<KeepingSeal> m_keeping;                   // from the broker, once after the start
  std::uint64_t m_keyAskAtNanoseconds = Ipc::NO_DEADLINE; // when it is asked for again
  EpochKeys m_epochKeys;
  SealedAnew m_sealedAnew;
  PlacementKnowledge m_knowledge;
  KnownManifests m_manifests;
  PlacementsExplained m_placements;
  std::map<Crypto::Hash256, std::uint64_t> m_latencies; // for `TakeMeasuredLatencies`
  /// Intents of which a write to the store was asked for and got no answer: it may still arrive. A restart ends every
  /// service together (ADR-057), and such a write with them, so this need not outlive the core.
  std::set<Crypto::Hash256> m_unsettled;
  bool m_hasLostTrack = false; // there were more than it remembers, so it says of no intent that it never happens
  /// Intents of which the record that they never happen was asked for and may not have been stored. None is started.
  std::set<Crypto::Hash256> m_closing;
  std::vector<std::uint64_t> m_early; // calls that came before the keeping key and the mark did

  /// What the broker said the time was, and the steady time when it said so.
  struct BrokersTime
  {
    std::uint64_t timeNanoseconds = 0;
    std::uint64_t atMonotonicNanoseconds = 0;
  };
  std::optional<BrokersTime> m_brokersTime;
  bool m_isMarkRead = false;                               // forgottenThroughSeconds is the store's, read after this start
  std::uint64_t m_markAskAtNanoseconds = Ipc::NO_DEADLINE; // when it is asked for again
  /// One look through the records for what may be forgotten.
  struct ForgettingPass
  {
    struct Found
    {
      Crypto::Hash256 name{};
      std::uint64_t endSeconds = 0;
    };
    std::uint64_t bySeconds = 0;     // what ended by this second may go
    std::vector<Found> intents;      // served intents, by their names
    std::vector<Found> values;       // activations' records, by the names they are kept under
    std::size_t readCount = 0;       // kept values that were asked for and are not read yet
    Crypto::Hash256 listedThrough{}; // the last kept value's name that was listed
    bool isListedToTheEnd = false;
    bool isCutShort = false; // more may go than one record of the store names
  };
  std::optional<ForgettingPass> m_forgetting;
  std::uint64_t m_forgetAtNanoseconds = Ipc::NO_DEADLINE; // when the next look begins
  static constexpr std::size_t EARLY_CALLS_MAX = 64;
};

} // namespace Neuron::RuntimeServiceCore
