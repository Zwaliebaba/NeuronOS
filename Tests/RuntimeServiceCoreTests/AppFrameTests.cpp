// Tests/RuntimeServiceCoreTests/AppFrameTests.cpp
//
// Which of the person's input is the open app's, and which is the workspace's (ADR-107).
#include "pch.h"
#include "CppUnitTest.h"

#include "Platform/Input.h"
#include "RuntimeServiceCore/AppFrame.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Encoding::ScreenLayer;
using RuntimeServiceCore::AppFrame;
using RuntimeServiceCore::CloseViewCommand;
using RuntimeServiceCore::OpenViewCommand;
using RuntimeServiceCore::ViewCommand;
using RuntimeServiceCore::ViewEvent;
using RuntimeServiceCore::ViewEventKind;

constexpr Crypto::Hash256 APP{0x41};
constexpr Crypto::Hash256 OTHER{0x42};
constexpr Crypto::Hash256 TASK{0x43};
constexpr Views::Room FRAME{.width = 600, .height = 340};
constexpr std::uint64_t OPENED_AT = 5;

[[nodiscard]] Encoding::TakeInput Input(Encoding::ScreenInput _input, std::uint64_t _picture = OPENED_AT)
{
  return {.picture = _picture, .isQuestionReadable = false, .input = std::move(_input)};
}

[[nodiscard]] Encoding::PointerPressed PressIn(ScreenLayer _layer)
{
  return {.place = {.layer = _layer, .item = 7, .textOffset = {}}, .button = Encoding::ScreenButton::Primary};
}

[[nodiscard]] Encoding::PointerReleased ReleaseIn(ScreenLayer _layer)
{
  return {.place = {.layer = _layer, .item = 7, .textOffset = {}}, .button = Encoding::ScreenButton::Primary};
}

[[nodiscard]] Encoding::KeyPressed KeyOf(Platform::Key _key)
{
  return {.key = static_cast<std::uint8_t>(_key)};
}

/// A frame with the app open in it, and everything said about that taken.
struct Opened
{
  Opened()
  {
    frame.Follow(APP, TASK, FRAME, OPENED_AT);
    static_cast<void>(frame.TakeCommands());
  }

  /// The kinds of what the app was told since the last time.
  [[nodiscard]] std::vector<ViewEventKind> Told()
  {
    std::vector<ViewEventKind> kinds;
    for (const ViewCommand& command : frame.TakeCommands())
    {
      const auto* event = std::get_if<ViewEvent>(&command);
      Assert::IsTrue(event != nullptr, L"something else than an event");
      if (event != nullptr)
      {
        kinds.push_back(event->kind);
      }
    }
    return kinds;
  }

  AppFrame frame;
};

} // namespace

TEST_CLASS(AppFrameTests)
{
public:
  TEST_METHOD(TheSameAppInAnotherTaskIsAnotherRun)
  {
    AppFrame frame;
    frame.Follow(APP, TASK, FRAME, 1);
    frame.Follow(APP, OTHER, FRAME, 2);
    const std::vector<ViewCommand> commands = frame.TakeCommands();
    Assert::AreEqual(std::size_t{3}, commands.size());
    Assert::IsTrue(std::holds_alternative<RuntimeServiceCore::CloseViewCommand>(commands[1]));
    const auto* first = std::get_if<OpenViewCommand>(&commands[0]);
    const auto* second = std::get_if<OpenViewCommand>(&commands[2]);
    Assert::IsTrue(first != nullptr && first->task == TASK && second != nullptr && second->task == OTHER);
  }

  TEST_METHOD(OpeningAnotherAppClosesTheFirst)
  {
    AppFrame frame;
    frame.Follow(APP, TASK, FRAME, 1);
    frame.Follow(APP, TASK, FRAME, 2);
    frame.Follow(OTHER, TASK, FRAME, 3);
    frame.Follow(std::nullopt, {}, {}, 4);
    const std::vector<ViewCommand> commands = frame.TakeCommands();
    Assert::AreEqual(std::size_t{4}, commands.size());
    const auto* first = std::get_if<OpenViewCommand>(&commands[0]);
    const auto* second = std::get_if<OpenViewCommand>(&commands[2]);
    Assert::IsTrue(first != nullptr && first->app == APP && first->widthSteps == 600 * 64 && first->heightSteps == 340 * 64);
    Assert::IsTrue(second != nullptr && second->app == OTHER);
    Assert::IsTrue(std::holds_alternative<CloseViewCommand>(commands[1]) && std::holds_alternative<CloseViewCommand>(commands[3]));
  }

  TEST_METHOD(KeysAreTheAppsOnlyAfterAPressInItAndUntilOneBesideIt)
  {
    Opened opened;
    Assert::IsFalse(opened.frame.Take(Input(KeyOf(Platform::Key::A))));
    Assert::IsTrue(opened.frame.Take(Input(PressIn(ScreenLayer::App))));
    Assert::IsTrue(opened.frame.Take(Input(ReleaseIn(ScreenLayer::App))));
    Assert::IsTrue(opened.frame.Take(Input(KeyOf(Platform::Key::A))));
    Assert::IsTrue(opened.frame.Take(Input(Encoding::TextTyped{.text = {'a'}})));
    Assert::IsTrue(opened.Told() == std::vector{ViewEventKind::Focus, ViewEventKind::Pressed, ViewEventKind::Released, ViewEventKind::Key,
                                                ViewEventKind::Text});
    Assert::IsFalse(opened.frame.Take(Input(PressIn(ScreenLayer::Workspace))));
    Assert::IsFalse(opened.frame.Take(Input(KeyOf(Platform::Key::A))));
    Assert::IsFalse(opened.frame.Take(Input(Encoding::TextTyped{.text = {'a'}})));
    Assert::IsTrue(opened.Told() == std::vector{ViewEventKind::Focus});
  }

  TEST_METHOD(TheSwitchKeyIsNeverTheApps)
  {
    Opened opened;
    Assert::IsTrue(opened.frame.Take(Input(KeyOf(Platform::Key::F6))));
    Assert::IsTrue(opened.frame.Take(Input(KeyOf(Platform::Key::Escape))), L"every other key is the app's");
    Assert::IsTrue(opened.frame.Take(Input(KeyOf(Platform::Key::F6))));
    Assert::IsFalse(opened.frame.Take(Input(KeyOf(Platform::Key::Escape))));
    Assert::IsTrue(opened.Told() == std::vector{ViewEventKind::Focus, ViewEventKind::Key, ViewEventKind::Focus});
  }

  TEST_METHOD(APressThatWasMeantForWhatWasThereBeforeIsNotTheApps)
  {
    Opened opened;
    Assert::IsFalse(opened.frame.Take(Input(PressIn(ScreenLayer::App), OPENED_AT - 1)));
    Assert::IsTrue(opened.Told().empty());
  }

  TEST_METHOD(APressIsLetGoWhereItBegan)
  {
    Opened opened;
    // Begun in the app and let go beside it: the app hears of it, on no item of its own.
    Assert::IsTrue(opened.frame.Take(Input(PressIn(ScreenLayer::App))));
    Assert::IsTrue(opened.frame.Take(Input(ReleaseIn(ScreenLayer::Workspace))));
    const std::vector<ViewCommand> commands = opened.frame.TakeCommands();
    const auto* released = commands.empty() ? nullptr : std::get_if<ViewEvent>(&commands.back());
    Assert::IsTrue(released != nullptr && released->kind == ViewEventKind::Released && released->item == 0);
    // Begun in the workspace: the app hears nothing.
    Assert::IsFalse(opened.frame.Take(Input(PressIn(ScreenLayer::Workspace))));
    static_cast<void>(opened.Told());
    Assert::IsFalse(opened.frame.Take(Input(ReleaseIn(ScreenLayer::App))));
    Assert::IsTrue(opened.Told().empty());
  }

  TEST_METHOD(OnlyWhatTheOpenAppShowsIsShown)
  {
    Opened opened;
    Assert::IsFalse(opened.frame.Picture(3, "Calendar").has_value());
    Assert::IsFalse(opened.frame.OnShown({.app = OTHER, .list = {1}}));
    Assert::IsFalse(opened.frame.Picture(3, "Calendar").has_value());
    Assert::IsTrue(opened.frame.OnShown({.app = APP, .list = {1}}));
    const auto picture = opened.frame.Picture(3, "Calendar");
    Assert::IsTrue(picture && picture->frameItem == 3 && picture->list.size() == 1 && picture->name.size() == 8);
    Assert::IsFalse(opened.frame.OnEnded({.app = OTHER}));
    Assert::IsTrue(opened.frame.OnEnded({.app = APP}));
    Assert::IsFalse(opened.frame.Picture(3, "Calendar").has_value());
    Assert::IsFalse(opened.frame.Take(Input(PressIn(ScreenLayer::App))), L"there is no app to take it");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
