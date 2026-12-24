// Tests/SystemTests/ScreenTests.cpp
//
// Two whole installations that someone sits at, each with a window (ADR-106, ADR-107). The person is the test: they find
// what they want on the screen by the words on it, press it and type, and everything else is what the installations do.
#include "pch.h"
#include "CppUnitTest.h"

#include "BrokerCore/MachineSigner.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/SigningKey.h"
#include "Drawing/DrawList.h"
#include "Encoding/BackupBook.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/StoreRecord.h"
#include "Platform/Input.h"
#include "ScreenCore/ShownPicture.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/OwnerBox.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Machines.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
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

/// Two devices of yours with a screen, and on both the view, if there is one.
FixtureCore::FixtureState TwoHomesWith(std::span<const std::uint8_t> _view)
{
  const DemonstratorComponents& components = Demonstrator();
  const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                .issuedAtSeconds = 1'800'000'000,
                                                .mergeComponent = components.tally,
                                                .centralComponent = components.ledger,
                                                .callerComponent = _view,
                                                .helperComponents = {},
                                                .isEdgeHome = true});
  Assert::IsTrue(built.has_value(), L"the fixture must build");
  return built ? *built : FixtureCore::FixtureState{};
}

const FixtureCore::FixtureState& TwoHomes()
{
  static const FixtureCore::FixtureState STATE = TwoHomesWith({});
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
    if (event.kind == NcViewEventRefused || event.kind == NcViewEventClosed)
    {
      printf("impostor: %s\n", event.kind == NcViewEventRefused ? "refused" : "closed");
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
      pair(_seed, WithTallWindows(), Fixture(), &keys)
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
      pair(_seed, WithTallWindows(), Fixture(), &keys)
  {
    pair.CutLink();
    pair.Launch(Side::Center);
    pair.LaunchWithScreen(Side::Edge);
  }
  /// Machines of the first stage with a view, and someone at the edge who can open it.
  Desk(std::uint64_t _seed, const FixtureCore::FixtureState& _withView)
    : keys(1),
      pair(_seed, WithTallWindows(), _withView, &keys)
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
      pair(_seed, WithTallWindows(), TwoHomesWithBoard(), &keys)
  {
    for (const Side side : BOTH_SIDES)
    {
      pair.LaunchWithScreen(side);
    }
  }
  struct WithStorageNode
  {
  };
  /// Someone at the center, whose backup goes to the third machine. That one is not started yet.
  Desk(std::uint64_t _seed, WithStorageNode /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), WithNamedNode(), &keys)
  {
    pair.WriteRecords(Side::Newcomer, ServingTheCenter());
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  explicit Desk(std::uint64_t _seed)
    : keys(1),
      pair(_seed, WithTallWindows(), TwoHomes(), &keys)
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
  void Await(Side _side, std::string_view _words, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    if (!pair.Simulation().RunUntil([&] { return Sees(_side, _words, _layer); }, SEEN_NANOSECONDS_MAX))
    {
      Fail(_side, std::format("is not on the screen: {}", _words));
    }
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
    SimulatedPlatform::SimulatedWindow& window = *pair.WindowAt(_side);
    window.Do([&](Platform::InputQueue& _queue) { _queue.PressButton(Platform::PointerButton::Primary, _x, _y); });
    pair.Simulation().RunFor(50 * MILLISECOND);
    window.Do([&](Platform::InputQueue& _queue) { _queue.ReleaseButton(Platform::PointerButton::Primary, _x, _y); });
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

  FixtureCore::FixtureRootKeys keys;
  SimulatedPair pair;
};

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
    Assert::IsTrue(desk.pair.HasSaid(Side::Edge, "program 1 did not run to its end"), L"it goes on after it was closed");
    Assert::IsFalse(desk.Sees(Side::Edge, "Allow it", ScreenLayer::App), L"a closed app shows something");
  }

  TEST_METHOD(TheBackupIsMadeFromTheScreenAndItsNodeIsDropped)
  {
    Desk desk(11, Desk::WithStorageNode{});
    // The list on the left grows, and what is under it moves, until everything there is was read.
    desk.Await(Side::Center, "Runs on");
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

  TEST_METHOD(TheScreenComesBackWhenItsProcessEndsAndTheRuntimeShowsItAgain)
  {
    Desk desk(5);
    desk.CreateTask(Side::Center, "Water the plants");
    Assert::IsTrue(desk.pair.Crash(Side::Center, "Screen"));
    desk.Await(Side::Center, "Water the plants");
  }
};

} // namespace Neuron::SystemTests
