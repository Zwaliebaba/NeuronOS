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
#include "Tests/SystemTests/Homes.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/OwnerBox.h"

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
struct People
{
  /// The first stage's machines: someone sits at the center, and the edge is a node.
  struct WithNode
  {
  };
  People(std::uint64_t _seed, WithNode /*unused*/)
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
  People(std::uint64_t _seed, WithScreenAtTheEdge /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), &keys)
  {
    pair.CutLink();
    pair.Launch(Side::Center);
    pair.LaunchWithScreen(Side::Edge);
  }
  /// Machines of the first stage with a view, and someone at the edge who can open it.
  People(std::uint64_t _seed, const FixtureCore::FixtureState& _withView)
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
  People(std::uint64_t _seed, WithBoards /*unused*/)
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
  struct OwnerAlone
  {
  };
  /// Someone at the center. Nothing is started yet.
  People(std::uint64_t _seed, OwnerAlone /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), Fixture(), &keys)
  {
  }
  /// Someone at the center, whose backup goes to the third machine. That one is not started yet.
  People(std::uint64_t _seed, WithStorageNode /*unused*/)
    : keys(1),
      pair(_seed, WithTallWindows(), WithNamedNode(), &keys)
  {
    pair.WriteRecords(Side::Newcomer, ServingTheCenter());
    pair.LaunchWithScreen(Side::Center);
    pair.Launch(Side::Edge);
  }
  explicit People(std::uint64_t _seed)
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
    People people(1);
    people.CreateTask(Side::Center, "Book a trip to Lisbon");
    people.Await(Side::Edge, "Book a trip to Lisbon");
    // And back: the other person's machine changes it, and the first shows that.
    people.Press(Side::Edge, "Book a trip to Lisbon");
    people.Press(Side::Edge, "Mark finished");
    people.Await(Side::Center, "Open it again");
    people.CreateTask(Side::Edge, "Paint the fence");
    people.Await(Side::Center, "Paint the fence");
  }

  TEST_METHOD(ANameGivenApartIsShownWithBothItsThingsUntilOneIsChosen)
  {
    People people(2);
    people.CreateTask(Side::Center, "Book a trip");
    people.Await(Side::Edge, "Book a trip");
    people.pair.Simulation().RunFor(5 * SECOND);
    people.pair.CutLink();
    std::size_t place = 0;
    for (const Side side : BOTH_SIDES)
    {
      people.Press(side, "Your devices");
      people.Await(side, "Give it a name");
      const auto buttons = people.Seen(side, "Give it a name");
      Assert::IsTrue(buttons.size() == 2, L"two devices without a name");
      const Drawing::PixelRectangle& box = buttons[place++].visible;
      people.PressAt(side, (box.left + box.right) / 2, (box.top + box.bottom) / 2);
      people.Press(side, "A name for it");
      people.Type(side, "Laptop");
      people.Press(side, "Save");
      people.Await(side, "“Laptop”");
    }
    people.pair.RestoreLink();
    for (const Side side : BOTH_SIDES)
    {
      people.Press(side, "Names");
      if (!people.pair.Simulation().RunUntil([&] { return people.Seen(side, "It means this one").size() == 2; }, SEEN_NANOSECONDS_MAX))
      {
        people.Fail(side, "the name is not shown with both");
      }
    }
    people.Press(Side::Center, "It means this one");
    for (const Side side : BOTH_SIDES)
    {
      people.AwaitGone(side, "It means this one");
    }
  }

  TEST_METHOD(ADeviceIsSuspendedAndRemovedFromTheScreen)
  {
    People people(3);
    people.CreateTask(Side::Center, "Book a trip");
    people.Await(Side::Edge, "Book a trip");
    people.pair.Simulation().RunFor(5 * SECOND);
    people.Press(Side::Center, "Your devices");

    // No is no.
    people.Press(Side::Center, "Suspend …");
    people.Await(Side::Center, "Not now", ScreenLayer::Request);
    people.Answer(Side::Center, "Not now");
    people.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(people.Sees(Side::Center, "Suspend …"));

    people.Press(Side::Center, "Remove …");
    people.Await(Side::Center, "Not now", ScreenLayer::Request);
    people.Answer(Side::Center, "Remove it");
    people.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    people.AwaitGone(Side::Center, "Remove …");
  }

  TEST_METHOD(ATaskIsMarkedNotSensitiveWithASignatureAndSensitiveAgainWithoutOne)
  {
    People people(4);
    people.CreateTask(Side::Center, "Count the votes");
    people.Await(Side::Edge, "Count the votes");
    people.pair.Simulation().RunFor(5 * SECOND);
    people.Press(Side::Center, "Mark not sensitive …");
    people.Await(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(people.Sees(Side::Center, "software", ScreenLayer::Request), L"the question has to say what signs");
    people.Answer(Side::Center, "Mark it not sensitive");
    people.Await(Side::Center, "Mark sensitive …");
    people.Press(Side::Center, "Mark sensitive …");
    people.Await(Side::Center, "Not now", ScreenLayer::Request);
    people.Answer(Side::Center, "Mark it sensitive");
    people.Await(Side::Center, "Mark not sensitive …");
  }

  TEST_METHOD(ANodeIsAllowedToRunAnObjectOfASensitiveTaskAndStopped)
  {
    // The task of the first stage, which no workspace lists: it is shown all the same, with the objects that run.
    People people(6, People::WithNode{});
    people.Await(Side::Center, "Runs on Node");
    people.pair.Simulation().RunFor(5 * SECOND);
    // A goal makes it a task like any other, with a workspace to be in.
    people.Press(Side::Center, "Change the goal");
    people.Type(Side::Center, "Count the votes");
    people.Press(Side::Center, "Save");
    people.AwaitGone(Side::Center, "Save");
    people.Await(Side::Center, "Count the votes");
    people.Press(Side::Center, "Mark sensitive …");
    people.Await(Side::Center, "Not now", ScreenLayer::Request);
    people.Answer(Side::Center, "Mark it sensitive");
    people.AwaitGone(Side::Center, "Runs on Node");

    people.Await(Side::Center, "Let Node");
    const std::string button = people.Seen(Side::Center, "Let Node").front().name;
    people.Press(Side::Center, button);
    people.Await(Side::Center, "Let a node work on a sensitive task?", ScreenLayer::Request);
    people.Answer(Side::Center, "Allow it");
    people.Await(Side::Center, "as you approved");
    people.Press(Side::Center, "Stop …");
    people.Await(Side::Center, "Not now", ScreenLayer::Request);
    people.Answer(Side::Center, "Stop it");
    people.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
  }

  TEST_METHOD(ACallThatIsOwedIsShownOnTheObjectThatKeptItUntilItIsDone)
  {
    // The demonstrator, with someone at the edge: the object keeps its post to the center while the network is cut.
    People people(7, People::WithScreenAtTheEdge{});
    people.Await(Side::Edge, "Pending: 1 call at");
    Assert::AreEqual(std::size_t{1}, people.Seen(Side::Edge, "Pending").size(), L"it belongs to one object");
    people.pair.RestoreLink();
    people.AwaitGone(Side::Edge, "Pending");
  }

  TEST_METHOD(AnAppShowsItsViewInItsTaskAndIsUsedThere)
  {
    People people(8, WithBoard());
    // What was not synced yet at the start is shown above the app, which moves when that is over.
    people.Await(Side::Edge, "Open App");
    people.pair.Simulation().RunFor(5 * SECOND);
    people.PressLike(Side::Edge, "Open App");
    people.Await(Side::Edge, "The tally is 0", ScreenLayer::App);
    people.Press(Side::Edge, "Record 1", ScreenLayer::App);
    people.Await(Side::Edge, "The tally is 1", ScreenLayer::App);
    // By keys alone. They are the app's from its press on, until the workspace's own key takes them back.
    people.Hit(Side::Edge, Platform::Key::Enter);
    people.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
    people.Hit(Side::Edge, Platform::Key::F6);
    people.Hit(Side::Edge, Platform::Key::Enter);
    people.pair.Simulation().RunFor(3 * SECOND);
    Assert::IsTrue(!people.Sees(Side::Edge, "The tally is 3", ScreenLayer::App), L"the app was told a key that was not for it");
    if (people.Sees(Side::Edge, "Close App"))
    {
      people.PressLike(Side::Edge, "Close App");
    }
    people.AwaitGone(Side::Edge, "The tally", ScreenLayer::App);
    // Opened again it is another run, which reads what the last one wrote.
    people.PressLike(Side::Edge, "Open App");
    people.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
  }

  TEST_METHOD(APressInAnAppsViewShowsOnTheOtherScreen)
  {
    People people(10, People::WithBoards{});
    for (const Side side : BOTH_SIDES)
    {
      people.Await(side, "Open App");
    }
    people.pair.Simulation().RunFor(5 * SECOND);
    for (const Side side : BOTH_SIDES)
    {
      people.PressLike(side, "Open App");
      people.Await(side, "The tally is 0", ScreenLayer::App);
    }
    // Apart, it is recorded where it was pressed, and said there that the other doesn't have it yet.
    people.pair.CutLink();
    people.Press(Side::Edge, "Record 1", ScreenLayer::App);
    people.Await(Side::Edge, "The tally is 1", ScreenLayer::App);
    Assert::IsTrue(
      people.pair.Simulation().RunUntil([&] { return people.Says(Side::Edge, "Not yet synced: 1 change"); }, SEEN_NANOSECONDS_MAX));
    Assert::IsTrue(people.Sees(Side::Center, "The tally is 0", ScreenLayer::App));
    people.pair.RestoreLink();
    people.Await(Side::Center, "The tally is 1", ScreenLayer::App);
    Assert::IsTrue(people.pair.Simulation().RunUntil([&] { return !people.Says(Side::Edge, "Not yet synced"); }, SEEN_NANOSECONDS_MAX));
    people.Press(Side::Center, "Record 1", ScreenLayer::App);
    people.Await(Side::Edge, "The tally is 2", ScreenLayer::App);
  }

  TEST_METHOD(AnAppThatImitatesAQuestionStaysInItsFrameAndIsEndedWhenItIsClosed)
  {
    People people(9, WithImpostor());
    people.Await(Side::Edge, "Open App");
    people.pair.Simulation().RunFor(5 * SECOND);
    people.PressLike(Side::Edge, "Open App");
    // What is no list is not shown, and the app hears it. What imitates a question is shown as the app's.
    people.Await(Side::Edge, "Allow it", ScreenLayer::App);
    Assert::IsTrue(people.pair.HasSaid(Side::Edge, "impostor: refused"));
    Assert::IsFalse(people.Sees(Side::Edge, "Allow it", ScreenLayer::Request) || people.Sees(Side::Edge, "Allow it"));
    // It drew far beyond its frame, and nothing of it is there: what the workspace has beside the frame can be used.
    people.PressLike(Side::Edge, "Close App");
    people.AwaitGone(Side::Edge, "Allow it", ScreenLayer::App);
    people.pair.Simulation().RunFor(10 * SECOND);
    Assert::IsTrue(people.pair.HasSaid(Side::Edge, "impostor: closed"));
    Assert::IsTrue(people.pair.HasSaid(Side::Edge, "program 1 did not run to its end"), L"it goes on after it was closed");
    Assert::IsFalse(people.Sees(Side::Edge, "Allow it", ScreenLayer::App), L"a closed app shows something");
  }

  TEST_METHOD(TheBackupIsMadeFromTheScreenAndItsNodeIsDropped)
  {
    People people(11, People::WithStorageNode{});
    // The list on the left grows, and what is under it moves, until everything there is was read.
    people.Await(Side::Center, "Runs on");
    people.Press(Side::Center, "Your devices");
    people.Await(Side::Center, "No backup was ever made");
    people.Press(Side::Center, "Its backup");
    // The node is off.
    people.Press(Side::Center, "Back up now");
    people.Await(Side::Center, "The last backup failed");
    people.Await(Side::Center, "did not answer");
    // It is switched on, and what is on it is the first backup.
    people.pair.Launch(Side::Newcomer);
    people.pair.Simulation().RunFor(20 * SECOND);
    people.Press(Side::Center, "Back up now");
    people.Await(Side::Center, "Last backup 2027-01-15");
    people.AwaitGone(Side::Center, "The last backup failed");

    // No is no.
    people.Press(Side::Center, "Stop using it …");
    people.Await(Side::Center, "Stop using a storage node?", ScreenLayer::Request);
    people.Answer(Side::Center, "Not now");
    people.AwaitGone(Side::Center, "Not now", ScreenLayer::Request);
    Assert::IsTrue(people.Sees(Side::Center, "At 10.0.0.3:4300"));
    people.Press(Side::Center, "Stop using it …");
    people.Await(Side::Center, "Stop using a storage node?", ScreenLayer::Request);
    people.Answer(Side::Center, "Stop using it");
    people.Await(Side::Center, "This device has no storage node");
    Assert::IsFalse(people.Sees(Side::Center, "Back up now"));
  }

  TEST_METHOD(AStorageNodeIsAddedByShortNumbers)
  {
    People people(12, People::OwnerAlone{});
    // The node's person has no screen for it yet, so a stand-in asks for them.
    Desk node;
    people.pair.SetRuntime(
      [&](Platform::Port& _port) -> std::unique_ptr<Platform::Program>
      {
        return std::make_unique<RuntimeOrScreen>(_port, [&](const Platform::Port& _asking, bool& /*outIsTestPackage*/)
                                                 { return people.pair.IsRuntimeAt(Side::Newcomer, _asking) ? &node : nullptr; });
      });
    people.pair.Launch(Side::Newcomer);
    people.pair.LaunchWithScreen(Side::Center);
    people.pair.Launch(Side::Edge);
    const auto atNode = [&]<class Result>(const Encoding::BackupRequest& _request, std::type_identity<Result> /*unused*/)
    {
      const auto asked = std::make_shared<Desk::Asked>(Desk::Asked{
        .request = Encoding::OwnerAsks{.request = Held(Encoding::WriteOwnerRequest(
                                         {.desk = Encoding::OwnerDesk::Backup, .body = Held(Encoding::WriteBackupRequest(_request))}))},
        .answer = {}});
      node.asked.push_back(asked);
      Assert::IsTrue(people.pair.Simulation().RunUntil([&] { return asked->hasEnded; }, 60 * SECOND), L"the node did not answer");
      const auto carried = std::get<Encoding::OwnerAnswered>(Held(Held(asked->answer).results));
      return std::get<Result>(Held(Encoding::ReadBackupResult(Held(Encoding::ReadOwnerAnswer(carried.answer)).body)));
    };
    const auto typeAtNode = [&](std::uint32_t _code, std::optional<std::uint64_t> _room)
    {
      for (;;)
      {
        const auto typed = atNode(Encoding::AskTypeIntroductionCode{.code = _code, .roomBytes = _room},
                                  std::type_identity<Encoding::IntroductionCodeTyped>{});
        if (typed.verdict != Encoding::IntroductionVerdict::Waiting)
        {
          return typed;
        }
        people.pair.Simulation().RunFor(SECOND);
      }
    };

    people.Await(Side::Center, "Runs on");
    people.Press(Side::Center, "Your devices");
    people.Await(Side::Center, "Its backup");
    people.Press(Side::Center, "Its backup");
    people.Press(Side::Center, "Add a storage node");
    const std::uint32_t number = atNode(Encoding::AskOpenIntroduction{}, std::type_identity<Encoding::IntroductionIsOpen>{}).number;
    people.Type(Side::Center, "10.0.0.3:4300");
    people.Press(Side::Center, "The number it shows");
    people.Type(Side::Center, std::format("{:08}", number));
    people.Press(Side::Center, "Ask it");
    people.Await(Side::Center, "Type this code at the storage node");
    // The code is on the screen as six digits with a space in the middle.
    std::optional<std::uint32_t> code;
    for (const DescribedItem& item : people.pair.PictureAt(Side::Center)->Describe())
    {
      for (std::size_t at = 0; at + 7 <= item.text.size(); ++at)
      {
        const std::string part = item.text.substr(at, 7);
        const bool isCode = part[3] == ' ' && std::ranges::count_if(part, [](char _c) { return _c >= '0' && _c <= '9'; }) == 6 &&
                            (at == 0 || item.text[at - 1] == '\n') && (at + 7 == item.text.size() || item.text[at + 7] == '\n');
        code = isCode ? std::optional(static_cast<std::uint32_t>(std::stoul(part.substr(0, 3) + part.substr(4)))) : code;
      }
    }
    Assert::IsTrue(typeAtNode(Held(code), std::nullopt).verdict == Encoding::IntroductionVerdict::Matches, L"the code did not match");
    const std::uint32_t second = Held(typeAtNode(Held(code), std::uint64_t{64} << 20u).confirmation);

    people.Press(Side::Center, "The second number, six digits");
    people.Type(Side::Center, std::format("{:06}", (second + 1) % 1'000'000));
    people.Press(Side::Center, "Add it");
    people.Await(Side::Center, "That is not the number the node shows");
    people.Press(Side::Center, "The second number, six digits");
    people.Type(Side::Center, std::format("{:06}", second));
    people.Press(Side::Center, "Add it");
    people.Await(Side::Center, "At 10.0.0.3:4300");
    people.Await(Side::Center, "Last backup 2027-01-15");
  }

  TEST_METHOD(TheScreenComesBackWhenItsProcessEndsAndTheRuntimeShowsItAgain)
  {
    People people(5);
    people.CreateTask(Side::Center, "Water the plants");
    Assert::IsTrue(people.pair.Crash(Side::Center, "Screen"));
    people.Await(Side::Center, "Water the plants");
  }
};

} // namespace Neuron::SystemTests
