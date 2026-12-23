// Tests/SystemTests/ScreenTests.cpp
//
// Two whole installations that someone sits at, each with a window (ADR-106, ADR-107). The person is the test: they find
// what they want on the screen by the words on it, press it and type, and everything else is what the installations do.
#include "pch.h"
#include "CppUnitTest.h"

#include "Drawing/DrawList.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Platform/Input.h"
#include "ScreenCore/ShownPicture.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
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

const FixtureCore::FixtureState& TwoHomes()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const DemonstratorComponents& components = Demonstrator();
    const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                  .issuedAtSeconds = 1'800'000'000,
                                                  .mergeComponent = components.tally,
                                                  .centralComponent = components.ledger,
                                                  .callerComponent = {},
                                                  .helperComponents = {},
                                                  .isEdgeHome = true});
    Assert::IsTrue(built.has_value(), L"the fixture must build");
    return built ? *built : FixtureCore::FixtureState{};
  }();
  return STATE;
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
      pair(_seed, {}, Fixture(), &keys)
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
      pair(_seed, {}, Fixture(), &keys)
  {
    pair.CutLink();
    pair.Launch(Side::Center);
    pair.LaunchWithScreen(Side::Edge);
  }
  explicit Desk(std::uint64_t _seed)
    : keys(1),
      pair(_seed, {}, TwoHomes(), &keys)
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

  TEST_METHOD(TheScreenComesBackWhenItsProcessEndsAndTheRuntimeShowsItAgain)
  {
    Desk desk(5);
    desk.CreateTask(Side::Center, "Water the plants");
    Assert::IsTrue(desk.pair.Crash(Side::Center, "Screen"));
    desk.Await(Side::Center, "Water the plants");
  }
};

} // namespace Neuron::SystemTests
