// Tests/ViewsTests/QuestionViewTests.cpp
//
// What a question says, and what counts as an answer to it (ADR-107).
#include "pch.h"
#include "Crypto/SigningKey.h"
#include "Encoding/Approval.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "ScreenCore/ShownPicture.h"
#include "ScreenCore/ShippedFonts.h"
#include "Tests/ViewsTests/Person.h"
#include "Views/QuestionView.h"
#include "Views/SigningText.h"
#include "Views/WorkspaceView.h"
#include "WorkspaceCore/Tasks.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ViewsTests
{
namespace
{

using Encoding::ScreenLayer;
using Platform::Key;
using Views::QuestionAnswer;
using Views::QuestionView;

constexpr Views::Room ROOM{.width = 1024, .height = 700};

Encoding::Approval HostingApproval(std::vector<Crypto::Hash256> _objects)
{
  return {.task = Named(10),
          .approvedBy = Named(90),
          .signer = {.device = Named(1), .certificate = Named(77)},
          .position = {{Named(5)}},
          .issuedAtNanoseconds = 1,
          .after = {},
          .body =
            Encoding::AllowHosting{.host = Named(3), .objects = std::move(_objects), .expiresAtNanoseconds = 1'800'000'000'000'000'000}};
}

Views::QuestionText TextOf(const Encoding::Approval& _approval)
{
  const auto bytes = Encoding::WriteApproval(_approval);
  return Held(Views::TextOfApproval(Held(bytes), SmallWorkspace()));
}

std::string LinesOf(const Views::QuestionText& _text)
{
  std::string all = _text.title;
  for (const Views::QuestionLine& line : _text.lines)
    all += "\n" + line.label + ": " + line.text;
  return all;
}

/// A calendar is here, and what its imports are for is known.
Views::ShownWorkspace WithApps()
{
  Views::ShownWorkspace workspace = SmallWorkspace();
  workspace.interfaces = {{.hash = Named(81), .use = Views::InterfaceUse::Console}};
  workspace.apps = {{.app = Named(60),
                     .versions = {{.change = Named(63),
                                   .number = Named(62),
                                   .name = "Calendar",
                                   .publisher = Encoding::AppPublisher{.keys = Named(70), .name = "Quay"},
                                   .version = 3,
                                   .isNewest = true,
                                   .isByMaker = true,
                                   .imports = {}}},
                     .isByStranger = false}};
  return workspace;
}

/// The next version of it, as it stands in the question.
Views::PackageFacts VersionOfCalendar()
{
  Views::PackageFacts facts;
  facts.number = Named(64);
  facts.manifest.name = "Calendar";
  facts.manifest.version = 4;
  const Encoding::AppPublisher quay{.keys = Named(70), .name = "Quay"};
  facts.manifest.publisher = quay;
  facts.isPublisherKnown = true;
  facts.knownPublishers = {quay};
  facts.knownApps = {{.app = Named(60), .names = {"Calendar"}}, {.app = Named(61), .names = {"Clock"}}};
  facts.app = Named(60);
  facts.follows = {Named(63)};
  facts.before = {{.change = Named(63), .number = Named(62), .name = "Calendar", .version = 3}};
  facts.imports = {
    {.shape = {.hash = Named(71), .linkKind = PCode::LinkKind::Splittable, .operations = {PCode::OperationKind::Write}},
     .isNeuronCores = false,
     .isNew = true},
    {.shape = {.hash = Named(81), .linkKind = PCode::LinkKind::Fused, .operations = {PCode::OperationKind::Write}}, .isNeuronCores = true}};
  facts.objects = {{.object = Named(20), .task = Named(10), .isTaskSensitive = true, .mayRunOnNode = false}};
  return facts;
}

/// A question on a screen that can read it, unless told otherwise.
struct Asked
{
  explicit Asked(Views::QuestionText _text, const Views::Room& _room = ROOM)
    : view(std::move(_text), "", 1, _room)
  {
    Look();
  }

  std::vector<std::uint8_t> Look()
  {
    const auto drawn = view.Draw(++picture);
    question = Held(drawn).question;
    return Held(drawn).list;
  }
  Encoding::ScreenPlace PlaceOf(std::string_view _button)
  {
    const auto found = ButtonsIn(Look(), _button);
    Assert::IsTrue(found.size() == 1, L"no such button on this page");
    return {.layer = ScreenLayer::Request, .item = found.front(), .textOffset = {}};
  }
  void Tell(const Encoding::ScreenInput& _input, bool _isReadable = true, std::optional<std::uint64_t> _picture = std::nullopt)
  {
    static_cast<void>(view.Take({.picture = _picture.value_or(picture), .isQuestionReadable = _isReadable, .input = _input}));
  }
  void Press(std::string_view _button, bool _isReadable = true)
  {
    const auto place = PlaceOf(_button);
    Tell(Encoding::PointerPressed{.place = place}, _isReadable);
    Tell(Encoding::PointerReleased{.place = place}, _isReadable);
  }

  QuestionView view;
  std::uint64_t picture = 0;
  std::uint64_t question = 0;
};

/// Turns the pages of a question in windows of several sizes. The screen says of each page whether all of it is seen.
void ExpectEveryPageWhole(const Views::QuestionText& _text, const Views::ShownWorkspace& _workspace, const Drawing::FontSet& _fonts)
{
  for (const ScreenCore::WindowSize window :
       {ScreenCore::WindowSize{1280, 720, 96}, {1024, 600, 96}, {2560, 1440, 192}, {1500, 900, 144}, {700, 560, 96}})
  {
    const Encoding::SurfaceChanged surface = ScreenCore::RoomIn(window);
    const Views::Room room{.width = static_cast<std::int32_t>(surface.widthSteps / 64),
                           .height = static_cast<std::int32_t>(surface.heightSteps / 64)};
    Views::WorkspaceView behind;
    behind.SetRoom(room);
    const auto workspacePicture = behind.Draw(_workspace);
    Asked asked(_text, room);
    for (bool isLast = false; !isLast;)
    {
      const Encoding::ShowPicture picture{.number = 1,
                                          .workspace = Held(workspacePicture).list,
                                          .app = {},
                                          .request = Encoding::RequestPicture{.list = asked.Look(), .question = asked.question}};
      const auto shown = ScreenCore::ShownPicture::Make(picture, _fonts, window);
      Assert::IsTrue(Held(shown).IsQuestionWhole(), L"a page can't be answered");
      isLast = ButtonsIn(asked.Look(), "Next page").empty();
      if (!isLast)
        asked.Press("Next page");
    }
  }
}

} // namespace

TEST_CLASS(QuestionViewTests)
{
public:
  TEST_METHOD(WhatIsSaidComesFromTheBytesThatGetSigned)
  {
    const Encoding::Approval approval = HostingApproval({Named(20), Named(21)});
    const std::string said = LinesOf(TextOf(approval));
    for (const Crypto::Hash256& named : {Named(10), Named(3), Named(20), Named(21), Named(90)})
      Assert::IsTrue(said.contains(Views::LongWords(named)), L"something that is signed is not said");
    Assert::IsTrue(said.contains("“Edge”") && said.contains("Book a trip") && said.contains("2027-01-15 08:00 UTC"));

    // Another value in the bytes is another text, field by field.
    std::vector<Encoding::Approval> others(5, approval);
    others[0].task = Named(11);
    std::get<Encoding::AllowHosting>(others[1].body).host = Named(2);
    std::get<Encoding::AllowHosting>(others[2].body).objects = {Named(20)};
    std::get<Encoding::AllowHosting>(others[3].body).expiresAtNanoseconds += 60'000'000'000;
    others[4].body = Encoding::MarkNotSensitive{};
    for (const Encoding::Approval& other : others)
      Assert::AreNotEqual(said, LinesOf(TextOf(other)));
  }

  TEST_METHOD(ANameNeverStandsWithoutTheThingItself)
  {
    // Whoever has one of your devices can give a name of yours to something else.
    Views::ShownWorkspace workspace = SmallWorkspace();
    workspace.names = {{.name = "Edge", .targets = {Named(2)}}, {.name = "Desk", .targets = {Named(3)}}};
    const auto bytes = Encoding::WriteApproval(HostingApproval({Named(20)}));
    const auto text = Views::TextOfApproval(*bytes, workspace);
    Assert::IsTrue(text && LinesOf(*text).contains("Desk") && LinesOf(*text).contains(Views::LongWords(Named(3))));
  }

  TEST_METHOD(BytesThatCanNotBeReadAreNotAskedAbout)
  {
    auto bytes = *Encoding::WriteApproval(HostingApproval({Named(20)}));
    bytes.pop_back();
    Assert::IsFalse(Views::TextOfApproval(bytes, SmallWorkspace()).has_value());
    Assert::IsFalse(Views::TextOfKeyEvent(bytes, Named(90), SmallWorkspace()).has_value());
    Assert::IsFalse(Views::TextOfKeyEvent({}, Named(90), SmallWorkspace()).has_value());
    // A suspension takes no root key, so one that comes to be signed is not what anybody asked for.
    Encoding::SuspendDevice suspend;
    suspend.device = Named(2);
    suspend.signer = {.device = Named(1), .certificate = Named(77)};
    suspend.place = {.number = 1, .previous = {}};
    suspend.cut = {.number = 1, .hash = Named(78)};
    const auto suspension = Encoding::WriteKeyEvent({.restsOn = {}, .hadSeen = {}, .body = suspend});
    Assert::IsTrue(suspension.has_value());
    Assert::IsFalse(Views::TextOfKeyEvent(*suspension, Named(90), SmallWorkspace()).has_value());
  }

  TEST_METHOD(ReplacingARootKeyIsAskedWithEverythingThatStops)
  {
    Encoding::KeyGroup added;
    added.keys.push_back(
      {.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::vector<std::uint8_t>(32, 7)});
    const auto event = Encoding::WriteKeyEvent(
      {.restsOn = {Named(5)}, .hadSeen = {}, .body = Encoding::ReplaceRootKey{.removedKey = Named(91), .addedKey = added}});
    Assert::IsFalse(Views::TextOfKeyEvent(Held(event), Named(90), SmallWorkspace()).has_value(), L"it is asked without what stops");
    Encoding::WhatRestsOn resting = RestingOnAKey();
    const auto text = Views::TextOfKeyEvent(Held(event), Named(90), SmallWorkspace(), &resting);
    const std::string said = LinesOf(Held(text));
    for (const Crypto::Hash256& named : {Named(91), Held(Encoding::NameOf(added)), Named(90), Named(10), Named(20), Named(21)})
      Assert::IsTrue(said.contains(Views::LongWords(named)), L"something that is signed, or stops, is not said");
    Assert::IsTrue(said.contains("Sensitive again: “Book a trip”") && said.contains("where it does not run now") &&
                   said.contains("Up to 3 cents for payments") && said.contains("what this device has heard of"));
    ExpectEveryPageWhole(Held(text), SmallWorkspace(), ScreenCore::MakeShippedFonts());

    // Many of them are counted, and what the answer had no room for is a warning.
    for (std::uint8_t index = 0; index < 20; ++index)
      resting.approvals.push_back({.approval = Named(static_cast<std::uint8_t>(110 + index)),
                                   .task = Named(static_cast<std::uint8_t>(110 + index)),
                                   .body = Encoding::MarkNotSensitive{}});
    resting.approvalCount = 40;
    const auto many = Views::TextOfKeyEvent(Held(event), Named(90), SmallWorkspace(), &resting);
    Assert::IsTrue(LinesOf(Held(many)).contains("And 13 more tasks") && LinesOf(Held(many)).contains("17 more may stop"));
    const Encoding::WhatRestsOn none;
    Assert::IsTrue(
      LinesOf(Held(Views::TextOfKeyEvent(Held(event), Named(90), SmallWorkspace(), &none))).contains("Nothing that this device"));
  }

  TEST_METHOD(ASwitchIsAskedWithItsKeysAndWithWhatItDoesToTheDevices)
  {
    const auto group = [](std::uint8_t _fill)
    {
      Encoding::KeyGroup made;
      made.keys.push_back(
        {.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::vector<std::uint8_t>(32, _fill)});
      return made;
    };
    std::vector<Encoding::KeyGroup> rootKeys{group(7), group(8)};
    std::ranges::sort(rootKeys, {}, [](const Encoding::KeyGroup& _group) { return Held(Encoding::NameOf(_group)); });
    const auto event = Encoding::WriteKeyEvent(
      {.restsOn = {Named(5)},
       .hadSeen = {},
       .body = Encoding::SwitchRootKeys{.fallbackKey = group(9), .rootKeys = rootKeys, .nextFallbackCommitment = Named(77)}});
    Encoding::SwitchPrepared prepared{.event = Held(event),
                                      .isViewFresh = true,
                                      .endsContest = false,
                                      .rootKeys = {},
                                      .rootKeysEnded = {Named(91)},
                                      .devicesLost = {Named(4)},
                                      .devicesBack = {Named(3)},
                                      .devicesHeld = {Named(5), Named(6)},
                                      .eventsVoided = {Named(60), Named(61), Named(62)}};
    const auto text = Views::TextOfSwitch(prepared, Named(90), SmallWorkspace());
    const std::string said = LinesOf(Held(text));
    Assert::IsTrue(Held(text).isSigned);
    for (const Crypto::Hash256& named :
         {Held(Encoding::NameOf(group(7))), Held(Encoding::NameOf(group(8))), Held(Encoding::NameOf(group(9))), Named(91), Named(90)})
      Assert::IsTrue(said.contains(Views::LongWords(named)), L"a key that is signed, or that signs, is not said");
    for (const std::string_view words :
         {"Your root key from now on", "With the fallback key", "That key is spent", "No root key undoes a switch",
          "This key stops counting", "No device of yours any more", "A device of yours again", "2 of your devices", "3 events in all"})
      Assert::IsTrue(said.contains(words), L"something of the switch is not said");
    Assert::IsFalse(said.contains("has not heard from your other devices") || said.contains("contested"));
    ExpectEveryPageWhole(Held(text), SmallWorkspace(), ScreenCore::MakeShippedFonts());

    // A key that counts no more and is named again is said to come back, in the question too.
    Assert::IsFalse(said.contains("A root key again, which was replaced"));
    Views::ShownWorkspace withSwitch = SmallWorkspace();
    withSwitch.rootKeySwitch = Views::ShownSwitch{};
    withSwitch.rootKeySwitch->keys = {{.rootKey = Held(Encoding::NameOf(group(7))), .counts = false},
                                      {.rootKey = Held(Encoding::NameOf(group(8))), .isNew = true}};
    const std::string back = LinesOf(Held(Views::TextOfSwitch(prepared, Named(90), withSwitch)));
    Assert::IsTrue(back.contains("A root key again, which was replaced") && back.contains("Your root key from now on"));

    prepared.isViewFresh = false;
    prepared.endsContest = true;
    const std::string unsure = LinesOf(Held(Views::TextOfSwitch(prepared, Named(90), SmallWorkspace())));
    Assert::IsTrue(unsure.contains("has not heard from your other devices lately") && unsure.contains("is not after the switch"));

    // What is no switch is not asked as one.
    prepared.event = Held(Encoding::WriteKeyEvent(
      {.restsOn = {Named(5)}, .hadSeen = {}, .body = Encoding::ReplaceRootKey{.removedKey = Named(91), .addedKey = group(7)}}));
    Assert::IsFalse(Views::TextOfSwitch(prepared, Named(90), SmallWorkspace()).has_value());
  }

  /// Only the replaced key opens the recovery key. Where it is lost, nobody makes a lock for another one afterwards.
  TEST_METHOD(ReplacingTheKeyWithTheOnlyLockSaysSo)
  {
    Encoding::KeyGroup added;
    added.keys.push_back(
      {.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::vector<std::uint8_t>(32, 7)});
    const auto event = Encoding::WriteKeyEvent(
      {.restsOn = {Named(5)}, .hadSeen = {}, .body = Encoding::ReplaceRootKey{.removedKey = Named(91), .addedKey = added}});
    Views::ShownWorkspace workspace = SmallWorkspace();
    workspace.rootKeys = {Named(90), Named(91)};
    workspace.recoveryKey = Encoding::RecoveryKeyState{};
    workspace.recoveryKey->locks = {{.rootKey = Named(91), .salt = Named(1), .isOfRootKey = true, .ofDevice = {}}};
    const Encoding::WhatRestsOn none;
    Assert::IsTrue(LinesOf(Held(Views::TextOfKeyEvent(Held(event), Named(90), workspace, &none))).contains("recovery key"),
                   L"the question hides that the way back after losing every device goes with this key");
    // One that another device brought may open nothing. One that this device made is enough.
    workspace.recoveryKey->locks.push_back({.rootKey = Named(90), .salt = Named(2), .isOfRootKey = true, .ofDevice = Named(2)});
    const auto warns = [&](std::string_view _words)
    { return LinesOf(Held(Views::TextOfKeyEvent(Held(event), Named(90), workspace, &none))).contains(_words); };
    Assert::IsTrue(warns("lock it for the key you keep first"));
    workspace.recoveryKey->locks.back().ofDevice.reset();
    Assert::IsFalse(warns("recovery key"));
    Assert::IsTrue(warns("a stolen device was removed"));
    workspace.rootKeys = {Named(91)};
    Assert::IsTrue(warns("Keep the old key until the new one has a lock"));
    workspace.recoveryKey.reset();
    Assert::IsTrue(warns("doesn’t know whether"));
  }

  TEST_METHOD(YesIsAPressAndItsReleaseOnTheButton)
  {
    Asked asked(TextOf(HostingApproval({Named(20)})));
    asked.Press("Allow it");
    Assert::IsTrue(asked.view.Answer() == QuestionAnswer::Approved);
  }

  TEST_METHOD(NothingElseIsAYes)
  {
    const Views::QuestionText text = TextOf(HostingApproval({Named(20)}));
    const auto expectNone = [](const Asked& _asked) { Assert::IsFalse(_asked.view.Answer().has_value()); };
    {
      Asked asked(text); // it can't be read, or not yet long enough
      asked.Press("Allow it", false);
      asked.Tell(Pressed(Key::Tab), false);
      asked.Tell(Pressed(Key::Enter), false);
      expectNone(asked);
    }
    {
      Asked asked(text); // the press was lost
      const auto place = asked.PlaceOf("Allow it");
      asked.Tell(Encoding::PointerPressed{.place = place});
      asked.Tell(Encoding::PressesLost{});
      asked.Tell(Encoding::PointerReleased{.place = place});
      expectNone(asked);
    }
    {
      Asked asked(text); // it began before the question could be read
      const auto place = asked.PlaceOf("Allow it");
      asked.Tell(Encoding::PointerPressed{.place = place}, false);
      asked.Tell(Encoding::PointerReleased{.place = place});
      expectNone(asked);
    }
    {
      Asked asked(text); // the same item in another layer
      auto place = asked.PlaceOf("Allow it");
      for (const ScreenLayer layer : {ScreenLayer::App, ScreenLayer::Workspace, ScreenLayer::None})
      {
        place.layer = layer;
        asked.Tell(Encoding::PointerPressed{.place = place});
        asked.Tell(Encoding::PointerReleased{.place = place});
      }
      expectNone(asked);
    }
    {
      Asked asked(text); // a key that is held down
      asked.Tell(Pressed(Key::Tab));
      Encoding::KeyPressed held = Pressed(Key::Enter);
      held.isRepeated = true;
      asked.Tell(held);
      expectNone(asked);
    }
    {
      Asked asked(text); // it was meant for the picture before
      asked.Tell(Pressed(Key::Tab), true, 0);
      asked.Tell(Pressed(Key::Enter), true, 0);
      expectNone(asked);
    }
  }

  TEST_METHOD(TheKeysBeginOnNo)
  {
    Asked asked(TextOf(HostingApproval({Named(20)})));
    asked.Tell(Pressed(Key::Enter));
    Assert::IsTrue(asked.view.Answer() == QuestionAnswer::Declined);
    Asked again(TextOf(HostingApproval({Named(20)})));
    again.Tell(Pressed(Key::Tab));
    again.Tell(Pressed(Key::Enter));
    Assert::IsTrue(again.view.Answer() == QuestionAnswer::Approved);
    // No is always possible.
    Asked unread(TextOf(HostingApproval({Named(20)})));
    unread.Tell(Pressed(Key::Escape), false);
    Assert::IsTrue(unread.view.Answer() == QuestionAnswer::Declined);
  }

  TEST_METHOD(ALongQuestionIsReadToItsEndBeforeAYes)
  {
    std::vector<Crypto::Hash256> objects;
    for (std::uint8_t number = 100; number < 130; ++number)
      objects.push_back(Named(number));
    const Views::QuestionText text = TextOf(HostingApproval(objects));
    Asked asked(text);
    std::string all;
    std::uint64_t last = 0;
    std::size_t pages = 1;
    for (; !ButtonsIn(asked.Look(), "Next page").empty(); ++pages)
    {
      Assert::IsTrue(ButtonsIn(asked.Look(), "Allow it").empty(), L"yes can be said before the end");
      Assert::IsTrue(asked.question > last, L"another page is another question to the screen");
      last = asked.question;
      all += TextIn(asked.Look());
      asked.Press("Next page");
    }
    all += TextIn(asked.Look());
    Assert::IsTrue(pages > 1);
    for (const Views::QuestionLine& line : text.lines)
      Assert::IsTrue(all.contains(line.text), L"a line is on no page");
    asked.Press("Allow it");
    Assert::IsTrue(asked.view.Answer() == QuestionAnswer::Approved);
  }

  TEST_METHOD(EveryPageCanBeReadInTheWindowItWasMadeFor)
  {
    // The heights are guessed without the letters, and the screen that has them says whether they hold.
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    std::vector<Crypto::Hash256> objects;
    for (std::uint8_t number = 100; number < 112; ++number)
      objects.push_back(Named(number));
    Views::ShownWorkspace workspace = SmallWorkspace();
    // As long as a goal can be, with every second letter of it spelled out, or with the widest letter alone.
    std::string mixed;
    while (mixed.size() + 3 <= WorkspaceCore::GOAL_BYTES_MAX)
      mixed += "pа";
    for (const std::string& goal :
         {std::string("WWWWWWWWWWWW MMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMM and-so-on-and-so-on"), mixed,
          std::string(WorkspaceCore::GOAL_BYTES_MAX, 'W')})
    {
      workspace.tasks[0].goals = {goal};
      const auto text = Views::TextOfApproval(Held(Encoding::WriteApproval(HostingApproval(objects))), workspace);
      ExpectEveryPageWhole(Held(text), workspace, fonts);
    }
  }

  TEST_METHOD(TheQuestionAboutAStorageNodeSaysWhatIsLost)
  {
    Views::ShownWorkspace workspace = SmallWorkspace();
    workspace.backup = Views::ShownBackup{};
    workspace.backup->nodes = {{.node = Named(50), .role = Encoding::NodeRole::Backup, .address = {.ipv6 = {}, .portNumber = 1}},
                               {.node = Named(51), .role = Encoding::NodeRole::Checkpoint, .address = {.ipv6 = {}, .portNumber = 2}}};
    const auto says = [&workspace](std::uint8_t _node, std::string_view _words)
    {
      const Views::QuestionText text = Views::TextOfForgetting({.node = Named(_node)}, workspace);
      Assert::IsFalse(text.isSigned);
      return std::ranges::any_of(text.lines, [_words](const Views::QuestionLine& _line) { return _line.text.contains(_words); });
    };
    Assert::IsTrue(says(50, Views::LongWords(Named(50))) && says(50, "makes no backup") && !says(50, "latest"));
    Assert::IsTrue(says(51, "latest") && !says(51, "makes no backup"));
    Assert::IsTrue(says(52, "no longer has it"));
  }

  TEST_METHOD(TheQuestionAboutAnAppSaysAllThatAYesIsTo)
  {
    const Views::ShownWorkspace workspace = WithApps();
    const Views::PackageFacts facts = VersionOfCalendar();
    const auto linesOf = [&workspace](const Views::PackageFacts& _facts) { return LinesOf(Held(Views::TextOfPackage(_facts, workspace))); };
    const std::string said = linesOf(facts);
    for (const Crypto::Hash256& named : {facts.number, Named(60), Named(62), Named(70), Named(20), Named(71)})
      Assert::IsTrue(said.contains(Views::LongWords(named)), L"something that a yes is to is not said");
    Assert::IsTrue(said.contains("“Calendar”") && said.contains("“Quay”") && said.contains("published something with this key before"));
    Assert::IsTrue(said.contains("Asks for what it didn’t before: To call another app’s object") &&
                   said.contains("Asks for: To write text on the console"));
    Assert::IsTrue(said.contains("Everything that the objects you made for this app may reach"));

    // Another value is another text, field by field.
    std::vector<Views::PackageFacts> others(14, facts);
    others[0].number = Named(99);
    others[1].manifest.name = "Kalender";
    others[2].manifest.version = 9;
    others[3].manifest.publisher = Encoding::AppPublisher{.keys = Named(70), .name = "Quai"};
    others[4].isPublisherKnown = false;
    others[5].isLowerThanYours = true;
    others[6].before.clear();
    others[7].imports.pop_back();
    others[8].objects.clear();
    others[9].unreadAppCount = 2;
    others[10].objects.front().mayRunOnNode = true;
    others[11].bearsMarkOf = {{.app = Named(61), .name = "Clock", .publisher = {}, .version = 1}};
    others[12].knownApps[1].names.emplace_back("Calendar");
    others[13].objects.push_back({.object = Named(21), .task = Named(10), .isRead = false});
    for (const Views::PackageFacts& other : others)
      Assert::AreNotEqual(said, linesOf(other));
  }

  TEST_METHOD(AnAppThatNobodySignedSaysSoFirst)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.app.reset();
    facts.before.clear();
    facts.objects.clear();
    facts.manifest.publisher.reset();
    facts.task = Named(10);
    const Views::QuestionText text = Held(Views::TextOfPackage(facts, WithApps()));
    Assert::IsTrue(text.lines.front().isWarning && text.lines.front().text.contains("Nobody signed this"));
    Assert::IsTrue(LinesOf(text).contains("Nothing yet") && LinesOf(text).contains(Views::LongWords(Named(10))));
    // It has the name of one that is here and is another app.
    Assert::IsTrue(LinesOf(text).contains("Another app of yours calls itself the same"));
  }

  TEST_METHOD(APublisherThatLooksLikeOneYouKnowIsToldFromIt)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.isPublisherKnown = false;
    facts.manifest.publisher = Encoding::AppPublisher{.keys = Named(72), .name = "QUAY"};
    Assert::IsTrue(
      LinesOf(Held(Views::TextOfPackage(facts, WithApps()))).contains("This is not the publisher you know that calls itself “Quay”"));
    facts = VersionOfCalendar();
    facts.manifest.publisher = Encoding::AppPublisher{.keys = Named(70), .name = "Harbour"};
    Assert::IsTrue(LinesOf(Held(Views::TextOfPackage(facts, WithApps()))).contains("called itself “Quay” before"));
  }

  TEST_METHOD(WhatNeuronCoreHasNoWordsForIsNotAsked)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.imports.push_back({.shape = {.hash = Named(98), .operations = {}}, .isNeuronCores = true});
    Assert::IsFalse(Views::TextOfPackage(facts, WithApps()).has_value());
  }

  TEST_METHOD(APublisherWithoutAnAppHereIsSaidToHaveNone)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.isPublisherKnown = false;
    facts.manifest.publisher = Encoding::AppPublisher{.keys = Named(72), .name = "Dock"};
    const std::string said = LinesOf(Held(Views::TextOfPackage(facts, WithApps())));
    Assert::IsTrue(said.contains("None of the apps you have is by this publisher") && !said.contains("_publisher"));
  }

  TEST_METHOD(ASensitiveTaskPastTheEighthObjectIsNotPassedOver)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.objects.assign(40, {.object = Named(20), .task = Named(10), .isTaskSensitive = false, .mayRunOnNode = false});
    std::fill_n(facts.objects.begin(), 8, Views::PackageObject{.object = Named(20), .task = Named(10), .isTaskSensitive = true});
    const std::string eight = LinesOf(Held(Views::TextOfPackage(facts, WithApps())));
    std::fill_n(facts.objects.begin(), 30, Views::PackageObject{.object = Named(20), .task = Named(10), .isTaskSensitive = true});
    Assert::AreNotEqual(eight, LinesOf(Held(Views::TextOfPackage(facts, WithApps()))));
  }

  TEST_METHOD(ThatAnUnsignedVersionIsOneOnlyByYourOwnWordIsSaid)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.manifest.publisher.reset();
    facts.candidates = {{.app = Named(60), .name = "Calendar", .publisher = {}, .version = 3}};
    const std::string said = LinesOf(Held(Views::TextOfPackage(facts, WithApps())));
    Assert::IsTrue(said.contains("You said"), L"it says that this is a version of that app as if anything showed it");
  }

  TEST_METHOD(ObjectsThatCanNotBeReadAreCountedAndNotNamed)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.objects = {{.object = Named(21), .task = Named(10), .isRead = false}, {.object = Named(22), .task = Named(10), .isRead = false}};
    const std::string said = LinesOf(Held(Views::TextOfPackage(facts, WithApps())));
    Assert::IsTrue(said.contains("Of the objects in your tasks, 2 can’t be read here now"));
    Assert::IsTrue(said.contains("No object that this device knows of") && !said.contains(Views::LongWords(Named(21))));
  }

  TEST_METHOD(TheLongestQuestionAboutAnAppCanBeRead)
  {
    Views::PackageFacts facts = VersionOfCalendar();
    facts.imports.assign(32, Views::PackageImport(facts.imports.front()));
    facts.objects.assign(40, Views::PackageObject(facts.objects.front()));
    facts.bearsMarkOf.assign(9, {.app = Named(61), .name = std::string(128, 'W'), .publisher = {}, .version = 1});
    facts.manifest.name = std::string(128, 'W');
    facts.manifest.publisher = Encoding::AppPublisher{.keys = Named(70), .name = std::string(128, 'W')};
    facts.before.assign(6, {.change = Named(63), .number = Named(62), .name = std::string(128, 'W'), .version = 3});
    ExpectEveryPageWhole(Held(Views::TextOfPackage(facts, WithApps())), WithApps(), ScreenCore::MakeShippedFonts());
  }
};

} // namespace Neuron::ViewsTests
