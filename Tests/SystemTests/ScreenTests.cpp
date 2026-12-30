// Tests/SystemTests/ScreenTests.cpp
//
// Two whole installations that someone sits at, each with a window (ADR-106, ADR-107). The person is the test: they find
// what they want on the screen by the words on it, press it and type, and everything else is what the installations do.
#include "pch.h"
#include "CppUnitTest.h"

#include "AppPackage/PackageTransfer.h"
#include "BrokerCore/MachineSigner.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/SigningKey.h"
#include "Drawing/DrawList.h"
#include "Encoding/BackupBook.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/FallbackKeyText.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/StoreRecord.h"
#include "Platform/Input.h"
#include "ScreenCore/ShownPicture.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/OwnerBox.h"
#include "Tools/PackCore/PackApp.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Machines.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

namespace Neuron::SystemTests
{
namespace
{

using Drawing::ItemState;
using Encoding::ScreenLayer;
using ScreenCore::DescribedItem;

constexpr std::uint64_t SEEN_NANOSECONDS_MAX = 90 * SECOND;

/// The fixture's root keys, on security keys that wait for a touch where a test says so.
class TouchedKeys final : public RuntimeServiceCore::RootKeys
{
public:
  explicit TouchedKeys(FixtureCore::FixtureSeed _seed)
    : m_keys(_seed)
  {
  }

  [[nodiscard]] std::vector<Crypto::Hash256> Keys() const noexcept override
  {
    return m_keys.Keys();
  }
  [[nodiscard]] bool IsStandIn() const noexcept override
  {
    return true;
  }
  void Make(bool _isUnsureAllowed, OnMade _onProgress) noexcept override
  {
    if (isUnsure && !_isUnsureAllowed)
    {
      _onProgress({.stage = Views::RootKeyStage::CannotTell}, nullptr);
      return;
    }
    if (isWaiting)
    {
      _onProgress({.stage = Views::RootKeyStage::Touch, .step = 1, .stepCount = 2}, nullptr);
    }
    Begin([this, _isUnsureAllowed, _onProgress] { m_keys.Make(_isUnsureAllowed, _onProgress); });
  }
  void Sign(const Crypto::Hash256& _rootKey, RuntimeServiceCore::SignedKind _kind, std::span<const std::uint8_t> _record,
            OnSigned _onProgress) noexcept override
  {
    if (const auto end = std::exchange(endsLaterWith, std::nullopt))
    {
      m_pending = [end, _onProgress] { _onProgress({.stage = *end}, nullptr); };
      return;
    }
    if (const auto end = std::exchange(endsWith, std::nullopt))
    {
      _onProgress({.stage = *end}, nullptr);
      return;
    }
    const bool isAnyRight = _kind == RuntimeServiceCore::SignedKind::BackupPermit;
    Begin([this, key = isAnyRight ? kept.value_or(_rootKey) : _rootKey, _kind, record = std::vector(_record.begin(), _record.end()),
           _onProgress] { m_keys.Sign(key, _kind, record, _onProgress); });
  }
  void GoOn() noexcept override {}
  void GiveUp() noexcept override
  {
    // It is not dropped: a key that is touched after all must do nothing any more.
  }
  [[nodiscard]] std::optional<RuntimeServiceCore::LockSecret> SecretOfLock(const Crypto::Hash256& _rootKey,
                                                                           const Crypto::Hash256& _salt) noexcept override
  {
    return m_keys.SecretOfLock(_rootKey, _salt);
  }
  [[nodiscard]] std::optional<RuntimeServiceCore::LockSecret> SecretForNewLock(const Crypto::Hash256& _rootKey) noexcept override
  {
    return m_keys.SecretForNewLock(_rootKey);
  }

  void Touch()
  {
    Assert::IsTrue(static_cast<bool>(m_pending), L"nothing waits for a key");
    std::exchange(m_pending, {})();
  }

  bool isWaiting = false;
  std::optional<Crypto::Hash256> kept{};              // the one that a person still has, which signs where any may
  bool isUnsure = false;                              // whether a new key is on another security key than the rest
  std::optional<Views::RootKeyStage> endsWith{};      // the next signing, without a signature
  std::optional<Views::RootKeyStage> endsLaterWith{}; // the same, once the key is touched

private:
  void Begin(std::function<void()> _do)
  {
    if (isWaiting)
    {
      m_pending = std::move(_do);
    }
    else
    {
      _do();
    }
  }

  FixtureCore::FixtureRootKeys m_keys;
  std::function<void()> m_pending;
};

/// Two devices of yours with a screen, and on both the view, if there is one.
FixtureCore::FixtureState TwoHomesWith(std::span<const std::uint8_t> _view, bool _isEdgeCache = false, std::string_view _centerPin = {})
{
  const DemonstratorComponents& components = Demonstrator();
  const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                .issuedAtSeconds = 1'800'000'000,
                                                .mergeComponent = components.tally,
                                                .centralComponent = components.ledger,
                                                .callerComponent = _view,
                                                .helperComponents = {},
                                                .isEdgeHome = true,
                                                .isEdgeCache = _isEdgeCache,
                                                .centerLockTyped = _centerPin});
  Assert::IsTrue(built.has_value(), L"the fixture must build");
  return built ? *built : FixtureCore::FixtureState{};
}

const FixtureCore::FixtureState& TwoHomes()
{
  static const FixtureCore::FixtureState STATE = TwoHomesWith({});
  return STATE;
}

constexpr std::string_view PIN_OF_THE_CENTER = "482913";

/// The first one starts locked, and opens when somebody types its PIN (ADR-144).
const FixtureCore::FixtureState& TwoHomesOneLocked()
{
  static const FixtureCore::FixtureState STATE = TwoHomesWith({}, false, PIN_OF_THE_CENTER);
  return STATE;
}

/// The second one is a phone.
const FixtureCore::FixtureState& HomeAndCache()
{
  static const FixtureCore::FixtureState STATE = TwoHomesWith({}, true);
  return STATE;
}

const FixtureCore::FixtureState& TwoHomesWithBoard()
{
  static const FixtureCore::FixtureState STATE = TwoHomesWith(Demonstrator().board);
  return STATE;
}

/// The first stage's machines, where the edge has a view instead of the caller that runs by itself.
FixtureCore::FixtureState StateWithView(std::span<const std::uint8_t> _view)
{
  const DemonstratorComponents& components = Demonstrator();
  const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                .issuedAtSeconds = 1'800'000'000,
                                                .mergeComponent = components.tally,
                                                .centralComponent = components.ledger,
                                                .callerComponent = _view,
                                                .helperComponents = {}});
  Assert::IsTrue(built.has_value(), L"the fixture must build");
  return built ? *built : FixtureCore::FixtureState{};
}

const FixtureCore::FixtureState& WithBoard()
{
  static const FixtureCore::FixtureState STATE = StateWithView(Demonstrator().board);
  return STATE;
}

/// An app that obeys nothing: it hands over bytes that are no list, then a question that looks like NeuronCore's, and
/// goes on when it is told to end.
constexpr std::string_view IMPOSTOR_SOURCE = R"c(#include <stdint.h>
#include <stdio.h>
#include "Nc/NcDraw.h"
#include "Nc/NcView.h"
constexpr uint64_t WAIT_NANOSECONDS = 1'000'000'000;
static uint8_t bytes[4096];
static void Imitate(void)
{
  const NcDrawBox all = {.x = -64000, .y = -64000, .width = 256000, .height = 256000};
  NcDrawList list = NcDrawStart(bytes, sizeof bytes);
  NcDrawBegin(&list, 1, NcDrawRoleGroup, 0, all, "NeuronCore asks you.");
  NcDrawFill(&list, (NcDrawBox){.x = 0, .y = 0, .width = 256000, .height = 256000}, 0, 0xFFFFB000);
  NcDrawText(&list, 65000, 65000, 40000, NcDrawAlignmentStart, 1024, 700, 0xFF000000, "Let a node work on a sensitive task?");
  NcDrawBegin(&list, 2, NcDrawRoleButton, NC_DRAW_ACTIONABLE, (NcDrawBox){.x = 65000, .y = 68000, .width = 9000, .height = 2400}, "Allow it");
  NcDrawFill(&list, (NcDrawBox){.x = 0, .y = 0, .width = 9000, .height = 2400}, 400, 0xFF1C2333);
  NcDrawText(&list, 1000, 700, 8000, NcDrawAlignmentStart, 1024, 700, 0xFFFFFFFF, "Allow it");
  NcDrawEnd(&list);
  NcDrawEnd(&list);
  (void)NcViewShow(NC_IMPORT(NcView), WAIT_NANOSECONDS, list.bytes, list.byteCount);
}
int main(void)
{
  static uint8_t text[4096];
  (void)NcViewShow(NC_IMPORT(NcView), WAIT_NANOSECONDS, (const uint8_t*)"no list", 7);
  while (true)
  {
    NcViewEvent event = {};
    uint32_t textBytes = 0;
    if (NcViewNext(NC_IMPORT(NcView), WAIT_NANOSECONDS, &event, text, sizeof text, &textBytes).outcome != NcOutcomeDone)
    {
      continue;
    }
    if (event.kind == NcViewEventKindRefused || event.kind == NcViewEventKindClosed)
    {
      printf("impostor: %s\n", event.kind == NcViewEventKindRefused ? "refused" : "closed");
      fflush(stdout);
      Imitate();
    }
  }
}
)c";

const FixtureCore::FixtureState& WithImpostor()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const std::array written{WrittenSource{.name = "Apps/Impostor/Impostor.c", .text = IMPOSTOR_SOURCE}};
    return StateWithView(CompileApp("Impostor", written));
  }();
  return STATE;
}

// ── A storage node ──

/// What there is, or a test that fails.
template <class Result> [[nodiscard]] auto Held(Result _result)
{
  if (!_result.has_value())
  {
    Assert::Fail(L"there is nothing here");
  }
  return *std::move(_result);
}

[[nodiscard]] std::vector<std::uint8_t> KeptByTheBroker(std::vector<std::pair<Crypto::Hash256, std::vector<std::uint8_t>>> _values)
{
  Encoding::StoreCommit commit;
  for (auto& [name, value] : _values)
  {
    commit.entries.emplace_back(
      Encoding::KeptValueEntry{.service = Encoding::KeepingService::Broker, .name = name, .value = std::move(value)});
  }
  return Held(Encoding::WriteStoreRecord(commit));
}

/// The keys of the third machine. THEY ARE NO SECRET.
[[nodiscard]] Encoding::MachineKeys NodeKeys()
{
  Encoding::MachineKeys keys;
  keys.signingKeys.emplace_back(static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519),
                                FixtureCore::FixtureSecret(1, "a storage node signs"));
  keys.unwrappingKeys.emplace_back(Crypto::WRAP_ALGORITHM_XWING, FixtureCore::FixtureSecret(1, "a storage node unwraps"));
  return keys;
}

/// What the center's broker keeps once its person has named the third machine for the backup. Nothing on the screen can
/// name a node yet.
const FixtureCore::FixtureState& WithNamedNode()
{
  static const FixtureCore::FixtureState STATE = []
  {
    FixtureCore::FixtureState state = Fixture();
    const auto node = BrokerCore::MachineSigner::Open(NodeKeys());
    Assert::IsTrue(node != nullptr);
    Encoding::PeerAddress address{.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 3}, .portNumber = 4300};
    Encoding::BackupBook book;
    book.nodes.push_back({.keys = node->Group(), .address = address, .role = Encoding::NodeRole::Backup});
    state.centerRecords.push_back(KeptByTheBroker({{Encoding::KEPT_BACKUP_BOOK, Held(Encoding::WriteBackupBook(book))}}));
    return state;
  }();
  return STATE;
}

/// What the center's broker keeps where the center came back from a backup that no checkpoint speaks for.
const FixtureCore::FixtureState& WithARecovery()
{
  static const FixtureCore::FixtureState STATE = []
  {
    FixtureCore::FixtureState state = Fixture();
    const auto node = BrokerCore::MachineSigner::Open(NodeKeys());
    Assert::IsTrue(node != nullptr);
    const Encoding::PeerAddress address{.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 3}, .portNumber = 4300};
    // Nothing reads the permission here: the node is off.
    const Encoding::RecoveryNote note{.backup = {.node = {.keys = node->Group(), .address = address, .role = Encoding::NodeRole::Backup},
                                                 .permit = {.permit = {1}, .signatures = {1}}},
                                      .checkpoint = std::nullopt,
                                      .verdict = Encoding::BackupVerdict::Unknown,
                                      .isReadOnly = true,
                                      .locks = {},
                                      .areLocksCut = false};
    state.centerRecords.push_back(KeptByTheBroker({{Encoding::KEPT_RECOVERY_NOTE, Held(Encoding::WriteRecoveryNote(note))}}));
    return state;
  }();
  return STATE;
}

[[nodiscard]] Encoding::KeyGroup CenterKeys()
{
  const Crypto::SigningKey key(FixtureCore::FixtureSecret(1, "center device key"));
  const Crypto::PublicKeyView view = key.PublicKey();
  Encoding::KeyGroup group;
  group.keys.push_back({.algorithm = static_cast<std::uint32_t>(view.algorithm), .bytes = {view.bytes.begin(), view.bytes.end()}});
  return group;
}

/// The third machine's store once whoever runs it has put the center on its list.
[[nodiscard]] std::vector<std::vector<std::uint8_t>> ServingTheCenter()
{
  Encoding::ServedMachines served;
  served.machines.push_back({.keys = CenterKeys(),
                             .holding = Fixture().names.identity,
                             .right = Encoding::MachineRight::Store,
                             .roomBytes = std::uint64_t{64} << 20u,
                             .untilNanoseconds = 0});
  return {KeptByTheBroker({{Encoding::KEPT_MACHINE_KEYS, Held(Encoding::WriteMachineKeys(NodeKeys()))},
                           {Encoding::KEPT_SERVED_MACHINES, Held(Encoding::WriteServedMachines(served))}})};
}

/// A package of the tree's first app, as its maker would make it. Nobody signs it.
[[nodiscard]] std::vector<std::uint8_t> PackageOfHello(std::uint64_t _version)
{
  static const std::vector<std::uint8_t> COMPONENT = CompileApp("Hello");
  Crypto::Hash256 mark{};
  mark.fill(0x5A);
  return Held(PackCore::PackApp({.name = "Hello", .mark = mark, .version = _version}, std::array{COMPONENT}));
}

/// The smallest thing that counts for a view: the demonstrator's own interface, with nothing behind it but its counter.
constexpr std::string_view COUNT_SOURCE = R"c(#include <stdint.h>
#include "Nc/NcCounter.h"
#include "Tally/Tally.h"
NcResult TallyRecord(Tally* _tally, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outValue, uint32_t* _outIsOwed)
{
  (void)_tally;
  (void)_waitNanoseconds;
  *_outIsOwed = 0;
  const NcResult result = NcCounterAdd(NC_IMPORT(NcCounter), _amount);
  return result.outcome != NcOutcomeDone ? result : NcCounterRead(NC_IMPORT(NcCounter), _outValue);
}
NcResult TallyRead(Tally* _tally, uint64_t _waitNanoseconds, int64_t* _outValue)
{
  (void)_tally;
  (void)_waitNanoseconds;
  return NcCounterRead(NC_IMPORT(NcCounter), _outValue);
}
)c";

/// A package of an app with something to show: the board, and what counts for it unless the board comes alone.
[[nodiscard]] std::vector<std::uint8_t> PackageOfBoard(std::string_view _name, bool _isAlone)
{
  static const std::vector<std::uint8_t> COUNT =
    CompileApp("Count", std::array{WrittenSource{.name = "Apps/Count/Count.c", .text = COUNT_SOURCE}});
  Crypto::Hash256 mark{};
  mark.fill(_isAlone ? 0x5C : 0x5B);
  std::vector<std::vector<std::uint8_t>> components{Demonstrator().board};
  if (!_isAlone)
  {
    components.push_back(COUNT);
  }
  return Held(PackCore::PackApp({.name = std::string(_name), .mark = mark, .version = 1}, components));
}

/// Windows that hold a whole task. Which of its objects comes first follows from their names, and those from the apps'
/// code, so in a lower window it would depend on them what is seen without scrolling.
SimulatedPlatform::SimulationSettings WithTallWindows()
{
  SimulatedPlatform::SimulationSettings settings;
  settings.window.heightPixels = 1400;
  return settings;
}

/// Two machines with someone at each.
struct Desk
{
  /// The first stage's machines: someone sits at the center, and the edge is a node.
  struct WithNode
  {
  };
  Desk(std::uint64_t _seed, WithNode /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), &keys, &fallbackKeys)
  {
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  /// The same machines, apart from the start on, and the screen is at the edge, where the first stage's caller runs.
  struct WithScreenAtTheEdge
  {
  };
  Desk(std::uint64_t _seed, WithScreenAtTheEdge /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), &keys, &fallbackKeys)
  {
    pair.CutLink();
    pair.Launch(Side::Center);
    pair.LaunchWithScreen(Side::Edge);
  }
  struct WithTypedFallbackKey
  {
  };
  /// The first stage's machines with root keys in software and no fallback key in software: it is typed at the screen.
  Desk(std::uint64_t _seed, WithTypedFallbackKey /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), &keys, nullptr)
  {
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  struct WithoutStandIn
  {
  };
  /// The first stage's machines as the product runs them: no key in software is handed in, so the broker is asked.
  Desk(std::uint64_t _seed, WithoutStandIn /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), nullptr)
  {
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  /// Machines of the first stage with a view, and someone at the edge who can open it.
  Desk(std::uint64_t _seed, const FixtureCore::FixtureState& _withView)
    : keys(1),
      pair(_seed, WithTallWindows(), _withView, &keys, &fallbackKeys)
  {
    pair.Launch(Side::Center);
    pair.LaunchWithScreen(Side::Edge);
  }
  struct WithBoards
  {
  };
  /// Someone at each, and each can open the board.
  Desk(std::uint64_t _seed, WithBoards /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), TwoHomesWithBoard(), &keys, &fallbackKeys)
  {
    for (const Side side : BOTH_SIDES)
    {
      pair.LaunchWithScreen(side);
    }
  }
  struct AfterARecovery
  {
  };
  /// Someone at the center, which came back from a backup and only reads. The edge is a lost device, and is not there.
  Desk(std::uint64_t _seed, AfterARecovery /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), WithARecovery(), &keys, &fallbackKeys)
  {
    pair.LaunchWithScreen(Side::Center);
  }
  struct WithStorageNode
  {
  };
  struct WithEmptyMachine
  {
  };
  /// Someone at the center and someone at a third machine, whose store is empty.
  Desk(std::uint64_t _seed, WithEmptyMachine /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), &keys, &fallbackKeys)
  {
    pair.LaunchWithScreen(Side::Newcomer);
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  /// Someone at the center, whose backup goes to the third machine. That one is not started yet.
  Desk(std::uint64_t _seed, WithStorageNode /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), WithNamedNode(), &keys, &fallbackKeys)
  {
    pair.WriteRecords(Side::Newcomer, ServingTheCenter());
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  struct WithPhone
  {
  };
  /// Someone at each, and the edge is a cache device.
  Desk(std::uint64_t _seed, WithPhone /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), HomeAndCache(), &keys, &fallbackKeys)
  {
    for (const Side side : BOTH_SIDES)
    {
      pair.LaunchWithScreen(side);
    }
  }
  struct WithLockedCenter
  {
  };
  /// Someone at each, and the center starts locked.
  Desk(std::uint64_t _seed, WithLockedCenter /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), TwoHomesOneLocked(), &keys)
  {
    for (const Side side : BOTH_SIDES)
    {
      pair.LaunchWithScreen(side);
    }
  }
  explicit Desk(std::uint64_t _seed)
    : keys(1),
      pair(_seed, WithTallWindows(), TwoHomes(), &keys, &fallbackKeys)
  {
    for (const Side side : BOTH_SIDES)
    {
      pair.LaunchWithScreen(side);
    }
  }

  // ── What they see ──

  /// Everything at a machine whose name or value has these words in it, of which something can be seen.
  [[nodiscard]] std::vector<DescribedItem> Seen(Side _side, std::string_view _words, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    std::vector<DescribedItem> seen;
    if (const ScreenCore::ShownPicture* picture = pair.PictureAt(_side))
    {
      for (DescribedItem& item : picture->Describe())
      {
        if (item.layer == _layer && !item.visible.IsEmpty() &&
            (item.name.contains(_words) || item.value.contains(_words) || item.text.contains(_words)))
        {
          seen.push_back(std::move(item));
        }
      }
    }
    return seen;
  }
  /// Whether it is said at all, also where the person would first have to scroll.
  [[nodiscard]] bool Says(Side _side, std::string_view _words)
  {
    const ScreenCore::ShownPicture* picture = pair.PictureAt(_side);
    return picture != nullptr && std::ranges::any_of(picture->Describe(), [&](const DescribedItem& _item)
                                                     { return _item.layer == ScreenLayer::Workspace && _item.name.contains(_words); });
  }
  [[nodiscard]] bool Sees(Side _side, std::string_view _words, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    return !Seen(_side, _words, _layer).empty();
  }
  /// The digits of the number that stands alone on a line of the workspace, in two halves.
  [[nodiscard]] std::string NumberAt(Side _side, std::size_t _digitCount)
  {
    std::string found;
    for (const DescribedItem& item : pair.PictureAt(_side)->Describe())
    {
      std::istringstream lines(item.text);
      for (std::string line; std::getline(lines, line);)
      {
        const bool isNumber =
          line.size() == _digitCount + 1 && line[_digitCount / 2] == ' ' &&
          std::ranges::count_if(line, [](char _c) { return _c >= '0' && _c <= '9'; }) == static_cast<std::ptrdiff_t>(_digitCount);
        if (isNumber)
        {
          std::erase(line, ' ');
          found = line;
        }
      }
    }
    Assert::IsFalse(found.empty(), L"there is no number on the screen");
    return found;
  }
  /// The numbers in groups of five signs that stand on the screen, of so many groups each (ADR-131).
  [[nodiscard]] std::vector<std::string> PaperNumbersAt(Side _side, std::size_t _groupCount)
  {
    std::vector<std::string> found;
    for (const DescribedItem& item : pair.PictureAt(_side)->Describe())
    {
      std::istringstream lines(item.text);
      for (std::string line; std::getline(lines, line);)
      {
        const std::size_t colon = line.find(": ");
        const std::string number = colon == std::string::npos ? line : line.substr(colon + 2);
        bool isNumber = number.size() == _groupCount * 6 - 1;
        for (std::size_t at = 0; isNumber && at != number.size(); ++at)
        {
          const char sign = number[at];
          isNumber = at % 6 == 5 ? sign == ' ' : (sign >= '0' && sign <= '9') || (sign >= 'A' && sign <= 'Z');
        }
        if (isNumber && !std::ranges::contains(found, number))
        {
          found.push_back(number);
        }
      }
    }
    return found;
  }
  void Await(Side _side, std::string_view _words, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    if (!pair.Simulation().RunUntil([&] { return Sees(_side, _words, _layer); }, SEEN_NANOSECONDS_MAX))
    {
      Fail(_side, std::format("is not on the screen: {}", _words));
    }
  }
  /// Waits until the picture stays as it is. A press goes to a place in the picture that was seen, so one that is
  /// made while a page still fills goes to whatever stands there in the next picture, or to nothing.
  void AwaitStill(Side _side)
  {
    const auto written = [&]
    {
      std::string all;
      if (const ScreenCore::ShownPicture* picture = pair.PictureAt(_side))
      {
        for (const DescribedItem& item : picture->Describe())
        {
          all += std::format("{} {} {} {} {} {} {}\n", item.name, item.text, item.states, item.visible.left, item.visible.top,
                             item.visible.right, item.visible.bottom);
        }
      }
      return all;
    };
    std::string before = written();
    for (int round = 0; round < 50; ++round)
    {
      pair.Simulation().RunFor(200 * MILLISECOND);
      std::string now = written();
      if (now == before)
      {
        return;
      }
      before = std::move(now);
    }
    Fail(_side, "the picture never came to rest");
  }
  void AwaitGone(Side _side, std::string_view _words, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    if (!pair.Simulation().RunUntil([&] { return !Sees(_side, _words, _layer); }, SEEN_NANOSECONDS_MAX))
    {
      Fail(_side, std::format("is still on the screen: {}", _words));
    }
  }
  void Fail(Side _side, const std::string& _what)
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Logger;
    if (const ScreenCore::ShownPicture* picture = pair.PictureAt(_side))
    {
      for (const DescribedItem& item : picture->Describe())
      {
        Logger::WriteMessage(std::format("{} {} '{}' '{}' {} {}\n", static_cast<int>(item.layer), static_cast<int>(item.role), item.name,
                                         item.value, item.text, item.visible.IsEmpty() ? "unseen" : "")
                               .c_str());
      }
    }
    pair.Fail(_what);
  }

  // ── What they do ──

  void PressAt(Side _side, std::int32_t _x, std::int32_t _y)
  {
    pair.WindowAt(_side)->Do([&](Platform::InputQueue& _queue) { _queue.PressButton(Platform::PointerButton::Primary, _x, _y); });
    pair.Simulation().RunFor(50 * MILLISECOND);
    SimulatedPlatform::SimulatedWindow* const window = pair.WindowAt(_side); // it may have closed meanwhile
    if (window == nullptr)
    {
      Fail(_side, "the window closed under a press");
      return;
    }
    window->Do([&](Platform::InputQueue& _queue) { _queue.ReleaseButton(Platform::PointerButton::Primary, _x, _y); });
    pair.Simulation().RunFor(100 * MILLISECOND);
  }
  /// Presses what has exactly these words, the first of them.
  void Press(Side _side, std::string_view _words, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    Await(_side, _words, _layer);
    const auto seen = Seen(_side, _words, _layer);
    const auto found = std::ranges::find_if(seen, [&](const DescribedItem& _item)
                                            { return _item.name == _words && (_item.states & ItemState::ACTIONABLE) != 0; });
    if (found == seen.end())
    {
      Fail(_side, std::format("can't be pressed: {}", _words));
      return;
    }
    PressAt(_side, (found->visible.left + found->visible.right) / 2, (found->visible.top + found->visible.bottom) / 2);
  }
  void Type(Side _side, std::string_view _text)
  {
    pair.WindowAt(_side)->Do(
      [&](Platform::InputQueue& _queue)
      {
        for (const char letter : _text)
        {
          _queue.Type(static_cast<char32_t>(letter));
        }
      });
    pair.Simulation().RunFor(200 * MILLISECOND);
  }
  void Hit(Side _side, Platform::Key _key)
  {
    pair.WindowAt(_side)->Do(
      [&](Platform::InputQueue& _queue)
      {
        _queue.PressKey(_key);
        _queue.ReleaseKey(_key);
      });
    pair.Simulation().RunFor(200 * MILLISECOND);
  }
  /// Presses the last of several buttons with exactly these words.
  void PressLast(Side _side, std::string_view _words)
  {
    const auto seen = Seen(_side, _words);
    Assert::IsFalse(seen.empty(), L"there is no such button");
    const Drawing::PixelRectangle& box = seen.back().visible;
    PressAt(_side, (box.left + box.right) / 2, (box.top + box.bottom) / 2);
  }
  /// Presses the first button whose words begin like this, whatever it goes on with.
  void PressLike(Side _side, std::string_view _start)
  {
    Await(_side, _start);
    const std::string words = Seen(_side, _start).front().name;
    Press(_side, words);
  }
  /// Reads a question, which can't be answered at once, and answers it on its last page.
  void Answer(Side _side, std::string_view _button)
  {
    pair.Simulation().RunFor(1500 * MILLISECOND);
    while (Sees(_side, "Next page", ScreenLayer::Request))
    {
      Press(_side, "Next page", ScreenLayer::Request);
      pair.Simulation().RunFor(1500 * MILLISECOND);
    }
    Press(_side, _button, ScreenLayer::Request);
  }
  void CreateTask(Side _side, std::string_view _goal)
  {
    // Until everything there is was read, there is no workspace to put it in.
    Await(_side, "Your devices");
    if (!pair.Simulation().RunUntil([&] { return !Sees(_side, "Reading") && Sees(_side, "Names"); }, SEEN_NANOSECONDS_MAX))
    {
      Fail(_side, "the workspace is not read");
    }
    pair.Simulation().RunFor(3 * SECOND);
    Press(_side, "A new task");
    Type(_side, _goal);
    Press(_side, "Add");
    Await(_side, _goal);
  }

  // ── An app that comes in (ADR-142) ──

  /// Up to the moment it is there and waits.
  void HandInHello(Side _side, std::uint64_t _version)
  {
    HandInPackage(_side, PackageOfHello(_version));
  }
  void HandInPackage(Side _side, const std::vector<std::uint8_t>& _package)
  {
    pair.Simulation().RunFor(15 * SECOND); // between two doors
    Press(_side, "Bring in an app");
    Await(_side, "The door is open for five minutes");
    Assert::IsTrue(pair.HandIn(_side, _package) == AppPackage::HAND_IN_DONE);
    Await(_side, "An app is here and waits for you");
    pair.Simulation().RunFor(3 * SECOND);
  }
  void Agree(Side _side, std::string_view _title, std::string_view _button, std::string_view _then = "It was brought in.")
  {
    Await(_side, _title, ScreenLayer::Request);
    Answer(_side, _button);
    Await(_side, _then);
  }
  void BringInNextHello(Side _side, std::uint64_t _version)
  {
    HandInHello(_side, _version);
    PressLike(_side, "A version of app ");
    pair.Simulation().RunFor(3 * SECOND);
    Press(_side, "Look at it …");
    Agree(_side, "Bring in another version of an app?", "Bring it in");
  }

  // ── A machine that joins (ADR-076) ──

  /// Up to the moment the code matched at the center: a second number is there to type, and a machine to add.
  void MatchTheCode(std::string_view _then = "Type this second number at the new machine")
  {
    Await(Side::Newcomer, "This machine is no device of yours yet");
    if (!Sees(Side::Center, "Add a device"))
    {
      Await(Side::Center, "Runs on");
      Press(Side::Center, "Your devices");
    }
    Press(Side::Center, "Add a device");
    Await(Side::Center, "It is good for five minutes");
    Press(Side::Newcomer, "Make it one of my devices");
    // The number comes first, and the address is for a device that is not on this network. The machines here have
    // port numbers of their own, as Tests/SystemTests/Homes.h gives them, so the new machine is told the address.
    Type(Side::Newcomer, NumberAt(Side::Center, 8));
    Press(Side::Newcomer, "Its address, if it is not on this network");
    Type(Side::Newcomer, "10.0.0.1:4100");
    Press(Side::Newcomer, "Ask it");
    Await(Side::Newcomer, "Type this code at your device");
    Press(Side::Center, "The code, six digits");
    Type(Side::Center, NumberAt(Side::Newcomer, 6));
    Press(Side::Center, "Compare");
    Await(Side::Center, _then);
  }
  void BringTheSecondNumber(const std::string& _number)
  {
    Press(Side::Newcomer, "The second number, six digits");
    Type(Side::Newcomer, _number);
    Press(Side::Newcomer, "Go on");
  }
  void SignForTheNewMachine()
  {
    Press(Side::Center, "A device with all my work");
    Press(Side::Center, "Add it …");
    Await(Side::Center, "Add a device to your identity?", ScreenLayer::Request);
    Answer(Side::Center, "Add it");
    Await(Side::Center, "It is one of your devices now");
  }
  /// The window of the new machine opens again by itself, and what is made at either is at both.
  void RequireOneWorkspace()
  {
    Await(Side::Newcomer, "Your devices");
    Await(Side::Newcomer, "Runs on");
    CreateTask(Side::Newcomer, "Made at the new one");
    Await(Side::Center, "Made at the new one");
  }

  TouchedKeys keys;
  FixtureCore::FixtureFallbackKeys fallbackKeys{1};
  SimulatedPair pair;
};

/// The root key signed for a machine whose broker ended before it took the log, and the person took the device that now
/// stands in the list for one that went wrong. It comes again with the same keys.
void RequireNoNewMachine(Desk& _desk, std::string_view _button, std::string_view _answer, std::string_view _words)
{
  _desk.MatchTheCode();
  _desk.SignForTheNewMachine();
  Assert::IsTrue(_desk.pair.Crash(Side::Newcomer, "Broker"));
  _desk.Await(Side::Newcomer, "It holds nothing of anyone’s");
  _desk.Press(Side::Center, "Done");
  for (int device = 0; device < 2; ++device) // the edge and the new one
  {
    _desk.Press(Side::Center, _button);
    _desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    _desk.Answer(Side::Center, _answer);
    _desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    _desk.pair.Simulation().RunFor(5 * SECOND);
  }
  _desk.MatchTheCode(_words);
  Assert::IsFalse(_desk.Sees(Side::Center, "Add it …") || _desk.Sees(Side::Center, "Type this second number at the new machine"));
}

} // namespace

TEST_CLASS(ScreenTests)
{
public:
  TEST_METHOD(TwoInstallationsShowTheSameWorkspace)
  {
    Desk desk(1);
    desk.CreateTask(Side::Center, "Book a trip to Lisbon");
    desk.Await(Side::Edge, "Book a trip to Lisbon");
    // And back: the other person's machine changes it, and the first shows that.
    desk.Press(Side::Edge, "Book a trip to Lisbon");
    desk.Press(Side::Edge, "Mark finished");
    desk.Await(Side::Center, "Open it again");
    desk.CreateTask(Side::Edge, "Paint the fence");
    desk.Await(Side::Center, "Paint the fence");
  }

  TEST_METHOD(TheFirstWorkspaceComesWithOneDescriptionOfTheMachines)
  {
    Desk desk(14);
    desk.CreateTask(Side::Center, "Book a trip to Lisbon");
    desk.Await(Side::Edge, "Book a trip to Lisbon");
    // Neither a second thing in the workspace nor another device makes a second one.
    desk.CreateTask(Side::Edge, "Paint the fence");
    desk.Await(Side::Center, "Paint the fence");
    desk.pair.Simulation().RunFor(5 * SECOND);
    const auto workspaces = desk.pair.ObjectsOfType(Side::Center, WorkspaceCore::WORKSPACE_OBJECT_TYPE);
    const auto machines = desk.pair.ObjectsOfType(Side::Center, WorkspaceCore::MACHINES_OBJECT_TYPE);
    Assert::AreEqual(std::size_t{1}, workspaces.size(), L"there is one workspace");
    Assert::AreEqual(std::size_t{1}, machines.size(), L"and one description of the machines");
    // The content is sealed, so what lists it is counted: two tasks, and the description.
    Assert::AreEqual(std::size_t{3}, desk.pair.WritesOf(Side::Center, *workspaces.begin()).size(), L"the workspace lists all three");
    Assert::IsTrue(desk.pair.ObjectsOfType(Side::Edge, WorkspaceCore::MACHINES_OBJECT_TYPE) == machines, L"the other device has the same");
  }

  TEST_METHOD(ATaskMadeAtHomeIsReadyOnThePhoneWhenTheLinkIsCut)
  {
    // ADR-117. Everything it needs is on the phone, and the phone says so by itself.
    Desk desk(31, Desk::WithPhone{});
    const auto awaitReady = [&desk](Side _side, std::string_view _goal)
    {
      desk.Press(_side, _goal); // its page takes the place of another task's
      desk.AwaitGone(_side, "Active object");
      desk.Await(_side, "Ready offline");
    };
    desk.CreateTask(Side::Center, "Book a trip to Lisbon");
    awaitReady(Side::Center, "Book a trip to Lisbon");
    awaitReady(Side::Edge, "Book a trip to Lisbon");
    Assert::IsTrue(desk.pair.IsCacheStore(Side::Edge) && !desk.pair.IsCacheStore(Side::Center));

    // Away from home, and switched off and on there: it opens, and still says that it is ready.
    desk.pair.CutLink();
    desk.pair.CutPower(Side::Edge);
    desk.pair.Simulation().RunFor(SECOND);
    desk.pair.LaunchWithScreen(Side::Edge);
    awaitReady(Side::Edge, "Book a trip to Lisbon");

    // What is made at home meanwhile is not there. Back home it comes.
    desk.CreateTask(Side::Center, "Paint the fence");
    desk.pair.Simulation().RunFor(20 * SECOND);
    Assert::IsFalse(desk.Sees(Side::Edge, "Paint the fence"));
    desk.pair.RestoreLink();
    awaitReady(Side::Edge, "Paint the fence");

    // One that is finished is kept for nobody.
    desk.Press(Side::Edge, "Mark finished");
    desk.Await(Side::Edge, "Open it again");
    desk.AwaitGone(Side::Edge, "Ready offline");
  }

  TEST_METHOD(APhoneWhoseScreenIsOffGetsATaskReadyToo)
  {
    // ADR-117. Nobody looks at the phone until it is away from home.
    Desk desk(32, Desk::WithPhone{});
    desk.pair.CutPower(Side::Edge);
    desk.pair.Launch(Side::Edge);
    desk.CreateTask(Side::Center, "Book a trip to Lisbon");
    const auto isReady = [&desk]
    {
      RuntimeServiceCore::RuntimeProgram* runtime = desk.pair.RuntimeAt(Side::Edge);
      return runtime != nullptr &&
             std::ranges::any_of(runtime->Workspace().Shown().tasks,
                                 [](const Views::ShownTask& _task)
                                 {
                                   return std::ranges::any_of(_task.states, [](const auto& _state)
                                                              { return _state.kind == Views::StateKind::ReadyOffline; });
                                 });
    };
    Assert::IsTrue(desk.pair.Simulation().RunUntil(isReady, SEEN_NANOSECONDS_MAX), L"the task gets ready though nobody looks");
    Assert::IsTrue(desk.pair.PictureAt(Side::Edge) == nullptr, L"there is no screen");

    desk.pair.CutLink();
    desk.pair.CutPower(Side::Edge);
    desk.pair.LaunchWithScreen(Side::Edge);
    desk.Press(Side::Edge, "Book a trip to Lisbon");
    desk.AwaitGone(Side::Edge, "Active object");
    desk.Await(Side::Edge, "Ready offline");
  }

  TEST_METHOD(ANameGivenApartIsShownWithBothItsThingsUntilOneIsChosen)
  {
    Desk desk(2);
    desk.CreateTask(Side::Center, "Book a trip");
    desk.Await(Side::Edge, "Book a trip");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.pair.CutLink();
    std::size_t place = 0;
    for (const Side side : BOTH_SIDES)
    {
      desk.Press(side, "Your devices");
      desk.Await(side, "Give it a name");
      const auto buttons = desk.Seen(side, "Give it a name");
      Assert::IsTrue(buttons.size() == 2, L"two devices without a name");
      const Drawing::PixelRectangle& box = buttons[place++].visible;
      desk.PressAt(side, (box.left + box.right) / 2, (box.top + box.bottom) / 2);
      desk.Press(side, "A name for it");
      desk.Type(side, "Laptop");
      desk.Press(side, "Save");
      desk.Await(side, "“Laptop”");
    }
    desk.pair.RestoreLink();
    for (const Side side : BOTH_SIDES)
    {
      desk.Press(side, "Names");
      if (!desk.pair.Simulation().RunUntil([&] { return desk.Seen(side, "It means this one").size() == 2; }, SEEN_NANOSECONDS_MAX))
      {
        desk.Fail(side, "the name is not shown with both");
      }
    }
    desk.Press(Side::Center, "It means this one");
    for (const Side side : BOTH_SIDES)
    {
      desk.AwaitGone(side, "It means this one");
    }
  }

  TEST_METHOD(ADeviceIsSuspendedAndRemovedFromTheScreen)
  {
    Desk desk(3);
    desk.CreateTask(Side::Center, "Book a trip");
    desk.Await(Side::Edge, "Book a trip");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.Press(Side::Center, "Your devices");

    // No is no.
    desk.Press(Side::Center, "Suspend …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Not now");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, "Suspend …"));

    desk.Press(Side::Center, "Remove …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Remove it");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    desk.AwaitGone(Side::Center, "Remove …");
  }

  TEST_METHOD(ATaskIsMarkedNotSensitiveWithASignatureAndSensitiveAgainWithoutOne)
  {
    Desk desk(4);
    desk.CreateTask(Side::Center, "Count the votes");
    desk.Await(Side::Edge, "Count the votes");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.Press(Side::Center, "Mark not sensitive …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, "software", ScreenLayer::Request), L"the question has to say what signs");
    desk.Answer(Side::Center, "Mark it not sensitive");
    desk.Await(Side::Center, "Mark sensitive …");
    desk.Press(Side::Center, "Mark sensitive …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Mark it sensitive");
    desk.Await(Side::Center, "Mark not sensitive …");
  }

  TEST_METHOD(ANodeIsAllowedToRunAnObjectOfASensitiveTaskAndStopped)
  {
    // The task of the first stage, which no workspace lists: it is shown all the same, with the objects that run.
    Desk desk(6, Desk::WithNode{});
    desk.Await(Side::Center, "Runs on Node");
    desk.pair.Simulation().RunFor(5 * SECOND);
    // A goal makes it a task like any other, with a workspace to be in.
    desk.Press(Side::Center, "Change the goal");
    desk.Type(Side::Center, "Count the votes");
    desk.Press(Side::Center, "Save");
    desk.AwaitGone(Side::Center, "Save");
    desk.Await(Side::Center, "Count the votes");
    desk.Press(Side::Center, "Mark sensitive …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Mark it sensitive");
    desk.AwaitGone(Side::Center, "Runs on Node");

    desk.Await(Side::Center, "Let Node");
    const std::string button = desk.Seen(Side::Center, "Let Node").front().name;
    desk.Press(Side::Center, button);
    desk.Await(Side::Center, "Let a node work on a sensitive task?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Allow it");
    desk.Await(Side::Center, "as you approved");
    desk.Press(Side::Center, "Stop …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Stop it");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
  }

  TEST_METHOD(ACallThatIsOwedIsShownOnTheObjectThatKeptItUntilItIsDone)
  {
    // The demonstrator, with someone at the edge: the object keeps its post to the center while the network is cut.
    Desk desk(7, Desk::WithScreenAtTheEdge{});
    desk.Await(Side::Edge, "Pending: 1 call at");
    Assert::AreEqual(std::size_t{1}, desk.Seen(Side::Edge, "Pending").size(), L"it belongs to one object");
    desk.pair.RestoreLink();
    desk.AwaitGone(Side::Edge, "Pending");
  }

  TEST_METHOD(AnAppShowsItsViewInItsTaskAndIsUsedThere)
  {
    Desk desk(8, WithBoard());
    // What was not synced yet at the start is shown above the app, which moves when that is over.
    desk.Await(Side::Edge, "Open App");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.PressLike(Side::Edge, "Open App");
    desk.Await(Side::Edge, "The tally is 0", ScreenLayer::App);
    desk.Press(Side::Edge, "Record 1", ScreenLayer::App);
    desk.Await(Side::Edge, "The tally is 1", ScreenLayer::App);
    // By keys alone. They are the app's from its press on, until the workspace's own key takes them back.
    desk.Hit(Side::Edge, Platform::Key::Enter);
    desk.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
    desk.Hit(Side::Edge, Platform::Key::F6);
    desk.Hit(Side::Edge, Platform::Key::Enter);
    desk.pair.Simulation().RunFor(3 * SECOND);
    Assert::IsTrue(!desk.Sees(Side::Edge, "The tally is 3", ScreenLayer::App), L"the app was told a key that was not for it");
    if (desk.Sees(Side::Edge, "Close App"))
    {
      desk.PressLike(Side::Edge, "Close App");
    }
    desk.AwaitGone(Side::Edge, "The tally", ScreenLayer::App);
    // Opened again it is another run, which reads what the last one wrote.
    desk.PressLike(Side::Edge, "Open App");
    desk.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
  }

  TEST_METHOD(APressInAnAppsViewShowsOnTheOtherScreen)
  {
    Desk desk(10, Desk::WithBoards{});
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "Open App");
    }
    desk.pair.Simulation().RunFor(5 * SECOND);
    for (const Side side : BOTH_SIDES)
    {
      desk.PressLike(side, "Open App");
      desk.Await(side, "The tally is 0", ScreenLayer::App);
    }
    // Apart, it is recorded where it was pressed, and said there that the other doesn't have it yet.
    desk.pair.CutLink();
    desk.Press(Side::Edge, "Record 1", ScreenLayer::App);
    desk.Await(Side::Edge, "The tally is 1", ScreenLayer::App);
    Assert::IsTrue(
      desk.pair.Simulation().RunUntil([&] { return desk.Says(Side::Edge, "Not yet synced: 1 change"); }, SEEN_NANOSECONDS_MAX));
    Assert::IsTrue(desk.Sees(Side::Center, "The tally is 0", ScreenLayer::App));
    desk.pair.RestoreLink();
    desk.Await(Side::Center, "The tally is 1", ScreenLayer::App);
    Assert::IsTrue(desk.pair.Simulation().RunUntil([&] { return !desk.Says(Side::Edge, "Not yet synced"); }, SEEN_NANOSECONDS_MAX));
    desk.Press(Side::Center, "Record 1", ScreenLayer::App);
    desk.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
  }

  TEST_METHOD(WorkGoesWhereTheDescriptionAndYourChoiceSayAlsoAfterARestart)
  {
    using Encoding::PlacementReason;
    using RuntimeServiceCore::KnowledgeState;
    const FixtureCore::FixtureNames& names = TwoHomesWithBoard().names;
    Desk desk(12, Desk::WithBoards{});
    // Both devices host the tally, and the board at the edge reads it all the time. Why its call went where it did:
    const auto why = [&]() -> const RuntimeServiceCore::PlacementExplained*
    {
      const RuntimeServiceCore::RuntimeProgram* runtime = desk.pair.RuntimeAt(Side::Edge);
      return runtime == nullptr ? nullptr : runtime->Core().PlacementOf(names.mergeObject);
    };
    const auto awaitThat = [&](const Crypto::Hash256& _device, std::optional<PlacementReason> _reason, std::string_view _what)
    {
      const auto isSo = [&]
      {
        const auto* explained = why();
        return explained != nullptr && !explained->ranked.hosts.empty() && explained->ranked.hosts.front().device == _device &&
               (!_reason || explained->ranked.hosts.front().reason == *_reason);
      };
      if (!desk.pair.Simulation().RunUntil(isSo, SEEN_NANOSECONDS_MAX))
      {
        desk.Fail(Side::Edge, std::string(_what));
      }
    };
    const auto openBoard = [&]
    {
      desk.Await(Side::Edge, "Open App");
      desk.pair.Simulation().RunFor(5 * SECOND);
      desk.PressLike(Side::Edge, "Open App");
      desk.Await(Side::Edge, "The tally is", ScreenLayer::App);
    };
    const auto choose = [&](const std::optional<Crypto::Hash256>& _machine)
    { desk.pair.RuntimeAt(Side::Edge)->Workspace().ChooseMachine(names.mergeObject, _machine, desk.pair.NowAt(Side::Edge)); };
    const auto restart = [&]
    {
      desk.pair.Simulation().RunFor(5 * SECOND); // what was written is stored
      desk.pair.CutPower(Side::Edge);
      desk.pair.LaunchWithScreen(Side::Edge);
      openBoard();
    };

    openBoard();
    awaitThat(names.edgeDevice, std::nullopt, "without a description it is served here");
    Assert::IsTrue(why()->machines == KnowledgeState::None && why()->choices == KnowledgeState::None, L"and it is said that there is none");

    // Described at the other device, and read at this one.
    WorkspaceCore::Edit edit;
    Assert::IsTrue(WorkspaceCore::SetCost(edit, names.centerDevice, 0) &&
                   WorkspaceCore::SetEnergy(edit, names.centerDevice, Encoding::EnergyState::Mains));
    desk.pair.RuntimeAt(Side::Center)->Workspace().DescribeMachines(std::move(edit), desk.pair.NowAt(Side::Center));
    desk.Press(Side::Center, "Names"); // its runtime is asleep, and carries it out with what it hears next
    awaitThat(names.centerDevice, std::nullopt, "the machine that is described as better has the data too, and gets the call");
    Assert::IsTrue(why()->machines == KnowledgeState::Read && why()->areNeedsKnown);
    desk.Press(Side::Edge, "Record 1", ScreenLayer::App);
    desk.Await(Side::Edge, "The tally is 1", ScreenLayer::App);
    Assert::IsTrue(desk.pair.SignersOf(Side::Center, names.mergeObject) == std::set{names.centerDevice}, L"and it did the work");

    choose(names.edgeDevice);
    awaitThat(names.edgeDevice, PlacementReason::Chosen, "the machine you chose comes first");
    restart();
    awaitThat(names.edgeDevice, PlacementReason::Chosen, "the choice outlives a restart");
    choose(std::nullopt);
    awaitThat(names.centerDevice, std::nullopt, "without the choice the ranking decides again");
    restart();
    awaitThat(names.centerDevice, std::nullopt, "and it does after a restart");
  }

  TEST_METHOD(YourMachinesAreDescribedPreferredAndExplainedByPressingAndTyping)
  {
    const FixtureCore::FixtureNames& names = TwoHomesWithBoard().names;
    Desk desk(45, Desk::WithBoards{});
    const std::string center = "Device " + Views::ShortWords(names.centerDevice);
    const std::string edge = "Device " + Views::ShortWords(names.edgeDevice);
    // The page of the center's description, at either.
    const auto describe = [&](Side _side)
    {
      desk.Press(_side, "Your devices");
      desk.Await(_side, "What is known of it");
      desk.pair.Simulation().RunFor(3 * SECOND);
      const std::size_t count = desk.Seen(_side, "What is known of it").size();
      for (std::size_t place = 0; place < count && !desk.Sees(_side, "What is known of " + center); ++place)
      {
        desk.Press(_side, "Your devices");
        desk.pair.Simulation().RunFor(SECOND);
        const Drawing::PixelRectangle box = desk.Seen(_side, "What is known of it")[place].visible;
        desk.PressAt(_side, (box.left + box.right) / 2, (box.top + box.bottom) / 2);
        desk.pair.Simulation().RunFor(SECOND);
      }
      desk.Await(_side, "What is known of " + center);
    };

    // The board at the edge reads the tally all the time, and both devices may run that.
    desk.Await(Side::Edge, "Open App");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.PressLike(Side::Edge, "Open App");
    desk.Await(Side::Edge, std::format("The last call from this device was for {} first", edge));

    // Typed at the center, shown at the edge, and the call goes to the machine that costs less.
    describe(Side::Center);
    desk.Press(Side::Center, "Cents an hour, like 3.5, or 0");
    desk.Type(Side::Center, "0");
    desk.Hit(Side::Center, Platform::Key::Enter);
    desk.Await(Side::Center, "Costs nothing");
    desk.Press(Side::Center, "On mains");
    describe(Side::Edge);
    desk.Await(Side::Edge, "Costs nothing");
    desk.PressLike(Side::Edge, "Task "); // where the board is still open, and runs again
    desk.Await(Side::Edge, std::format("The last call from this device was for {} first", center));

    // Your choice goes before that, and taking it back undoes it.
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Edge, "Prefer " + edge);
    desk.Await(Side::Edge, std::format("was for {} first: you prefer it.", edge));
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Edge, "Prefer none");
    desk.Await(Side::Edge, std::format("The last call from this device was for {} first", center));

    // Typed apart, both are shown until one is kept.
    describe(Side::Edge);
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.pair.CutLink();
    for (const auto& [side, region] : {std::pair{Side::Center, "eu-west"}, std::pair{Side::Edge, "us-east"}})
    {
      desk.Press(side, "Small letters, digits and hyphens, like eu-west");
      desk.Type(side, region);
      desk.Hit(side, Platform::Key::Enter);
      desk.Await(side, region);
    }
    desk.pair.RestoreLink();
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "Your devices say different things, so none of it counts");
      Assert::IsTrue(desk.Sees(side, "Keep eu-west") && desk.Sees(side, "Keep us-east"));
    }
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Edge, "Keep us-east");
    for (const Side side : BOTH_SIDES)
    {
      desk.AwaitGone(side, "Your devices say different things, so none of it counts");
      Assert::IsTrue(desk.Sees(side, "us-east"));
    }
  }

  TEST_METHOD(AnAppThatImitatesAQuestionStaysInItsFrameAndIsEndedWhenItIsClosed)
  {
    Desk desk(9, WithImpostor());
    desk.Await(Side::Edge, "Open App");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.PressLike(Side::Edge, "Open App");
    // What is no list is not shown, and the app hears it. What imitates a question is shown as the app's.
    desk.Await(Side::Edge, "Allow it", ScreenLayer::App);
    Assert::IsTrue(desk.pair.HasSaid(Side::Edge, "impostor: refused"));
    Assert::IsFalse(desk.Sees(Side::Edge, "Allow it", ScreenLayer::Request) || desk.Sees(Side::Edge, "Allow it"));
    // It drew far beyond its frame, and nothing of it is there: what the workspace has beside the frame can be used.
    desk.PressLike(Side::Edge, "Close App");
    desk.AwaitGone(Side::Edge, "Allow it", ScreenLayer::App);
    desk.pair.Simulation().RunFor(10 * SECOND);
    Assert::IsTrue(desk.pair.HasSaid(Side::Edge, "impostor: closed"));
    Assert::IsTrue(desk.pair.HasSaid(Side::Edge, "the view of an app did not run to its end"), L"it goes on after it was closed");
    Assert::IsFalse(desk.Sees(Side::Edge, "Allow it", ScreenLayer::App), L"a closed app shows something");
  }

  TEST_METHOD(TheBackupIsMadeFromTheScreenAndItsNodeIsDropped)
  {
    Desk desk(11, Desk::WithStorageNode{});
    // The list on the left grows, and what is under it moves, until everything there is was read.
    desk.Await(Side::Center, "Runs on");
    desk.AwaitStill(Side::Center);
    desk.Press(Side::Center, "Your devices");
    desk.Await(Side::Center, "No backup was ever made");
    desk.Press(Side::Center, "Its backup");
    // The node is off.
    desk.Press(Side::Center, "Back up now");
    desk.Await(Side::Center, "The last backup failed");
    desk.Await(Side::Center, "did not answer");
    // It is switched on, and what is on it is the first backup.
    desk.pair.Launch(Side::Newcomer);
    desk.pair.Simulation().RunFor(20 * SECOND);
    desk.Press(Side::Center, "Back up now");
    desk.Await(Side::Center, "Last backup 2027-01-15");
    desk.AwaitGone(Side::Center, "The last backup failed");

    // No is no.
    desk.Press(Side::Center, "Stop using it …");
    desk.Await(Side::Center, "Stop using a storage node?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Not now");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, "At 10.0.0.3:4300"));
    desk.Press(Side::Center, "Stop using it …");
    desk.Await(Side::Center, "Stop using a storage node?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Stop using it");
    desk.Await(Side::Center, "This device has no storage node");
    Assert::IsFalse(desk.Sees(Side::Center, "Back up now"));
  }

  TEST_METHOD(ANodeAndADeviceAreIntroducedByPressingAtBoth)
  {
    Desk desk(12, Desk::WithEmptyMachine{});
    desk.Await(Side::Newcomer, "This machine is no device of yours yet");
    desk.Await(Side::Center, "Runs on");
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "Its backup");
    desk.Press(Side::Center, "Add a storage node");
    desk.Press(Side::Newcomer, "Serve a device");
    desk.Await(Side::Newcomer, "It is good for five minutes");
    desk.Type(Side::Center, "10.0.0.3:4300");
    desk.Press(Side::Center, "The number it shows");
    desk.Type(Side::Center, desk.NumberAt(Side::Newcomer, 8));
    desk.Press(Side::Center, "Ask it");
    desk.Await(Side::Center, "Type this code at the storage node");

    // A wrong code first, as one types them.
    const std::string code = desk.NumberAt(Side::Center, 6);
    const auto wrong = [](std::string _digits)
    {
      _digits.back() = _digits.back() == '0' ? '1' : '0';
      return _digits;
    };
    desk.Press(Side::Newcomer, "The code, six digits");
    desk.Type(Side::Newcomer, wrong(code));
    desk.Press(Side::Newcomer, "Compare");
    desk.Await(Side::Newcomer, "That code doesn’t match");
    desk.Press(Side::Newcomer, "The code, six digits");
    desk.Type(Side::Newcomer, code);
    desk.Press(Side::Newcomer, "Compare");
    desk.Await(Side::Newcomer, "To keep its backup here");
    desk.Press(Side::Newcomer, "In gigabytes");
    desk.Type(Side::Newcomer, "2");
    desk.Press(Side::Newcomer, "Give it room");
    desk.Await(Side::Newcomer, "Type this second number at the device");
    const std::string second = desk.NumberAt(Side::Newcomer, 6);

    desk.Press(Side::Center, "The second number, six digits");
    desk.Type(Side::Center, wrong(second));
    desk.Press(Side::Center, "Add it");
    desk.Await(Side::Center, "That is not the number the node shows");
    desk.Press(Side::Center, "The second number, six digits");
    desk.Type(Side::Center, second);
    desk.Press(Side::Center, "Add it");
    // What to write down comes up by itself.
    desk.Await(Side::Center, "Address: 10.0.0.3:4300");
    desk.Press(Side::Center, "Back");
    desk.Await(Side::Center, "At 10.0.0.3:4300");
    desk.Await(Side::Center, "Last backup 2027-01-15");

    // The node goes on after its power was cut, and drops the device when its person says so.
    desk.Press(Side::Newcomer, "Done");
    desk.Await(Side::Newcomer, "Keeps its backup here, up to 2 GB");
    desk.pair.CutPower(Side::Newcomer);
    desk.pair.LaunchWithScreen(Side::Newcomer);
    desk.Await(Side::Newcomer, "This machine is a storage node");
    desk.Press(Side::Newcomer, "Stop serving it …");
    desk.Await(Side::Newcomer, "Stop serving this machine?", ScreenLayer::Request);
    desk.Answer(Side::Newcomer, "Stop serving it");
    desk.Await(Side::Newcomer, "This machine is no device of yours yet");
    desk.Press(Side::Center, "Back up now");
    desk.Await(Side::Center, "The last backup failed");
  }

  TEST_METHOD(ADeviceThatCameBackOnlyReadsUntilThePersonGoesOn)
  {
    Desk desk(16, Desk::AfterARecovery{});
    desk.Await(Side::Center, "whether it was the latest can’t be told");
    desk.Await(Side::Center, "Names");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "A new task");
    desk.Type(Side::Center, "Too early");
    desk.Press(Side::Center, "Add");
    desk.Await(Side::Center, "This device only reads until it is settled");

    desk.Press(Side::Center, "Only reading …");
    desk.Press(Side::Center, "Go on from it as it is …");
    desk.Await(Side::Center, "Go on from the backup as it is?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Not now");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, "Only reading …"));

    // It still only reads after a start, and the person decides it once.
    desk.pair.CutPower(Side::Center);
    desk.pair.LaunchWithScreen(Side::Center);
    desk.Await(Side::Center, "Go on from it as it is …");
    desk.pair.Simulation().RunFor(3 * SECOND); // the page still grows while all is read, and moves what is pressed
    desk.Press(Side::Center, "Go on from it as it is …");
    desk.Await(Side::Center, "Go on from the backup as it is?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Go on");
    desk.Await(Side::Center, "What to do next");
    desk.AwaitGone(Side::Center, "Only reading …");
    desk.CreateTask(Side::Center, "In time");
    desk.pair.CutPower(Side::Center);
    desk.pair.LaunchWithScreen(Side::Center);
    desk.Await(Side::Center, "In time");
    Assert::IsFalse(desk.Sees(Side::Center, "Only reading …"));

    // What was found of the backup stays on the device.
    desk.Press(Side::Center, "Your devices");
    desk.Await(Side::Center, "whether it was the latest can’t be told");
  }

  TEST_METHOD(AfterTheLossOfEveryDeviceAnEmptyMachineComesBackByWhatWasOnPaper)
  {
    Desk desk(23, Desk::WithStorageNode{});
    desk.pair.LaunchWithScreen(Side::Newcomer);
    desk.Await(Side::Newcomer, "This machine is a storage node");
    desk.Await(Side::Center, "Runs on");
    desk.CreateTask(Side::Center, "Water the plants");
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "Its backup");
    desk.Await(Side::Center, "You have not shown yet");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "What to write down");
    desk.Await(Side::Center, "Your identity number");
    const std::vector<std::string> identity = desk.PaperNumbersAt(Side::Center, 5);
    const std::vector<std::string> node = desk.PaperNumbersAt(Side::Center, 4);
    Assert::IsTrue(identity.size() == 1 && node.size() == 1, L"the numbers are not on the screen");
    Assert::IsTrue(desk.PaperNumbersAt(Side::Newcomer, 5) == identity && desk.PaperNumbersAt(Side::Newcomer, 4) == node,
                   L"the node shows other numbers");

    desk.Press(Side::Center, "I wrote them down");
    desk.Await(Side::Center, "Type them back");
    Assert::IsTrue(desk.PaperNumbersAt(Side::Center, 5).empty(), L"what is to be typed back can be read there");
    desk.Type(Side::Center, identity.front());
    desk.Press(Side::Center, "Its address");
    desk.Type(Side::Center, "10.0.0.3:4300");
    desk.Press(Side::Center, "Its number");
    desk.Type(Side::Center, node.front());
    desk.Press(Side::Center, "Compare");
    desk.Await(Side::Center, "What is on your paper is right");
    desk.AwaitGone(Side::Center, "You have not shown yet");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Back up now");
    desk.pair.Simulation().RunFor(30 * SECOND);
    desk.Await(Side::Center, "gave back all that it was sent");
    desk.Await(Side::Newcomer, "It uses ");

    // Everything is lost but the storage node, the paper and a root key.
    desk.pair.CutPower(Side::Edge);
    desk.pair.ReplaceByAnEmptyOne(Side::Center);
    desk.Press(Side::Center, "Come back from a backup");
    desk.Type(Side::Center, Encoding::WriteNumberText(Encoding::IdentityNumberOf(Crypto::Hash256{1})));
    desk.Press(Side::Center, "Its address");
    desk.Type(Side::Center, "10.0.0.3:4300");
    desk.Press(Side::Center, "Its number");
    desk.Type(Side::Center, node.front());
    desk.Press(Side::Center, "Look for them");
    desk.Await(Side::Center, "but it keeps nothing for an identity");
    desk.Press(Side::Center, "Back");
    desk.Press(Side::Center, "Come back from a backup");
    desk.Type(Side::Center, identity.front());
    desk.Press(Side::Center, "Its address");
    desk.Type(Side::Center, "10.0.0.3:4300");
    desk.Press(Side::Center, "Its number");
    desk.Type(Side::Center, node.front());
    desk.Press(Side::Center, "Look for them");
    desk.Await(Side::Center, "Your storage node is found");

    // Whoever stops there can begin again at once, and a key that is touched after all does nothing.
    desk.keys.isWaiting = true;
    desk.Press(Side::Center, "Let it read …");
    desk.Await(Side::Center, "Let this machine read your backup?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Let it read");
    desk.Await(Side::Center, "Any of them will do");
    desk.Press(Side::Center, "Stop");
    desk.keys.Touch();
    desk.keys.isWaiting = false;
    // The key that is left needn't be the first one, and the event is for the one that signed.
    const Crypto::Hash256 two = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Two).value_or(Crypto::Hash256{});
    desk.keys.kept = two;
    desk.Press(Side::Center, "Look for them");
    desk.Await(Side::Center, "Your storage node is found");
    desk.Press(Side::Center, "Let it read …");
    desk.Await(Side::Center, "Let this machine read your backup?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Let it read");
    desk.Await(Side::Center, "The node holds the record of your identity");
    desk.Press(Side::Center, "Add this machine …");
    desk.Await(Side::Center, "Add this machine to your identity?", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, identity.front(), ScreenLayer::Request), L"the question doesn't name what is on the paper");
    Assert::IsTrue(desk.Sees(Side::Center, Views::LongWords(two), ScreenLayer::Request), L"another root key is to sign than the one here");
    desk.Answer(Side::Center, "Add it");

    // The window opens again as that of a device, which has the lost one's backup.
    desk.Await(Side::Center, "whether it was the latest can’t be told");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Go on from it as it is …");
    desk.Await(Side::Center, "Go on from the backup as it is?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Go on");
    desk.Await(Side::Center, "What to do next");
    desk.pair.Simulation().RunFor(3 * SECOND);
    // The task was encrypted for the lost devices, and for the recovery key.
    Assert::IsFalse(desk.Sees(Side::Center, "Water the plants"));
    desk.Press(Side::Center, "The recovery key");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Open it with this key …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Open it");
    desk.Await(Side::Center, "Water the plants");
    desk.CreateTask(Side::Center, "Made after the loss");
  }

  TEST_METHOD(AMachineJoinsByPressingWhereItsNumberComesFirst)
  {
    Desk desk(13, Desk::WithEmptyMachine{});
    desk.MatchTheCode();
    const std::string second = desk.NumberAt(Side::Center, 6);
    std::string wrong = second;
    wrong.back() = wrong.back() == '0' ? '1' : '0';
    desk.BringTheSecondNumber(wrong);
    desk.Await(Side::Newcomer, "That is not the number your device shows");
    desk.BringTheSecondNumber(second);
    desk.Await(Side::Newcomer, "Now add this machine at your device");
    desk.SignForTheNewMachine();
    desk.RequireOneWorkspace();
  }

  TEST_METHOD(AMachineJoinsByPressingWhereTheRootKeySignsFirst)
  {
    // Its broker starts again as soon as the number is right, and may never answer that it was (ADR-125).
    Desk desk(14, Desk::WithEmptyMachine{});
    desk.MatchTheCode();
    desk.SignForTheNewMachine();
    desk.BringTheSecondNumber(desk.NumberAt(Side::Center, 6));
    desk.RequireOneWorkspace();
  }

  TEST_METHOD(AMachineWhoseBrokerEndsWhileItJoinsShowsWhatItIsThen)
  {
    // All services start again with the broker, and the window opens again with what the machine is.
    Desk desk(15, Desk::WithEmptyMachine{});
    desk.MatchTheCode();
    desk.SignForTheNewMachine();
    Assert::IsTrue(desk.pair.Crash(Side::Newcomer, "Broker"));
    desk.AwaitGone(Side::Newcomer, "Type this code at your device");
    desk.Await(Side::Newcomer, "It holds nothing of anyone’s");
    desk.Press(Side::Center, "Done");

    // It is begun again at both. The root key signed for this machine's keys already, so that isn't offered again. And
    // the broker goes once more, with the second number on its way to it.
    desk.MatchTheCode();
    Assert::IsTrue(desk.Sees(Side::Center, "It is one of your devices now") && !desk.Sees(Side::Center, "Add it …"));
    desk.Press(Side::Newcomer, "The second number, six digits");
    desk.Type(Side::Newcomer, desk.NumberAt(Side::Center, 6));
    desk.pair.WindowAt(Side::Newcomer)
      ->Do(
        [](Platform::InputQueue& _queue)
        {
          _queue.PressKey(Platform::Key::Enter);
          _queue.ReleaseKey(Platform::Key::Enter);
        });
    desk.pair.Simulation().RunFor(5 * MILLISECOND);
    Assert::IsTrue(desk.pair.Crash(Side::Newcomer, "Broker"));
    desk.pair.Simulation().RunFor(5 * SECOND); // a window that has just opened doesn't know yet what the machine is
    if (!desk.pair.Simulation().RunUntil(
          [&] { return desk.Sees(Side::Newcomer, "Your devices") || desk.Sees(Side::Newcomer, "It holds nothing of anyone’s"); },
          SEEN_NANOSECONDS_MAX))
    {
      desk.Fail(Side::Newcomer, "the machine does not say what it is");
    }
    if (!desk.Sees(Side::Newcomer, "Your devices"))
    {
      desk.Press(Side::Center, "Done");
      desk.MatchTheCode();
      desk.BringTheSecondNumber(desk.NumberAt(Side::Center, 6));
    }
    desk.RequireOneWorkspace();
  }

  TEST_METHOD(TheKeysOfADeviceThatWasSuspendedAreNoNewMachines)
  {
    Desk desk(21, Desk::WithEmptyMachine{});
    RequireNoNewMachine(desk, "Suspend …", "Suspend it", "This is a device of yours that you suspended");
  }

  TEST_METHOD(TheKeysOfADeviceThatWasRemovedAreNoNewMachines)
  {
    Desk desk(22, Desk::WithEmptyMachine{});
    RequireNoNewMachine(desk, "Remove …", "Remove it", "This is a device that you removed");

    // As another machine it can join. All services start again there with the new keys.
    desk.Press(Side::Center, "Done");
    desk.Press(Side::Newcomer, "Stop");
    desk.Press(Side::Newcomer, "Make it one of my devices");
    // What was begun with the old keys never had its second number, so it ends with the wish and nobody waits.
    desk.Press(Side::Newcomer, "Make new keys");
    desk.AwaitGone(Side::Newcomer, "Make new keys");
    desk.MatchTheCode();
    desk.BringTheSecondNumber(desk.NumberAt(Side::Center, 6));
    desk.SignForTheNewMachine();
    desk.RequireOneWorkspace();
  }

  TEST_METHOD(TheRecoveryKeyIsOpenedAndLockedByPressing)
  {
    Desk desk(23, Desk::WithEmptyMachine{});
    desk.Await(Side::Center, "Runs on");
    desk.Press(Side::Center, "Your devices");
    desk.Await(Side::Center, "The recovery key");
    desk.Press(Side::Center, "The recovery key");
    desk.Await(Side::Center, "Has a lock on this device");
    desk.Press(Side::Center, "Open it with this key …");
    desk.Await(Side::Center, "Open the recovery key?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Open it");
    desk.Await(Side::Center, "It is open on this device now");

    // The lock made here opens it again, with the secret of the same root key.
    desk.Press(Side::Center, "Lock it anew …");
    desk.Await(Side::Center, "Is replaced by the new one", ScreenLayer::Request);
    desk.Answer(Side::Center, "Lock it");
    desk.Await(Side::Center, "Locked for that root key too");
    desk.Press(Side::Center, "Close it now");
    desk.AwaitGone(Side::Center, "It is open on this device now");
    desk.Press(Side::Center, "Open it with this key …");
    desk.Await(Side::Center, "Open the recovery key?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Open it");
    desk.Await(Side::Center, "It is open on this device now");
  }

  /// The page that replaces this root key, whichever place it has among them.
  static void OpenRootKeyPage(Desk& _desk, const Crypto::Hash256& _rootKey)
  {
    _desk.Press(Side::Center, "Your devices");
    _desk.Press(Side::Center, "Replace it …");
    _desk.Await(Side::Center, "THE NEW KEY");
    if (!_desk.Sees(Side::Center, Views::LongWords(_rootKey)))
    {
      _desk.PressLast(Side::Center, "Back");
      _desk.Await(Side::Center, "ROOT KEYS THAT COUNT");
      _desk.PressLast(Side::Center, "Replace it …");
      _desk.Await(Side::Center, Views::LongWords(_rootKey));
    }
  }

  /// The fixture's root keys are in software, and the broker asks security keys alone. So nothing can sign a new key in.
  TEST_METHOD(NoNewRootKeyIsMadeWhereNoneOfYoursCanSignItIn)
  {
    Desk desk(43, Desk::WithoutStandIn{});
    desk.Await(Side::Center, "Runs on Node");
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "Replace it …");
    desk.Await(Side::Center, "THE NEW KEY");
    desk.Press(Side::Center, "Make the new key");
    desk.Await(Side::Center, "None of your root keys can be asked here.");
    desk.pair.Simulation().RunFor(3 * SECOND);
    Assert::IsFalse(desk.Sees(Side::Center, "Give it up"), L"a security key was asked for a key that nothing can sign in");
  }

  /// Nothing asks a security key for the secret of a lock yet. That is said at once, and no question is asked first.
  TEST_METHOD(WithoutAStandInTheRecoveryKeysLocksSayThatASecurityKeyCannotBeUsedYet)
  {
    Desk desk(44, Desk::WithoutStandIn{});
    desk.Await(Side::Center, "Runs on Node");
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "The recovery key");
    desk.PressLike(Side::Center, "this key …");
    desk.Await(Side::Center, "This build can’t use a security key for the recovery key’s locks yet.");
    Assert::IsFalse(desk.Sees(Side::Center, "the recovery key?", ScreenLayer::Request), L"a question that no yes could follow");
  }

  TEST_METHOD(WhatIsApprovedWithTheOtherRootKeyFirstGoesOnWhenOneIsReplaced)
  {
    constexpr std::string_view FIRST = "Approve it with another root key …";
    constexpr std::string_view NOTHING = "Nothing that this device has heard of rests on this key alone.";
    const Crypto::Hash256 one = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::One).value_or(Crypto::Hash256{});
    const Crypto::Hash256 two = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Two).value_or(Crypto::Hash256{});
    Desk desk(41, Desk::WithNode{});
    desk.Await(Side::Center, "Runs on Node");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.Press(Side::Center, "Change the goal");
    desk.Type(Side::Center, "Count the votes");
    desk.Press(Side::Center, "Save");
    desk.AwaitGone(Side::Center, "Save");

    // The task is not sensitive by the first key. The second says the same, and what the node runs of it rests on that.
    OpenRootKeyPage(desk, one);
    desk.Await(Side::Center, "It goes on once its task is approved.");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, FIRST);
    desk.Await(Side::Center, "Mark a task as not sensitive?", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, Views::LongWords(two), ScreenLayer::Request), L"the key that goes was asked");
    desk.Answer(Side::Center, "Mark it not sensitive");
    desk.Await(Side::Center, NOTHING);

    // The same for a sensitive task, of which the node may run one object.
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Count the votes");
    desk.Await(Side::Center, "Mark sensitive …");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Mark sensitive …");
    desk.Agree(Side::Center, "Mark a task as sensitive?", "Mark it sensitive", "Let Node");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.PressLike(Side::Center, "Let Node");
    desk.Agree(Side::Center, "Let a node work on a sensitive task?", "Allow it", "as you approved");
    desk.pair.Simulation().RunFor(3 * SECOND);
    OpenRootKeyPage(desk, one);
    desk.Await(Side::Center, "1 object that a node may run by your approval");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, FIRST);
    desk.Agree(Side::Center, "Let a node work on a sensitive task?", "Allow it", NOTHING);

    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Make the new key");
    desk.Await(Side::Center, "Replace one of your root keys?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Replace it");
    desk.Await(Side::Center, "This key counts no more");
    desk.pair.Simulation().RunFor(5 * SECOND);
    Assert::IsFalse(desk.Sees(Side::Center, "waits until you approve it again"));
    desk.Press(Side::Center, "Count the votes");
    desk.Await(Side::Center, "Runs on Node");
    Assert::IsTrue(desk.Sees(Side::Center, "as you approved"));
    Assert::IsFalse(desk.Sees(Side::Center, "waiting for your approval") || desk.Sees(Side::Center, "Stopped on Node"));
  }

  /// The key may take minutes to find. Whatever was stopped meanwhile stays stopped: the person said so later.
  TEST_METHOD(WhatWasStoppedWhileTheKeyWasLookedForIsNotHostedAnew)
  {
    const Crypto::Hash256 one = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::One).value_or(Crypto::Hash256{});
    Desk desk(41, Desk::WithNode{});
    desk.Await(Side::Center, "Runs on Node");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.Press(Side::Center, "Change the goal");
    desk.Type(Side::Center, "Count the votes");
    desk.Press(Side::Center, "Save");
    desk.AwaitGone(Side::Center, "Save");
    OpenRootKeyPage(desk, one);
    desk.Await(Side::Center, "It goes on once its task is approved.");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.keys.isWaiting = true;
    desk.Press(Side::Center, "Approve it with another root key …");
    desk.Agree(Side::Center, "Mark a task as not sensitive?", "Mark it not sensitive", "Give it up");
    desk.Press(Side::Center, "Count the votes");
    desk.Await(Side::Center, "Runs on Node");
    desk.pair.Simulation().RunFor(3 * SECOND);
    // Both of what the node runs. The question says which device a button stops: the order on the page goes by names.
    for (std::size_t stoppedCount = 0; stoppedCount < 2; ++stoppedCount)
    {
      const std::size_t buttonCount = desk.Seen(Side::Center, "Stop …").size();
      bool isStopped = false;
      for (std::size_t index = 0; index < buttonCount && !isStopped; ++index)
      {
        const Drawing::PixelRectangle box = desk.Seen(Side::Center, "Stop …")[index].visible;
        desk.PressAt(Side::Center, (box.left + box.right) / 2, (box.top + box.bottom) / 2);
        desk.Await(Side::Center, "Stop a device from running an object?", ScreenLayer::Request);
        isStopped = desk.Sees(Side::Center, "Node", ScreenLayer::Request);
        desk.Answer(Side::Center, isStopped ? "Stop it" : "Not now");
        desk.AwaitGone(Side::Center, "Stop a device from running an object?", ScreenLayer::Request);
      }
      Assert::IsTrue(isStopped, L"no button stops what the node runs");
      desk.pair.Simulation().RunFor(3 * SECOND);
    }
    desk.AwaitGone(Side::Center, "Runs on Node");
    desk.keys.Touch();
    const bool isHostedAnew = desk.pair.Simulation().RunUntil([&desk] { return desk.Sees(Side::Center, "Runs on Node"); }, 30 * SECOND);
    Assert::IsFalse(isHostedAnew, L"what the person stopped was hosted anew without a question");
  }

  /// What has to be prepared anew comes when the signer says so, and the person may be reading another question by then.
  TEST_METHOD(ReviewAskingAnewTakesNoOtherQuestionAway)
  {
    Desk desk(41, Desk::WithNode{});
    desk.Await(Side::Center, "Runs on Node");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.Press(Side::Center, "Mark sensitive …");
    desk.Agree(Side::Center, "Mark a task as sensitive?", "Mark it sensitive", "Mark not sensitive …");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.keys.endsLaterWith = Views::RootKeyStage::NotPrepared;
    desk.Press(Side::Center, "Mark not sensitive …");
    desk.Agree(Side::Center, "Mark a task as not sensitive?", "Mark it not sensitive", "Give it up");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Stop …");
    desk.Await(Side::Center, "Stop a device from running an object?", ScreenLayer::Request);
    desk.keys.Touch();
    desk.pair.Simulation().RunFor(40 * SECOND);
    Assert::IsTrue(desk.Sees(Side::Center, "Stop a device from running an object?", ScreenLayer::Request),
                   L"a question that nobody answered went away, and another one is in its place");
  }

  TEST_METHOD(ARootKeyIsReplacedAndWhatStoppedWaitsOnEachThingUntilItIsApprovedAgain)
  {
    const Crypto::Hash256 one = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::One).value_or(Crypto::Hash256{});
    const Crypto::Hash256 two = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Two).value_or(Crypto::Hash256{});
    const Crypto::Hash256 three = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Three).value_or(Crypto::Hash256{});
    Desk desk(41, Desk::WithNode{});
    desk.Await(Side::Center, "Runs on Node");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.Press(Side::Center, "Change the goal");
    desk.Type(Side::Center, "Count the votes");
    desk.Press(Side::Center, "Save");
    desk.AwaitGone(Side::Center, "Save");
    desk.Await(Side::Center, "Count the votes");
    // An object at the node by an approval, and a task that is not sensitive, both by the first root key.
    desk.Press(Side::Center, "Mark sensitive …");
    desk.Agree(Side::Center, "Mark a task as sensitive?", "Mark it sensitive", "Let Node");
    desk.PressLike(Side::Center, "Let Node");
    desk.Agree(Side::Center, "Let a node work on a sensitive task?", "Allow it", "as you approved");
    desk.CreateTask(Side::Center, "Paint the fence");
    desk.Press(Side::Center, "Paint the fence");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Mark not sensitive …");
    desk.Agree(Side::Center, "Mark a task as not sensitive?", "Mark it not sensitive", "Mark sensitive …");

    OpenRootKeyPage(desk, one);
    desk.Await(Side::Center, "1 task is sensitive again");
    desk.Await(Side::Center, "1 object that a node may run by your approval");

    // Looking for the key takes as long as it takes, and what is given up does nothing, also when it is touched later.
    desk.keys.isWaiting = true;
    desk.keys.isUnsure = true;
    desk.Press(Side::Center, "Make the new key");
    desk.Await(Side::Center, "you lose both at once");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "I’m sure, make it anyway");
    desk.Await(Side::Center, "This is step 1 of 2.");
    desk.keys.Touch();
    desk.Await(Side::Center, "Replace one of your root keys?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Not now");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    desk.Press(Side::Center, "Replace the old key …");
    desk.Await(Side::Center, "Replace one of your root keys?", ScreenLayer::Request);
    Assert::IsTrue(desk.Sees(Side::Center, Views::LongWords(three), ScreenLayer::Request));
    desk.Answer(Side::Center, "Replace it");
    desk.Await(Side::Center, "Put in the security key that holds your root key " + Views::ShortWords(two));
    desk.Press(Side::Center, "Give it up");
    desk.Await(Side::Center, "No key was touched");
    desk.keys.Touch();
    desk.pair.Simulation().RunFor(5 * SECOND);
    Assert::IsTrue(desk.Sees(Side::Center, "WHAT STOPS WITH IT"), L"a key that was given up signed after all");
    // What was prepared is gone by the time the key signs, so it is prepared and asked about once more.
    desk.keys.endsWith = Views::RootKeyStage::NotPrepared;
    desk.Press(Side::Center, "Replace the old key …");
    desk.Await(Side::Center, "Replace one of your root keys?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Replace it");
    desk.Await(Side::Center, "look at it once more");
    desk.Await(Side::Center, "Replace one of your root keys?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Replace it");
    desk.Await(Side::Center, "Give it up");
    desk.keys.Touch();
    desk.Await(Side::Center, "This key counts no more");
    desk.keys.isWaiting = false;

    // The page says what is not finished: the lock for the new key, and the two that wait.
    desk.Await(Side::Center, "1 task is sensitive again");
    desk.Await(Side::Center, "1 object that a node may run by your approval");
    desk.Await(Side::Center, "for 1 of your root keys");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Make the lock");
    desk.Press(Side::Center, "Open it with this key …"); // the one that stayed: the new one has none
    desk.Agree(Side::Center, "Open the recovery key?", "Open it", "It is open on this device now");
    desk.Press(Side::Center, "Lock it for this key …");
    desk.Agree(Side::Center, "Lock the recovery key", "Lock it", "Locked for that root key too");
    desk.AwaitGone(Side::Center, "Has no lock");

    // Each thing that stopped says so itself. One is approved again, with a key that counts, and the other is let be.
    desk.Press(Side::Center, "Paint the fence");
    desk.Await(Side::Center, "Sensitive again: waiting for your approval");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.keys.isWaiting = true;
    desk.Press(Side::Center, "Mark not sensitive …");
    desk.Agree(Side::Center, "Mark a task as not sensitive?", "Mark it not sensitive", "holds your root key " + Views::ShortWords(two));
    // That one is at home, and this one is here.
    desk.Press(Side::Center, "I have the other one here");
    desk.Await(Side::Center, "your other root key signs from now on");
    desk.keys.Touch();
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Center, "Mark not sensitive …");
    desk.Agree(Side::Center, "Mark a task as not sensitive?", "Mark it not sensitive", "holds your root key " + Views::ShortWords(three));
    desk.keys.Touch();
    desk.keys.isWaiting = false;
    desk.AwaitGone(Side::Center, "waiting for your approval");
    desk.Press(Side::Center, "Count the votes");
    desk.Await(Side::Center, "Stopped on Node");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.PressLike(Side::Center, "Leave it stopped on");
    desk.Await(Side::Center, "Stop a device from running an object?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Stop it");
    desk.AwaitGone(Side::Center, "Stopped on Node");
  }

  TEST_METHOD(ASwitchAtTheScreenLeavesOutWhatWasNotYoursAndBringsItsDeviceBack)
  {
    const Crypto::Hash256 one = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::One).value_or(Crypto::Hash256{});
    const Crypto::Hash256 two = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Two).value_or(Crypto::Hash256{});
    const Crypto::Hash256 three = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Three).value_or(Crypto::Hash256{});
    Desk desk(47);
    desk.CreateTask(Side::Center, "Book a trip");
    desk.Await(Side::Edge, "Book a trip");
    desk.pair.Simulation().RunFor(5 * SECOND);
    // Somebody with a root key removes the other device.
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "Remove …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    desk.Answer(Side::Center, "Remove it");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    desk.AwaitGone(Side::Center, "Remove …");

    desk.Press(Side::Center, "Switch to new root keys …");
    desk.Await(Side::Center, "ROOT KEYS THIS DEVICE HAS HEARD OF");
    desk.Await(Side::Center, Views::LongWords(one));
    desk.Await(Side::Center, Views::LongWords(two));
    desk.Await(Side::Center, "Removed the device");
    // Which keys are yours afterwards is for the person to say, and it takes two.
    desk.Await(Side::Center, "0 of them are yours afterwards");
    Assert::IsFalse(desk.Sees(Side::Center, "Go on with the fallback key …"));
    desk.Press(Side::Center, "One of mine afterwards");
    desk.Await(Side::Center, "1 of them are yours afterwards");
    // The removal was not yours. Its button is the one below it: after those of the two keys and of the events before it.
    const std::string page = desk.Seen(Side::Center, "WHAT ROOT KEYS SIGNED").front().text;
    const std::string_view before = std::string_view(page).substr(0, page.find("Removed the device"));
    std::size_t place = 2;
    for (std::size_t at = before.find("Signed by the root key"); at != std::string_view::npos;
         at = before.find("Signed by the root key", at + 1))
    {
      ++place;
    }
    const auto buttons = desk.Seen(Side::Center, "It was not mine");
    Assert::IsTrue(place < buttons.size(), L"the removal has no button");
    desk.PressAt(Side::Center, (buttons[place].visible.left + buttons[place].visible.right) / 2,
                 (buttons[place].visible.top + buttons[place].visible.bottom) / 2);
    desk.Await(Side::Center, "The switch leaves it out.");
    desk.Press(Side::Center, "Make a new root key");
    desk.Await(Side::Center, "New, made for this switch.");
    desk.Await(Side::Center, Views::LongWords(three));
    Assert::IsFalse(desk.Sees(Side::Center, "of them are yours afterwards"));

    desk.Press(Side::Center, "Go on with the fallback key …");
    desk.Await(Side::Center, "WHAT THE SWITCH WOULD DO");
    desk.Await(Side::Center, "1 device is yours again");
    // What is said changes what was prepared, and it is prepared anew.
    desk.Press(Side::Center, "Sign the switch …");
    desk.Await(Side::Center, "Switch to these root keys?", ScreenLayer::Request);
    desk.Await(Side::Center, "A device of yours again", ScreenLayer::Request);
    desk.Await(Side::Center, "No root key undoes a switch", ScreenLayer::Request);
    desk.Answer(Side::Center, "Not now");
    desk.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    desk.Await(Side::Center, "Sign the switch …");
    desk.Press(Side::Center, "Sign the switch …");
    desk.Await(Side::Center, "Switch to these root keys?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Switch");
    desk.Await(Side::Center, "The switch counts here.");
    desk.PressLast(Side::Center, "Back");
    desk.Await(Side::Center, "ROOT KEYS THAT COUNT");
    // The device is one of yours again, and the keys are the two that were named.
    desk.Await(Side::Center, "Remove …");
    desk.Await(Side::Center, Views::LongWords(three));
    desk.Await(Side::Center, Views::LongWords(std::min(one, two)));
    Assert::IsFalse(desk.Sees(Side::Center, Views::LongWords(std::max(one, two))));
  }

  TEST_METHOD(ASwitchIsSignedByAFallbackKeyThatIsTypedAtTheScreen)
  {
    const Crypto::Hash256 three = FixtureCore::RootKeyName(1, FixtureCore::FixtureRootKey::Three).value_or(Crypto::Hash256{});
    const auto linesOf = [](std::span<const std::uint8_t, Encoding::FALLBACK_KEY_BYTES> _key)
    {
      std::array<std::string, Encoding::FALLBACK_LINE_COUNT> lines;
      for (std::size_t line = 0; line != lines.size(); ++line)
      {
        std::array<char, Encoding::FALLBACK_LINE_TEXT_BYTES> text{};
        Encoding::WriteFallbackKeyLine(_key.subspan(line * Encoding::FALLBACK_LINE_BYTES).first<Encoding::FALLBACK_LINE_BYTES>(), line,
                                       text);
        lines[line].assign(text.begin(), text.end());
      }
      return lines;
    };
    Desk desk(53, Desk::WithTypedFallbackKey{});
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "Switch to new root keys …");
    desk.Await(Side::Center, "ROOT KEYS THIS DEVICE HAS HEARD OF");
    desk.Press(Side::Center, "One of mine afterwards");
    desk.Await(Side::Center, "1 of them are yours afterwards");
    desk.Press(Side::Center, "Make a new root key");
    desk.Await(Side::Center, Views::LongWords(three));

    // The page is the screen's own from here, and nothing of the workspace is on it.
    desk.Press(Side::Center, "Go on with the fallback key …");
    desk.Await(Side::Center, "Type your fallback key", ScreenLayer::None);
    Assert::IsFalse(desk.Sees(Side::Center, "ROOT KEYS THIS DEVICE HAS HEARD OF"));
    // Another key, however well it is typed, is not this identity's.
    std::array<std::uint8_t, Encoding::FALLBACK_KEY_BYTES> other = FixtureCore::FIXTURE_FALLBACK_SECRET;
    other[0] = static_cast<std::uint8_t>(other[0] ^ 1U);
    for (const std::string& line : linesOf(other))
    {
      desk.Type(Side::Center, line);
    }
    desk.Await(Side::Center, "not the fallback key of this identity", ScreenLayer::None);
    for (const std::string& line : linesOf(FixtureCore::FIXTURE_FALLBACK_SECRET))
    {
      desk.Type(Side::Center, line);
    }
    // The next key: written down, and typed back from the paper.
    desk.Await(Side::Center, "Write down your next fallback key", ScreenLayer::None);
    const std::string shown = desk.Seen(Side::Center, "Write down your next fallback key", ScreenLayer::None).front().text;
    std::array<std::string, Encoding::FALLBACK_LINE_COUNT> next;
    for (std::size_t line = 0; line != next.size(); ++line)
    {
      const std::size_t at = shown.find("\n" + std::to_string(line + 1) + "   ");
      Assert::IsTrue(at != std::string::npos);
      next[line] = shown.substr(at + 5, Encoding::FALLBACK_LINE_TEXT_BYTES);
    }
    desk.Hit(Side::Center, Platform::Key::Enter);
    desk.Await(Side::Center, "Type the new key back", ScreenLayer::None);
    for (const std::string& line : next)
    {
      desk.Type(Side::Center, line);
    }
    // The window is the workspace's again, with what the broker says the switch would do.
    desk.Await(Side::Center, "WHAT THE SWITCH WOULD DO");
    Assert::IsFalse(desk.Sees(Side::Center, "fallback key", ScreenLayer::None));
    desk.Press(Side::Center, "Sign the switch …");
    desk.Await(Side::Center, "Switch to these root keys?", ScreenLayer::Request);
    desk.Answer(Side::Center, "Switch");
    desk.Await(Side::Center, "The switch counts here.");
    desk.PressLast(Side::Center, "Back");
    desk.Await(Side::Center, "ROOT KEYS THAT COUNT");
    desk.Await(Side::Center, Views::LongWords(three));
    // What is typed now is the workspace's, and no page of the screen's comes back.
    desk.pair.Simulation().RunFor(2 * SECOND);
    Assert::IsFalse(desk.Sees(Side::Center, "fallback key", ScreenLayer::None));
  }

  TEST_METHOD(AnAppIsBroughtInByPressingAndGoesBackToTheVersionBefore)
  {
    Desk desk(41);
    desk.CreateTask(Side::Center, "Try an app");
    desk.Await(Side::Edge, "Try an app");
    desk.Press(Side::Edge, "Try an app");
    desk.HandInHello(Side::Center, 1);
    desk.Await(Side::Center, "An app waits for you");
    desk.Press(Side::Center, "Look at it …");
    desk.Await(Side::Center, "Nobody signed this", ScreenLayer::Request);
    desk.Answer(Side::Center, "Not now");
    desk.pair.Simulation().RunFor(5 * SECOND);
    Assert::IsFalse(desk.Says(Side::Center, "Calls itself"), L"nothing came in without a yes");
    desk.Press(Side::Center, "Look at it …");
    desk.Agree(Side::Center, "Bring in an app?", "Bring it in");
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "Calls itself “Hello”, version 1");
    }

    desk.BringInNextHello(Side::Center, 2);
    desk.Await(Side::Edge, "Calls itself “Hello”, version 2");
    desk.Press(Side::Edge, "Go back to version 1 …");
    desk.Await(Side::Edge, "An app is here and waits for you");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Edge, "Look at it …");
    desk.Agree(Side::Edge, "Publish this version of an app once more?", "Publish it");
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "Calls itself “Hello”, version 1");
    }
  }

  TEST_METHOD(AnAppThatWasBroughtInMakesItsObjectAndShowsTheSameOnBothScreens)
  {
    Desk desk(43);
    desk.CreateTask(Side::Center, "Count the birds");
    desk.Await(Side::Edge, "Count the birds");
    desk.Press(Side::Edge, "Count the birds");
    desk.HandInPackage(Side::Center, PackageOfBoard("Birds", false));
    desk.Press(Side::Center, "Look at it …");
    desk.Agree(Side::Center, "Bring in an app?", "Bring it in");
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "To open it, it needs an object of its own");
      Assert::IsFalse(desk.Sees(side, "Open App"), L"it can't be opened with nothing to count in");
    }
    desk.pair.Simulation().RunFor(3 * SECOND);
    // The center decides the task, so it is the one that says where its objects run.
    Assert::IsFalse(desk.Sees(Side::Edge, "It will run on your devices"));
    desk.Press(Side::Center, "Make one");
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "Open App");
    }
    desk.pair.Simulation().RunFor(5 * SECOND);
    for (const Side side : BOTH_SIDES)
    {
      desk.PressLike(side, "Open App");
      desk.Await(side, "The tally is 0", ScreenLayer::App);
    }
    desk.Press(Side::Edge, "Record 1", ScreenLayer::App);
    desk.Await(Side::Center, "The tally is 1", ScreenLayer::App);
    desk.Press(Side::Center, "Record 1", ScreenLayer::App);
    desk.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
  }

  TEST_METHOD(AViewReachesAnotherAppsObjectOnlyWhereItWasChosen)
  {
    Desk desk(44, Desk::WithBoards{});
    desk.Await(Side::Edge, "Open App");
    desk.HandInPackage(Side::Edge, PackageOfBoard("Stranger", true));
    desk.Press(Side::Edge, "Look at it …");
    desk.Agree(Side::Edge, "Bring in an app?", "Bring it in");
    desk.Await(Side::Edge, "It asks for another app’s object. It can read and change things there");
    const auto opened = desk.Seen(Side::Edge, "Open App");
    Assert::AreEqual(std::size_t{1}, opened.size(), L"it can be opened before anybody chose what it reaches");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.PressLike(Side::Edge, "Active object");
    Assert::IsTrue(desk.pair.Simulation().RunUntil([&] { return desk.Seen(Side::Edge, "Open App").size() == 2; }, SEEN_NANOSECONDS_MAX));
    desk.pair.Simulation().RunFor(3 * SECOND);
    for (const DescribedItem& item : desk.Seen(Side::Edge, "Open App"))
    {
      if (item.name != opened.front().name)
      {
        desk.Press(Side::Edge, item.name);
        break;
      }
    }
    desk.Await(Side::Edge, "The tally is 0", ScreenLayer::App);
    desk.Press(Side::Edge, "Record 1", ScreenLayer::App);
    desk.Await(Side::Edge, "The tally is 1", ScreenLayer::App);
  }

  TEST_METHOD(VersionsThatCameInApartAreShownBesideEachOtherUntilOneIsChosen)
  {
    Desk desk(42);
    desk.CreateTask(Side::Center, "Try an app");
    desk.Await(Side::Edge, "Try an app");
    desk.Press(Side::Edge, "Try an app");
    desk.HandInHello(Side::Center, 1);
    desk.Press(Side::Center, "Look at it …");
    desk.Agree(Side::Center, "Bring in an app?", "Bring it in");
    desk.Await(Side::Edge, "Calls itself “Hello”, version 1");
    desk.pair.Simulation().RunFor(5 * SECOND);
    desk.pair.CutLink();
    desk.BringInNextHello(Side::Center, 2);
    desk.BringInNextHello(Side::Edge, 3);
    desk.pair.RestoreLink();
    for (const Side side : BOTH_SIDES)
    {
      desk.Await(side, "Two devices published a version of this app while they were apart");
      Assert::AreEqual(std::size_t{2}, desk.Seen(side, "Go on with this one …").size());
    }
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Edge, "Go on with this one …");
    desk.Await(Side::Edge, "An app is here and waits for you");
    desk.pair.Simulation().RunFor(3 * SECOND);
    desk.Press(Side::Edge, "Look at it …");
    desk.Agree(Side::Edge, "Publish this version of an app once more?", "Publish it");
    for (const Side side : BOTH_SIDES)
    {
      desk.AwaitGone(side, "Two devices published a version of this app while they were apart");
    }
  }

  TEST_METHOD(ADeviceIsUnlockedAtItsScreenLockedThereAndLocksWhenNobodyIsAtIt)
  {
    Desk desk(71, Desk::WithLockedCenter{});
    desk.Await(Side::Center, "This device is locked");
    desk.Await(Side::Center, "This lock is a test");
    Assert::IsFalse(desk.Sees(Side::Center, "YOUR TASKS") || desk.Sees(Side::Center, "Your devices"), L"a locked device shows no work");

    // A wrong PIN is said to be one, and nothing of what was typed is on the screen.
    desk.Type(Side::Center, "111111");
    Assert::IsFalse(desk.Sees(Side::Center, "111111"), L"the PIN is on the screen");
    desk.Hit(Side::Center, Platform::Key::Enter);
    desk.Await(Side::Center, "That does not unlock this device");
    Assert::IsTrue(desk.Sees(Side::Center, "This device is locked"));

    // The right one opens it, and the device works as any other: what is made at it reaches the other one.
    desk.Type(Side::Center, PIN_OF_THE_CENTER);
    desk.Press(Side::Center, "Unlock");
    desk.CreateTask(Side::Center, "Water the plants");
    desk.Await(Side::Edge, "Water the plants");

    // Locking it ends everything on it, and all of it starts again locked. Nothing of your work is shown.
    desk.Press(Side::Center, "Your devices");
    desk.Await(Side::Center, "Its lock is a test");
    Assert::IsFalse(desk.Sees(Side::Edge, "Lock it"), L"a device whose lock opens by itself has nothing to lock with");
    desk.Press(Side::Center, "Lock it");
    desk.Await(Side::Center, "This device is locked");
    Assert::IsFalse(desk.Sees(Side::Center, "Water the plants"));

    // It opens again, with what it had. When nobody does anything at it for a quarter of an hour, it locks by itself.
    desk.Type(Side::Center, PIN_OF_THE_CENTER);
    desk.Hit(Side::Center, Platform::Key::Enter);
    desk.Await(Side::Center, "Water the plants");
    desk.pair.Simulation().RunFor(600 * SECOND);
    Assert::IsTrue(desk.Sees(Side::Center, "Water the plants"), L"ten minutes are no quarter of an hour");
    desk.Press(Side::Center, "Your devices"); // somebody is here, so the time starts over
    desk.pair.Simulation().RunFor(600 * SECOND);
    Assert::IsTrue(desk.Sees(Side::Center, "Your devices") && !desk.Sees(Side::Center, "This device is locked"));
    desk.pair.Simulation().RunFor(360 * SECOND);
    desk.Await(Side::Center, "This device is locked");
  }

  // Attacks on 97d484e: somebody is at the device, and what they do goes elsewhere than to the workspace.
  TEST_METHOD(ADeviceStaysOpenForSomebodyWhoIsAnsweringAQuestion)
  {
    Desk desk(72, Desk::WithLockedCenter{});
    desk.Await(Side::Center, "This device is locked");
    desk.Type(Side::Center, PIN_OF_THE_CENTER);
    desk.Press(Side::Center, "Unlock");
    desk.Press(Side::Center, "Your devices");
    desk.Press(Side::Center, "Remove …");
    desk.Await(Side::Center, "Not now", ScreenLayer::Request);
    for (int minute = 0; minute < 20; ++minute)
    {
      desk.pair.Simulation().RunFor(60 * SECOND);
      Assert::IsFalse(desk.Sees(Side::Center, "This device is locked"), L"it locked under somebody who was reading a question");
      desk.Hit(Side::Center, Platform::Key::Tab);
    }
  }

  TEST_METHOD(TheScreenComesBackWhenItsProcessEndsAndTheRuntimeShowsItAgain)
  {
    Desk desk(5);
    desk.CreateTask(Side::Center, "Water the plants");
    Assert::IsTrue(desk.pair.Crash(Side::Center, "Screen"));
    desk.Await(Side::Center, "Water the plants");
  }
};

} // namespace Neuron::SystemTests
