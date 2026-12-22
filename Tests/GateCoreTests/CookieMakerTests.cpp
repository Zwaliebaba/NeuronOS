// Tests/GateCoreTests/CookieMakerTests.cpp
//
// What a cookie is bound to, and how long it holds.
#include "pch.h"
#include "GateCore/CookieMaker.h"
#include "Tests/GateCoreTests/GateSamples.h"

#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::GateCoreTests
{
namespace
{

constexpr std::uint64_t PERIOD = GateCore::COOKIE_PERIOD_NANOSECONDS;

} // namespace

TEST_CLASS(CookieMakerTests)
{
public:
  TEST_METHOD(HoldsForWhomItWasMadeAndForNobodyElse)
  {
    const GateCore::CookieMaker maker(SecretOf(7));
    const auto cookie = maker.Make(AddressOf(1), 5, 0);
    Assert::IsTrue(maker.Holds(cookie, AddressOf(1), 5, 0));
    Assert::IsFalse(maker.Holds(cookie, AddressOf(2), 5, 0), L"another address");
    Assert::IsFalse(maker.Holds(cookie, AddressOf(1, 4001), 5, 0), L"another port number");
    Assert::IsFalse(maker.Holds(cookie, AddressOf(1), 6, 0), L"another connection");
    Assert::IsFalse(GateCore::CookieMaker(SecretOf(8)).Holds(cookie, AddressOf(1), 5, 0), L"another gate");
  }

  TEST_METHOD(EveryBitCounts)
  {
    const GateCore::CookieMaker maker(SecretOf(7));
    const auto cookie = maker.Make(AddressOf(1), 5, 0);
    for (std::size_t bit = 0; bit < cookie.size() * 8; ++bit)
    {
      auto changed = cookie;
      changed[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
      Assert::IsFalse(maker.Holds(changed, AddressOf(1), 5, 0));
    }
  }

  TEST_METHOD(HoldsIntoTheNextPeriodAndNoLonger)
  {
    const GateCore::CookieMaker maker(SecretOf(7));
    const auto early = maker.Make(AddressOf(1), 5, 10 * PERIOD);
    const auto late = maker.Make(AddressOf(1), 5, 11 * PERIOD - 1);
    Assert::IsTrue(early == late, L"one period has one cookie");
    Assert::IsTrue(maker.Holds(late, AddressOf(1), 5, 12 * PERIOD - 1));
    Assert::IsFalse(maker.Holds(late, AddressOf(1), 5, 12 * PERIOD));
    Assert::IsFalse(maker.Holds(early, AddressOf(1), 5, 10 * PERIOD - 1), L"a cookie of a later time");
  }
};

} // namespace Neuron::GateCoreTests
