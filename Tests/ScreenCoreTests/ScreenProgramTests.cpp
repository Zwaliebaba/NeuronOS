// Tests/ScreenCoreTests/ScreenProgramTests.cpp
//
// The screen's process on a simulated machine, with the test as the launcher, the runtime and the person (ADR-106).
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "PCode/Outcome.h"
#include "Platform/Input.h"
#include "Platform/InputQueue.h"
#include "Platform/Port.h"
#include "ScreenCore/ScreenProgram.h"
#include "ScreenCore/ShownPicture.h"
#include "Tests/ScreenCoreTests/Pictures.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/SimulatedWindow.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ScreenCoreTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;
using Encoding::InstallationProcess;
using Encoding::ScreenLayer;
using Platform::InputQueue;
using Platform::Key;
using Platform::PointerButton;

constexpr std::uint64_t WAIT_NANOSECONDS = 10'000'000'000;
constexpr std::uint64_t A_SECOND = 1'000'000'000;
constexpr std::string_view INSTALLATION = "home";
constexpr std::uint32_t ANSWER_BYTES_MAX = 4096;
constexpr Ipc::Window RUNTIME_WINDOW{.callCountMax = 64, .callBytesMax = 1u << 20u, .answerBytesMax = 1u << 20u};

struct Fixture
{
  SimulatedPlatform::SeededChoices choices;
  SimulatedPlatform::Simulation simulation{choices};
  SimulatedPlatform::MachineNumber machine{};
  Platform::Port* port = nullptr;
  std::unique_ptr<Ipc::ChannelLink> launcher;
  std::unique_ptr<Ipc::ChannelLink> runtime;
  SimulatedPlatform::ProcessNumber screen{};
  std::vector<Encoding::TakeInput> heard;
  bool isHearing = true;

  explicit Fixture(std::uint64_t _seed = 37, bool _hasDisplay = true,
                   const std::vector<InstallationProcess>& _named = {InstallationProcess::Launcher, InstallationProcess::RuntimeService})
    : choices(_seed)
  {
    simulation.AddProgram("Runtime", {});
    simulation.AddProgram("Screen", [](Platform::Port& _port) { return std::make_unique<ScreenCore::ScreenProgram>(_port); });
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    machine = simulation.AddMachine(addresses);
    simulation.AddInstallation(machine, INSTALLATION);
    port = &simulation.PortOf(simulation.Launch(machine, "Runtime", ""));
    Assert::IsTrue(port->OpenInstallation({reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size()}).has_value());
    const auto toLauncher = port->CreateChannelPair();
    const auto toRuntime = port->CreateChannelPair();
    Assert::IsTrue(toLauncher.has_value() && toRuntime.has_value());
    const std::array channels{toLauncher->second, toRuntime->second};
    const auto start = Encoding::WriteServiceStart(
      {.service = InstallationProcess::Screen, .channels = _named, .ownAddress = std::nullopt, .peerAddress = std::nullopt});
    Assert::IsTrue(start.has_value());
    Platform::ProcessGrants grants{};
    grants.display = _hasDisplay;
    Assert::IsTrue(port->StartProcess({"Screen", channels, *start, grants}).has_value());
    launcher = std::make_unique<Ipc::ChannelLink>(*port, toLauncher->first, RUNTIME_WINDOW);
    runtime = std::make_unique<Ipc::ChannelLink>(*port, toRuntime->first, RUNTIME_WINDOW);
    launcher->SendWaiting();
    runtime->SendWaiting();
    Assert::IsTrue(simulation.RunUntil([&] { return !simulation.Running(machine, "Screen").empty(); }, WAIT_NANOSECONDS));
    screen = simulation.Running(machine, "Screen").front();
  }

  /// Everything that happens in a time, with what the screen says taken and answered while `isHearing`.
  std::vector<Ipc::CallEvent> Run(std::uint64_t _nanoseconds = A_SECOND)
  {
    std::vector<Ipc::CallEvent> others;
    const std::uint64_t until = port->MonotonicNanoseconds() + _nanoseconds;
    while (port->MonotonicNanoseconds() < until)
    {
      launcher->SendWaiting();
      runtime->SendWaiting();
      const Platform::Event event = port->Wait(until);
      static_cast<void>(launcher->Handle(event));
      static_cast<void>(runtime->Handle(event));
      while (isHearing)
      {
        auto call = runtime->Calls().NextEvent();
        if (!call)
          break;
        if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*call))
        {
          const auto said = Encoding::ReadScreenToRuntime(arrived->record);
          Assert::IsTrue(said.has_value());
          heard.push_back(std::get<Encoding::TakeInput>(*said));
          const auto answer =
            Encoding::WriteScreenToRuntimeAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::InputTaken{}});
          Assert::IsTrue(answer.has_value() && runtime->Calls().Answer(arrived->call, *answer).has_value());
        }
        else
        {
          others.push_back(std::move(*call));
        }
      }
    }
    launcher->SendWaiting();
    runtime->SendWaiting();
    return others;
  }

  /// Shows a picture and says what the screen answered.
  Encoding::RuntimeToScreenAnswer Show(const Encoding::ShowPicture& _picture)
  {
    const auto record = Encoding::WriteRuntimeToScreen(_picture);
    Assert::IsTrue(record.has_value());
    auto called = runtime->Calls().Call(*record, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE);
    if (!called)
    {
      Run();
      called = runtime->Calls().Call(*record, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE);
    }
    Assert::IsTrue(called.has_value());
    for (const Ipc::CallEvent& event : Run())
    {
      if (const auto* arrived = std::get_if<Ipc::AnswerArrived>(&event))
      {
        const auto answer = Encoding::ReadRuntimeToScreenAnswer(arrived->record);
        Assert::IsTrue(answer.has_value());
        return *answer;
      }
    }
    Assert::Fail(L"no answer came");
    return {};
  }

  template <typename Fn> void Do(Fn _what)
  {
    auto* window = simulation.WindowOf(screen);
    Assert::IsNotNull(window);
    window->Do(_what);
  }
  void Click(std::int32_t _x, std::int32_t _y)
  {
    Do(
      [&](InputQueue& _queue)
      {
        _queue.PressButton(PointerButton::Primary, _x, _y);
        _queue.ReleaseButton(PointerButton::Primary, _x, _y);
      });
  }

  std::uint32_t PixelAt(std::uint32_t _x, std::uint32_t _y)
  {
    const auto& shown = simulation.WindowOf(screen)->Shown();
    Assert::IsTrue(_x < shown.widthPixels && _y < shown.heightPixels);
    const std::size_t at = (std::size_t{_y} * shown.widthPixels + _x) * 4;
    return shown.pixels[at] | (std::uint32_t{shown.pixels[at + 1]} << 8u) | (std::uint32_t{shown.pixels[at + 2]} << 16u) |
           (std::uint32_t{shown.pixels[at + 3]} << 24u);
  }

  /// What was heard of one kind, in order.
  template <typename Input> std::vector<Encoding::TakeInput> Heard() const
  {
    std::vector<Encoding::TakeInput> of;
    std::ranges::copy_if(heard, std::back_inserter(of), [](const auto& _taken) { return std::holds_alternative<Input>(_taken.input); });
    return of;
  }

  std::optional<std::uint32_t> ExitStatus()
  {
    Assert::IsTrue(simulation.RunUntil([&] { return simulation.ExitStatus(screen).has_value(); }, WAIT_NANOSECONDS), L"it still runs");
    return simulation.ExitStatus(screen);
  }
};

constexpr std::int32_t APPROVE_X = 210;
constexpr std::int32_t APPROVE_Y = ScreenCore::BAND_UNITS + 190;

} // namespace

TEST_CLASS(ScreenProgramTests)
{
public:
  TEST_METHOD(ThePictureOfTheRuntimeIsInTheWindow)
  {
    Fixture fixture;
    fixture.Run();
    Assert::AreEqual(std::string("Neuron OS"), fixture.simulation.WindowOf(fixture.screen)->Title());
    const auto room = fixture.Heard<Encoding::SurfaceChanged>();
    Assert::IsFalse(room.empty());
    const auto& last = std::get<Encoding::SurfaceChanged>(room.back().input);
    Assert::AreEqual(1280u * 64u, last.widthSteps);
    Assert::AreEqual((720u - 34u) * 64u, last.heightSteps);
    Assert::IsTrue(last.isVisible);

    const auto answer = fixture.Show(Picture(1));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done);
    Assert::AreEqual(WORKSPACE_COLOR.value, fixture.PixelAt(300, 300));
    const auto withApp = fixture.Show(PictureWithApp(2, {9, 9}));
    Assert::IsTrue(withApp.results && std::get<Encoding::PictureShown>(*withApp.results).isAppLeftOut);
  }

  TEST_METHOD(APictureThatBreaksARuleChangesNothing)
  {
    Fixture fixture;
    static_cast<void>(fixture.Show(Picture(1)));
    Encoding::ShowPicture broken = Picture(2);
    broken.workspace = {1};
    const auto answer = fixture.Show(broken);
    Assert::IsTrue(answer.outcome == PCode::Outcome::Rejected);
    Assert::AreEqual(static_cast<std::uint32_t>(Encoding::ServiceDetail::PictureRefused), answer.detail);
    Assert::AreEqual(WORKSPACE_COLOR.value, fixture.PixelAt(300, 300));
    Assert::IsTrue(fixture.Show(Picture(3)).outcome == PCode::Outcome::Done);
  }

  TEST_METHOD(WhatThePersonDoesIsToldInOrderWithTheItemItWasDoneTo)
  {
    Fixture fixture;
    static_cast<void>(fixture.Show(PictureWithApp(1, GreedyAppList())));
    fixture.heard.clear();
    fixture.Do([](InputQueue& _queue) { _queue.Focus(true); });
    fixture.Do([](InputQueue& _queue) { _queue.MovePointer(110, ScreenCore::BAND_UNITS + 110); });
    fixture.Do([](InputQueue& _queue) { _queue.MovePointer(111, ScreenCore::BAND_UNITS + 111); });
    fixture.Run();
    fixture.Click(20, 400);
    fixture.Do(
      [](InputQueue& _queue)
      {
        _queue.PressKey(Key::Shift);
        _queue.PressKey(Key::Tab);
        _queue.ReleaseKey(Key::Tab);
        _queue.ReleaseKey(Key::Shift);
        _queue.Type(U'h');
        _queue.Type(U'\u00E9');
        _queue.Type(U'\U0001F600');
      });
    fixture.Do([](InputQueue& _queue) { _queue.TurnWheel(0, 240, 20, 400); });
    fixture.Run();

    Assert::AreEqual(std::size_t{1}, fixture.Heard<Encoding::PointerMoved>().size(), L"a move inside one place was told");
    Assert::IsTrue(std::get<Encoding::PointerMoved>(fixture.Heard<Encoding::PointerMoved>().front().input).place.layer == ScreenLayer::App);
    const auto pressed = fixture.Heard<Encoding::PointerPressed>();
    Assert::AreEqual(std::size_t{1}, pressed.size());
    Assert::AreEqual(std::uint64_t{1}, pressed.front().picture);
    Assert::IsTrue(std::get<Encoding::PointerPressed>(pressed.front().input).place ==
                   Encoding::ScreenPlace{.layer = ScreenLayer::Workspace, .item = WORKSPACE_ITEM, .textOffset = {}});
    Assert::AreEqual(std::size_t{1}, fixture.Heard<Encoding::PointerReleased>().size());
    const auto keys = fixture.Heard<Encoding::KeyPressed>();
    Assert::IsTrue(std::get<Encoding::KeyPressed>(keys.back().input) ==
                   Encoding::KeyPressed{.key = static_cast<std::uint8_t>(Key::Tab), .hasShift = true});
    std::string typed;
    for (const auto& said : fixture.Heard<Encoding::TextTyped>())
    {
      const auto& text = std::get<Encoding::TextTyped>(said.input).text;
      typed.append(text.begin(), text.end());
    }
    Assert::AreEqual(std::string("h\xC3\xA9\xF0\x9F\x98\x80"), typed);
    Assert::AreEqual(std::int32_t{120} * 64, std::get<Encoding::Scrolled>(fixture.Heard<Encoding::Scrolled>().back().input).downSteps);
  }

  TEST_METHOD(AQuestionIsReadableOnceItHasBeenThereForAWhile)
  {
    Fixture fixture;
    static_cast<void>(fixture.Show(Picture(1)));
    fixture.heard.clear();
    const auto record = Encoding::WriteRuntimeToScreen(PictureWithQuestion(2, 5));
    Assert::IsTrue(record && fixture.runtime->Calls().Call(*record, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE).has_value());
    fixture.Run(A_SECOND / 10);
    // The press that was on its way to something else.
    fixture.Click(APPROVE_X, APPROVE_Y);
    fixture.Run();
    fixture.Click(APPROVE_X, APPROVE_Y);
    fixture.Run(A_SECOND / 10);
    const auto pressed = fixture.Heard<Encoding::PointerPressed>();
    Assert::AreEqual(std::size_t{2}, pressed.size());
    Assert::AreEqual(std::uint64_t{2}, pressed[0].picture);
    Assert::IsFalse(pressed[0].isQuestionReadable);
    Assert::IsTrue(pressed[1].isQuestionReadable);
    Assert::IsTrue(std::get<Encoding::PointerPressed>(pressed[1].input).place ==
                   Encoding::ScreenPlace{.layer = ScreenLayer::Request, .item = APPROVE_ITEM, .textOffset = {}});

    // The same question in another picture goes on counting. Another question starts anew, and so does a hidden window.
    const auto readableAfter = [&](const Encoding::ShowPicture& _picture)
    {
      const auto next = Encoding::WriteRuntimeToScreen(_picture);
      Assert::IsTrue(next && fixture.runtime->Calls().Call(*next, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE).has_value());
      fixture.Run(A_SECOND / 10);
      fixture.Click(APPROVE_X, APPROVE_Y);
      fixture.Run(A_SECOND / 10);
      return fixture.Heard<Encoding::PointerPressed>().back().isQuestionReadable;
    };
    Assert::IsTrue(readableAfter(PictureWithQuestion(3, 5)));
    Assert::IsFalse(readableAfter(PictureWithQuestion(4, 6)));
    fixture.Run();
    fixture.Do([](InputQueue& _queue) { _queue.Show(false); });
    fixture.Run(A_SECOND / 10);
    fixture.Do([](InputQueue& _queue) { _queue.Show(true); });
    Assert::IsFalse(readableAfter(PictureWithQuestion(5, 6)));
  }

  TEST_METHOD(AQuestionThatDoesNotFitIsNeverReadable)
  {
    Fixture fixture;
    static_cast<void>(fixture.Show(PictureWithQuestion(1, 1)));
    fixture.Do([](InputQueue& _queue) { _queue.Change(640, 280, 96); });
    fixture.Run(3 * A_SECOND);
    fixture.Click(APPROVE_X, APPROVE_Y);
    fixture.Run();
    Assert::IsFalse(fixture.Heard<Encoding::PointerPressed>().back().isQuestionReadable);
    fixture.Do([](InputQueue& _queue) { _queue.Change(640, 480, 96); });
    fixture.Run(3 * A_SECOND);
    fixture.Click(APPROVE_X, APPROVE_Y);
    fixture.Run();
    Assert::IsTrue(fixture.Heard<Encoding::PointerPressed>().back().isQuestionReadable);
  }

  TEST_METHOD(WhatIsDoneWhileNobodyListensIsLostAloudAndNeverInPart)
  {
    Fixture fixture;
    static_cast<void>(fixture.Show(Picture(1)));
    fixture.isHearing = false;
    fixture.heard.clear();
    for (int press = 0; press < 700; ++press)
    {
      fixture.Click(20, 400);
      if (press % 20 == 0)
        fixture.Run(A_SECOND / 10);
    }
    fixture.isHearing = true;
    fixture.Run(); // which takes what is here already at its end, and then
    fixture.Run();
    Assert::IsFalse(fixture.Heard<Encoding::PressesLost>().empty());
    // Whoever lets go of everything at a loss never takes two presses for one.
    bool isDown = false;
    for (const auto& said : fixture.heard)
    {
      const bool isPress = std::holds_alternative<Encoding::PointerPressed>(said.input);
      Assert::IsFalse(isDown && isPress, L"a release is gone and nothing said so");
      isDown = isPress || (isDown && !std::holds_alternative<Encoding::PointerReleased>(said.input) &&
                           !std::holds_alternative<Encoding::PressesLost>(said.input));
    }
    Assert::IsFalse(isDown);
  }

  TEST_METHOD(ClosingTheWindowEndsItWithAStatusOfItsOwn)
  {
    Fixture fixture;
    static_cast<void>(fixture.Show(Picture(1)));
    fixture.Do([](InputQueue& _queue) { _queue.AskToClose(); });
    Assert::IsTrue(fixture.ExitStatus() == Encoding::STATUS_SCREEN_CLOSED);
  }

  TEST_METHOD(ItEndsWhenItIsAskedToOrCanNotShowAnything)
  {
    {
      Fixture fixture;
      fixture.Run();
      const auto stop = Encoding::WriteServiceCall(Encoding::StopService{});
      Assert::IsTrue(stop && fixture.launcher->Calls().Call(*stop, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE).has_value());
      fixture.launcher->SendWaiting();
      Assert::IsTrue(fixture.ExitStatus() == ScreenCore::EXIT_ASKED);
    }
    {
      Fixture fixture(1, false);
      Assert::IsTrue(fixture.ExitStatus() == ScreenCore::EXIT_NO_WINDOW);
    }
    {
      Fixture fixture(1, true, {InstallationProcess::Launcher, InstallationProcess::Broker});
      Assert::IsTrue(fixture.ExitStatus() == ScreenCore::EXIT_BAD_START);
    }
  }

  TEST_METHOD(TheRuntimeThatSaysSomethingElseEndsIt)
  {
    Fixture fixture;
    fixture.Run();
    const Bytes nonsense{1, 2, 3};
    Assert::IsTrue(fixture.runtime->Calls().Call(nonsense, ANSWER_BYTES_MAX, Ipc::NO_DEADLINE).has_value());
    fixture.runtime->SendWaiting();
    Assert::IsTrue(fixture.ExitStatus() == ScreenCore::EXIT_BROKEN_CONTRACT);
  }
};

} // namespace Neuron::ScreenCoreTests
