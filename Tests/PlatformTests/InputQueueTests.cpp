// Tests/PlatformTests/InputQueueTests.cpp
//
// What a window has to tell and has not yet told (ADR-122): what becomes one, what is bounded, and what is promised of
// everything held down. The contract's own tests are in WindowContract.h.
#include "pch.h"

#include "Platform/InputQueue.h"
#include "Platform/Port.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <utility>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

constexpr Platform::WindowId WINDOW{7};

Platform::InputQueue Opened()
{
  Platform::InputQueue queue(WINDOW);
  queue.Show(true);
  queue.Focus(true);
  queue.Change(800, 600, 96);
  Assert::IsTrue(std::holds_alternative<Platform::WindowChanged>(queue.Take().value_or(Platform::TimedOut{})));
  Assert::IsTrue(queue.IsEmpty(), L"how it is was said more than once");
  return queue;
}

template <typename E> E Next(Platform::InputQueue& _queue)
{
  const Platform::Event event = _queue.Take().value_or(Platform::TimedOut{});
  Assert::IsTrue(std::holds_alternative<E>(event), L"another event is next");
  return std::get<E>(event);
}

/// Holds a queue to its promises, from what it says alone.
class Listener
{
public:
  void Hear(const Platform::Event& _event)
  {
    if (const auto* key = std::get_if<Platform::KeyChanged>(&_event))
    {
      const bool wasDown = m_keys.contains(key->key);
      Assert::IsTrue(key->isDown ? key->isRepeated == wasDown : wasDown, L"a key came up or repeats that was not down");
      if (key->isDown)
        m_keys.insert(key->key);
      else
        m_keys.erase(key->key);
      Assert::IsTrue(key->modifiers.shift == m_keys.contains(Platform::Key::Shift));
    }
    if (const auto* pointer = std::get_if<Platform::PointerChanged>(&_event))
    {
      if (pointer->action == Platform::PointerAction::Pressed)
        Assert::IsTrue(m_buttons.insert(pointer->button).second, L"a button went down twice");
      if (pointer->action == Platform::PointerAction::Released)
        Assert::IsTrue(m_buttons.erase(pointer->button) == 1, L"a button came up that was not down");
    }
    if (const auto* changed = std::get_if<Platform::WindowChanged>(&_event))
      m_state = *changed;
    if (std::holds_alternative<Platform::InputLost>(_event))
    {
      m_keys.clear();
      m_buttons.clear();
    }
  }

  [[nodiscard]] bool IsAnyKeyHeld() const
  {
    return !m_keys.empty();
  }
  [[nodiscard]] const Platform::WindowChanged& State() const
  {
    return m_state;
  }

private:
  std::set<Platform::Key> m_keys;
  std::set<Platform::PointerButton> m_buttons;
  Platform::WindowChanged m_state{};
};

} // namespace

TEST_CLASS(InputQueueTests)
{
public:
  TEST_METHOD(NothingIsSaidBeforeTheWindowHasASize)
  {
    Platform::InputQueue queue(WINDOW);
    queue.Show(true);
    queue.Focus(true);
    queue.PressKey(Platform::Key::A);
    queue.Type(U'a');
    queue.MovePointer(1, 1);
    queue.PressButton(Platform::PointerButton::Primary, 1, 1);
    queue.ReleaseButton(Platform::PointerButton::Primary, 1, 1);
    queue.TurnWheel(0, 120, 1, 1);
    queue.LeavePointer();
    Assert::IsTrue(queue.IsEmpty());
    queue.Change(10, 20, 144);
    const auto state = Next<Platform::WindowChanged>(queue);
    Assert::IsTrue(state.window == WINDOW && state.widthPixels == 10 && state.heightPixels == 20 && state.dotsPerInch == 144);
    Assert::IsTrue(state.isVisible && state.hasFocus);
    queue.ReleaseKey(Platform::Key::A);
    Assert::IsTrue(queue.IsEmpty(), L"a key came up whose press was dropped");
  }

  TEST_METHOD(ASizeIsCutToWhatAFrameMayHave)
  {
    constexpr std::uint32_t MOST = std::numeric_limits<std::uint32_t>::max();
    for (const auto& [width, height] : {std::pair{MOST, MOST}, {MOST, 1u}, {1u, MOST}, {0u, MOST}, {8192u, 8192u}, {7680u, 4320u}})
    {
      Platform::InputQueue queue(WINDOW);
      queue.Change(width, height, 96);
      const auto state = Next<Platform::WindowChanged>(queue);
      Assert::IsTrue(state.widthPixels <= Platform::WINDOW_SIDE_PIXELS_MAX && state.heightPixels <= Platform::WINDOW_SIDE_PIXELS_MAX);
      Assert::IsTrue(std::uint64_t{state.widthPixels} * state.heightPixels <= Platform::WINDOW_PIXELS_MAX);
      if (width == 7680)
        Assert::IsTrue(state.widthPixels == width && state.heightPixels == height, L"a display of 8K is within the bounds");
    }
  }

  TEST_METHOD(WhatNobodyTookYetBecomesOne)
  {
    Platform::InputQueue queue = Opened();
    for (std::int32_t step = 1; step <= 1000; ++step)
      queue.MovePointer(step, -step);
    queue.TurnWheel(0, 120, 5, 5);
    queue.TurnWheel(-30, 120, 5, 5);
    queue.TurnWheel(0, std::numeric_limits<std::int32_t>::max(), 5, 5);
    for (std::uint32_t width = 1; width <= 1000; ++width)
      queue.Change(width, 10, 96);
    queue.MovePointer(0, 0);

    const auto moved = Next<Platform::PointerChanged>(queue);
    Assert::IsTrue(moved.x == 1000 && moved.y == -1000);
    const auto turned = Next<Platform::WheelTurned>(queue);
    Assert::IsTrue(turned.right == -30 && turned.down == std::numeric_limits<std::int32_t>::max());
    Assert::AreEqual(1000u, Next<Platform::WindowChanged>(queue).widthPixels);
    Assert::IsTrue(Next<Platform::PointerChanged>(queue).x == 0, L"a movement went before what it came after");
    Assert::IsTrue(queue.IsEmpty());
  }

  /// A click is where the pointer was, not where it went after.
  TEST_METHOD(AMovementIsNotMovedPastAClick)
  {
    Platform::InputQueue queue = Opened();
    queue.MovePointer(1, 1);
    queue.PressButton(Platform::PointerButton::Primary, 1, 1);
    queue.MovePointer(9, 9);
    Assert::IsTrue(Next<Platform::PointerChanged>(queue).x == 1);
    Assert::IsTrue(Next<Platform::PointerChanged>(queue).action == Platform::PointerAction::Pressed);
    Assert::IsTrue(Next<Platform::PointerChanged>(queue).x == 9);
  }

  TEST_METHOD(NothingFollowsAFailure)
  {
    Platform::InputQueue queue = Opened();
    queue.PressKey(Platform::Key::A);
    queue.Fail(Platform::PortFault::Failed);
    queue.Fail(Platform::PortFault::Exhausted);
    queue.AskToClose();
    queue.FinishFrame();
    queue.ReleaseKey(Platform::Key::A);
    queue.Change(1, 1, 96);
    Assert::IsTrue(Next<Platform::WindowFailed>(queue).fault == Platform::PortFault::Failed);
    Assert::IsTrue(queue.IsEmpty() && !queue.Take().has_value());
  }

  /// Anything a platform could say, in any order, and a process that takes it now and then.
  TEST_METHOD(WhatIsSaidAlwaysAddsUp)
  {
    constexpr std::uint32_t RUN_COUNT = 200;
    constexpr std::uint32_t STEP_COUNT = 3000;
    constexpr std::array KEYS = {Platform::Key::Shift, Platform::Key::A, Platform::Key::Alternate};
    for (std::uint32_t run = 0; run < RUN_COUNT; ++run)
    {
      std::mt19937 random(run);
      const auto choose = [&](std::uint32_t _count) { return static_cast<std::uint32_t>(random() % _count); };
      Platform::InputQueue queue = Opened();
      Listener listener;
      Platform::WindowChanged now{
        .window = WINDOW, .widthPixels = 800, .heightPixels = 600, .dotsPerInch = 96, .isVisible = true, .hasFocus = true};
      const std::uint32_t takeOneIn = 1 + choose(12);
      const auto takeAll = [&]
      {
        std::size_t count = 0;
        while (const auto event = queue.Take())
        {
          listener.Hear(*event);
          ++count;
        }
        // The frame and the closing are said besides what is counted.
        Assert::IsTrue(count <= Platform::WINDOW_INPUT_COUNT_MAX + 2);
      };
      for (std::uint32_t step = 0; step < STEP_COUNT; ++step)
      {
        const auto button = static_cast<Platform::PointerButton>(choose(4));
        const auto place = static_cast<std::int32_t>(choose(50)) - 10;
        switch (choose(13))
        {
        case 0:
          queue.PressKey(KEYS[choose(static_cast<std::uint32_t>(KEYS.size()))]);
          break;
        case 1:
          queue.ReleaseKey(KEYS[choose(static_cast<std::uint32_t>(KEYS.size()))]);
          break;
        case 2:
          queue.PressButton(button, place, place);
          break;
        case 3:
          queue.ReleaseButton(button, place, place);
          break;
        case 4:
          queue.MovePointer(place, place);
          break;
        case 5:
          queue.LeavePointer();
          break;
        case 6:
          queue.TurnWheel(0, place, place, place);
          break;
        case 7:
          queue.Type(choose(0x120000));
          break;
        case 8:
          now.widthPixels = choose(100);
          queue.Change(now.widthPixels, now.heightPixels, now.dotsPerInch);
          break;
        case 9:
          if (choose(10) == 0)
          {
            now.hasFocus = !now.hasFocus;
            queue.Focus(now.hasFocus);
          }
          break;
        case 10:
          queue.FinishFrame();
          break;
        case 11:
          if (choose(20) == 0)
            queue.LoseHeld();
          break;
        default:
          if (choose(takeOneIn * 20) == 0)
            takeAll();
          else if (const auto event = queue.Take())
            listener.Hear(*event);
          break;
        }
      }
      queue.Change(now.widthPixels + 1, now.heightPixels, now.dotsPerInch);
      takeAll();
      Assert::IsTrue(listener.State().widthPixels == now.widthPixels + 1 && listener.State().hasFocus == now.hasFocus,
                     L"the last said of the window is not how it is");
      Assert::IsTrue(now.hasFocus || !listener.IsAnyKeyHeld(), L"a key is held without the focus");
      Assert::IsTrue(queue.IsEmpty());
    }
  }
};

} // namespace Neuron::PlatformTests
