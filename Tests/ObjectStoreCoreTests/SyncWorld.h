// Tests/ObjectStoreCoreTests/SyncWorld.h
//
// Several simulated machines of one owner, each with an object store, and between them a network that loses, repeats
// and delays what it carries, and can be cut. On each machine one process stands in for the rest of the installation:
// it starts the store as the launcher does, calls it as the identity broker and as the runtime, and carries what the
// store has for another device's store, as the broker would over its sessions.
//
// The stand-in broker checks what the real one checks, with signatures that are valid by a rule of this file: a
// signature holds if its bytes begin with 0x81. So a test can have a device show forged ones.
#pragma once

#include "CppUnitTest.h"

#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/Credentials.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/Manifest.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StoreRecord.h"
#include "Ipc/ChannelLink.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "PCode/Outcome.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Platform/UdpAddress.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/StoreChoice.h"
#include "Tests/ObjectStoreCoreTests/StoreClient.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCoreTests
{

inline constexpr std::uint64_t MILLISECOND = 1'000'000;
inline constexpr std::uint64_t SECOND = 1'000'000'000;
inline constexpr std::uint64_t MINUTE = 60 * SECOND;
inline constexpr std::uint8_t VALID_SIGNATURE = 0x81;

/// What the network between two stores does to a message.
struct NetworkHabits
{
  std::uint32_t lossPerMillion = 0;
  std::uint32_t repeatPerMillion = 0;
  std::uint64_t delayFirstNanoseconds = MILLISECOND;
  std::uint64_t delayLastNanoseconds = 20 * MILLISECOND;
  /// How long the stand-in broker waits for an answer before it says TimedOut. Now and then it says nothing, and the
  /// store's own deadline ends the call.
  std::uint64_t patienceNanoseconds = 2 * SECOND;
  std::uint32_t silentPerMillion = 50'000;
  /// What a broker says of a device that is off: at once or as of a lost message, whichever comes, unless a test needs
  /// that each question waits for as long as the broker's patience lasts.
  bool isAwayWaitedFor = false;
};

template <class One, class Choice> inline constexpr bool IS_ONE_OF = false;
template <class One, class... Others> inline constexpr bool IS_ONE_OF<One, std::variant<Others...>> = (std::is_same_v<One, Others> || ...);

using StoreAnswer = std::variant<Encoding::BrokerToStoreAnswer, Encoding::RuntimeToStoreAnswer>;

/// One machine, as the test sees it. It outlives the processes on it.
struct Node
{
  SimulatedPlatform::MachineNumber machine{};
  Hash256 device{};
  Bytes addEvent;
  std::string program;
  /// The broker stand-ins of the others tell their stores that this device comes as a locked one (ADR-144).
  bool isLocked = false;

  // What the test has the stand-in ask the store, one after the other, and what it was answered.
  std::deque<Step> calls;
  std::vector<StoreAnswer> answers;
  std::size_t lostCallCount = 0; // the store ended before it answered
  std::vector<Encoding::StoreToRuntime> notices;
  std::optional<std::uint32_t> storeExitStatus;
  bool isBroken = false;
  std::uint64_t life = 0;

  // What the stand-in broker does with what sync shows it.
  std::set<Hash256> knownKeyEvents;
  std::set<Hash256> refusedRecords;
  /// Key events the rules have no use for until this broker knows another one: the name, and what brings it back.
  std::map<Hash256, Hash256> spentUntil;
  /// Credentials whose device or root key this broker does not know until it knows this event.
  std::map<Hash256, Hash256> credentialsSpentUntil;
  /// What each key event that this broker took rests on. An event the rules have no use for is kept while one that is
  /// known rests on it, and only then, as the broker's log does (KeyLog::Judge): it remembers nothing of an event that
  /// waits.
  std::map<Hash256, std::vector<Hash256>> restsOfKnown;
  std::map<Hash256, std::uint64_t> shownCount; // how often sync showed each key event
  /// Changes the number it answers TakeChain, for a broker that vouches for less.
  std::function<std::uint64_t(const Encoding::TakeChain&, std::uint64_t)> signedUpTo;
  std::vector<Encoding::TakeChain> chainsShown;

  /// Rewrites an answer of another store on its way in, for a device that does not keep the rules. Given the question
  /// and the answer as they were written.
  std::function<Bytes(const Bytes&, Bytes)> rewriteAnswer;
  std::optional<std::size_t> rewriteFrom; // only what this installation answers is rewritten, where it is set
  std::uint64_t carriedCount = 0;
  // A node is a machine that hosts objects, and is sent what is placed on it and nothing else (ADR-118). These say
  // what every stand-in broker knows of this machine: how far each object is shared with it.
  bool isNode = false;
  Encoding::DeviceRole role = Encoding::DeviceRole::Home; // as its key event has it
  /// How long the test's calls to the store may take. As long as they like where it says nothing.
  std::optional<std::uint64_t> callNanoseconds;
  std::map<Hash256, Encoding::ScopeReach> placed;
  /// What this machine's broker believes of another machine, where that is not what is so: its hosting decisions
  /// arrive at different times on different devices.
  std::map<std::size_t, std::map<Hash256, Encoding::ScopeReach>> believed;
  /// What this machine's stand-in broker says when the store asks whether versions are admitted (ADR-130), and the
  /// name it gives the judged log.
  Encoding::VersionsVerdict versionsVerdict = Encoding::VersionsVerdict::Admitted;
  Hash256 identityTurn = Name(0x7a);
  std::uint64_t versionsAskedCount = 0;
  std::uint64_t egressRefusedCount = 0; // messages of this machine's store that its broker's egress check refused
  std::uint64_t scopesReadCount = 0;
  std::uint64_t logsReadCount = 0;                  // of those, how many said that the other's key events were read to their end
  std::optional<Sync::CompareChains> lastStatement; // of this life
  bool hasStatedTooMuch = false;                    // of itself, to another store: more than was durable
  std::uint64_t servedCount = 0;
};

struct Letter
{
  std::size_t from = 0;
  std::size_t to = 0;
  bool isAnswer = false;
  std::uint64_t dueNanoseconds = 0;
  std::uint64_t askerLife = 0;
  Ipc::IncomingCallId askerCall{};
  Bytes question;
  Encoding::StoreToBrokerAnswer answer; // of an answer
};

class SyncWorld;

/// The rest of an installation.
class RestOfInstallation final : public Platform::Program
{
public:
  RestOfInstallation(Platform::Port& _port, SyncWorld& _world, std::size_t _node)
    : m_port(_port),
      m_world(_world),
      m_nodeNumber(_node)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  static constexpr std::size_t LAUNCHER = 0;
  static constexpr std::size_t BROKER = 1;
  static constexpr std::size_t RUNTIME = 2;
  static constexpr std::uint32_t ANSWER_BYTES_MAX = std::uint32_t{12} << 20u;
  static constexpr std::uint64_t TICK_NANOSECONDS = 10 * MILLISECOND;
  static constexpr Ipc::Window WINDOW{
    .callCountMax = 256, .callBytesMax = std::uint64_t{48} << 20u, .answerBytesMax = Ipc::WINDOW_BYTES_MAX};

  struct Carried
  {
    std::uint64_t sinceNanoseconds = 0;
    bool isSilent = false;
  };

  [[nodiscard]] Node& Self() noexcept;
  [[nodiscard]] Platform::NextTurn GiveUp() noexcept;
  [[nodiscard]] Platform::NextTurn EndTurn() noexcept;
  void TakeEvents() noexcept;
  void OnBrokerCall(const Ipc::CallArrived& _arrived) noexcept;
  void OnRuntimeCall(const Ipc::CallArrived& _arrived) noexcept;
  void Carry(Ipc::IncomingCallId _call, Encoding::CarrySync& _carry) noexcept;
  void TakeLetters() noexcept;
  void LosePatience() noexcept;
  void MakeCalls() noexcept;
  void AnswerStore(Ipc::IncomingCallId _call, const Encoding::StoreToBrokerAnswer& _answer) noexcept;
  [[nodiscard]] Encoding::KeyEventsTaken Judge(const Encoding::TakeKeyEvents& _shown) noexcept;
  [[nodiscard]] Encoding::CredentialsTaken Judge(const Encoding::TakeCredentials& _shown) noexcept;
  [[nodiscard]] Encoding::ChainTaken Judge(const Encoding::TakeChain& _shown) noexcept;

  Platform::Port& m_port;
  SyncWorld& m_world;
  std::size_t m_nodeNumber;
  std::array<std::unique_ptr<Ipc::ChannelLink>, 3> m_links;
  std::optional<std::pair<std::size_t, Ipc::OutgoingCallId>> m_testCall;
  std::map<Ipc::OutgoingCallId, Letter> m_serving;
  std::map<Ipc::IncomingCallId, Carried> m_carrying;
};

[[nodiscard]] inline bool HoldsSignatures(std::span<const std::uint8_t> _record, const Hash256& _subject)
{
  const auto record = Encoding::ReadSignatureRecord(_record);
  if (!record || record->subject != _subject || record->groups.empty())
  {
    return false;
  }
  return std::ranges::all_of(record->groups,
                             [](const Encoding::GroupSignature& _group)
                             {
                               return !_group.signatures.empty() &&
                                      std::ranges::all_of(
                                        _group.signatures, [](const auto& _signature)
                                        { return !_signature.bytes.empty() && _signature.bytes.front() == VALID_SIGNATURE; });
                             });
}

/// What a device signs next: its chain's end, which a broker reads from the store after a restart.
class Author
{
public:
  Author() = default;
  explicit Author(const Hash256& _device)
    : m_device(_device)
  {
  }

  [[nodiscard]] MadeChange Create(const Encoding::ConsistencyMode& _mode)
  {
    return Next(Encoding::CreateObject{.mode = _mode, .objectType = OBJECT_TYPE, .owningTask = {}, .binding = {}}, {});
  }

  /// An active object that this device decides.
  [[nodiscard]] MadeChange CreateActive(const Encoding::ActiveBinding& _binding)
  {
    return Next(
      Encoding::CreateObject{
        .mode = Encoding::DecidedByOneDevice{m_device}, .objectType = OBJECT_TYPE, .owningTask = Name(0x70), .binding = _binding},
      {});
  }

  /// An app's value that this device decides, whose every version is the whole of it (ADR-130). What this author writes
  /// to it afterwards is of a value's type.
  [[nodiscard]] MadeChange CreateValue()
  {
    MadeChange creation =
      Next(Encoding::CreateObject{.mode = Encoding::DecidedByOneDevice{m_device},
                                  .objectType = Encoding::VALUE_OBJECT_TYPE,
                                  .owningTask = Name(0x70),
                                  .binding =
                                    Encoding::ActiveBinding{.app = Name(0x6C), .component = Name(0x63), .exportedInterface = Name(0x64)},
                                  .isEachVersionWhole = true},
           {});
    m_values.insert(creation.name);
    return creation;
  }

  /// The record of an epoch of the object, as the next item of this device's chain. It has the form of one and wraps
  /// nothing: a store holds such records and opens none.
  [[nodiscard]] FixtureEpoch Epoch(const Hash256& _object)
  {
    const Encoding::ChainPlace place{.number = m_last.number + 1, .previous = m_last.hash};
    Encoding::WrappedKey recovery{.keyGroup = Name(0x53), .algorithm = 257, .bytes = Bytes(16, 0x54)};
    Encoding::WrappedKey reader{.keyGroup = Name(0x55), .algorithm = 257, .bytes = Bytes(16, 0x54)};
    FixtureEpoch epoch{.record = Written(Encoding::WriteEpochRecord({.head = {.object = _object,
                                                                              .signer = {.device = m_device, .certificate = Name(0x12)},
                                                                              .place = place,
                                                                              .position = {Name(0x61)},
                                                                              .hostingDecisions = {},
                                                                              .keyCommitment = Name(0x52)},
                                                                     .recovery = std::move(recovery),
                                                                     .readers = {std::move(reader)}})),
                       .name = {},
                       .link = {}};
    epoch.name = Encoding::NameOfItem(Encoding::ItemKind::EpochRecord, epoch.record);
    epoch.link = {
      .device = m_device,
      .link = {.number = place.number, .kind = Encoding::LinkKind::EpochRecord, .item = epoch.name, .previous = place.previous}};
    m_last = {.number = place.number, .hash = ObjectStoreCore::LinkOf(m_device, epoch.link.link)};
    return epoch;
  }

  /// `_epoch` is one whose record the store of this device holds for the object.
  [[nodiscard]] MadeChange Write(const Hash256& _object, std::vector<Hash256> _follows, const std::vector<Hash256>& _chunks,
                                 const Hash256& _epoch)
  {
    Encoding::Manifest manifest{.object = _object,
                                .device = m_device,
                                .number = m_last.number + 1,
                                .objectType = m_values.contains(_object) ? Encoding::VALUE_OBJECT_TYPE : OBJECT_TYPE,
                                .contentVersion = 1,
                                .chunks = {}};
    for (const Hash256& chunk : _chunks)
    {
      manifest.chunks.push_back({.address = chunk, .epoch = _epoch, .writer = m_device});
    }
    Bytes bytes = Written(Encoding::WriteManifest(manifest));
    const Hash256 name = Encoding::NameOfItem(Encoding::ItemKind::Manifest, bytes);
    std::ranges::sort(_follows);
    return Next(Encoding::WriteObject{.object = _object, .follows = std::move(_follows), .manifest = name}, std::move(bytes));
  }

  [[nodiscard]] const Hash256& Device() const
  {
    return m_device;
  }
  [[nodiscard]] Encoding::ItemLink Last() const
  {
    return m_last;
  }
  void GoBackTo(const Encoding::ItemLink& _last)
  {
    m_last = _last;
  }

private:
  [[nodiscard]] MadeChange Next(std::variant<Encoding::CreateObject, Encoding::WriteObject> _body, Bytes _manifest)
  {
    const Encoding::ChainPlace place{.number = m_last.number + 1, .previous = m_last.hash};
    Bytes change = Written(Encoding::WriteChange({.signer = {.device = m_device, .certificate = Name(0x12)},
                                                  .place = place,
                                                  .position = {Name(0x61)},
                                                  .delegation = {},
                                                  .intent = {},
                                                  .body = std::move(_body)}));
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, change);
    m_last = {.number = place.number, .hash = Encoding::LinkOf(m_device, place, Encoding::LinkKind::Change, name)};
    return {
      .name = name, .link = m_last.hash, .entry = {.change = std::move(change), .manifest = std::move(_manifest), .inheritedHead = {}}};
  }

  Hash256 m_device{};
  Encoding::ItemLink m_last;
  std::set<Hash256> m_values; // the objects made by CreateValue
};

class SyncWorld
{
public:
  SyncWorld(std::uint64_t _seed, std::size_t _nodeCount, const NetworkHabits& _habits = {},
            std::uint64_t _heldBytesMax = ObjectStoreCore::HELD_BYTES_MAX, const std::set<std::size_t>& _caches = {},
            const ObjectStoreCore::RewriteRule& _rule = {}, const ObjectStoreCore::HistoryRule& _history = {},
            const ObjectStoreCore::DayCountRule& _days = {})
    : m_choices(_seed),
      m_network(_seed ^ 0x5bd1e995u),
      m_simulation(m_choices),
      m_habits(_habits),
      m_inception(Inception()),
      m_nodes(_nodeCount),
      m_isCut(_nodeCount, std::vector<bool>(_nodeCount, false))
  {
    m_simulation.AddProgram("ObjectStore", [_heldBytesMax, _rule, _history, _days](Platform::Port& _port)
                            { return std::make_unique<ObjectStoreCore::ObjectStore>(_port, _heldBytesMax, _rule, _history, _days); });
    for (std::size_t number = 0; number != _nodeCount; ++number)
    {
      Node& node = m_nodes[number];
      node.role = _caches.contains(number) ? Encoding::DeviceRole::Cache : Encoding::DeviceRole::Home;
      const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, static_cast<std::uint8_t>(number + 1)}, 0);
      node.machine = m_simulation.AddMachine({&address, 1});
      m_simulation.AddInstallation(node.machine, INSTALLATION);
      node.addEvent = Written(
        Encoding::WriteKeyEvent({.restsOn = {KeyEventName(m_inception)},
                                 .hadSeen = {},
                                 .body = Encoding::AddDevice{.role = node.role,
                                                             .nodePlace = {},
                                                             .isInteractive = true,
                                                             .signingKeys = SomeKeys(static_cast<std::uint8_t>(0x40 + number)),
                                                             .unwrappingKeys = SomeKeys(static_cast<std::uint8_t>(0x60 + number))}}));
      node.device = KeyEventName(node.addEvent);
      node.program = std::format("Rest{}", number);
      m_simulation.AddProgram(node.program,
                              [this, number](Platform::Port& _port) { return std::make_unique<RestOfInstallation>(_port, *this, number); });
      m_authors.emplace_back(node.device);
    }
  }

  // ── Machines ──

  void SwitchOn(std::size_t _node)
  {
    Node& node = m_nodes[_node];
    ++node.life;
    node.calls.clear();
    node.storeExitStatus.reset();
    // A broker reads what it knows from the store when it starts.
    const auto index = Index(_node);
    node.knownKeyEvents.clear();
    node.restsOfKnown.clear();
    for (const auto& event : index->KeyEvents())
    {
      node.knownKeyEvents.insert(event.name);
      node.restsOfKnown[event.name] = event.restsOn;
    }
    const ObjectStoreCore::HeldChain* chain = index->FindChain(node.device);
    m_authors[_node].GoBackTo(chain == nullptr ? Encoding::ItemLink{} : chain->end);
    m_simulation.Launch(node.machine, node.program, {});
    m_isOn.insert(_node);
  }

  /// At whatever point it has reached. What is durable there must be whole.
  /// Has a store that is switched off hold this item, which nobody gave it.
  void PutItem(std::size_t _node, Encoding::ItemKind _kind, const Bytes& _item)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const auto records = Encoding::WriteItem(_kind, _item);
    Assert::IsTrue(!IsOn(_node) && records.has_value());
    AppendByHand(m_simulation, m_nodes[_node].machine, INSTALLATION, Encoding::OBJECT_STORE_NAME, records.value_or(std::vector<Bytes>{}));
    m_simulation.CutPower(m_nodes[_node].machine);
  }

  void SwitchOff(std::size_t _node)
  {
    Node& node = m_nodes[_node];
    m_simulation.CutPower(node.machine);
    m_isOn.erase(_node);
    RequireWhole(_node);
    // Whatever it last told another store that it holds is still there.
    if (const auto stated = std::exchange(node.lastStatement, std::nullopt))
    {
      const auto left = Index(_node);
      for (const Sync::ChainStatement& chain : stated->chains)
      {
        const ObjectStoreCore::HeldChain* held = left->FindChain(chain.device);
        const std::uint64_t number = chain.line.empty() ? 0 : chain.line.front().number;
        const bool isThere =
          held != nullptr && number != 0 && number <= held->line.size() &&
          ObjectStoreCore::LinkAt(chain.device, held->line, static_cast<std::size_t>(number - 1)).hash == chain.line.front().link &&
          ObjectStoreCore::ItemDigests(*left, held->line,
                                       ObjectStoreCore::SharedObjects::Everything())[static_cast<std::size_t>(number - 1)]
              .count >= chain.line.front().items.count;
        node.hasStatedTooMuch = node.hasStatedTooMuch || !isThere;
      }
      node.hasStatedTooMuch = node.hasStatedTooMuch || left->KeyEvents().size() < stated->keyEvents.count ||
                              left->CredentialsHeld().size() < stated->credentials.count;
    }
  }

  /// Has a machine go down after this many more steps of the simulation, in the middle of whatever is under way.
  void PlanCrash(std::size_t _node, std::uint64_t _stepCount)
  {
    m_plannedCrashes.emplace_back(_node, _stepCount);
  }

  /// Has a machine's byte store fail at its next write. The store then ends, and the machine is switched off.
  void FailStore(std::size_t _node)
  {
    m_simulation.FailStore(m_nodes[_node].machine, INSTALLATION, Encoding::OBJECT_STORE_NAME, Platform::PortFault::Failed);
  }

  /// Whether a machine that goes down is switched on again at once. Otherwise it stays off until the test does it.
  void ComeBackOn(bool _comesBackOn)
  {
    m_comesBackOn = _comesBackOn;
  }

  /// Runs for this long, with the crashes that were planned.
  void RunFor(std::uint64_t _nanoseconds)
  {
    static_cast<void>(m_simulation.RunUntil([this] { return BeforeStep(); }, _nanoseconds));
  }

  /// Runs for this long, and says how many steps the simulation took: how often anything on any machine had a turn.
  [[nodiscard]] std::uint64_t StepsIn(std::uint64_t _nanoseconds)
  {
    std::uint64_t stepCount = 0;
    static_cast<void>(m_simulation.RunUntil(
      [this, &stepCount]
      {
        ++stepCount;
        return BeforeStep();
      },
      _nanoseconds));
    return stepCount;
  }

  [[nodiscard]] bool IsOn(std::size_t _node) const
  {
    return m_isOn.contains(_node);
  }

  void Cut(std::size_t _one, std::size_t _other, bool _isCut = true)
  {
    m_isCut[_one][_other] = _isCut;
    m_isCut[_other][_one] = _isCut;
  }

  [[nodiscard]] bool IsCut(std::size_t _one, std::size_t _other) const
  {
    return m_isCut[_one][_other];
  }

  /// Every machine on, each knowing the owner's first key event and every device.
  void StartAll()
  {
    for (std::size_t node = 0; node != m_nodes.size(); ++node)
    {
      SwitchOn(node);
      Require(node, Ask(node, Encoding::BrokerToStore{Enrollment(m_nodes.size())}));
      if (m_nodes[node].role == Encoding::DeviceRole::Cache)
      {
        StateSelf(node);
      }
    }
  }

  /// Tells a store which device it is on, as its broker does whenever it starts.
  void StateSelf(std::size_t _node)
  {
    Require(_node, Ask(_node, Encoding::BrokerToStore{Encoding::StateHeirs{.self = m_nodes[_node].device, .heirs = {}}}));
  }

  /// The same for a machine that may be down just now: then nothing is said.
  void StateSelfIfOn(std::size_t _node)
  {
    static_cast<void>(Ask(_node, Encoding::BrokerToStore{Encoding::StateHeirs{.self = m_nodes[_node].device, .heirs = {}}}));
  }

  /// A commit of the first key event and of the first `_deviceCount` devices.
  [[nodiscard]] Encoding::CommitEntries Enrollment(std::size_t _deviceCount) const
  {
    Encoding::CommitEntries commit;
    commit.entries.emplace_back(Encoding::CommitKeyEvent{m_inception});
    commit.entries.emplace_back(Encoding::CommitSignatures{SignaturesOver(KeyEventName(m_inception))});
    for (std::size_t device = 0; device != _deviceCount; ++device)
    {
      commit.entries.emplace_back(Encoding::CommitKeyEvent{m_nodes[device].addEvent});
      commit.entries.emplace_back(Encoding::CommitSignatures{SignaturesOver(m_nodes[device].device)});
    }
    return commit;
  }

  // ── Asking a store ──

  /// Has the stand-in ask, and runs until it is answered. Nothing if the store ended first, or a minute passed.
  [[nodiscard]] std::optional<StoreAnswer> Ask(std::size_t _node, Step _step)
  {
    Node& node = m_nodes[_node];
    const std::size_t answeredCount = node.answers.size();
    const std::size_t lostCount = node.lostCallCount;
    node.calls.push_back(std::move(_step));
    const bool isAnswered = m_simulation.RunUntil(
      [&]
      {
        return BeforeStep() || !IsOn(_node) || node.answers.size() != answeredCount || node.lostCallCount != lostCount ||
               node.storeExitStatus.has_value();
      },
      60 * SECOND);
    if (!isAnswered || node.answers.size() == answeredCount)
    {
      return std::nullopt;
    }
    return node.answers.back();
  }

  static void Require(std::size_t _node, const std::optional<StoreAnswer>& _answer)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Assert::IsTrue(_answer.has_value(), std::format(L"the store of machine {} did not answer", _node).c_str());
    if (!_answer)
    {
      return;
    }
    const PCode::Outcome outcome = std::visit([](const auto& _one) { return _one.outcome; }, *_answer);
    const std::uint32_t detail = std::visit([](const auto& _one) { return _one.detail; }, *_answer);
    Assert::IsTrue(
      outcome == PCode::Outcome::Done,
      std::format(L"the store of machine {} answered outcome {} detail {}", _node, static_cast<std::uint32_t>(outcome), detail).c_str());
  }

  template <class Results> [[nodiscard]] static const Results* ResultsOf(const std::optional<StoreAnswer>& _answer)
  {
    if (!_answer)
    {
      return nullptr;
    }
    return std::visit(
      [](const auto& _one) -> const Results*
      {
        if (_one.outcome != PCode::Outcome::Done || !_one.results)
        {
          return nullptr;
        }
        if constexpr (IS_ONE_OF<Results, std::decay_t<decltype(*_one.results)>>)
        {
          return std::get_if<Results>(&*_one.results);
        }
        else
        {
          return nullptr;
        }
      },
      *_answer);
  }

  // ── Writing, as a device's runtime and broker do together ──

  /// Creates an object on a machine that stays up over it.
  [[nodiscard]] Hash256 MustCreate(std::size_t _node, const Encoding::ConsistencyMode& _mode = Encoding::MergeMode{})
  {
    const std::optional<Hash256> made = Create(_node, _mode);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(made.has_value(), L"the machine went down over a creation");
    return made.value_or(Hash256{});
  }

  /// Creates an object on this machine. Nothing if the machine went down over it.
  [[nodiscard]] std::optional<Hash256> Create(std::size_t _node, const Encoding::ConsistencyMode& _mode = Encoding::MergeMode{})
  {
    Author& author = m_authors[_node];
    const Encoding::ItemLink before = author.Last();
    MadeChange creation = author.Create(_mode);
    if (!Commit(_node, creation))
    {
      author.GoBackTo(before);
      return std::nullopt;
    }
    return creation.name;
  }

  /// Creates, on this machine, an app's value that the machine decides and whose old versions may go (ADR-130).
  [[nodiscard]] Hash256 MustCreateValue(std::size_t _node)
  {
    MadeChange creation = m_authors[_node].CreateValue();
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(Commit(_node, creation), L"the machine went down over a creation");
    return creation.name;
  }

  /// Writes a new version of the object on this machine, after the versions the machine holds. False if the machine
  /// does not hold the object, or went down over it.
  [[nodiscard]] bool Write(std::size_t _node, const Hash256& _object)
  {
    const Bytes content = TextBytes(std::format("content {} of machine {}", ++m_contentCount, _node));
    return Write(_node, _object, std::vector<Bytes>{ChunkOf(content)});
  }

  /// The same with these chunks.
  [[nodiscard]] bool Write(std::size_t _node, const Hash256& _object, const std::vector<Bytes>& _chunks)
  {
    const auto read = Ask(_node, Encoding::RuntimeToStore{Encoding::ReadObject{_object}});
    const auto* object = ResultsOf<Encoding::ObjectRead>(read);
    return object != nullptr && Write(_node, _object, object->heads, _chunks);
  }

  /// Writes a version with this content, in one chunk, after these changes.
  [[nodiscard]] bool Write(std::size_t _node, const Hash256& _object, const std::vector<Hash256>& _follows,
                           std::span<const std::uint8_t> _content)
  {
    return Write(_node, _object, _follows, std::vector<Bytes>{ChunkOf(_content)});
  }

  /// Writes a version with these chunks after these changes.
  [[nodiscard]] bool Write(std::size_t _node, const Hash256& _object, const std::vector<Hash256>& _follows,
                           const std::vector<Bytes>& _chunks)
  {
    const std::optional<Hash256> epoch = EpochFor(_node, _object);
    if (!epoch)
    {
      return false;
    }
    std::vector<Hash256> names;
    names.reserve(_chunks.size());
    for (const Bytes& chunk : _chunks)
    {
      const auto kept = Ask(_node, Encoding::RuntimeToStore{Encoding::KeepChunk{.object = _object, .chunk = chunk}});
      if (ResultsOf<Encoding::ChunkKept>(kept) == nullptr)
      {
        return false;
      }
      names.push_back(ChunkName(chunk));
    }
    Author& author = m_authors[_node];
    const Encoding::ItemLink before = author.Last();
    MadeChange write = author.Write(_object, _follows, names, *epoch);
    if (!Commit(_node, write))
    {
      author.GoBackTo(before);
      return false;
    }
    return true;
  }

  /// An epoch of the object whose record this machine's store holds, as a broker finds one: the last that came, and a
  /// new one of this machine's where there is none. Nothing if the machine went down over it.
  [[nodiscard]] std::optional<Hash256> EpochFor(std::size_t _node, const Hash256& _object)
  {
    const auto listed = Ask(_node, Encoding::BrokerToStore{Encoding::ListEpochs{.object = _object, .start = 0}});
    const auto* epochs = ResultsOf<Encoding::EpochsListed>(listed);
    if (epochs == nullptr)
    {
      return std::nullopt;
    }
    if (!epochs->epochs.empty())
    {
      return epochs->epochs.front();
    }
    Author& author = m_authors[_node];
    const Encoding::ItemLink before = author.Last();
    const FixtureEpoch epoch = author.Epoch(_object);
    const auto committed =
      Ask(_node, Encoding::BrokerToStore{Encoding::CommitEntries{
                   {Encoding::CommitKeyRecord{.kind = Encoding::KeyRecordKind::Epoch, .record = epoch.record},
                    Encoding::CommitSignatures{SignaturesOver(ObjectStoreCore::LinkOf(epoch.link.device, epoch.link.link))}}}});
    if (ResultsOf<Encoding::EntriesCommitted>(committed) == nullptr)
    {
      author.GoBackTo(before);
      return std::nullopt;
    }
    return epoch.name;
  }

  [[nodiscard]] bool Commit(std::size_t _node, const MadeChange& _change)
  {
    const auto committed = Ask(
      _node, Encoding::BrokerToStore{Encoding::CommitEntries{{_change.entry, Encoding::CommitSignatures{SignaturesOver(_change.link)}}}});
    return ResultsOf<Encoding::EntriesCommitted>(committed) != nullptr;
  }

  [[nodiscard]] Author& AuthorOf(std::size_t _node)
  {
    return m_authors[_node];
  }

  // ── What the stores hold ──

  /// The bytes of an item that is durable on a machine, or none if its store has no such item.
  [[nodiscard]] std::optional<Bytes> Item(std::size_t _node, Encoding::ItemKind _kind, const Hash256& _name) const
  {
    const auto records = m_simulation.StoreRecords(m_nodes[_node].machine, INSTALLATION, Encoding::OBJECT_STORE_NAME);
    return ItemIn(records, *Index(_node), _kind, _name);
  }

  /// What is durable on a machine, read as the store reads it when it starts.
  [[nodiscard]] std::unique_ptr<ObjectStoreCore::StoreIndex> Index(std::size_t _node) const
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    auto index = std::make_unique<ObjectStoreCore::StoreIndex>();
    for (const Bytes& record : StoreOf(m_simulation, m_nodes[_node].machine, INSTALLATION))
    {
      Assert::IsTrue(index->TakeRecord(record).has_value(), std::format(L"machine {} stored a record that does not read", _node).c_str());
    }
    return index;
  }

  /// Everything a store holds that every store of the owner is to hold, in one order.
  [[nodiscard]] static std::vector<std::string> Holdings(const ObjectStoreCore::StoreIndex& _index)
  {
    const auto hex = [](const Hash256& _name) { return std::format("{:02x}{:02x}{:02x}{:02x}", _name[0], _name[1], _name[2], _name[3]); };
    std::vector<std::string> holdings;
    for (const auto& event : _index.KeyEvents())
    {
      holdings.push_back("key event " + hex(event.name));
    }
    for (const auto& credential : _index.CredentialsHeld())
    {
      holdings.push_back("credential " + hex(credential.name));
    }
    for (const auto& [name, object] : _index.Objects())
    {
      holdings.push_back("object " + hex(name));
      for (const Hash256& write : object.writes)
      {
        holdings.push_back("object " + hex(name) + " write " + hex(write));
      }
      for (const Hash256& head : object.heads)
      {
        holdings.push_back("object " + hex(name) + " head " + hex(head));
      }
    }
    for (const auto& [device, chain] : _index.Chains())
    {
      for (const auto& [number, entries] : chain.entries)
      {
        for (const Encoding::ChainEntry& entry : entries)
        {
          holdings.push_back(std::format("chain {} item {} {} after {}", hex(device), number, hex(entry.item), hex(entry.previous)));
        }
      }
    }
    std::ranges::sort(holdings);
    return holdings;
  }

  /// Fails the test if a machine's durable store has a change without its manifest, or, where it is not a cache device's, a
  /// manifest without a chunk.
  void RequireWhole(std::size_t _node) const
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const auto index = Index(_node);
    const auto records = StoreOf(m_simulation, m_nodes[_node].machine, INSTALLATION);
    for (const auto& [name, object] : index->Objects())
    {
      Assert::IsTrue(index->FindChange(name) != nullptr, L"an object is held without its creation");
      for (const Hash256& write : object.writes)
      {
        const ObjectStoreCore::HeldChange* change = index->FindChange(write);
        Assert::IsTrue(change != nullptr && change->manifest.has_value(), L"a write is listed that is not held");
        if (change == nullptr || !change->manifest)
        {
          continue;
        }
        const auto manifest = ItemIn(records, *index, Encoding::ItemKind::Manifest, *change->manifest);
        Assert::IsTrue(manifest.has_value(), std::format(L"machine {} holds a change without its manifest", _node).c_str());
        const auto read = Encoding::ReadManifest(manifest.value_or(Bytes{}));
        Assert::IsTrue(read.has_value(), L"a stored manifest does not read");
        for (const auto& chunk : read->chunks)
        {
          // A version of an object whose old versions go may be noted as one without content (ADR-130).
          const ObjectStoreCore::HeldVersionNotes* noted = index->FindVersionNotes(write);
          const bool mayLack = index->IsCacheStore() || (object.creation.isEachVersionWhole && noted != nullptr &&
                                                         noted->content != ObjectStoreCore::VersionContent::Here);
          Assert::IsTrue(mayLack || index->FindItem(Encoding::ItemKind::Chunk, chunk.address) != nullptr,
                         std::format(L"machine {} refers to a chunk it lacks", _node).c_str());
        }
      }
    }
    for (const auto& [device, chain] : index->Chains())
    {
      for (const auto& [number, entries] : chain.entries)
      {
        Assert::IsTrue(number == 1 || chain.entries.contains(number - 1), L"a chain is held with a gap");
      }
    }
  }

  [[nodiscard]] bool HoldTheSame() const
  {
    std::optional<std::vector<std::string>> first;
    for (std::size_t node = 0; node != m_nodes.size(); ++node)
    {
      std::vector<std::string> holdings = Holdings(*Index(node));
      if (first && *first != holdings)
      {
        return false;
      }
      first = std::move(holdings);
    }
    return true;
  }

  /// Runs until every machine's durable store holds the same, looking twice a second.
  [[nodiscard]] bool RunUntilSame(std::uint64_t _nanosecondsMax)
  {
    const std::uint64_t end = m_simulation.NowNanoseconds() + _nanosecondsMax;
    while (!HoldTheSame())
    {
      if (m_simulation.NowNanoseconds() >= end)
      {
        return false;
      }
      RunFor(SECOND / 2);
    }
    return true;
  }

  /// Runs until a machine's durable store holds the object with this many writes.
  [[nodiscard]] bool RunUntilHolds(std::size_t _node, const Hash256& _object, std::size_t _writeCount, std::uint64_t _nanosecondsMax)
  {
    const std::uint64_t end = m_simulation.NowNanoseconds() + _nanosecondsMax;
    for (;;)
    {
      const auto index = Index(_node);
      const ObjectStoreCore::HeldObject* object = index->FindObject(_object);
      if (object != nullptr && object->writes.size() >= _writeCount)
      {
        return true;
      }
      if (m_simulation.NowNanoseconds() >= end)
      {
        return false;
      }
      RunFor(SECOND / 10);
    }
  }

  /// How one device's holdings differ from another's, for the message of a failed test.
  [[nodiscard]] std::wstring Difference() const
  {
    std::wstring text;
    const std::vector<std::string> first = Holdings(*Index(0));
    for (std::size_t node = 1; node != m_nodes.size(); ++node)
    {
      const std::vector<std::string> other = Holdings(*Index(node));
      std::vector<std::string> only;
      std::ranges::set_symmetric_difference(first, other, std::back_inserter(only));
      text += std::format(L"machine 0 holds {}, machine {} holds {}, {} differ", first.size(), node, other.size(), only.size());
      if (!only.empty())
      {
        text += L" (first: " + std::wstring(only.front().begin(), only.front().end()) + L")";
      }
      text += L"; ";
    }
    return text;
  }

  /// How much of an object one machine takes another device to lack. Nothing if the store did not say.
  [[nodiscard]] std::optional<std::uint64_t> MissingAt(std::size_t _asked, const Hash256& _object, std::size_t _device)
  {
    const auto answer =
      Ask(_asked, Encoding::RuntimeToStore{Encoding::ReadSyncState{.object = _object, .devices = {m_nodes[_device].device}}});
    const auto* state = ResultsOf<Encoding::SyncStateRead>(answer);
    if (state == nullptr || state->missingCounts.size() != 1)
    {
      return std::nullopt;
    }
    return state->missingCounts.front();
  }

  // ── For the stand-ins ──

  [[nodiscard]] Node& NodeAt(std::size_t _node)
  {
    return m_nodes[_node];
  }
  [[nodiscard]] const std::vector<Encoding::StoreToRuntime>& Notices(std::size_t _node) const
  {
    return m_nodes[_node].notices;
  }
  [[nodiscard]] std::size_t NodeCount() const
  {
    return m_nodes.size();
  }
  /// What the broker of one machine believes is placed on another.
  [[nodiscard]] const std::map<Hash256, Encoding::ScopeReach>& PlacedOn(std::size_t _viewer, std::size_t _node)
  {
    const auto believed = m_nodes[_viewer].believed.find(_node);
    return believed == m_nodes[_viewer].believed.end() ? m_nodes[_node].placed : believed->second;
  }

  /// What two machines share, as the broker of the first sees it: everything between two home devices, and otherwise
  /// what is or was placed on the one that is a node. A node may send a home device all it was ever given.
  [[nodiscard]] Encoding::SyncScope ScopeBetween(std::size_t _viewer, std::size_t _other)
  {
    if (!m_nodes[_viewer].isNode && !m_nodes[_other].isNode)
    {
      return Encoding::EveryObject{};
    }
    Encoding::NamedObjects named;
    if (m_nodes[_viewer].isNode && m_nodes[_other].isNode)
    {
      // What both hosted at some time: as content where the other one hosts it now, and withheld where it does not.
      const auto& theirs = PlacedOn(_viewer, _other);
      for (const auto& [object, reach] : PlacedOn(_viewer, _viewer))
      {
        const auto both = theirs.find(object);
        if (reach != Encoding::ScopeReach::Described && both != theirs.end() && both->second != Encoding::ScopeReach::Described)
        {
          named.objects.push_back({.object = object, .reach = both->second});
        }
      }
      return named;
    }
    const bool isToNode = m_nodes[_other].isNode;
    for (const auto& [object, reach] : PlacedOn(_viewer, isToNode ? _other : _viewer))
    {
      const bool isWithheldFromHome = !isToNode && reach == Encoding::ScopeReach::Withheld;
      named.objects.push_back({.object = object, .reach = isWithheldFromHome ? Encoding::ScopeReach::Content : reach});
    }
    return named;
  }

  /// The egress check of the stand-in broker of `_from`, on the objects named beside a sync message for `_to`. It
  /// goes by what the two share. A question carries hashes alone, and may name what is withheld. An answer carries
  /// content.
  [[nodiscard]] bool MayLeave(std::size_t _from, std::size_t _to, std::span<const Hash256> _objects, std::span<const Hash256> _described,
                              bool _isQuestion)
  {
    // To a home device nothing is limited.
    const Encoding::SyncScope scope = ScopeBetween(_from, _to);
    const auto* named = std::get_if<Encoding::NamedObjects>(&scope);
    if (named == nullptr || !m_nodes[_to].isNode)
    {
      return true;
    }
    const auto reachOf = [named](const Hash256& _object) -> std::optional<Encoding::ScopeReach>
    {
      const auto found = std::ranges::find(named->objects, _object, &Encoding::ScopedObject::object);
      return found == named->objects.end() ? std::nullopt : std::optional(found->reach);
    };
    const bool areObjectsAllowed =
      std::ranges::all_of(_objects,
                          [&reachOf, _isQuestion](const Hash256& _object)
                          {
                            const auto reach = reachOf(_object);
                            return reach == Encoding::ScopeReach::Content || (_isQuestion && reach == Encoding::ScopeReach::Withheld);
                          });
    const bool areDescribedAllowed =
      std::ranges::all_of(_described,
                          [&reachOf](const Hash256& _object)
                          {
                            const auto reach = reachOf(_object);
                            return reach == Encoding::ScopeReach::Content || reach == Encoding::ScopeReach::Described;
                          });
    return areObjectsAllowed && areDescribedAllowed;
  }

  [[nodiscard]] std::optional<std::size_t> NodeOf(const Hash256& _device) const
  {
    for (std::size_t node = 0; node != m_nodes.size(); ++node)
    {
      if (m_nodes[node].device == _device)
      {
        return node;
      }
    }
    return std::nullopt;
  }
  [[nodiscard]] const NetworkHabits& Habits() const
  {
    return m_habits;
  }
  void SetHabits(const NetworkHabits& _habits)
  {
    m_habits = _habits;
  }
  [[nodiscard]] SimulatedPlatform::Choices& Network()
  {
    return m_network;
  }
  [[nodiscard]] std::vector<Letter>& Letters()
  {
    return m_letters;
  }
  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] const Bytes& InceptionEvent() const
  {
    return m_inception;
  }

  /// Sends a letter on its way, unless the network loses it, and now and then twice.
  void Post(Letter _letter)
  {
    // By the simulation's own time: each machine's clock starts somewhere else.
    const std::uint64_t now = m_simulation.NowNanoseconds();
    if (m_isCut[_letter.from][_letter.to] || m_network.Happens(m_habits.lossPerMillion))
    {
      return;
    }
    const std::size_t copyCount = m_network.Happens(m_habits.repeatPerMillion) ? 2 : 1;
    for (std::size_t copy = 0; copy != copyCount; ++copy)
    {
      _letter.dueNanoseconds = now + m_network.Between(m_habits.delayFirstNanoseconds, m_habits.delayLastNanoseconds);
      m_letters.push_back(_letter);
    }
  }

private:
  /// What the world does between two steps of the simulation. Always false, for RunUntil.
  [[nodiscard]] bool BeforeStep()
  {
    for (auto planned = m_plannedCrashes.begin(); planned != m_plannedCrashes.end();)
    {
      if (planned->second-- != 0)
      {
        ++planned;
        continue;
      }
      if (IsOn(planned->first))
      {
        SwitchOff(planned->first);
      }
      planned = m_plannedCrashes.erase(planned);
    }
    // A store that ended takes the installation with it, as the launcher has it.
    for (std::size_t node = 0; node != m_nodes.size(); ++node)
    {
      if (IsOn(node) && m_nodes[node].storeExitStatus)
      {
        SwitchOff(node);
      }
      if (m_comesBackOn && !IsOn(node))
      {
        SwitchOn(node);
      }
    }
    return false;
  }

  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::SeededChoices m_network;
  SimulatedPlatform::Simulation m_simulation;
  NetworkHabits m_habits;
  Bytes m_inception;
  std::vector<Node> m_nodes;
  std::vector<Author> m_authors;
  std::vector<std::vector<bool>> m_isCut;
  std::set<std::size_t> m_isOn;
  std::vector<Letter> m_letters;
  std::vector<std::pair<std::size_t, std::uint64_t>> m_plannedCrashes;
  std::uint64_t m_contentCount = 0;
  bool m_comesBackOn = false;
};

// ── The stand-in ──

inline Node& RestOfInstallation::Self() noexcept
{
  return m_world.NodeAt(m_nodeNumber);
}

inline Platform::NextTurn RestOfInstallation::GiveUp() noexcept
{
  Self().isBroken = true;
  return {.exitStatus = 1};
}

inline Platform::NextTurn RestOfInstallation::Start() noexcept
{
  using Encoding::InstallationProcess;
  const std::span<const std::uint8_t> installation(reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size());
  if (!m_port.OpenInstallation(installation))
  {
    return GiveUp();
  }
  std::array<Platform::ChannelId, 3> given{};
  for (std::size_t index = 0; index < given.size(); ++index)
  {
    const auto pair = m_port.CreateChannelPair();
    if (!pair)
    {
      return GiveUp();
    }
    m_links[index] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, WINDOW);
    given[index] = pair->second;
  }
  const auto start = Encoding::WriteServiceStart(
    {.service = InstallationProcess::ObjectStore,
     .channels = {InstallationProcess::Launcher, InstallationProcess::Broker, InstallationProcess::RuntimeService},
     .ownAddress = {},
     .peerAddress = {}});
  if (!start || !m_port.StartProcess({.program = "ObjectStore", .channels = given, .startupBytes = *start, .grants = {.storage = true}}))
  {
    return GiveUp();
  }
  return EndTurn();
}

inline Platform::NextTurn RestOfInstallation::OnEvent(const Platform::Event& _event) noexcept
{
  if (const auto* ended = std::get_if<Platform::ProcessEnded>(&_event))
  {
    Self().storeExitStatus = ended->exitStatus;
  }
  for (const auto& link : m_links)
  {
    link->Handle(_event);
  }
  return EndTurn();
}

inline Platform::NextTurn RestOfInstallation::EndTurn() noexcept
{
  TakeEvents();
  TakeLetters();
  LosePatience();
  MakeCalls();
  Platform::NextTurn next{.deadlineNanoseconds = m_port.MonotonicNanoseconds() + TICK_NANOSECONDS, .exitStatus = {}};
  for (const auto& link : m_links)
  {
    link->SendWaiting();
    next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, link->Calls().NextDeadlineNanoseconds());
  }
  return next;
}

inline void RestOfInstallation::TakeEvents() noexcept
{
  Node& node = Self();
  for (std::size_t index = 0; index < m_links.size(); ++index)
  {
    while (const auto event = m_links[index]->Calls().NextEvent())
    {
      if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        if (index == BROKER)
        {
          OnBrokerCall(*arrived);
        }
        else if (index == RUNTIME)
        {
          OnRuntimeCall(*arrived);
        }
        continue;
      }
      if (const auto* canceled = std::get_if<Ipc::CancelAsked>(&*event))
      {
        // The store waits no longer for what was carried.
        if (index == BROKER && m_carrying.erase(canceled->call) != 0)
        {
          static_cast<void>(m_links[BROKER]->Calls().Refuse(canceled->call).has_value());
        }
        continue;
      }
      const auto* answered = std::get_if<Ipc::AnswerArrived>(&*event);
      const auto* ended = std::get_if<Ipc::CallEnded>(&*event);
      if (answered == nullptr && ended == nullptr)
      {
        continue;
      }
      const Ipc::OutgoingCallId call = answered != nullptr ? answered->call : ended->call;
      if (m_testCall && m_testCall->first == index && m_testCall->second == call)
      {
        m_testCall.reset();
        if (answered == nullptr)
        {
          ++node.lostCallCount;
        }
        else if (index == BROKER)
        {
          const auto answer = Encoding::ReadBrokerToStoreAnswer(answered->record);
          node.isBroken = node.isBroken || !answer;
          node.answers.emplace_back(
            answer.value_or(Encoding::BrokerToStoreAnswer{.outcome = PCode::Outcome::Rejected, .detail = 0, .results = std::nullopt}));
        }
        else
        {
          const auto answer = Encoding::ReadRuntimeToStoreAnswer(answered->record);
          node.isBroken = node.isBroken || !answer;
          node.answers.emplace_back(
            answer.value_or(Encoding::RuntimeToStoreAnswer{.outcome = PCode::Outcome::Rejected, .detail = 0, .results = std::nullopt}));
        }
        continue;
      }
      // What this store answered another device's store.
      const auto serving = m_serving.find(call);
      if (index != BROKER || serving == m_serving.end() || answered == nullptr)
      {
        continue;
      }
      Letter reply{.from = m_nodeNumber,
                   .to = serving->second.from,
                   .isAnswer = true,
                   .dueNanoseconds = 0,
                   .askerLife = serving->second.askerLife,
                   .askerCall = serving->second.askerCall,
                   .question = std::move(serving->second.question),
                   .answer = {}};
      m_serving.erase(serving);
      const auto answer = Encoding::ReadBrokerToStoreAnswer(answered->record);
      if (!answer)
      {
        node.isBroken = true;
        continue;
      }
      reply.answer = {.outcome = answer->outcome, .detail = answer->detail, .results = std::nullopt};
      if (answer->results)
      {
        if (const auto* served = std::get_if<Encoding::SyncServed>(&*answer->results))
        {
          if (m_world.MayLeave(m_nodeNumber, reply.to, served->objects, served->described, false))
          {
            reply.answer.results = Encoding::SyncCarried{.message = served->message, .isBelieved = !node.isLocked};
          }
          else
          {
            ++node.egressRefusedCount;
            reply.answer = {.outcome = PCode::Outcome::Rejected,
                            .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::EgressRefused),
                            .results = std::nullopt};
          }
        }
      }
      ++node.servedCount;
      m_world.Post(std::move(reply));
    }
  }
}

inline void RestOfInstallation::AnswerStore(Ipc::IncomingCallId _call, const Encoding::StoreToBrokerAnswer& _answer) noexcept
{
  const auto record = Encoding::WriteStoreToBrokerAnswer(_answer);
  if (!record || !m_links[BROKER]->Calls().Answer(_call, *record))
  {
    // The store has ended the call, or left no room: it hears nothing, as from a broker that is late.
    static_cast<void>(m_links[BROKER]->Calls().Refuse(_call).has_value());
  }
}

inline void RestOfInstallation::OnBrokerCall(const Ipc::CallArrived& _arrived) noexcept
{
  auto request = Encoding::ReadStoreToBroker(_arrived.record);
  if (!request)
  {
    Self().isBroken = true; // the store asked what does not read
    static_cast<void>(m_links[BROKER]->Calls().Refuse(_arrived.call).has_value());
    return;
  }
  if (auto* carry = std::get_if<Encoding::CarrySync>(&*request))
  {
    Carry(_arrived.call, *carry);
    return;
  }
  Encoding::StoreToBrokerAnswer answer;
  if (const auto* scope = std::get_if<Encoding::ReadSyncScope>(&*request))
  {
    const auto other = m_world.NodeOf(scope->device);
    ++Self().scopesReadCount;
    Self().logsReadCount += scope->hasReadLog ? 1 : 0;
    if (!other || *other == m_nodeNumber)
    {
      answer = {.outcome = PCode::Outcome::Rejected,
                .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceUnknown),
                .results = std::nullopt};
    }
    else
    {
      answer.results = Encoding::SyncScopeRead{.scope = m_world.ScopeBetween(m_nodeNumber, *other)};
    }
  }
  else if (const auto* events = std::get_if<Encoding::TakeKeyEvents>(&*request))
  {
    answer.results = Judge(*events);
  }
  else if (const auto* credentials = std::get_if<Encoding::TakeCredentials>(&*request))
  {
    answer.results = Judge(*credentials);
  }
  else if (const auto* chain = std::get_if<Encoding::TakeChain>(&*request))
  {
    answer.results = Judge(*chain);
  }
  else if (std::holds_alternative<Encoding::JudgeVersions>(*request))
  {
    ++Self().versionsAskedCount;
    answer.results =
      Encoding::VersionsJudged{.verdict = Self().versionsVerdict, .view = 1, .value = {}, .identityTurn = Self().identityTurn};
  }
  AnswerStore(_arrived.call, answer);
}

inline Encoding::KeyEventsTaken RestOfInstallation::Judge(const Encoding::TakeKeyEvents& _shown) noexcept
{
  Node& node = Self();
  Encoding::KeyEventsTaken taken;
  // The events of this question that the rules have no use for as the log stands: held while it is judged, and kept
  // only if another one that is held by then rests on them.
  std::vector<std::pair<std::size_t, Hash256>> heldForNow;
  for (const Encoding::SignedRecord& shown : _shown.events)
  {
    const Hash256 name = KeyEventName(shown.record);
    const auto event = Encoding::ReadKeyEvent(shown.record);
    ++node.shownCount[name];
    const auto spent = node.spentUntil.find(name);
    // A suspension is signed over its link, and every other key event over its name.
    Hash256 subject = name;
    if (event)
    {
      if (const auto* suspension = std::get_if<Encoding::SuspendDevice>(&event->body))
      {
        subject = Encoding::LinkOf(suspension->signer.device, suspension->place, Encoding::LinkKind::KeyEvent, name);
      }
    }
    if (node.knownKeyEvents.contains(name))
    {
      // A name it holds is taken whatever came with it, so that the store is tested without the broker's help.
      taken.verdicts.push_back(Encoding::RecordVerdict::Taken);
    }
    else if (!event || node.refusedRecords.contains(name) || !HoldsSignatures(shown.signatures, subject))
    {
      taken.verdicts.push_back(Encoding::RecordVerdict::Refused);
    }
    else if (const std::vector<Hash256> restsOn = Encoding::WhatItRestsOn(*event);
             !std::ranges::all_of(restsOn, [&node](const Hash256& _rested) { return node.knownKeyEvents.contains(_rested); }))
    {
      taken.verdicts.push_back(Encoding::RecordVerdict::NotYet);
    }
    else
    {
      if (spent != node.spentUntil.end() && !node.knownKeyEvents.contains(spent->second))
      {
        heldForNow.emplace_back(taken.verdicts.size(), name);
      }
      node.knownKeyEvents.insert(name);
      node.restsOfKnown[name] = Encoding::WhatItRestsOn(*event);
      taken.verdicts.push_back(Encoding::RecordVerdict::Taken);
    }
  }
  // Leaving one out may take the hold from another, so this goes round until nothing more goes.
  for (bool hasLeft = true; hasLeft;)
  {
    hasLeft = false;
    for (const auto& [place, name] : heldForNow)
    {
      const bool isRestedOn =
        std::ranges::any_of(node.restsOfKnown, [&node, &name](const auto& _known)
                            { return node.knownKeyEvents.contains(_known.first) && std::ranges::contains(_known.second, name); });
      if (!isRestedOn && node.knownKeyEvents.erase(name) != 0)
      {
        node.restsOfKnown.erase(name);
        taken.verdicts[place] = Encoding::RecordVerdict::Spent;
        hasLeft = true;
      }
    }
  }
  return taken;
}

inline Encoding::CredentialsTaken RestOfInstallation::Judge(const Encoding::TakeCredentials& _shown) noexcept
{
  Encoding::CredentialsTaken taken;
  const auto credentials = Encoding::ReadCredentials(_shown.credentials);
  if (!credentials)
  {
    Self().isBroken = true;
    return taken;
  }
  for (const Encoding::Credential& credential : credentials->items)
  {
    const Hash256 name = Encoding::NameOf(credential);
    if (const auto spent = Self().credentialsSpentUntil.find(name);
        spent != Self().credentialsSpentUntil.end() && !Self().knownKeyEvents.contains(spent->second))
    {
      taken.verdicts.push_back(Encoding::RecordVerdict::Spent);
      continue;
    }
    const bool isTaken = !Self().refusedRecords.contains(name) && HoldsSignatures(credential.signatures, name);
    taken.verdicts.push_back(isTaken ? Encoding::RecordVerdict::Taken : Encoding::RecordVerdict::Refused);
  }
  return taken;
}

inline Encoding::ChainTaken RestOfInstallation::Judge(const Encoding::TakeChain& _shown) noexcept
{
  Node& node = Self();
  node.chainsShown.push_back(_shown);
  std::uint64_t signedUpTo = 0;
  Encoding::ItemLink link = _shown.stretch.start;
  for (const Encoding::LinkedItem& item : _shown.stretch.items)
  {
    const Encoding::ChainPlace place{.number = link.number + 1, .previous = link.hash};
    link = {.number = place.number, .hash = Encoding::LinkOf(_shown.device, place, item.kind, item.name)};
    if (std::ranges::any_of(_shown.signatures, [&link](const Bytes& _record) { return HoldsSignatures(_record, link.hash); }))
    {
      signedUpTo = link.number;
    }
  }
  if (node.signedUpTo)
  {
    signedUpTo = node.signedUpTo(_shown, signedUpTo);
  }
  return {.signedUpTo = signedUpTo};
}

inline void RestOfInstallation::OnRuntimeCall(const Ipc::CallArrived& _arrived) noexcept
{
  Node& node = Self();
  auto notice = Encoding::ReadStoreToRuntime(_arrived.record);
  if (!notice)
  {
    node.isBroken = true;
    static_cast<void>(m_links[RUNTIME]->Calls().Refuse(_arrived.call).has_value());
    return;
  }
  Encoding::StoreToRuntimeAnswer answer;
  if (std::holds_alternative<Encoding::ObjectChanged>(*notice))
  {
    answer.results = Encoding::ObjectChangeTaken{};
  }
  else if (std::holds_alternative<Encoding::SyncStateChanged>(*notice))
  {
    answer.results = Encoding::SyncStateChangeTaken{};
  }
  else
  {
    answer.results = Encoding::OfflineStateChangeTaken{};
  }
  node.notices.push_back(*notice);
  const auto record = Encoding::WriteStoreToRuntimeAnswer(answer);
  if (!record || !m_links[RUNTIME]->Calls().Answer(_arrived.call, *record))
  {
    static_cast<void>(m_links[RUNTIME]->Calls().Refuse(_arrived.call).has_value());
  }
}

inline void RestOfInstallation::Carry(Ipc::IncomingCallId _call, Encoding::CarrySync& _carry) noexcept
{
  Node& node = Self();
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const auto to = m_world.NodeOf(_carry.device);
  if (!to || *to == m_nodeNumber)
  {
    AnswerStore(_call, {.outcome = PCode::Outcome::Rejected,
                        .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceUnknown),
                        .results = std::nullopt});
    return;
  }
  if (!m_world.MayLeave(m_nodeNumber, *to, _carry.objects, {}, true))
  {
    ++node.egressRefusedCount;
    AnswerStore(_call, {.outcome = PCode::Outcome::Rejected,
                        .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::EgressRefused),
                        .results = std::nullopt});
    return;
  }
  ++node.carriedCount;
  // What a store states of itself has to be durable, since the other one tells apps what is safe here by it. It is
  // held against what a crash leaves, when there is one.
  if (auto request = Sync::ReadSyncRequest(_carry.message))
  {
    if (auto* stated = std::get_if<Sync::CompareChains>(&*request))
    {
      node.lastStatement = std::move(*stated);
    }
  }
  SimulatedPlatform::Choices& network = m_world.Network();
  if ((m_world.IsCut(m_nodeNumber, *to) || !m_world.IsOn(*to)) && !m_world.Habits().isAwayWaitedFor && network.Happens(500'000))
  {
    // A broker that knows it has no way to the device says so, and has sent nothing.
    AnswerStore(_call, {.outcome = PCode::Outcome::Unreachable, .detail = 0, .results = std::nullopt});
    return;
  }
  m_carrying.emplace(_call, Carried{.sinceNanoseconds = now, .isSilent = network.Happens(m_world.Habits().silentPerMillion)});
  m_world.Post({.from = m_nodeNumber,
                .to = *to,
                .isAnswer = false,
                .dueNanoseconds = 0,
                .askerLife = node.life,
                .askerCall = _call,
                .question = std::move(_carry.message),
                .answer = {}});
}

inline void RestOfInstallation::TakeLetters() noexcept
{
  Node& node = Self();
  const std::uint64_t now = m_world.Simulation().NowNanoseconds();
  std::vector<Letter>& letters = m_world.Letters();
  std::vector<Letter> mine;
  std::erase_if(letters,
                [&](Letter& _letter)
                {
                  if (_letter.to != m_nodeNumber || _letter.dueNanoseconds > now)
                  {
                    return false;
                  }
                  mine.push_back(std::move(_letter));
                  return true;
                });
  for (Letter& letter : mine)
  {
    if (!letter.isAnswer)
    {
      const auto record =
        Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ServeSync{.device = m_world.NodeAt(letter.from).device,
                                                                                 .message = letter.question,
                                                                                 .scope = m_world.ScopeBetween(m_nodeNumber, letter.from),
                                                                                 .isBelieved = !m_world.NodeAt(letter.from).isLocked}});
      if (!record)
      {
        continue;
      }
      const auto call = m_links[BROKER]->Calls().Call(*record, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE);
      if (call)
      {
        m_serving.emplace(*call, std::move(letter));
      }
      continue; // otherwise it is lost, as on the way
    }
    if (letter.askerLife != node.life || m_carrying.erase(letter.askerCall) == 0)
    {
      continue; // for a process that is gone, or a call that was answered or given up
    }
    if (letter.answer.results && node.rewriteAnswer && (!node.rewriteFrom || *node.rewriteFrom == letter.from))
    {
      if (auto* carried = std::get_if<Encoding::SyncCarried>(&*letter.answer.results))
      {
        carried->message = node.rewriteAnswer(letter.question, std::move(carried->message));
      }
    }
    AnswerStore(letter.askerCall, letter.answer);
  }
}

inline void RestOfInstallation::LosePatience() noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  for (auto carried = m_carrying.begin(); carried != m_carrying.end();)
  {
    if (carried->second.isSilent || now - carried->second.sinceNanoseconds < m_world.Habits().patienceNanoseconds)
    {
      ++carried;
      continue;
    }
    AnswerStore(carried->first, {.outcome = PCode::Outcome::TimedOut, .detail = 0, .results = std::nullopt});
    carried = m_carrying.erase(carried);
  }
}

inline void RestOfInstallation::MakeCalls() noexcept
{
  Node& node = Self();
  if (m_testCall || node.calls.empty())
  {
    return;
  }
  const Step& step = node.calls.front();
  const std::size_t service = step.index() == 0 ? BROKER : RUNTIME;
  const auto* toStore = std::get_if<Encoding::BrokerToStore>(&step);
  const auto record = toStore != nullptr ? Encoding::WriteBrokerToStore(*toStore)
                                         : Encoding::WriteRuntimeToStore(*std::get_if<Encoding::RuntimeToStore>(&step));
  if (!record)
  {
    node.isBroken = true; // the test asked what can't be written
    node.calls.pop_front();
    ++node.lostCallCount;
    return;
  }
  const std::uint64_t deadline = node.callNanoseconds ? m_port.MonotonicNanoseconds() + *node.callNanoseconds : Ipc::NO_DEADLINE;
  const auto call = m_links[service]->Calls().Call(*record, ANSWER_BYTES_MAX, deadline);
  if (!call)
  {
    return; // it has not said yet what it takes, or it is gone
  }
  m_testCall = {service, *call};
  if (const auto* commit = toStore == nullptr ? nullptr : std::get_if<Encoding::CommitEntries>(toStore))
  {
    // A broker knows the key events it commits.
    for (const Encoding::CommitEntry& entry : commit->entries)
    {
      if (const auto* event = std::get_if<Encoding::CommitKeyEvent>(&entry))
      {
        node.knownKeyEvents.insert(KeyEventName(event->event));
        if (const auto read = Encoding::ReadKeyEvent(event->event))
        {
          node.restsOfKnown[KeyEventName(event->event)] = Encoding::WhatItRestsOn(*read);
        }
      }
    }
  }
  node.calls.pop_front();
}

} // namespace Neuron::ObjectStoreCoreTests
