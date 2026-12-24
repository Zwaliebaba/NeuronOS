// Tests/SimulatedPlatformTests/WindowTests.cpp
//
// The simulated window. What every port does alike is in Tests/PlatformTests/WindowContract.h.
#include "pch.h"

#include "Tests/PlatformTests/WindowContract.h"
#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <cstddef>
#include <cstdint>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

namespace Contract = PlatformTests::WindowContract;

/// A simulated machine and the person at it, for WindowContract.h.
class SimulatedWorld
{
public:
  explicit SimulatedWorld(std::uint64_t _seed)
    : m_driven(_seed)
  {
  }

  [[nodiscard]] Platform::Port& Port()
  {
    return m_driven.Launcher();
  }

  void Resize(std::uint32_t _width, std::uint32_t _height)
  {
    m_size = {_width, _height};
    Do([&](Platform::InputQueue& _queue) { _queue.Change(_width, _height, 96); });
  }
  [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> Size() const
  {
    return m_size;
  }
  void Focus(bool _has)
  {
    Do([_has](Platform::InputQueue& _queue) { _queue.Focus(_has); });
  }
  void Press(Platform::Key _key)
  {
    Do([_key](Platform::InputQueue& _queue) { _queue.PressKey(_key); });
  }
  void Release(Platform::Key _key)
  {
    Do([_key](Platform::InputQueue& _queue) { _queue.ReleaseKey(_key); });
  }
  void Type(char32_t _character)
  {
    Do([_character](Platform::InputQueue& _queue) { _queue.Type(_character); });
  }
  void Move(std::int32_t _x, std::int32_t _y)
  {
    Do([&](Platform::InputQueue& _queue) { _queue.MovePointer(_x, _y); });
  }
  void Press(Platform::PointerButton _button, std::int32_t _x, std::int32_t _y)
  {
    Do([&](Platform::InputQueue& _queue) { _queue.PressButton(_button, _x, _y); });
  }
  void Release(Platform::PointerButton _button, std::int32_t _x, std::int32_t _y)
  {
    Do([&](Platform::InputQueue& _queue) { _queue.ReleaseButton(_button, _x, _y); });
  }
  void Turn(std::int32_t _down, std::int32_t _x, std::int32_t _y)
  {
    Do([&](Platform::InputQueue& _queue) { _queue.TurnWheel(0, _down, _x, _y); });
  }
  void AskToClose()
  {
    Do([](Platform::InputQueue& _queue) { _queue.AskToClose(); });
  }

  [[nodiscard]] std::uint32_t Pixel(std::int32_t _x, std::int32_t _y)
  {
    const Platform::KeptFrame& shown = Window().Shown();
    const auto x = static_cast<std::uint32_t>(_x);
    const auto y = static_cast<std::uint32_t>(_y);
    if (x >= shown.widthPixels || y >= shown.heightPixels)
      return Contract::BLACK;
    const std::size_t at = ((std::size_t{y} * shown.widthPixels) + x) * Platform::PIXEL_BYTES;
    return shown.pixels[at] | (std::uint32_t{shown.pixels[at + 1]} << 8u) | (std::uint32_t{shown.pixels[at + 2]} << 16u);
  }

private:
  [[nodiscard]] SimulatedPlatform::SimulatedWindow& Window()
  {
    auto* const window = m_driven.Simulation().WindowOf(m_driven.LauncherNumber());
    Assert::IsNotNull(window);
    return *window;
  }
  template <typename Fn> void Do(Fn _what)
  {
    Window().Do(_what);
  }

  HandDriven m_driven;
  std::pair<std::uint32_t, std::uint32_t> m_size{SimulatedPlatform::WindowSettings{}.widthPixels,
                                                 SimulatedPlatform::WindowSettings{}.heightPixels};
};

/// Runs a part of the contract in many simulated worlds, each of which orders things in its own way.
template <typename Fn> void InManyWorlds(Fn _part)
{
  constexpr std::uint64_t WORLD_COUNT = 20;
  for (std::uint64_t seed = 0; seed < WORLD_COUNT; ++seed)
  {
    SimulatedWorld world(seed);
    _part(world);
  }
}

} // namespace

TEST_CLASS(SimulatedWindowTests)
{
public:
  TEST_METHOD(AWindowIsOpenedOnceAndClosed)
  {
    InManyWorlds([](auto& _world) { Contract::AWindowIsOpenedOnceAndClosed(_world); });
  }
  TEST_METHOD(AWindowSaysItsSize)
  {
    InManyWorlds([](auto& _world) { Contract::AWindowSaysItsSize(_world); });
  }
  TEST_METHOD(ClosingIsAskedAndNotDone)
  {
    InManyWorlds([](auto& _world) { Contract::ClosingIsAskedAndNotDone(_world); });
  }
  TEST_METHOD(OnlyThePartThatChangedIsRead)
  {
    InManyWorlds([](auto& _world) { Contract::OnlyThePartThatChangedIsRead(_world); });
  }
  TEST_METHOD(AFrameThatIsNoneIsRefused)
  {
    InManyWorlds([](auto& _world) { Contract::AFrameThatIsNoneIsRefused(_world); });
  }
  TEST_METHOD(KeysAndTextAreSaidApart)
  {
    InManyWorlds([](auto& _world) { Contract::KeysAndTextAreSaidApart(_world); });
  }
  TEST_METHOD(ThePointerIsFollowedWhileAButtonIsHeld)
  {
    InManyWorlds([](auto& _world) { Contract::ThePointerIsFollowedWhileAButtonIsHeld(_world); });
  }
  TEST_METHOD(WhatIsHeldIsLostWithTheFocus)
  {
    InManyWorlds([](auto& _world) { Contract::WhatIsHeldIsLostWithTheFocus(_world); });
  }
  TEST_METHOD(WhatIsNotTakenIsBounded)
  {
    InManyWorlds([](auto& _world) { Contract::WhatIsNotTakenIsBounded(_world); });
  }

  TEST_METHOD(OnlyAProcessGrantedTheDisplayOpensAWindow)
  {
    HandDriven driven;
    const auto without = driven.Start({}, {.network = true, .storage = true, .receivesChannels = true});
    ExpectFault(without.port.OpenWindow("Mine"), Platform::PortFault::Denied);
    const auto with = driven.Start({}, {.display = true});
    Assert::IsTrue(with.port.OpenWindow("Mine").has_value());
    Next<Platform::WindowChanged>(with.port);
  }

  /// A process that ends takes its window with it, and what was on its way to it reaches nobody.
  TEST_METHOD(AWindowEndsWithItsProcess)
  {
    HandDriven driven;
    Assert::IsTrue(driven.Launcher().OpenWindow("Mine").has_value());
    driven.Simulation().Crash(driven.LauncherNumber());
    Assert::IsNull(driven.Simulation().WindowOf(driven.LauncherNumber()));
    driven.Simulation().RunFor(SECOND_NANOSECONDS);
  }
};

} // namespace Neuron::SimulatedPlatformTests
