// Tests/ViewsTests/WorkspaceViewTests.cpp
#include "pch.h"
#include "Encoding/AddressText.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Platform/Input.h"
#include "Tests/ViewsTests/Person.h"
#include "Views/ShownWorkspace.h"
#include "Views/SigningText.h"
#include "Views/WhatStops.h"
#include "Views/WorkspaceView.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ViewsTests
{
namespace
{

using Encoding::ScreenLayer;
using Encoding::ScreenPlace;
using Platform::Key;
using Views::StateKind;

struct Seat
{
  explicit Seat(Views::ShownWorkspace _workspace = SmallWorkspace())
    : workspace(std::move(_workspace))
  {
    view.SetRoom({.width = 1280, .height = 4000});
  }

  [[nodiscard]] std::vector<std::uint8_t> Look()
  {
    return Held(view.Draw(workspace)).list;
  }
  [[nodiscard]] std::uint32_t Find(std::string_view _button, std::size_t _which = 0)
  {
    const auto found = ButtonsIn(Look(), _button);
    if (_which >= found.size())
      Assert::Fail((L"no such button: " + std::wstring(_button.begin(), _button.end())).c_str());
    return found[_which];
  }
  void PressItem(std::uint32_t _item, ScreenLayer _layer = ScreenLayer::Workspace)
  {
    const ScreenPlace place{.layer = _layer, .item = _item, .textOffset = {}};
    static_cast<void>(view.Take(Encoding::PointerPressed{.place = place}, workspace));
    static_cast<void>(view.Take(Encoding::PointerReleased{.place = place}, workspace));
  }
  void Press(std::string_view _button, std::size_t _which = 0)
  {
    PressItem(Find(_button, _which));
  }
  void Type(std::string_view _text)
  {
    static_cast<void>(view.Take(Encoding::TextTyped{.text = {_text.begin(), _text.end()}}, workspace));
  }
  void Hit(Key _key)
  {
    static_cast<void>(view.Take(Pressed(_key), workspace));
  }
  template <class Wish> [[nodiscard]] Wish Wanted()
  {
    const auto wish = view.TakeWish();
    Assert::IsTrue(std::holds_alternative<Wish>(Held(wish)), L"something else was wanted");
    return std::get<Wish>(Held(wish));
  }

  Views::ShownWorkspace workspace;
  Views::WorkspaceView view;
};

} // namespace

TEST_CLASS(WorkspaceViewTests)
{
public:
  TEST_METHOD(EveryStateIsShownOnItsOwnObjectAndOnNoOther)
  {
    // Also those that nothing in the tree can say yet, as the age of a backup and an approval that is waited for.
    for (std::uint32_t kind = 1; kind <= static_cast<std::uint32_t>(StateKind::Last); ++kind)
    {
      const Views::ShownState state{.kind = static_cast<StateKind>(kind), .count = 2, .device = Named(2), .timeNanoseconds = 0};
      Seat seat;
      const std::string words = Views::StateWords(seat.workspace, state);
      Assert::AreNotEqual(std::string("Unknown state"), words);
      Assert::IsFalse(TextIn(seat.Look()).contains(words));

      seat.workspace.tasks[0].objects[0].states = {state};
      const auto onObject = seat.Look();
      Assert::IsTrue(TextInItem(onObject, Views::ObjectWords(seat.workspace, seat.workspace.tasks[0].objects[0])).contains(words));
      Assert::IsFalse(TextInItem(onObject, Views::ObjectWords(seat.workspace, seat.workspace.tasks[0].objects[1])).contains(words));

      seat.workspace.tasks[0].objects[0].states.clear();
      seat.workspace.tasks[0].states = {state};
      Assert::IsTrue(TextIn(seat.Look()).contains(words), L"on the task");
      seat.workspace.tasks[0].states.clear();
      seat.workspace.states = {state};
      Assert::IsTrue(TextInItem(seat.Look(), "Tasks").contains(words), L"on the workspace");
      seat.workspace.states.clear();
      seat.workspace.devices[2].states = {state};
      seat.workspace.identityStates = {};
      seat.Press("Your devices");
      Assert::IsTrue(TextInItem(seat.Look(), Views::DeviceWords(seat.workspace, Named(3))).contains(words), L"on the device");
      Assert::IsFalse(TextInItem(seat.Look(), Views::DeviceWords(seat.workspace, Named(2))).contains(words));
      seat.workspace.devices[2].states.clear();
      seat.workspace.identityStates = {state};
      Assert::IsTrue(TextIn(seat.Look()).contains(words), L"on the identity");
    }
  }

  TEST_METHOD(ATaskThatHasSomethingToLookAtSaysSoInTheList)
  {
    Seat seat;
    Assert::IsFalse(TextInItem(seat.Look(), "Tasks").contains("to look at"));
    Views::ShownObject unsure = ObjectOf(30);
    unsure.states = {{.kind = StateKind::NeedsChecking, .count = 1, .device = {}, .timeNanoseconds = 0}};
    seat.workspace.tasks[1].objects = {unsure};
    Assert::IsTrue(TextInItem(seat.Look(), "Paint the fence").contains("1 to look at"));
  }

  TEST_METHOD(ATaskIsWrittenAndAddedWithKeysAlone)
  {
    Seat seat;
    static_cast<void>(seat.Look());
    seat.Hit(Key::Tab);
    seat.Type("Buy milkk");
    seat.Hit(Key::Backspace);
    seat.Hit(Key::Enter);
    Assert::IsTrue(seat.Wanted<Views::CreateTaskWish>() == Views::CreateTaskWish{.goal = "Buy milk"});
    Assert::IsFalse(seat.view.TakeWish().has_value(), L"a wish is taken once");
    // Nothing is added when nothing was written.
    seat.Press("Add");
    Assert::IsFalse(seat.view.TakeWish().has_value());
  }

  TEST_METHOD(EveryButtonIsReachedWithTheKeys)
  {
    Seat seat;
    for (const std::string_view page : {"Names", "Your devices", "Book a trip"})
    {
      seat.Press(page);
      std::vector<std::uint32_t> focused;
      std::size_t count = 0;
      for (const Drawing::Command& command : CommandsOf(seat.Look()))
        if (const auto* item = std::get_if<Drawing::BeginItem>(&command))
          count += (item->states & Drawing::ItemState::FOCUSABLE) != 0 ? 1 : 0;
      for (std::size_t step = 0; step < count; ++step)
      {
        seat.Hit(Key::Tab);
        for (const Drawing::Command& command : CommandsOf(seat.Look()))
          if (const auto* item = std::get_if<Drawing::BeginItem>(&command);
              item != nullptr && (item->states & Drawing::ItemState::FOCUSED) != 0)
            focused.push_back(item->id);
      }
      std::ranges::sort(focused);
      Assert::IsTrue(std::ranges::adjacent_find(focused) == focused.end());
      Assert::AreEqual(count, focused.size());
    }
  }

  TEST_METHOD(APressThatWasLostDoesNothing)
  {
    Seat seat;
    const ScreenPlace finish{.layer = ScreenLayer::Workspace, .item = seat.Find("Mark finished"), .textOffset = {}};
    static_cast<void>(seat.view.Take(Encoding::PointerPressed{.place = finish}, seat.workspace));
    static_cast<void>(seat.view.Take(Encoding::PressesLost{}, seat.workspace));
    static_cast<void>(seat.view.Take(Encoding::PointerReleased{.place = finish}, seat.workspace));
    Assert::IsFalse(seat.view.TakeWish().has_value());
    // And one that ends somewhere else.
    static_cast<void>(seat.view.Take(Encoding::PointerPressed{.place = finish}, seat.workspace));
    static_cast<void>(seat.view.Take(
      Encoding::PointerReleased{.place = {.layer = ScreenLayer::Workspace, .item = seat.Find("Add"), .textOffset = {}}}, seat.workspace));
    Assert::IsFalse(seat.view.TakeWish().has_value());
    seat.PressItem(finish.item);
    Assert::IsTrue(seat.Wanted<Views::FinishWish>() == Views::FinishWish{.task = Named(10), .isFinished = true});
  }

  TEST_METHOD(WhatIsPressedInAnAppIsNoPressHere)
  {
    // An app numbers its own items, and may pick the number of any button.
    Seat seat;
    for (std::uint32_t item = 0; item < 200; ++item)
    {
      seat.PressItem(item, ScreenLayer::App);
      seat.PressItem(item, ScreenLayer::Request);
    }
    Assert::IsFalse(seat.view.TakeWish().has_value());
  }

  TEST_METHOD(APressIsOnWhatWasReadThoughTheListChangedMeanwhile)
  {
    Seat seat;
    seat.workspace.names.push_back({.name = "Thesis", .targets = {Named(20), Named(21)}});
    seat.Press("Names");
    const std::uint32_t second = seat.Find("It means this one", 1);
    // Another name comes before it in the list, and one of its things too.
    seat.workspace.names.insert(seat.workspace.names.begin(), {.name = "Aunt", .targets = {Named(20), Named(21)}});
    static_cast<void>(seat.Look());
    seat.PressItem(second);
    Assert::IsTrue(seat.Wanted<Views::GiveNameWish>() == Views::GiveNameWish{.name = "Thesis", .target = Named(21)});
  }

  TEST_METHOD(ANameForTwoThingsIsShownWithBothAndNoneIsChosen)
  {
    Seat seat;
    seat.workspace.names.push_back({.name = "Thesis", .targets = {Named(20), Named(21)}});
    seat.Press("Names");
    const std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("“Thesis” leads to 2 things"));
    Assert::IsTrue(text.contains(Views::ShortWords(Named(20))) && text.contains(Views::ShortWords(Named(21))));
    Assert::AreEqual<std::size_t>(2, ButtonsIn(seat.Look(), "It means this one").size());
  }

  TEST_METHOD(AGoalWrittenApartIsShownWithBoth)
  {
    Seat seat;
    seat.workspace.tasks[0].goals = {"Book a trip in June", "Book a trip in May"};
    const std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Book a trip in June") && text.contains("Book a trip in May"));
    seat.Press("Keep this one", 1);
    Assert::IsTrue(seat.Wanted<Views::SetGoalWish>() == Views::SetGoalWish{.task = Named(10), .goal = "Book a trip in May"});
  }

  TEST_METHOD(EachThingThatCanBeAskedForComesOutAsItsWish)
  {
    Seat seat;
    seat.Press("Mark not sensitive …");
    Assert::IsTrue(seat.Wanted<Views::MarkSensitiveWish>() == Views::MarkSensitiveWish{.task = Named(10), .isSensitive = false});
    seat.Press("Let “Edge” run it …");
    Assert::IsTrue(seat.Wanted<Views::HostWish>() == Views::HostWish{.task = Named(10), .object = Named(20), .host = Named(3)});
    seat.workspace.tasks[0].objects[0].hostings = {{.host = Named(3), .expiresAtNanoseconds = 1}};
    seat.Press("Stop …");
    Assert::IsTrue(seat.Wanted<Views::StopHostingWish>() == Views::StopHostingWish{.object = Named(20), .host = Named(3)});
    seat.Press("Change the goal");
    seat.Type(" soon");
    seat.Press("Save");
    Assert::IsTrue(seat.Wanted<Views::SetGoalWish>() == Views::SetGoalWish{.task = Named(10), .goal = "Book a trip soon"});
    seat.Press("Give it a name");
    seat.Type("Search");
    seat.Hit(Key::Enter);
    Assert::IsTrue(seat.Wanted<Views::GiveNameWish>() == Views::GiveNameWish{.name = "Search", .target = Named(20)});

    seat.Press("Your devices");
    seat.Press("Suspend …");
    Assert::IsTrue(seat.Wanted<Views::SuspendWish>() == Views::SuspendWish{.device = Named(2)});
    seat.Press("Remove …", 1);
    Assert::IsTrue(seat.Wanted<Views::RemoveWish>() == Views::RemoveWish{.device = Named(3)});
    seat.workspace.devices[1].isSuspended = true;
    seat.Press("End it, without its work …");
    Assert::IsTrue(seat.Wanted<Views::LiftWish>() == Views::LiftWish{.device = Named(2), .isWorkAccepted = false});
    seat.Press("End it, and accept its work …");
    Assert::IsTrue(seat.Wanted<Views::LiftWish>() == Views::LiftWish{.device = Named(2), .isWorkAccepted = true});
  }

  TEST_METHOD(ATaskThatIsDecidedElsewhereOffersNothingThatWouldBeRefused)
  {
    Seat seat;
    seat.workspace.tasks[1].objects = seat.workspace.tasks[0].objects;
    seat.Press("Paint the fence");
    const auto list = seat.Look();
    Assert::IsTrue(TextIn(list).contains("Decided on “Desk”"));
    Assert::IsTrue(ButtonsIn(list, "Mark not sensitive …").empty());
    Assert::IsTrue(ButtonsIn(list, "Let “Edge” run it …").empty());
  }

  TEST_METHOD(AnObjectWithOnePlaceIsNotOfferedAnother)
  {
    Seat seat;
    Assert::IsFalse(ButtonsIn(seat.Look(), "Let “Edge” run it …").empty());
    seat.workspace.tasks[0].objects[0].hasOnePlace = true;
    const auto list = seat.Look();
    Assert::IsTrue(ButtonsIn(list, "Let “Edge” run it …").empty() && ButtonsIn(list, "Let “Desk” run it").empty());
    Assert::IsFalse(ButtonsIn(list, "Let “Laptop” run it").empty(), L"the device that decides it is its place");
  }

  TEST_METHOD(OneRootKeyLeftIsSaid)
  {
    Seat seat;
    seat.Press("Your devices");
    Assert::IsFalse(TextIn(seat.Look()).contains("one root key left"));
    seat.workspace.rootKeys.pop_back();
    Assert::IsTrue(TextIn(seat.Look()).contains("one root key left"));
  }

  TEST_METHOD(AnAppIsOpenedInAFrameOfItsTask)
  {
    Seat seat;
    seat.workspace.tasks[0].apps = {Named(40)};
    seat.workspace.names.push_back({.name = "Calendar", .targets = {Named(40)}});
    Assert::IsTrue(ButtonsIn(seat.Look(), "Open “Calendar”").empty() && TextIn(seat.Look()).contains("“Calendar”"));
    // An app that shows something says what it needs in this task, and opens once it has all of it.
    Views::ShownViewNeed own{
      .shape = {.role = PCode::InterfaceRole::Imported, .hash = Named(50), .linkKind = PCode::LinkKind::Splittable, .operations = {}},
      .isOwn = true,
      .canBeMade = false,
      .isBeingMade = false,
      .fitting = {},
      .object = std::nullopt};
    Views::ShownView view{.app = Named(40), .isFit = false, .needs = {}};
    seat.workspace.tasks[0].views = {view};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Open “Calendar”").empty() && TextIn(seat.Look()).contains("no view can have"));
    view.isFit = true;
    view.needs = {own};
    seat.workspace.tasks[0].views = {view};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Make one").empty() && TextIn(seat.Look()).contains("can’t be made by a press"));
    view.needs[0].canBeMade = true;
    seat.workspace.tasks[0].views = {view};
    seat.Press("Make one");
    Assert::IsTrue(seat.view.TakeWish() == Views::WorkspaceWish(Views::MakeForViewWish{
                                             .task = seat.workspace.tasks[0].task, .app = Named(40), .interfaceHash = Named(50)}));
    view.needs[0].isBeingMade = true;
    seat.workspace.tasks[0].views = {view};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Make one").empty() && TextIn(seat.Look()).contains("is being made"));
    view.needs[0].isBeingMade = false;
    view.needs[0].fitting = {{.object = Named(60), .app = Named(40)}};
    view.needs[0].object = Named(60);
    view.needs.push_back(
      {.shape = {.role = PCode::InterfaceRole::Imported, .hash = Named(51), .linkKind = PCode::LinkKind::Splittable, .operations = {}},
       .isOwn = false,
       .canBeMade = false,
       .isBeingMade = false,
       .fitting = {{.object = Named(61), .app = Named(41)}},
       .object = std::nullopt});
    seat.workspace.tasks[0].views = {view};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Open “Calendar”").empty() && TextIn(seat.Look()).contains("another app’s object"));
    seat.Press("Object " + Views::ShortWords(Named(61)) + ", of App " + Views::ShortWords(Named(41)));
    Assert::IsTrue(seat.view.TakeWish() == Views::WorkspaceWish(Views::PickForViewWish{
                                             .task = seat.workspace.tasks[0].task, .app = Named(40), .object = Named(61)}));
    view.needs[1].object = Named(61);
    seat.workspace.tasks[0].views = {view};
    seat.Press("Open “Calendar”");
    const auto open = seat.view.Draw(seat.workspace);
    Assert::IsTrue(open && open->frameItem && open->app == Named(40) && open->frame.width > 0 && open->frame.height > 0);
    seat.Press("Paint the fence");
    const auto other = seat.view.Draw(seat.workspace);
    Assert::IsTrue(other && !other->frameItem && !other->app, L"the app of one task is shown in another");
  }

  TEST_METHOD(EveryRoomThereCanBeIsDrawn)
  {
    Seat seat;
    for (const Views::Room room : {Views::Room{1, 1}, {30, 2000}, {4000, 20}, {300, 300}})
      for (const std::string_view page : {"Names", "Your devices", "Book a trip"})
      {
        seat.view.SetRoom({.width = 1280, .height = 4000});
        seat.Press(page);
        seat.view.SetRoom(room);
        static_cast<void>(seat.Look());
      }
  }

  TEST_METHOD(TheBackupIsShownWithItsNodesAndWhatFailed)
  {
    Seat seat;
    seat.Press("Your devices");
    Assert::IsTrue(ButtonsIn(seat.Look(), "Its backup").empty(), L"it is not known yet");
    seat.workspace.backup = Views::ShownBackup{};
    Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), "Its backup").size(), L"on this device alone");
    seat.Press("Its backup");
    Assert::IsTrue(TextIn(seat.Look()).contains("No backup was ever made"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Back up now").empty(), L"there is nowhere for it to go");

    Encoding::PeerAddress address{.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 3}, .portNumber = 4300};
    seat.workspace.backup->nodes = {{.node = Named(50), .role = Encoding::NodeRole::Backup, .address = address}};
    seat.workspace.backup->standing = Encoding::BackupStanding::Done;
    seat.workspace.backup->doneAtNanoseconds = 1'800'000'000'000'000'000;
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Last backup 2027-01-15 08:00 UTC"));
    Assert::IsTrue(text.contains("At 10.0.0.3:4300"));
    Assert::IsTrue(text.contains("No node keeps which backup was the latest"));
    Assert::IsFalse(text.contains("The last backup failed"));
    seat.Press("Back up now");
    static_cast<void>(seat.Wanted<Views::BackUpNowWish>());
    seat.Press("Stop using it …");
    Assert::IsTrue(seat.Wanted<Views::ForgetNodeWish>().node == Named(50));

    // What failed is said, and what there is from before stays.
    seat.workspace.backup->standing = Encoding::BackupStanding::Failed;
    std::vector<std::string> said;
    for (std::uint8_t trouble = 2; trouble <= static_cast<std::uint8_t>(Encoding::BackupTrouble::Changing); ++trouble)
    {
      seat.workspace.backup->trouble = static_cast<Encoding::BackupTrouble>(trouble);
      text = TextIn(seat.Look());
      Assert::IsTrue(text.contains("The last backup failed") && text.contains("Last backup 2027-01-15"));
      const std::string words(Views::TroubleWords(seat.workspace.backup->trouble));
      Assert::IsTrue(!words.empty() && text.contains(words) && !std::ranges::contains(said, words));
      said.push_back(words);
    }
    seat.workspace.backup->standing = Encoding::BackupStanding::Running;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Back up now").empty(), L"one is on its way");
  }

  TEST_METHOD(AStorageNodeIsAddedByItsAddressAndNumbers)
  {
    Seat seat;
    const Encoding::PeerAddress address{.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 3}, .portNumber = 4300};
    seat.workspace.backup = Views::ShownBackup{};
    seat.workspace.backup->nodes = {{.node = Named(50), .role = Encoding::NodeRole::Checkpoint, .address = address}};
    seat.Press("Your devices");
    seat.Press("Its backup");
    seat.Press("Add a storage node");
    Assert::IsFalse(TextIn(seat.Look()).contains("takes the place of"));
    seat.Press("Which one was the latest");
    Assert::IsTrue(TextIn(seat.Look()).contains("takes the place of"), L"a node of the same use goes");

    // What is no address or no number is asked of nobody.
    seat.Press("Ask it");
    Assert::IsTrue(TextIn(seat.Look()).contains("That is no address"));
    seat.Press("Its address, like 192.168.1.20:4100");
    seat.Type("10.0.0.3:4300");
    seat.Press("The number it shows");
    seat.Type("1234567");
    seat.Press("Ask it");
    Assert::IsTrue(TextIn(seat.Look()).contains("The number has eight digits"));
    Assert::IsFalse(seat.view.TakeWish().has_value());
    seat.Type("8");
    seat.Press("Ask it");
    const Encoding::AskIntroduceNode asked{.address = address, .number = 12'345'678, .use = Encoding::NodeRole::Checkpoint};
    Assert::IsTrue(seat.Wanted<Views::IntroduceNodeWish>().asked == asked);

    seat.workspace.introduction = Views::ShownIntroduction{.asked = asked, .nodesBefore = std::vector<Crypto::Hash256>{}};
    Assert::IsTrue(TextIn(seat.Look()).contains("Asking 10.0.0.3:4300"));
    seat.workspace.introduction->isWaiting = true;
    Assert::IsTrue(TextIn(seat.Look()).contains("The number is right") && ButtonsIn(seat.Look(), "Stop").empty());
    seat.workspace.introduction->isWaiting = false;
    seat.workspace.introduction->standing = {.stage = Encoding::NodeAskStage::CodeShown, .code = 1'234};
    Assert::IsTrue(TextIn(seat.Look()).contains("001 234"), L"a code has six digits, however small it is");
    seat.Press("The second number, six digits");
    seat.Type("000 042");
    seat.Press("Add it");
    Assert::AreEqual(std::uint32_t{42}, seat.Wanted<Views::ConfirmNodeWish>().confirmation);

    for (const auto& [detail, words] : {std::pair{Encoding::ServiceDetail::NodeKeysRefused, "one of your own"},
                                        std::pair{Encoding::ServiceDetail::NodeIsOutside, "that isn’t yours"},
                                        std::pair{Encoding::ServiceDetail::NodeHasOtherUse, "on two machines"}})
    {
      seat.workspace.introduction->standing = {.stage = Encoding::NodeAskStage::Refused, .detail = static_cast<std::uint32_t>(detail)};
      Assert::IsTrue(TextIn(seat.Look()).contains(words));
      Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), "Ask it").size(), L"one can begin again");
    }
    // When the answer was lost, the list says whether it was added. An entry from before says nothing.
    seat.workspace.introduction->standing = {.stage = Encoding::NodeAskStage::Ended};
    seat.workspace.backup = Views::ShownBackup{.nodes = {{.node = Named(90), .role = asked.use, .address = asked.address}}};
    Assert::IsTrue(TextIn(seat.Look()).contains("is on your list"));
    seat.workspace.introduction->nodesBefore = std::vector{Named(90)};
    Assert::IsTrue(TextIn(seat.Look()).contains("It was not added"));
    seat.workspace.introduction->standing = {.stage = Encoding::NodeAskStage::Asking};
    seat.Press("Stop");
    static_cast<void>(seat.Wanted<Views::StopAddingWish>());
  }

  TEST_METHOD(AMachineThatIsNoDeviceServesOneByACode)
  {
    using Views::ServingStep;
    Seat seat;
    seat.workspace = Views::ShownWorkspace{};
    seat.workspace.machine = Views::ShownMachine{};
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("This machine is no device of yours yet"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Your devices").empty() && !text.contains("YOUR TASKS"), L"it has none of that");
    seat.Press("Serve a device");
    static_cast<void>(seat.Wanted<Views::OpenServingWish>());

    seat.workspace.machine->serving = Views::ShownServing{.number = 1'234, .asked = {}};
    Assert::IsTrue(TextIn(seat.Look()).contains("0000 1234"));
    seat.Type("12 3456");
    seat.Hit(Key::Enter);
    Assert::AreEqual(std::uint32_t{123'456}, seat.Wanted<Views::TypeDeviceCodeWish>().code);

    // What asked is shown before anybody says how much it gets, and what doesn't fit is said.
    Views::ShownServing& serving = *seat.workspace.machine->serving;
    serving.step = ServingStep::Asked;
    serving.asked =
      Encoding::IntroducedDevice{.keys = {}, .identity = Named(60), .use = Encoding::NodeRole::Checkpoint, .sameIdentity = {}};
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains(Views::ShortWords(Named(60))) && text.contains("only which backup was the latest"));
    Assert::IsTrue(text.contains("stores for no other device") && !text.contains("doesn’t name this device"));
    serving.asked->sameIdentity = {Named(61)};
    serving.asked->logSays = Encoding::HoldingWord::DoesNotName;
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains(Views::MachineWords(Named(61))) && text.contains("doesn’t name this device"));
    for (const std::string_view room : {"", "0", "1.5", "123456"})
    {
      seat.Press("In gigabytes");
      seat.Type(room);
      seat.Press("Give it room");
      Assert::IsFalse(seat.view.TakeWish().has_value(), L"that is no amount");
      seat.Press("In gigabytes");
      static_cast<void>(
        seat.view.Take(Encoding::KeyPressed{.key = static_cast<std::uint16_t>(Key::A), .hasControl = true}, seat.workspace));
      seat.Hit(Key::Delete);
    }
    seat.Type("20");
    seat.Press("Give it room");
    Assert::AreEqual(std::uint64_t{20'000'000'000}, seat.Wanted<Views::GiveRoomWish>().roomBytes);
    serving.step = ServingStep::Listed;
    serving.confirmation = 42;
    Assert::IsTrue(TextIn(seat.Look()).contains("000 042"));
    seat.Press("Done");
    static_cast<void>(seat.Wanted<Views::EndServingWish>());

    seat.workspace.machine = Views::ShownMachine{.served = {{.machine = Named(61),
                                                             .identity = Named(60),
                                                             .right = Encoding::MachineRight::Store,
                                                             .roomBytes = 20'000'000'000,
                                                             .usedBytes = {}}},
                                                 .serving = {},
                                                 .joining = {},
                                                 .comingBack = {},
                                                 .node = {}};
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("This machine is a storage node") && text.contains("up to 20 GB"));
    seat.Press("Stop serving it …");
    Assert::IsTrue(seat.Wanted<Views::StopServingWish>().machine == Named(61));
    const Views::QuestionText question = Views::TextOfStopServing({.machine = Named(61)}, *seat.workspace.machine);
    Assert::IsFalse(question.isSigned);
    Assert::AreEqual(Views::LongWords(Named(61)), question.lines.front().text);
  }

  TEST_METHOD(EachResultOfARestoreIsSaidAndOnlyThePersonGoesOn)
  {
    using Encoding::BackupVerdict;
    const std::array<std::pair<BackupVerdict, std::string_view>, 5> results{{{BackupVerdict::NotYet, "is being read"},
                                                                             {BackupVerdict::Verified, "Restored and verified"},
                                                                             {BackupVerdict::Stale, "not the latest"},
                                                                             {BackupVerdict::Incomplete, "Restored in part"},
                                                                             {BackupVerdict::Unknown, "can’t be told"}}};
    for (const auto& [verdict, words] : results)
    {
      Seat seat;
      Encoding::RecoveryState restore;
      restore.stage = Encoding::RecoveryStage::Done;
      restore.verdict = verdict;
      restore.isReadOnly = verdict != BackupVerdict::Verified;
      restore.suspended = {Named(70)};
      seat.workspace.restore = restore;
      if (verdict == BackupVerdict::Verified)
      {
        seat.Press("Your devices");
        seat.Press("What came back");
      }
      const std::string text = TextIn(seat.Look()); // the page comes up by itself where the device only reads
      Assert::IsTrue(text.contains(words) && text.contains("was suspended"));
      if (restore.isReadOnly)
      {
        seat.Press("Go on from it as it is …");
        static_cast<void>(seat.Wanted<Views::ContinueFromBackupWish>());
      }
      else
      {
        Assert::IsTrue(ButtonsIn(seat.Look(), "Go on from it as it is …").empty() && text.contains("isn’t backed up yet"));
      }
      const Views::QuestionText question = Views::TextOfContinuing(restore);
      Assert::AreEqual(restore.isReadOnly, question.lines.front().isWarning);
      Assert::AreEqual(restore.isReadOnly, question.lines.front().text.contains("that device counts again"));
      Assert::IsTrue(std::ranges::any_of(question.lines, [](const Views::QuestionLine& _line)
                                         { return _line.text.contains(Views::LongWords(Named(70))); }));
    }
  }

  TEST_METHOD(OldVersionsThatWereNotInTheBackupAreSaidWithTheirNumber)
  {
    const auto shown = [](std::uint32_t _count)
    {
      Seat seat;
      Encoding::RecoveryState restore;
      restore.stage = Encoding::RecoveryStage::Done;
      restore.verdict = Encoding::BackupVerdict::Unknown;
      restore.isReadOnly = true;
      restore.withoutContentCount = _count;
      seat.workspace.restore = restore;
      const auto lines = Views::TextOfContinuing(restore).lines;
      Assert::AreEqual(_count != 0, std::ranges::any_of(lines, [](const Views::QuestionLine& _line)
                                                        { return _line.isWarning && _line.text.contains("not in the backup"); }));
      return TextIn(seat.Look());
    };
    Assert::IsFalse(shown(0).contains("not in the backup"));
    Assert::IsTrue(shown(1).contains("The content of 1 old version was not in the backup. It was replaced"));
    Assert::IsTrue(shown(7).contains("The content of 7 old versions was not in the backup. They were replaced"));
    Assert::IsTrue(shown(7).contains("had no content of them either"));
    Assert::IsTrue(shown(Encoding::RESTORED_WITHOUT_CONTENT_MAX).contains("65536 old versions or more"));
  }

  TEST_METHOD(AMachineAsksToJoinByAnAddressAndTwoNumbers)
  {
    using Encoding::JoinStage;
    Seat seat;
    seat.workspace = Views::ShownWorkspace{};
    seat.workspace.machine = Views::ShownMachine{};
    seat.Press("Make it one of my devices");
    // The number alone: the device is looked for on this network, and no address is asked for (ADR-153).
    seat.Type("0123");
    seat.Press("Ask it");
    Assert::IsFalse(seat.view.TakeWish().has_value(), L"the number is not whole");
    seat.Type("4567");
    seat.Press("Ask it");
    const Views::JoinWish nearby = seat.Wanted<Views::JoinWish>();
    Assert::IsTrue(nearby.isOnThisNetwork);
    Assert::AreEqual(std::uint32_t{1'234'567}, nearby.asked.number);
    // With an address, the device there is asked.
    seat.Press("Its address, if it is not on this network");
    seat.Type("192.168.1.20");
    seat.Press("Ask it");
    Assert::IsFalse(seat.view.TakeWish().has_value(), L"that address has no port");
    seat.Type(":4100");
    seat.Press("Ask it");
    const Views::JoinWish elsewhere = seat.Wanted<Views::JoinWish>();
    Assert::IsFalse(elsewhere.isOnThisNetwork);
    const Encoding::AskJoin asked = elsewhere.asked;
    Assert::AreEqual(std::string("192.168.1.20:4100"), Views::AddressWords(asked.address));
    Assert::AreEqual(std::uint32_t{1'234'567}, asked.number);

    seat.workspace.machine->joining = Encoding::JoinState{.stage = JoinStage::CodeShown, .code = 7'089};
    Assert::IsTrue(TextIn(seat.Look()).contains("007 089"));
    seat.Type("654 321");
    seat.Hit(Key::Enter);
    Assert::AreEqual(std::uint32_t{654'321}, seat.Wanted<Views::ConfirmJoinWish>().confirmation);
    // Nothing can be stopped any more, so nothing says so.
    seat.workspace.machine->joining = Encoding::JoinState{.stage = JoinStage::Confirmed};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Stop").empty() && TextIn(seat.Look()).contains("with a root key"));
    // After an end it can be begun again on the same page, and left.
    seat.workspace.machine->joining = Encoding::JoinState{.stage = JoinStage::Ended};
    Assert::IsTrue(TextIn(seat.Look()).contains("nothing was added here"));
    seat.workspace.machine->joining = Encoding::JoinState{.stage = JoinStage::EndedTwoAnswered};
    Assert::IsTrue(TextIn(seat.Look()).contains("two machines on this network"));
    seat.Press("Make new keys");
    static_cast<void>(seat.Wanted<Views::MakeNewKeysWish>());
    seat.Press("Back");
    static_cast<void>(seat.Wanted<Views::StopJoiningWish>());
    seat.workspace.machine->joining.reset();
    Assert::IsTrue(TextIn(seat.Look()).contains("It holds nothing of anyone’s"));

    // One that stores for others becomes no device.
    seat.workspace.machine->served.push_back({.machine = Named(61), .identity = Named(60), .usedBytes = {}});
    Assert::IsTrue(ButtonsIn(seat.Look(), "Make it one of my devices").empty());
  }

  TEST_METHOD(ADeviceAddsAMachineAsWhatThePersonSays)
  {
    using Views::PairingStep;
    Seat seat;
    seat.Press("Your devices");
    seat.Press("Add a device");
    static_cast<void>(seat.Wanted<Views::OpenPairingWish>());
    Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), "Back").size(), L"there is a page before the broker answers");
    seat.workspace.pairing = Views::ShownPairing{.number = 98'765'432, .admitted = {}};
    Assert::IsTrue(TextIn(seat.Look()).contains("9876 5432"));
    // Going back to it opens no other one: the number would be a new one.
    seat.Press("Your devices");
    seat.Press("Go on adding a device");
    Assert::IsFalse(seat.view.TakeWish().has_value());
    seat.Type("007 089");
    seat.Press("Compare");
    Assert::AreEqual(std::uint32_t{7'089}, seat.Wanted<Views::TypeJoinCodeWish>().code);

    seat.workspace.pairing->step = PairingStep::Matches;
    seat.workspace.pairing->admitted = Encoding::AdmittedKeys{
      .signingKeys = {}, .unwrappingKeys = {}, .confirmation = 654'321, .device = {}, .standing = Encoding::KeysStanding::New};
    Assert::IsTrue(TextIn(seat.Look()).contains("654 321"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Add it …").empty(), L"what it may do is for the person to say");
    seat.Press("A device with all my work");
    seat.Press("Add it …");
    Assert::IsTrue(seat.Wanted<Views::AddDeviceWish>() == Views::AddDeviceWish{.role = Encoding::DeviceRole::Home, .nodePlace = {}});
    seat.Press("A rented node");
    Assert::IsTrue(TextIn(seat.Look()).contains("never works on a sensitive task"));
    seat.Press("Add it …");
    Assert::IsTrue(seat.Wanted<Views::AddDeviceWish>() ==
                   Views::AddDeviceWish{.role = Encoding::DeviceRole::Node, .nodePlace = Encoding::NodePlace::Rented});

    seat.workspace.pairing->step = PairingStep::Added;
    Assert::IsTrue(TextIn(seat.Look()).contains("654 321") && ButtonsIn(seat.Look(), "Add it …").empty(), L"it is not added twice");
    seat.Press("Done");
    static_cast<void>(seat.Wanted<Views::EndPairingWish>());

    // The keys of a device that was put out are no new machine's.
    Views::ShownPairing known{.number = 0, .admitted = seat.workspace.pairing->admitted};
    Held(known.admitted).device = Named(71);
    for (const auto& [step, words] :
         {std::pair{PairingStep::Suspended, "end its suspension"}, std::pair{PairingStep::Removed, "can’t come back"}})
    {
      known.step = step;
      seat.workspace.pairing.reset();
      seat.Press("Add a device");
      seat.workspace.pairing = known;
      const std::string text = TextIn(seat.Look());
      Assert::IsTrue(text.contains(words) && !text.contains("654 321") && ButtonsIn(seat.Look(), "Add it …").empty());
      seat.Press(step == PairingStep::Suspended ? "Your devices" : "Done");
    }

    // And what the last one was is not taken for the next.
    seat.workspace.pairing.reset();
    seat.Press("Add a device");
    seat.workspace.pairing = Views::ShownPairing{.step = PairingStep::Matches, .admitted = known.admitted};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Add it …").empty());
  }

  TEST_METHOD(ARootKeyWithoutALockOfTheRecoveryKeyIsWarnedAbout)
  {
    using Encoding::LockSecretKind;
    Seat seat;
    seat.workspace.rootKeys = {Named(80), Named(81)};
    seat.Press("Your devices");
    Assert::IsTrue(ButtonsIn(seat.Look(), "The recovery key").empty(), L"this device keeps none");
    seat.workspace.recoveryKey = Encoding::RecoveryKeyState{};
    seat.workspace.recoveryKey->locks = {
      {.rootKey = Named(80), .kind = LockSecretKind::SecurityKeyAfterPin, .salt = Named(1), .isOfRootKey = true, .ofDevice = {}}};
    Assert::AreEqual(std::size_t{1}, Views::RootKeysWithoutLock(seat.workspace));
    Assert::IsTrue(TextIn(seat.Look()).contains("1 of them can’t open your work"));
    seat.Press("The recovery key");
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Has a lock on this device") && text.contains("With this key alone you can’t open your work") &&
                   !text.contains("stand-in"));
    Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), "Open it with this key …").size());
    seat.Press("Open it with this key …");
    Assert::IsTrue(seat.Wanted<Views::OpenRecoveryKeyWish>().rootKey == Named(80));

    // Open, it can be locked for the other one.
    seat.workspace.recoveryKey->isOpen = true;
    seat.workspace.recoveryKey->epochsLeftCount = 3;
    Assert::IsTrue(TextIn(seat.Look()).contains("3 of the keys") && ButtonsIn(seat.Look(), "Open it with this key …").empty());
    seat.Press("Lock it for this key …");
    Assert::IsTrue(seat.Wanted<Views::LockRecoveryKeyWish>().rootKey == Named(81));
    seat.Press("Close it now");
    static_cast<void>(seat.Wanted<Views::CloseRecoveryKeyWish>());

    // What another device brought isn't called good, and a key that was replaced is no way to be safe.
    seat.workspace.recoveryKey->isOpen = false;
    seat.workspace.recoveryKey->locks = {
      {.rootKey = Named(81), .kind = LockSecretKind::StandIn, .salt = Named(2), .isOfRootKey = true, .ofDevice = Named(71)},
      {.rootKey = Named(82), .kind = LockSecretKind::SecurityKeyAfterPin, .salt = Named(3), .isOfRootKey = false, .ofDevice = {}}};
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Whether it opens shows only") && text.contains("protects nothing") &&
                   text.contains("no root key any more"));
    Assert::IsTrue(Views::TextOfLockingRecoveryKey(Named(80), seat.workspace).lines.back().text.contains("left out"));
  }

  TEST_METHOD(ARootKeyIsReplacedWithEverythingInViewThatStops)
  {
    Seat seat;
    seat.Press("Your devices");
    seat.Press("Replace it …", 1);
    Assert::IsTrue(seat.Wanted<Views::LookAtRootKeyWish>().rootKey == Named(91));
    Assert::IsTrue(TextIn(seat.Look()).contains("looking up what you approved"), L"it says nothing stops before it knows");
    // What was told of the other key is not this one's.
    seat.workspace.resting = Views::ShownResting{.rootKey = Named(90), .stops = {}};
    Assert::IsTrue(TextIn(seat.Look()).contains("looking up what you approved"));
    seat.workspace.resting->rootKey = Named(91);
    Assert::IsTrue(TextIn(seat.Look()).contains("Nothing that this device has heard of"));
    seat.workspace.resting->stops = Views::WhatStopsOf(RestingOnAKey());
    const std::string text = TextIn(seat.Look());
    for (const std::string_view words : {"1 task is sensitive again", "“Book a trip”", "2 objects that a node may run", "on “Edge”",
                                         "It does not run there now", "1 amount that may be spent", "Up to 3 cents for payments"})
      Assert::IsTrue(text.contains(words), L"something that stops is not on the page");

    // Each of them can be approved with the other key first, but for the money.
    constexpr std::string_view FIRST = "Approve it with another root key …";
    Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), FIRST).size());
    Assert::IsTrue(text.contains("It goes on once its task is approved") && text.contains("Money can’t be approved beforehand") &&
                   text.contains("Not if somebody else may have the key"));
    seat.Press(FIRST);
    Assert::IsTrue(seat.Wanted<Views::ApproveFirstWish>() == Views::ApproveFirstWish{.rootKey = Named(91), .what = Named(10), .host = {}});
    seat.workspace.resting->stops.tasks.clear();
    Assert::AreEqual(std::size_t{2}, ButtonsIn(seat.Look(), FIRST).size());
    seat.Press(FIRST);
    Assert::IsTrue(seat.Wanted<Views::ApproveFirstWish>() ==
                   Views::ApproveFirstWish{.rootKey = Named(91), .what = Named(20), .host = Named(3)});
    seat.workspace.tasks[0].isDecidedHere = false;
    Assert::IsTrue(ButtonsIn(seat.Look(), FIRST).empty() && TextIn(seat.Look()).contains("can take an approval for it"));
    seat.workspace.tasks[0].isDecidedHere = true;
    seat.workspace.rootKeys = {Named(91)};
    Assert::IsTrue(ButtonsIn(seat.Look(), FIRST).empty(), L"there is no other key");
    seat.workspace.rootKeys = {Named(90), Named(91)};

    Assert::IsTrue(ButtonsIn(seat.Look(), "Replace the old key …").empty(), L"there is no new key yet");
    seat.Press("Make the new key");
    Assert::IsTrue(seat.Wanted<Views::MakeRootKeyWish>().replaced == Named(91));
    Assert::IsTrue(ButtonsIn(seat.Look(), "I’m sure, make it anyway").empty());
    seat.workspace.isNewKeyUnsure = true;
    Assert::IsTrue(TextIn(seat.Look()).contains("you lose both at once"));
    seat.Press("I’m sure, make it anyway");
    Assert::IsTrue(seat.Wanted<Views::MakeRootKeyWish>() == Views::MakeRootKeyWish{.replaced = Named(91), .isUnsureAllowed = true});
    seat.workspace.newRootKey = Named(92);
    Assert::IsTrue(ButtonsIn(seat.Look(), "I’m sure, make it anyway").empty());
    seat.Press("Replace the old key …");
    Assert::IsTrue(seat.Wanted<Views::ReplaceRootKeyWish>().replaced == Named(91));

    // Afterwards the same page says what is not finished.
    seat.workspace.rootKeys = {Named(90), Named(92)};
    seat.workspace.newRootKey.reset();
    Assert::IsTrue(TextIn(seat.Look()).contains("is not known here"), L"what is not known is said to be done");
    seat.workspace.recoveryKey = Encoding::RecoveryKeyState{};
    seat.workspace.recoveryKey->locks = {
      {.rootKey = Named(90), .kind = Encoding::LockSecretKind::StandIn, .salt = Named(1), .isOfRootKey = true, .ofDevice = {}}};
    seat.workspace.waiting = Views::WhatStopsOf(RestingOnAKey());
    const std::string after = TextIn(seat.Look());
    Assert::IsTrue(after.contains("counts no more") && after.contains("for 1 of your root keys") &&
                   after.contains("waits until you approve it again") && after.contains("1 task is sensitive again"));
    // A lock that another device brought is not taken for the end of it.
    seat.workspace.recoveryKey->locks.push_back(
      {.rootKey = Named(92), .kind = Encoding::LockSecretKind::StandIn, .salt = Named(2), .isOfRootKey = true, .ofDevice = Named(2)});
    seat.Press("Make the lock");
    Assert::IsTrue(TextIn(seat.Look()).contains("The recovery key"));
  }

  TEST_METHOD(TheSwitchIsMadeByPressingWhatWasNotYoursAndWhatComesBack)
  {
    using Views::ShownSwitchEvent;
    using Views::ShownSwitchKey;
    Seat seat;
    seat.Press("Your devices");
    seat.Press("Switch to new root keys …");
    static_cast<void>(seat.Wanted<Views::BeginSwitchWish>());
    // Until the steps are there, the page it came from stays.
    Assert::IsTrue(TextIn(seat.Look()).contains("ROOT KEYS THAT COUNT"));
    seat.workspace.rootKeySwitch = Views::ShownSwitch{.isAsking = true};
    Assert::IsTrue(TextIn(seat.Look()).contains("looking up what it has heard of"));
    seat.workspace.rootKeySwitch = Views::ShownSwitch{
      .keys = {ShownSwitchKey{.rootKey = Named(89), .isHere = true}, ShownSwitchKey{.rootKey = Named(90), .counts = true, .isHere = true},
               ShownSwitchKey{.rootKey = Named(91), .counts = true},
               ShownSwitchKey{.rootKey = Named(92), .counts = true, .namedBy = Named(60), .broughtInBy = Named(91)}},
      .events = {ShownSwitchEvent{.event = Named(60), .kind = 7, .signer = Named(91), .subject = Named(89), .counts = true},
                 ShownSwitchEvent{.event = Named(61), .kind = 5, .signer = Named(91), .subject = Named(3), .counts = true}}};
    std::string text = TextIn(seat.Look());
    for (const std::string_view words : {"Counts no more, and can be asked here.", "Counts now.", "Brought in by the root key",
                                         "Replaced the root key", "Removed the device", "0 of them are yours afterwards"})
      Assert::IsTrue(text.contains(words), L"something of the keys or the events is not on the page");
    Assert::IsTrue(ButtonsIn(seat.Look(), "Go on with the fallback key …").empty(), L"it goes on without two keys");

    seat.Press("It was not mine", 2);
    Assert::IsTrue(seat.Wanted<Views::SwitchKeyWish>() == Views::SwitchKeyWish{.rootKey = Named(91), .isNotYours = true});
    seat.Press("It was not mine", 5);
    Assert::IsTrue(seat.Wanted<Views::SwitchEventWish>() == Views::SwitchEventWish{.event = Named(61), .isNotYours = true});
    seat.Press("One of mine afterwards", 1);
    Assert::IsTrue(seat.Wanted<Views::SwitchKeepWish>() == Views::SwitchKeepWish{.rootKey = Named(90), .stays = true});
    seat.Press("Make a new root key");
    Assert::IsTrue(seat.Wanted<Views::SwitchNewKeyWish>() == Views::SwitchNewKeyWish{});
    seat.workspace.isNewKeyUnsure = true;
    seat.Press("I’m sure, make it anyway");
    Assert::IsTrue(seat.Wanted<Views::SwitchNewKeyWish>().isUnsureAllowed);
    seat.workspace.isNewKeyUnsure = false;

    // What the steps made of it: nothing of a key that was not yours can be chosen, and what it said is taken back.
    auto& shown = Held(seat.workspace.rootKeySwitch);
    shown.keys[1].stays = true;
    shown.keys[2].isNotYours = true;
    shown.keys[3].isOfNotYours = true;
    shown.events[0].isOfNotYours = true;
    shown.events[1].isNotYours = true;
    shown.keys.push_back(ShownSwitchKey{.rootKey = Named(93), .isHere = true, .isNew = true, .stays = true});
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("None of yours: nothing that was yours brought it in.") && text.contains("New, made for this switch.") &&
                   text.contains("The switch leaves it out.") && !text.contains("of them are yours afterwards"));
    Assert::AreEqual(std::size_t{2}, ButtonsIn(seat.Look(), "It was not mine").size(), L"only the two keys that may be yours");
    Assert::AreEqual(std::size_t{2}, ButtonsIn(seat.Look(), "It was mine after all").size());
    seat.Press("It was mine after all", 1);
    Assert::IsTrue(seat.Wanted<Views::SwitchEventWish>() == Views::SwitchEventWish{.event = Named(61), .isNotYours = false});
    seat.Press("Not one of mine afterwards", 1);
    Assert::IsTrue(seat.Wanted<Views::SwitchKeepWish>() == Views::SwitchKeepWish{.rootKey = Named(93), .stays = false});

    // Of what a key signed that was not theirs, the person says whose it was, one by one or the rest at once, and the
    // page does not go on before.
    shown.events[1].isNotYours = false;
    shown.events[1].isToBeSaid = true;
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Say of 1 more whose they were.") && text.contains("The rest of what"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Go on with the fallback key …").empty(), L"it goes on with an event unanswered");
    seat.Press("It was mine");
    Assert::IsTrue(seat.Wanted<Views::SwitchEventWish>() == Views::SwitchEventWish{.event = Named(61), .isNotYours = false});
    seat.Press("None of the rest was mine");
    Assert::IsTrue(seat.Wanted<Views::SwitchRestWish>() == Views::SwitchRestWish{.rootKey = Named(91), .isNotYours = true});
    seat.Press("All of the rest was mine");
    Assert::IsTrue(seat.Wanted<Views::SwitchRestWish>() == Views::SwitchRestWish{.rootKey = Named(91), .isNotYours = false});
    shown.events[1].isToBeSaid = false;
    shown.events[1].isNotYours = true;
    Assert::IsFalse(ButtonsIn(seat.Look(), "Go on with the fallback key …").empty());

    // Keys that the broker had no room for are said to be missing.
    Assert::IsFalse(text.contains("are not listed"));
    shown.keysLeftOut = 16;
    Assert::IsTrue(TextIn(seat.Look()).contains("16 more root keys that this device has heard of are not listed"));
    shown.keysLeftOut = 0;

    // More events than are listed at a time are turned through, and what is still to be said comes first.
    const std::vector<Views::ShownSwitchEvent> few = shown.events;
    for (std::uint8_t number = 0; number < 120; ++number)
      shown.events.push_back(ShownSwitchEvent{
        .event = Named(static_cast<std::uint8_t>(100 + number)), .kind = 2, .signer = Named(90), .subject = Named(4), .counts = true});
    shown.events.back().signer = Named(91);
    shown.events.back().isToBeSaid = true;
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("These are 1 to 50 of 122.") && ButtonsIn(seat.Look(), "The ones before").empty());
    Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), "It was mine").size(), L"the unanswered one is not on the first part");
    seat.Press("The next ones");
    seat.Press("The next ones");
    Assert::IsTrue(TextIn(seat.Look()).contains("These are 101 to 122 of 122.") && ButtonsIn(seat.Look(), "The next ones").empty());
    seat.Press("The ones before");
    Assert::IsTrue(TextIn(seat.Look()).contains("These are 51 to 100 of 122."));
    shown.events = few;
    Assert::IsFalse(TextIn(seat.Look()).contains("These are"));
    Assert::IsTrue(TextIn(seat.Look()).contains("Removed the device"), L"a shorter list is not shown from its start");

    // A key that was replaced comes back only where the person says so, and it is said what that is.
    Assert::IsFalse(text.contains("makes it a root key again"));
    shown.keys[0].stays = true;
    shown.keys[4].stays = false;
    Assert::IsTrue(TextIn(seat.Look()).contains("This key was replaced, and the switch makes it a root key again."));
    shown.keys[0].stays = false;
    shown.keys[4].stays = true;

    // Without a key of yours that can be asked here, it does not go on.
    shown.keys[0].isHere = false;
    shown.keys[1].isHere = false;
    Assert::IsTrue(TextIn(seat.Look()).contains("None of your root keys can be asked here") &&
                   ButtonsIn(seat.Look(), "Go on with the fallback key …").empty());
    shown.keys[1].isHere = true;
    seat.workspace.keyStep = Views::ShownKeyStep{};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Go on with the fallback key …").empty(), L"a security key is being asked");
    seat.workspace.keyStep.reset();
    seat.Press("Go on with the fallback key …");
    static_cast<void>(seat.Wanted<Views::PrepareSwitchWish>());

    shown.stage = Views::SwitchStage::Prepared;
    shown.isAsking = true;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Sign the switch …").empty(), L"nothing is prepared yet");
    shown.isAsking = false;
    shown.prepared = Encoding::SwitchPrepared{.event = {1},
                                              .isViewFresh = false,
                                              .endsContest = true,
                                              .rootKeys = {Named(90), Named(93)},
                                              .rootKeysEnded = {Named(91), Named(92)},
                                              .devicesLost = {Named(4)},
                                              .devicesBack = {Named(3)},
                                              .devicesHeld = {Named(5), Named(6)},
                                              .eventsVoided = {Named(60), Named(61), Named(62)}};
    text = TextIn(seat.Look());
    for (const std::string_view words :
         {"WHAT THE SWITCH WOULD DO", "has not heard from your other devices lately", "stops counting, and what it approved ends",
          "1 device is yours again", "1 device is no device of yours any more", "2 devices are not brought back",
          "3 events in all are void afterwards", "is not after the switch"})
      Assert::IsTrue(text.contains(words), L"something that the switch would do is not on the page");
    // A device that a key added which was not theirs, and that they called theirs, is said to stay.
    Assert::IsFalse(text.contains("They stay."));
    shown.events.push_back(ShownSwitchEvent{.event = Named(70), .kind = 2, .signer = Named(91), .subject = Named(7), .counts = true});
    Assert::IsTrue(TextIn(seat.Look()).contains("1 device stays that such a key added"));
    shown.events.pop_back();
    seat.Press("Bring it back all the same", 1);
    Assert::IsTrue(seat.Wanted<Views::SwitchBringBackWish>() == Views::SwitchBringBackWish{.device = Named(6), .comesBack = true});
    shown.broughtBack = {Named(6)};
    Held(shown.prepared).devicesHeld = {Named(5)};
    Held(shown.prepared).devicesBack = {Named(3), Named(6)};
    Assert::IsTrue(TextIn(seat.Look()).contains("1 brought back because you said so"));
    seat.Press("Leave it out after all");
    Assert::IsTrue(seat.Wanted<Views::SwitchBringBackWish>() == Views::SwitchBringBackWish{.device = Named(6), .comesBack = false});
    seat.Press("Sign the switch …");
    static_cast<void>(seat.Wanted<Views::SignSwitchWish>());

    shown.stage = Views::SwitchStage::Taken;
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("The switch counts here.") && text.contains("is spent") && !text.contains("WHAT ROOT KEYS SIGNED"));
    seat.Press("Back");
    static_cast<void>(seat.Wanted<Views::StopSwitchWish>());
    seat.workspace.rootKeySwitch.reset();
    Assert::IsTrue(TextIn(seat.Look()).contains("ROOT KEYS THAT COUNT"));
  }

  TEST_METHOD(WhatAThingWaitsForIsSaidOnItWithAWayToLetItBe)
  {
    Seat seat;
    seat.workspace.tasks[0].states = {{.kind = StateKind::WaitingForApproval}, {.kind = StateKind::WaitingForApproval, .count = 2}};
    seat.workspace.tasks[0].isSensitive = true;
    seat.workspace.tasks[0].objects[0].states = {{.kind = StateKind::WaitingForApproval, .device = Named(3)}};
    const std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Sensitive again: waiting for your approval") && text.contains("Stopped on “Edge”: waiting") &&
                   text.contains("Nothing is spent, waiting for your approval: 2 amounts"));
    Assert::IsFalse(ButtonsIn(seat.Look(), "Mark not sensitive …").empty() || ButtonsIn(seat.Look(), "Let “Edge” run it …").empty());
    seat.Press("Leave it sensitive …");
    Assert::IsTrue(seat.Wanted<Views::MarkSensitiveWish>() == Views::MarkSensitiveWish{.task = Named(10), .isSensitive = true});
    seat.Press("Leave it stopped on “Edge” …");
    Assert::IsTrue(seat.Wanted<Views::StopHostingWish>() == Views::StopHostingWish{.object = Named(20), .host = Named(3)});
    // It may run there again before the last answer about what waits: two buttons for one thing would be no picture.
    seat.workspace.tasks[0].objects[0].hostings = {{.host = Named(3), .expiresAtNanoseconds = 1}};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Leave it stopped on “Edge” …").empty());
    seat.workspace.tasks[0].isDecidedHere = false;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Leave it sensitive …").empty());
  }

  TEST_METHOD(WhatToDoWithASecurityKeyIsBelowEveryPage)
  {
    Seat seat;
    seat.workspace.keyStep = Views::ShownKeyStep{.rootKey = Named(90), .step = 2, .stepCount = 6};
    for (const std::string_view page : {"Names", "Your devices", "Book a trip"})
    {
      seat.Press(page);
      seat.view.Say("Something was done.", false);
      const std::string text = TextIn(seat.Look());
      Assert::IsTrue(text.contains(Views::ShortWords(Named(90))) && text.contains("step 2 of 6") && text.contains("Something was done."));
    }
    Assert::IsTrue(ButtonsIn(seat.Look(), "The other one is in").empty() && ButtonsIn(seat.Look(), "I have the other one here").empty());
    seat.workspace.keyStep->hasOther = true;
    seat.Press("I have the other one here");
    static_cast<void>(seat.Wanted<Views::UseOtherKeyWish>());
    seat.workspace.keyStep = Views::ShownKeyStep{.rootKey = std::nullopt, .stage = Views::RootKeyStage::SwapKeys};
    seat.Press("The other one is in");
    static_cast<void>(seat.Wanted<Views::GoOnWithKeyWish>());
    seat.Press("Give it up");
    static_cast<void>(seat.Wanted<Views::GiveUpKeyWish>());
    seat.workspace.keyStep = Views::ShownKeyStep{};
    Assert::IsTrue(TextIn(seat.Look()).contains("Any of them will do"));
    // One of yours that the new one is compared with is named, in both steps.
    seat.workspace.keyStep = Views::ShownKeyStep{.rootKey = Named(90), .isMaking = true, .stage = Views::RootKeyStage::SwapKeys};
    Assert::IsTrue(TextIn(seat.Look()).contains("put in the one that holds your root key " + Views::ShortWords(Named(90))));
    seat.workspace.keyStep->stage = Views::RootKeyStage::Touch;
    Assert::IsTrue(TextIn(seat.Look()).contains("the new root key gets another one"));
    for (const Views::Room room : {Views::Room{1, 1}, {30, 2000}, {4000, 20}, {300, 300}})
    {
      seat.view.SetRoom(room);
      static_cast<void>(seat.Look());
    }
  }

  TEST_METHOD(AnAppIsBroughtInOnlyWhereYouSitAtAllYourWork)
  {
    Seat seat;
    seat.Press("Bring in an app");
    const auto task = seat.Wanted<Views::BringInAppWish>().task;
    seat.workspace.package = {.task = task, .step = Views::PackageStep::Open, .facts = {}, .trouble = {}};
    Assert::IsTrue(ButtonsIn(seat.Look(), "Bring in an app").empty() && TextIn(seat.Look()).contains("HandIn --installation"));
    seat.Press("Shut the door");
    static_cast<void>(seat.Wanted<Views::DropPackageWish>());
    seat.workspace.package.task = Named(99);
    Assert::IsTrue(ButtonsIn(seat.Look(), "Shut the door").empty() && TextIn(seat.Look()).contains("another task"));

    // Every end has words of its own, and is said where it was begun.
    std::vector<std::string> said;
    for (auto end = Views::PackageEnd::NotHere; end <= Views::PackageEnd::Expired;
         end = static_cast<Views::PackageEnd>(static_cast<int>(end) + 1))
    {
      const std::string words(Views::PackageEndWords(end));
      Assert::IsTrue(!words.empty() && !std::ranges::contains(said, words));
      said.push_back(words);
      seat.workspace.package = {.task = task, .step = Views::PackageStep::Shut, .end = end, .facts = {}, .trouble = {}};
      Assert::IsTrue(TextIn(seat.Look()).contains(words) && ButtonsIn(seat.Look(), "Bring in an app").size() == 1);
      seat.workspace.package.task = Named(99);
      Assert::IsFalse(TextIn(seat.Look()).contains(words));
    }
    for (Views::ShownDevice& device : seat.workspace.devices)
    {
      device.isInteractive = false;
    }
    Assert::IsTrue(ButtonsIn(seat.Look(), "Bring in an app").empty());
  }

  TEST_METHOD(AnUnsignedAppIsAVersionOnlyOfTheOneYouPick)
  {
    Seat seat;
    seat.Press("Bring in an app");
    const auto task = seat.Wanted<Views::BringInAppWish>().task;
    Views::PackageFacts facts;
    facts.manifest.name = "Board";
    facts.candidates = {{.app = Named(60), .name = "Board", .publisher = {}, .version = 4}};
    seat.workspace.package = {.task = task, .step = Views::PackageStep::Arrived, .facts = facts, .trouble = {}};
    Assert::IsTrue(TextIn(seat.Look()).contains("An app waits for you"));
    seat.Press(Views::Filled("A version of app {}, “Board” 4", {Views::ShortWords(Named(60))}));
    Assert::IsTrue(seat.Wanted<Views::PickAppWish>().app == Named(60));
    seat.Press("A new app");
    Assert::IsFalse(seat.Wanted<Views::PickAppWish>().app.has_value());
    seat.Press("Look at it …");
    static_cast<void>(seat.Wanted<Views::LookAtPackageWish>());
    seat.workspace.packageTrouble = "There is no room left on this device.";
    seat.workspace.package.isAskedAgain = true;
    Assert::IsTrue(TextIn(seat.Look()).contains("There is no room") && TextIn(seat.Look()).contains("no longer so"));
  }

  TEST_METHOD(OfVersionsThatCameInApartOnlyTheMakersCanBeChosen)
  {
    Seat seat;
    const Encoding::AppPublisher maker{.keys = Named(70), .name = "Quay"};
    const auto version = [&](std::uint8_t _number, bool _isNewest)
    {
      return Views::ShownAppVersion{.change = Named(_number),
                                    .number = Named(static_cast<std::uint8_t>(_number + 10)),
                                    .name = "Calendar",
                                    .publisher = maker,
                                    .version = _number,
                                    .isNewest = _isNewest,
                                    .isByMaker = true,
                                    .imports = {}};
    };
    const Crypto::Hash256 app = Named(60);
    seat.workspace.tasks.front().apps = {app};
    seat.workspace.apps = {{.app = app, .versions = {version(40, false), version(41, true)}, .isByStranger = false}};
    Assert::IsTrue(TextIn(seat.Look()).contains("Calls itself “Calendar”, version 41."));
    seat.Press("Go back to version 40 …");
    const auto back = seat.Wanted<Views::OfferVersionWish>();
    Assert::IsTrue(back.app == app && back.change == Named(40));

    seat.workspace.apps.front().isByStranger = true;
    Assert::IsTrue(TextIn(seat.Look()).contains("not known to be by the maker"));
    seat.workspace.apps.front().isByStranger = false;

    seat.workspace.apps.front().versions = {version(41, true), version(42, true)};
    Assert::AreEqual(std::size_t{2}, ButtonsIn(seat.Look(), "Go on with this one …").size());
    seat.workspace.apps.front().versions.front().isByMaker = false;
    seat.Press("Go on with this one …");
    Assert::IsTrue(seat.Wanted<Views::OfferVersionWish>().change == Named(42));
    // While another one waits, choosing would drop it.
    seat.workspace.package.step = Views::PackageStep::Arrived;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Go on with this one …").empty());
  }

  TEST_METHOD(WhatIsTypedInOfAMachineStandsBesideWhatWasMeasured)
  {
    Seat seat;
    const Crypto::Hash256 machine = seat.workspace.devices.back().device;
    seat.workspace.devices.back().isThisDevice = false;
    seat.Press("Your devices");
    seat.Press("What is known of it", seat.workspace.devices.size() - 1);
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("has not been measured yet") && text.contains("Not known."));

    seat.Press("Small letters, digits and hyphens, like eu-west");
    seat.Type("EU West");
    seat.Hit(Key::Enter);
    Assert::IsTrue(!seat.view.TakeWish() && TextIn(seat.Look()).contains("at most 32 small letters"));
    for (int count = 0; count < 7; ++count)
    {
      seat.Hit(Key::Backspace);
    }
    seat.Type("eu-west");
    seat.Hit(Key::Enter);
    Assert::IsTrue(
      seat.Wanted<Views::DescribeWish>() ==
      Views::DescribeWish{
        .machine = machine, .region = Encoding::RegionName{'e', 'u', '-', 'w', 'e', 's', 't'}, .costMicrocentsPerHour = {}, .energy = {}});
    const std::array<std::pair<std::string_view, std::optional<std::uint64_t>>, 9> costs{{{"3.5", 3'500'000},
                                                                                          {"0", 0},
                                                                                          {"0,000001", 1},
                                                                                          {"999999999", 999'999'999'000'000},
                                                                                          {"1.", {}},
                                                                                          {".5", {}},
                                                                                          {"-1", {}},
                                                                                          {"1.0000001", {}},
                                                                                          {"1000000000", {}}}};
    for (const auto& [typed, cost] : costs)
    {
      Seat other(seat.workspace);
      other.Press("Your devices");
      other.Press("What is known of it", other.workspace.devices.size() - 1);
      other.Press("Cents an hour, like 3.5, or 0");
      other.Type(typed);
      other.Press("Save", 1);
      const auto wish = other.view.TakeWish();
      Assert::AreEqual(cost.has_value(), wish.has_value());
      Assert::IsTrue(!wish || *wish == Views::WorkspaceWish(Views::DescribeWish{
                                         .machine = machine, .region = {}, .costMicrocentsPerHour = cost, .energy = {}}));
    }
    seat.Press("On battery");
    Assert::IsTrue(seat.Wanted<Views::DescribeWish>().energy == Encoding::EnergyState::Battery);

    seat.workspace.devices.back().description = {
      .written = {.regions = {{'a'}, {'b'}}, .costsMicrocentsPerHour = {3'500'000}, .energies = {}}, .latencyMicroseconds = 21'000};
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("takes 21 ms there and back") && text.contains("3.5 cents an hour") && text.contains("none of it counts"));
    seat.Press("Keep b");
    Assert::IsTrue(seat.Wanted<Views::DescribeWish>().region == Encoding::RegionName{'b'});
    seat.Press("Back");
    Assert::IsTrue(TextIn(seat.Look()).contains("3.5 cents an hour · 21 ms there and back"), L"what was said apart is not on the list");
  }

  TEST_METHOD(WhatCountsIsSetAndTakenBack)
  {
    Seat seat;
    seat.Press("Your devices");
    Assert::IsTrue(TextIn(seat.Look()).contains("You set nothing") && ButtonsIn(seat.Look(), "Go back to the usual").empty());
    seat.Press("Most", 2); // of what it costs
    const Encoding::RankingWeights first{.data = 6, .latency = 1, .cost = 6, .energy = 1};
    Assert::IsTrue(seat.Wanted<Views::SetWeightsWish>().weights == first, L"the others stay as they usually are");
    seat.workspace.weights = {first};
    seat.Press("Not at all");
    Assert::IsTrue(seat.Wanted<Views::SetWeightsWish>().weights ==
                   Encoding::RankingWeights{.data = 0, .latency = 1, .cost = 6, .energy = 1});
    seat.workspace.weights.push_back({.data = 1, .latency = 1, .cost = 1, .energy = 1});
    Assert::IsTrue(TextIn(seat.Look()).contains("Your devices set this differently"));
    seat.Press("Go back to the usual");
    Assert::IsTrue(!seat.Wanted<Views::SetWeightsWish>().weights);
  }

  TEST_METHOD(TheObjectSaysWhyItsCallWentWhereItDid)
  {
    Seat seat;
    Views::ShownObject& object = seat.workspace.tasks.front().objects.front();
    const Crypto::Hash256 first = Named(91);
    const Crypto::Hash256 second = Named(92);
    object.isActive = true;
    object.hasOnePlace = false;
    object.hostings = {{.host = first}, {.host = second}};
    Assert::IsTrue(!TextIn(seat.Look()).contains("The last call"));
    const std::string one = Views::DeviceWords(seat.workspace, first);
    const std::string other = Views::DeviceWords(seat.workspace, second);
    seat.Press("Prefer " + other);
    Assert::IsTrue(seat.Wanted<Views::PreferWish>() == Views::PreferWish{.object = object.object, .machine = second});

    using Encoding::PlacementReason;
    const std::array<std::pair<PlacementReason, std::string>, 9> reasons{
      {{PlacementReason::NothingAfter, "no other may run it"},
       {PlacementReason::Chosen, "you prefer it"},
       {PlacementReason::Reachable, other + " was not reachable"},
       {PlacementReason::Data, "not known to be on " + other},
       {PlacementReason::Latency, "nearer than " + other},
       {PlacementReason::Cost, "costs less than " + other},
       {PlacementReason::Energy, "power is better than that of " + other},
       {PlacementReason::ThisDevice, "it is this device"},
       {PlacementReason::HostingOrder, "comes after it in the list"}}};
    for (const auto& [reason, words] : reasons)
    {
      object.placement =
        Views::ShownPlacement{.ranked = {.hosts = {{.device = first, .reason = reason, .penalties = {}},
                                                   {.device = second, .reason = PlacementReason::NothingAfter, .penalties = {}}},
                                         .leftOut = {},
                                         .weights = {}},
                              .isDescriptionWhole = true,
                              .areNeedsKnown = true};
      const std::string text = TextIn(seat.Look());
      Assert::IsTrue(text.contains("was for " + one + " first") && text.contains(words), std::wstring(words.begin(), words.end()).c_str());
    }
    object.placement = Views::ShownPlacement{
      .ranked = {.hosts = {},
                 .leftOut = {{.device = second,
                              .constraints = {Encoding::PlacementConstraint::Region, Encoding::PlacementConstraint::Hardware}}},
                 .weights = {}},
      .isDescriptionWhole = false,
      .areNeedsKnown = false};
    const std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("no machine fits") &&
                   text.contains("in a region that is allowed, and it is not known to have the hardware"));
    Assert::IsTrue(text.contains("none of it counted") && text.contains("was not known, so that left none out"));

    object.preferred = {first, second};
    Assert::IsTrue(TextIn(seat.Look()).contains("prefer different machines"));
    object.preferred = {Named(93)};
    Assert::IsTrue(TextIn(seat.Look()).contains("which may not run it now"));
    seat.Press("Prefer none");
    Assert::IsTrue(seat.Wanted<Views::PreferWish>() == Views::PreferWish{.object = object.object, .machine = std::nullopt});
  }

  /// Two buttons for one host would be no picture at all, and the window would stay as it was.
  TEST_METHOD(AHostWithTwoDecisionsInForceIsShownOnce)
  {
    Views::ShownObject object;
    Views::AddHosting(object, {.host = Named(3), .expiresAtNanoseconds = 5, .isByApproval = true});
    Views::AddHosting(object, {.host = Named(4), .expiresAtNanoseconds = 7});
    Views::AddHosting(object, {.host = Named(3), .expiresAtNanoseconds = 9, .isByApproval = true});
    Views::AddHosting(object, {.host = Named(3), .expiresAtNanoseconds = 6});
    Assert::IsTrue(object.hostings == std::vector<Views::ShownHosting>{{.host = Named(3), .expiresAtNanoseconds = 9, .isByApproval = true},
                                                                       {.host = Named(4), .expiresAtNanoseconds = 7}});
  }

  TEST_METHOD(AnAddressIsWrittenAsItIsTyped)
  {
    Encoding::PeerAddress address{.ipv6 = {0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x04}, .portNumber = 4400};
    Assert::AreEqual(std::string("[2001:db8:0:0:0:0:0:1004]:4400"), Views::AddressWords(address));
    address.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 168, 0, 10};
    Assert::AreEqual(std::string("192.168.0.10:4400"), Views::AddressWords(address));
  }

  TEST_METHOD(ALockedDeviceShowsItsLockAndNothingElse)
  {
    using Encoding::DeviceLockKind;
    Seat seat;
    seat.workspace.lock = Views::ShownLock{};
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("This device is locked") && text.contains("Asking how it is opened"));
    Assert::IsTrue(!text.contains("YOUR TASKS") && !text.contains("Book a trip") && ButtonsIn(seat.Look(), "Your devices").empty(),
                   L"a locked device shows none of your work");
    Assert::IsTrue(ButtonsIn(seat.Look(), "Unlock").empty(), L"nobody knows yet how it is opened");

    seat.workspace.lock->waysIn = {DeviceLockKind::StandIn};
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("This lock is a test’s"), L"a lock that protects nothing says so");

    // What is typed goes to the lock without a press, and no letter of it is in the picture.
    seat.Type("482913");
    text = TextIn(seat.Look());
    Assert::IsFalse(text.contains("482913") || text.contains("4829"), L"the PIN is in the picture");
    Assert::IsTrue(text.contains("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\n"), L"a mark for each letter");
    for (const Drawing::Command& command : CommandsOf(seat.Look()))
    {
      if (const auto* item = std::get_if<Drawing::BeginItem>(&command))
      {
        Assert::IsFalse(item->description.value.contains("4829"), L"the PIN is in what is read aloud");
      }
    }
    seat.Hit(Key::Backspace);
    seat.Type("7");
    seat.Hit(Key::Enter);
    const auto wish = seat.Wanted<Views::UnlockWish>();
    Assert::IsTrue(wish.kind == DeviceLockKind::StandIn);
    const std::string_view expected = "482917";
    Assert::IsTrue(std::ranges::equal(wish.typed.View(), expected, {}, [](std::uint8_t _byte) { return static_cast<char>(_byte); }));
    Assert::IsFalse(TextIn(seat.Look()).contains("\xE2\x80\xA2"), L"what was typed stays with the view after it was handed on");

    // While it is tried there is nothing to press, and a wrong try leaves the page as it was.
    seat.workspace.lock->isAsked = true;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Unlock").empty() && TextIn(seat.Look()).contains("Opening it"));
    seat.workspace.lock->isAsked = false;
    seat.Type("12345");
    seat.Press("Unlock");
    Assert::IsFalse(seat.view.TakeWish().has_value(), L"that is too short for a PIN");
    Assert::IsTrue(TextIn(seat.Look()).contains("six digits or more"));
    seat.Type("6");
    seat.Press("Unlock");
    Assert::AreEqual(std::size_t{6}, seat.Wanted<Views::UnlockWish>().typed.View().size());

    // Once it is open the work is back, and what was typed and not sent is gone.
    seat.Type("999999");
    seat.workspace.lock.reset();
    Assert::IsTrue(TextIn(seat.Look()).contains("YOUR TASKS"));
    seat.workspace.lock = Views::ShownLock{.waysIn = {DeviceLockKind::StandIn}};
    Assert::IsFalse(TextIn(seat.Look()).contains("\xE2\x80\xA2"));
  }

  TEST_METHOD(ALockSaysWhatThisVersionCanNotAskYet)
  {
    using Encoding::DeviceLockKind;
    Seat seat;
    seat.workspace.lock = Views::ShownLock{.waysIn = {DeviceLockKind::PinAndChip}};
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("can’t ask the chip yet") && text.contains("If you forget the PIN, this device is at its end"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Unlock").empty() && ButtonsIn(seat.Look(), "The PIN of this device").empty());
    Assert::IsFalse(text.contains("a test’s"));
    seat.Type("482913");
    seat.Hit(Key::Enter);
    Assert::IsFalse(seat.view.TakeWish().has_value(), L"there is no way in to try");

    seat.workspace.lock->waysIn = {DeviceLockKind::PinAndChip, DeviceLockKind::SecurityKeyAfterPin};
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("also opens with a root security key") && !text.contains("at its end"));
  }

  TEST_METHOD(ALockThatASecurityKeyOpensHasAButtonForItAndTakesNoPin)
  {
    using Encoding::DeviceLockKind;
    Seat seat;
    seat.workspace.lock = Views::ShownLock{.waysIn = {DeviceLockKind::SecurityKeyAfterPin}};
    std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("It opens with a root security key and that key’s PIN."));
    Assert::IsFalse(text.contains("a test’s"));
    // The PIN of a security key is typed into Windows's window. This page has no field for it, and what is typed here
    // goes nowhere.
    Assert::IsTrue(ButtonsIn(seat.Look(), "The PIN of this device").empty());
    seat.Type("482913");
    seat.Hit(Key::Enter);
    Assert::IsFalse(seat.view.TakeWish().has_value());
    Assert::IsFalse(TextIn(seat.Look()).contains("\xE2\x80\xA2"));

    seat.Press("Unlock with a security key");
    const auto wish = seat.Wanted<Views::UnlockWish>();
    Assert::IsTrue(wish.kind == DeviceLockKind::SecurityKeyAfterPin);
    Assert::IsTrue(wish.typed.View().empty(), L"something that was typed went along to a security key's lock");

    // While the key is asked the page says where to look, and offers no second question.
    seat.workspace.lock->isAsked = true;
    seat.workspace.lock->isSecurityKeyAsked = true;
    text = TextIn(seat.Look());
    Assert::IsTrue(text.contains("Asking the security key") && text.contains("Windows shows a window"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Unlock with a security key").empty());

    // Beside a lock that takes what is typed, it is the second button, and what was typed does not go with it.
    seat.workspace.lock = Views::ShownLock{.waysIn = {DeviceLockKind::SecurityKeyAfterPin, DeviceLockKind::StandIn}};
    seat.Type("482913");
    seat.Press("Unlock with a security key");
    const auto second = seat.Wanted<Views::UnlockWish>();
    Assert::IsTrue(second.kind == DeviceLockKind::SecurityKeyAfterPin && second.typed.View().empty());
    Assert::IsFalse(TextIn(seat.Look()).contains("\xE2\x80\xA2"), L"what was typed stayed after the security key was chosen");
  }

  TEST_METHOD(ADeviceThatAPersonUnlockedCanBeLockedAtItsCard)
  {
    Seat seat;
    seat.Press("Your devices");
    Assert::IsTrue(ButtonsIn(seat.Look(), "Lock it").empty(), L"a device that nobody unlocked has nothing to lock with");
    Assert::IsFalse(TextIn(seat.Look()).contains("a test’s"));
    seat.workspace.canBeLocked = true;
    seat.workspace.hasLockOfATest = true;
    Assert::AreEqual(std::size_t{1}, ButtonsIn(seat.Look(), "Lock it").size(), L"only this device");
    Assert::IsTrue(TextIn(seat.Look()).contains("Its lock is a test’s"));
    seat.Press("Lock it");
    static_cast<void>(seat.Wanted<Views::LockWish>());
  }

  TEST_METHOD(WhatIsWrittenDownIsTypedBackWithoutTheNumbersInView)
  {
    const std::string identity = Encoding::WriteNumberText(Encoding::IdentityNumberOf(Named(60)));
    const std::string number = Encoding::WriteNumberText(Encoding::NodeNumberOf(Named(61)));
    const std::string other = Encoding::WriteNumberText(Encoding::NodeNumberOf(Named(62)));
    const auto address = Held(Encoding::ReadAddressText("192.168.1.20:4100"));
    Seat seat;
    seat.workspace.backup = Views::ShownBackup{
      .identity = Named(60),
      .nodes = {
        {.node = Named(61), .role = Encoding::NodeRole::Backup, .address = address},
        {.node = Named(62), .role = Encoding::NodeRole::Checkpoint, .address = Held(Encoding::ReadAddressText("[2001:db8::4]:4100"))}}};
    seat.view.OpenBackup();
    Assert::IsTrue(TextIn(seat.Look()).contains("You have not shown yet"));
    seat.Press("What to write down");
    std::string text = TextIn(seat.Look());
    for (const std::string_view words :
         {std::string_view(identity), std::string_view(number), std::string_view(other), std::string_view("Address: 192.168.1.20:4100"),
          std::string_view("Address: [2001:db8:0:0:0:0:0:4]:4100")})
      Assert::IsTrue(text.contains(words), L"a part of what is written down is missing");

    seat.Press("I wrote them down");
    text = TextIn(seat.Look());
    Assert::IsFalse(text.contains(identity) || text.contains(number) || text.contains(other) || text.contains("192.168.1.20"),
                    L"what is typed back can be read from the screen");
    const auto typeIn = [&seat](std::string_view _field, std::string_view _words)
    {
      seat.Press(_field);
      static_cast<void>(
        seat.view.Take(Encoding::KeyPressed{.key = static_cast<std::uint16_t>(Key::A), .hasControl = true}, seat.workspace));
      seat.Hit(Key::Delete);
      seat.Type(_words);
    };
    const auto refuses = [&](std::string_view _why)
    {
      seat.Press("Compare");
      Assert::IsFalse(seat.view.TakeWish().has_value(), L"a slip was taken");
      Assert::IsTrue(TextIn(seat.Look()).contains(_why));
    };
    refuses("25 letters and digits");
    typeIn("Your identity number", Encoding::WriteNumberText(Encoding::IdentityNumberOf(Named(99))));
    refuses("not the one of your identity");
    typeIn("Your identity number", identity);
    refuses("no address");
    typeIn("Its address", "192.168.1.21:4100");
    refuses("not the address this device uses");
    typeIn("Its address", " 192.168.1.20:4100 ");
    typeIn("Its number", other); // the two nodes' numbers in the wrong places
    refuses("not the number of that node");
    typeIn("Its number", number);
    refuses("no address");
    typeIn("The address of this one", "[2001:db8::4]:4100");
    typeIn("The number of this one", other);
    seat.Hit(Key::Enter);
    const std::vector<WorkspaceCore::WrittenDown> written{
      {.thing = Named(60), .address = {}},
      {.thing = Named(61), .address = address},
      {.thing = Named(62), .address = Held(Encoding::ReadAddressText("[2001:db8::4]:4100"))}};
    Assert::IsTrue(seat.Wanted<Views::NumbersCheckedWish>().things == written);

    // It is asked again only where something else is to be written down.
    seat.workspace.writtenDown = written;
    Assert::IsFalse(TextIn(seat.Look()).contains("You have not shown yet"));
    seat.workspace.backup->nodes[0].address = Held(Encoding::ReadAddressText("192.168.1.77:4100"));
    Assert::IsTrue(TextIn(seat.Look()).contains("You have not shown yet"), L"the paper has an address where nobody is any more");
    seat.workspace.backup->nodes[0] = {.node = Named(63), .role = Encoding::NodeRole::Backup, .address = address};
    Assert::IsTrue(TextIn(seat.Look()).contains("You have not shown yet"));
    seat.workspace.backup->nodes.clear();
    Assert::IsTrue(ButtonsIn(seat.Look(), "What to write down").empty());
    seat.view.OpenNumbers();
    Assert::IsTrue(TextIn(seat.Look()).contains("nothing to write down yet"));
  }

  TEST_METHOD(ANodeShowsItsNumberAndWhoseBackupsItKeeps)
  {
    Seat seat;
    seat.workspace = Views::ShownWorkspace{};
    seat.workspace.machine = Views::ShownMachine{};
    Views::ShownMachine& machine = *seat.workspace.machine;
    machine.node = Named(61);
    machine.served = {{.machine = Named(1), .identity = Named(60), .roomBytes = 20'000'000'000, .usedBytes = 3'000'000'000},
                      {.machine = Named(2), .identity = Named(60), .roomBytes = 20'000'000'000, .usedBytes = 0},
                      {.machine = Named(3), .identity = Named(59), .roomBytes = 20'000'000'000, .usedBytes = {}}};
    const std::string text = TextIn(seat.Look());
    Assert::IsTrue(text.contains(Encoding::WriteNumberText(Encoding::NodeNumberOf(Named(61)))) &&
                   text.contains(Encoding::WriteNumberText(Encoding::IdentityNumberOf(Named(60)))) &&
                   text.contains(Encoding::WriteNumberText(Encoding::IdentityNumberOf(Named(59)))));
    Assert::IsTrue(text.contains("It uses 3 GB now") && text.contains("It never stored anything here"));
    Assert::IsTrue(ButtonsIn(seat.Look(), "Come back from a backup").empty(), L"a machine that stores for others becomes no device");
  }

  TEST_METHOD(AnEmptyMachineComesBackByWhatWasWrittenDown)
  {
    using Encoding::BackupTrouble;
    using Encoding::RecoveryStage;
    const Encoding::SoughtNode first{.address = Held(Encoding::ReadAddressText("192.168.1.20:4100")),
                                     .number = Encoding::NodeNumberOf(Named(61))};
    const Encoding::SoughtNode second{.address = Held(Encoding::ReadAddressText("10.0.0.3:4300")),
                                      .number = Encoding::NodeNumberOf(Named(62))};
    Seat seat;
    seat.workspace = Views::ShownWorkspace{};
    seat.workspace.machine = Views::ShownMachine{};
    seat.Press("Come back from a backup");
    const auto refuses = [&seat](std::string_view _why)
    {
      seat.Press("Look for them");
      Assert::IsFalse(seat.view.TakeWish().has_value(), L"a slip was taken");
      Assert::IsTrue(TextIn(seat.Look()).contains(_why));
    };
    refuses("25 letters and digits");
    std::string identity = Encoding::WriteNumberText(Encoding::IdentityNumberOf(Named(60)));
    std::ranges::transform(identity, identity.begin(),
                           [](char _letter) { return _letter >= 'A' && _letter <= 'Z' ? static_cast<char>(_letter + 32) : _letter; });
    seat.Type(identity); // the field has the focus, and capitals don't matter
    seat.Press("Its address");
    seat.Type("192.168.1.20:4100");
    refuses("has 20 letters and digits");
    seat.Type(Encoding::WriteNumberText(first.number));
    seat.Press("Look for them");
    Assert::IsTrue(seat.Wanted<Views::ComeBackWish>().asked ==
                   Encoding::AskBeginRecovery{.identity = Encoding::IdentityNumberOf(Named(60)), .backup = first, .checkpoint = {}});
    seat.Press("The number of this one");
    seat.Type(Encoding::WriteNumberText(first.number));
    refuses("no address");
    seat.Type("10.0.0.3:4300");
    refuses("the same node twice");
    seat.Press("The number of this one");
    static_cast<void>(seat.view.Take(Encoding::KeyPressed{.key = static_cast<std::uint16_t>(Key::A), .hasControl = true}, seat.workspace));
    seat.Type(Encoding::WriteNumberText(second.number));
    seat.Hit(Key::Enter);
    Assert::IsTrue(seat.Wanted<Views::ComeBackWish>().asked.checkpoint == second);

    Views::ShownMachine& machine = *seat.workspace.machine;
    machine.comingBack = Views::ShownComingBack{.stage = RecoveryStage::FindingNodes, .troubleAt = {}, .hasCheckpoint = true};
    Assert::IsTrue(TextIn(seat.Look()).contains("your two storage nodes"));
    machine.comingBack->stage = RecoveryStage::AwaitingPermits;
    seat.Press("Let it read …");
    static_cast<void>(seat.Wanted<Views::LetReadWish>());
    machine.comingBack->stage = RecoveryStage::Reading;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Let it read …").empty() && !ButtonsIn(seat.Look(), "Stop").empty());
    machine.comingBack->stage = RecoveryStage::AwaitingSignature;
    seat.Press("Add this machine …");
    static_cast<void>(seat.Wanted<Views::BecomeDeviceWish>());
    machine.comingBack->stage = RecoveryStage::Adopting;
    Assert::IsTrue(ButtonsIn(seat.Look(), "Stop").empty(), L"it can’t be stopped any more");

    // Each end has words of its own, and what was typed is still there.
    std::set<std::string> said;
    for (const BackupTrouble trouble : {BackupTrouble::None, BackupTrouble::Unreachable, BackupTrouble::NotYourNode, BackupTrouble::Refused,
                                        BackupTrouble::Damaged, BackupTrouble::StoreFailed})
    {
      machine.comingBack = Views::ShownComingBack{.stage = RecoveryStage::Failed, .trouble = trouble, .troubleAt = {}};
      said.insert(TextIn(seat.Look()));
    }
    Assert::AreEqual(std::size_t{6}, said.size());
    // Leaving the second node out is what somebody who blocks it wants, so that is said right there and only there.
    for (const auto at : {std::optional(Encoding::NodeRole::Backup), std::optional(Encoding::NodeRole::Checkpoint)})
    {
      machine.comingBack = Views::ShownComingBack{
        .stage = RecoveryStage::Failed, .trouble = BackupTrouble::Unreachable, .troubleAt = at, .hasCheckpoint = true};
      Assert::AreEqual(at == Encoding::NodeRole::Checkpoint, TextIn(seat.Look()).contains("nobody notices when the backup is an old one"));
      said.insert(TextIn(seat.Look()));
    }
    Assert::AreEqual(std::size_t{8}, said.size());
    seat.Press("Look for them");
    Assert::IsTrue(seat.Wanted<Views::ComeBackWish>().asked.backup == first);

    // Stopped while it was under way, it can be begun again at once. Then Back is back.
    machine.comingBack->stage = RecoveryStage::Reading;
    seat.Press("Stop");
    static_cast<void>(seat.Wanted<Views::StopComingBackWish>());
    machine.comingBack.reset();
    seat.Press("Back");
    static_cast<void>(seat.Wanted<Views::StopComingBackWish>());
    Assert::IsFalse(ButtonsIn(seat.Look(), "Serve a device").empty());
  }

  TEST_METHOD(WhatLetsAMachineReadIsAskedInTheNumbersOfThePaper)
  {
    const auto permitOf = [](std::uint8_t _identity, std::uint8_t _node)
    {
      const auto bytes = Encoding::WriteBackupPermit({.identity = Named(_identity),
                                                      .node = Named(_node),
                                                      .reader = Named(5),
                                                      .issuedAtNanoseconds = 1'800'000'000'000'000'000,
                                                      .expiresAtNanoseconds = 1'800'000'600'000'000'000,
                                                      .fallbackKey = {}});
      Assert::IsTrue(bytes.has_value());
      return bytes.value_or(std::vector<std::uint8_t>{});
    };
    const auto question = Held(Views::TextOfPermits(std::vector{permitOf(60, 61), permitOf(60, 62)}));
    std::string text;
    for (const Views::QuestionLine& line : question.lines)
      text += line.text + "\n";
    Assert::IsTrue(question.isSigned);
    for (const std::string& words :
         {Encoding::WriteNumberText(Encoding::IdentityNumberOf(Named(60))), Encoding::WriteNumberText(Encoding::NodeNumberOf(Named(61))),
          Encoding::WriteNumberText(Encoding::NodeNumberOf(Named(62))), Views::LongWords(Named(5)),
          std::string("whichever you still have")})
      Assert::IsTrue(text.contains(words), L"the question doesn’t say it");
    // Two identities in one question, bytes that are no permission, and none at all.
    Assert::IsFalse(Views::TextOfPermits(std::vector{permitOf(60, 61), permitOf(59, 62)}).has_value());
    Assert::IsFalse(Views::TextOfPermits(std::vector<std::vector<std::uint8_t>>{{1, 2, 3}}).has_value());
    Assert::IsFalse(Views::TextOfPermits({}).has_value());
  }
};

} // namespace Neuron::ViewsTests
