// Tests/SimulatedPlatformTests/PortTests.cpp
//
// The rows that need no second process: waiting, the clocks, randomness, memory and the console.
#include "pch.h"

#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include "Tools/SimulatedPlatform/SimulatedClock.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

TEST_CLASS(PortTests)
{
public:
  TEST_METHOD(WaitTimesOutAtItsDeadlineAndNotBefore)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    for (const std::int32_t error : {0, 123'456, -123'456})
    {
      driven.Simulation().SetClockRateError(driven.Machine(), error);
      const std::uint64_t deadline = port.MonotonicNanoseconds() + 30'000'001;
      Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(port.Wait(deadline)));
      Assert::IsTrue(port.MonotonicNanoseconds() >= deadline && port.MonotonicNanoseconds() <= deadline + 1);
    }
  }

  TEST_METHOD(ADeadlineAlreadyPassedStillGivesWhatIsWaiting)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(port.Wait(0)));
    driven.Simulation().AskToStop(driven.LauncherNumber());
    Assert::IsTrue(std::holds_alternative<Platform::StopAsked>(port.Wait(0)));
  }

  TEST_METHOD(AWaitThatNothingEndsIsReported)
  {
    HandDriven driven;
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(driven.Launcher().Wait(Platform::WAIT_FOREVER)));
  }

  TEST_METHOD(TwoProcessesDoNotShareAMonotonicClock)
  {
    HandDriven driven;
    Platform::Port& other = driven.Simulation().PortOf(driven.OpenLauncher());
    Assert::IsTrue(driven.Launcher().MonotonicNanoseconds() != other.MonotonicNanoseconds());
    Assert::AreEqual<std::int64_t>(driven.Launcher().WallClockNanoseconds(), other.WallClockNanoseconds());
  }

  TEST_METHOD(AClockIsNeverEarlyAndNeverMovesBack)
  {
    SimulatedPlatform::SeededNumbers numbers(3);
    SimulatedPlatform::SimulatedClock clock(0);
    std::uint64_t now = 0;
    std::uint64_t counted = 0;
    for (int change = 0; change < 2000; ++change)
    {
      clock.SetRateError(now, static_cast<std::int32_t>(numbers.Next() % 1'000'001) - 500'000);
      Assert::AreEqual<std::uint64_t>(counted, clock.CountedNanoseconds(now));
      const std::uint64_t deadline = counted + 1 + (numbers.Next() % (std::uint64_t{1} << (numbers.Next() % 50)));
      now = clock.TrueNanoseconds(deadline);
      counted = clock.CountedNanoseconds(now);
      Assert::IsTrue(counted >= deadline && clock.CountedNanoseconds(now - 1) < deadline);
    }
  }

  TEST_METHOD(AWallClockIsWhatItIsSetToAndTheMonotonicClockIsNot)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const std::uint64_t before = port.MonotonicNanoseconds();
    driven.Simulation().SetWallClock(driven.Machine(), 5);
    Assert::AreEqual<std::int64_t>(5, port.WallClockNanoseconds());
    Assert::AreEqual<std::uint64_t>(before, port.MonotonicNanoseconds());
    driven.Simulation().SetClockRateError(driven.Machine(), 100'000);
    driven.Simulation().RunFor(SECOND_NANOSECONDS);
    Assert::AreEqual<std::int64_t>(5 + 1'100'000'000, port.WallClockNanoseconds());
    Assert::AreEqual<std::uint64_t>(before + 1'100'000'000, port.MonotonicNanoseconds());
  }

  TEST_METHOD(RandomnessDiffersEachTimeAndIsTheSameForTheSameSeed)
  {
    std::array<std::array<std::uint8_t, 64>, 4> drawn{};
    for (const std::size_t run : {0u, 1u})
    {
      HandDriven driven;
      Assert::IsTrue(driven.Launcher().FillRandom(drawn[run * 2]).has_value());
      Assert::IsTrue(driven.Launcher().FillRandom(drawn[(run * 2) + 1]).has_value());
    }
    Assert::IsFalse(drawn[0] == drawn[1]);
    Assert::IsTrue(drawn[0] == drawn[2] && drawn[1] == drawn[3]);
  }

  TEST_METHOD(ARegionIsZeroAndExactlyTheSizeAskedForUntilItIsReleased)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto first = port.ReserveRegion(5000);
    Assert::IsTrue(first.has_value());
    const auto bytes = port.RegionBytes(*first);
    Assert::AreEqual<std::size_t>(5000, bytes.size());
    Assert::IsTrue(std::ranges::all_of(bytes, [](std::uint8_t _byte) { return _byte == 0; }));
    port.ReleaseRegion(*first);
    port.ReleaseRegion(*first);
    Assert::IsTrue(port.RegionBytes(*first).empty());
    const auto second = port.ReserveRegion(5000);
    Assert::IsTrue(second.has_value() && *second != *first);
    ExpectFault(port.ReserveRegion(0), Platform::PortFault::Invalid);
    ExpectFault(port.ReserveRegion(std::uint64_t{1} << 40u), Platform::PortFault::Exhausted);
  }

  TEST_METHOD(AConsoleLineIsWholeTextWithNoControlCharacter)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    for (const std::string_view taken :
         {std::string_view(""), std::string_view("a line, and UTF-8: \xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"),
          std::string_view("\xED\x9F\xBF\xEE\x80\x80\xF4\x8F\xBF\xBF")})
      Assert::IsTrue(port.WriteLine(taken).has_value());
    for (const std::string_view refused :
         {std::string_view("two\nlines"), std::string_view("a\ttab"), std::string_view("delete \x7F"), std::string_view("cut \xC3"),
          std::string_view("overlong \xC0\x80"), std::string_view("overlong \xE0\x80\x80"), std::string_view("surrogate \xED\xA0\x80"),
          std::string_view("too far \xF4\x90\x80\x80"), std::string_view("alone \x80"), std::string_view("cut \xE2\x82")})
      ExpectFault(port.WriteLine(refused), Platform::PortFault::Invalid);
    ExpectFault(port.WriteLine(std::string(Platform::CONSOLE_LINE_BYTES_MAX + 1, 'x')), Platform::PortFault::Invalid);
    ExpectQuiet(port);
    Assert::AreEqual<std::size_t>(3, driven.Simulation().ConsoleLines().size());
  }

  TEST_METHOD(AStalledConsoleFillsUpAndSaysWhenItHasRoom)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    driven.Simulation().SetConsole(driven.Machine(), SimulatedPlatform::ConsoleState::Stalled);
    const std::string line(Platform::CONSOLE_LINE_BYTES_MAX, 'x');
    std::size_t written = 0;
    while (port.WriteLine(line).has_value())
      ++written;
    ExpectFault(port.WriteLine(line), Platform::PortFault::Full);
    ExpectQuiet(port);
    driven.Simulation().SetConsole(driven.Machine(), SimulatedPlatform::ConsoleState::Working);
    static_cast<void>(Next<Platform::ConsoleWritable>(port));
    Assert::IsTrue(port.WriteLine(line).has_value());
    ExpectQuiet(port);
    Assert::AreEqual<std::size_t>(written + 1, driven.Simulation().ConsoleLines().size());
    driven.Simulation().SetConsole(driven.Machine(), SimulatedPlatform::ConsoleState::Gone);
    ExpectFault(port.WriteLine("x"), Platform::PortFault::Closed);
  }
};

} // namespace Neuron::SimulatedPlatformTests
