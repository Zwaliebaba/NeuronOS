// Tests/PlatformTests/PortTests.cpp
//
// The port this suite is built for, through the platform contract alone (ADR-025): what OpenPort gives a process,
// on the machine the suite runs on. Confinement and other processes are not reachable from inside a test process,
// and are tested by starting real ones.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

constexpr std::uint64_t NANOSECONDS_PER_MILLISECOND = 1'000'000;
// 2026-01-01 00:00 UTC, in nanoseconds since 1970: a wall clock before it is wrong.
constexpr std::int64_t WALL_CLOCK_FLOOR_NANOSECONDS = 1'767'225'600'000'000'000;

std::unique_ptr<Platform::Port> Open()
{
  auto opened = Platform::OpenPort();
  if (!opened)
    Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
  return std::move(*opened);
}

} // namespace

TEST_CLASS(PortTests)
{
public:
  TEST_METHOD(OnePortIsOpenAtATime)
  {
    auto port = Open();
    const auto second = Platform::OpenPort();
    Assert::IsFalse(second.has_value());
    Assert::IsTrue(second.error() == Platform::PortFault::Invalid);
    port.reset();
    port = Open();
  }

  TEST_METHOD(WaitTimesOutAtItsDeadlineAndNotBefore)
  {
    auto port = Open();
    const std::uint64_t deadline = port->MonotonicNanoseconds() + 30 * NANOSECONDS_PER_MILLISECOND;
    const Platform::Event event = port->Wait(deadline);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(event));
    Assert::IsTrue(port->MonotonicNanoseconds() >= deadline);
  }

  TEST_METHOD(ADeadlineAlreadyPassedTimesOutAtOnce)
  {
    auto port = Open();
    const Platform::Event event = port->Wait(0);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(event));
  }

  TEST_METHOD(TheMonotonicClockNeverMovesBack)
  {
    auto port = Open();
    std::uint64_t previous = port->MonotonicNanoseconds();
    for (int reading = 0; reading < 10000; ++reading)
    {
      const std::uint64_t now = port->MonotonicNanoseconds();
      Assert::IsTrue(now >= previous);
      previous = now;
    }
  }

  TEST_METHOD(TheWallClockCountsFrom1970)
  {
    auto port = Open();
    Assert::IsTrue(port->WallClockNanoseconds() > WALL_CLOCK_FLOOR_NANOSECONDS);
  }

  TEST_METHOD(RandomnessFillsEveryByteAndDiffersEachTime)
  {
    auto port = Open();
    std::array<std::uint8_t, 64> first{};
    std::array<std::uint8_t, 64> second{};
    Assert::IsTrue(port->FillRandom(first).has_value());
    Assert::IsTrue(port->FillRandom(second).has_value());
    // 64 zero bytes, or two equal draws, happen by chance once in 2^512 runs.
    Assert::IsFalse(std::ranges::all_of(first, [](std::uint8_t _byte) { return _byte == 0; }));
    Assert::IsFalse(first == second);
    Assert::IsTrue(port->FillRandom({}).has_value());
  }

  TEST_METHOD(ARegionIsZeroAndExactlyTheSizeAskedFor)
  {
    auto port = Open();
    const auto region = port->ReserveRegion(5000);
    Assert::IsTrue(region.has_value());
    const auto bytes = port->RegionBytes(*region);
    Assert::AreEqual<std::size_t>(5000u, bytes.size());
    Assert::IsTrue(std::ranges::all_of(bytes, [](std::uint8_t _byte) { return _byte == 0; }));
    bytes.front() = 1;
    bytes.back() = 2;
    Assert::AreEqual<std::uint32_t>(2u, port->RegionBytes(*region).back());
  }

  TEST_METHOD(AReleasedRegionIsGoneAndItsNumberIsNotGivenAgain)
  {
    auto port = Open();
    const auto first = port->ReserveRegion(4096);
    Assert::IsTrue(first.has_value());
    port->ReleaseRegion(*first);
    Assert::IsTrue(port->RegionBytes(*first).empty());
    port->ReleaseRegion(*first);
    const auto second = port->ReserveRegion(4096);
    Assert::IsTrue(second.has_value());
    Assert::IsTrue(*second != *first);
  }

  TEST_METHOD(AnEmptyRegionIsRefused)
  {
    auto port = Open();
    const auto region = port->ReserveRegion(0);
    Assert::IsFalse(region.has_value());
    Assert::IsTrue(region.error() == Platform::PortFault::Invalid);
  }

  TEST_METHOD(ANumberThePortDidNotGiveNamesNoRegion)
  {
    auto port = Open();
    Assert::IsTrue(port->RegionBytes(Platform::RegionId{12345}).empty());
  }

  TEST_METHOD(AConsoleLineIsWholeTextWithNoControlCharacter)
  {
    auto port = Open();
    const auto written = port->WriteLine("PlatformTests: a line of text, and UTF-8: \xC3\xA9");
    // The suite's process may have no console to write to, which the port answers Closed.
    Assert::IsTrue(written.has_value() || written.error() == Platform::PortFault::Closed);

    for (const std::string_view refused :
         {std::string_view("two\nlines"), std::string_view("a\ttab"), std::string_view("delete \x7F"), std::string_view("cut \xC3")})
    {
      const auto result = port->WriteLine(refused);
      Assert::IsFalse(result.has_value());
      Assert::IsTrue(result.error() == Platform::PortFault::Invalid);
    }
    const std::string tooLong(Platform::CONSOLE_LINE_BYTES_MAX + 1, 'x');
    const auto result = port->WriteLine(tooLong);
    Assert::IsFalse(result.has_value());
    Assert::IsTrue(result.error() == Platform::PortFault::Invalid);
  }

  TEST_METHOD(ARowNotYetWrittenAnswersFailed)
  {
    auto port = Open();
    const auto socket = port->OpenUdp(Platform::UdpAddress{});
    Assert::IsFalse(socket.has_value());
    Assert::IsTrue(socket.error() == Platform::PortFault::Failed);
    Assert::IsTrue(port->StartupBytes().empty());
  }
};

} // namespace Neuron::PlatformTests
