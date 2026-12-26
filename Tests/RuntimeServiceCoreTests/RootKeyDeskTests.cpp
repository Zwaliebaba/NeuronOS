// Tests/RuntimeServiceCoreTests/RootKeyDeskTests.cpp: what is said and done with what a security key answers (ADR-107).
#include "pch.h"
#include "CppUnitTest.h"

#include "RuntimeServiceCore/RootKeyDesk.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using RuntimeServiceCore::RootKeyDesk;
using RuntimeServiceCore::RootKeyProgress;
using Views::RootKeyStage;

/// A security key that answers what the test says.
class SaidKeys final : public RuntimeServiceCore::RootKeys
{
public:
  [[nodiscard]] std::vector<Crypto::Hash256> Keys() const noexcept override
  {
    return {};
  }
  [[nodiscard]] bool IsStandIn() const noexcept override
  {
    return false;
  }
  void Make(bool _isUnsureAllowed, OnMade _onProgress) noexcept override
  {
    isUnsureAllowed = _isUnsureAllowed;
    onMade = std::move(_onProgress);
  }
  void Sign(const Crypto::Hash256& /*rootKey*/, RuntimeServiceCore::SignedKind /*kind*/, std::span<const std::uint8_t> /*record*/,
            OnSigned _onProgress) noexcept override
  {
    onSigned = std::move(_onProgress);
  }
  void GoOn() noexcept override {}
  void GiveUp() noexcept override {}
  [[nodiscard]] std::optional<RuntimeServiceCore::LockSecret> SecretOfLock(const Crypto::Hash256& /*rootKey*/,
                                                                           const Crypto::Hash256& /*salt*/) noexcept override
  {
    return std::nullopt;
  }
  [[nodiscard]] std::optional<RuntimeServiceCore::LockSecret> SecretForNewLock(const Crypto::Hash256& /*rootKey*/) noexcept override
  {
    return std::nullopt;
  }

  bool isUnsureAllowed = false;
  OnMade onMade;
  OnSigned onSigned;
};

struct Bench
{
  SaidKeys keys;
  std::string said;
  RootKeyDesk desk{{.onChanged = [] {}, .say = [this](std::string _words, bool /*isBad*/) { said = std::move(_words); }}, &keys};
};

constexpr std::string_view ENTRY = "you can delete it there";

} // namespace

TEST_CLASS(RootKeyDeskTests)
{
public:
  TEST_METHOD(EachEndHasWordsOfItsOwn)
  {
    std::vector<std::string> all;
    for (const RootKeyStage stage :
         {RootKeyStage::NotAnswered, RootKeyStage::AlreadyYours, RootKeyStage::NotUsable, RootKeyStage::NotPossible, RootKeyStage::TooSoon,
          RootKeyStage::KeyFull, RootKeyStage::CannotTell, RootKeyStage::NotPrepared, RootKeyStage::OtherKey})
    {
      Bench bench;
      bench.desk.Make(false, [](const Encoding::KeyGroup&) { Assert::Fail(L"nothing was made"); });
      bench.keys.onMade({.stage = stage}, nullptr);
      Assert::IsTrue(!bench.said.empty() && !std::ranges::contains(all, bench.said) && !bench.said.contains(ENTRY));
      Assert::IsFalse(bench.desk.Shown().has_value());
      Assert::AreEqual(stage == RootKeyStage::CannotTell, bench.desk.IsUnsure());
      all.push_back(bench.said);
    }
  }

  TEST_METHOD(OnlyWhoSaysSoMakesAKeyThatMayBeOnTheSameSecurityKey)
  {
    Bench bench;
    bench.desk.Make(false, [](const Encoding::KeyGroup&) {});
    Assert::IsFalse(bench.keys.isUnsureAllowed);
    bench.keys.onMade({.stage = RootKeyStage::CannotTell}, nullptr);
    Assert::IsTrue(bench.desk.IsUnsure());
    int madeCount = 0;
    bench.desk.Make(true, [&madeCount](const Encoding::KeyGroup&) { ++madeCount; });
    Assert::IsTrue(bench.keys.isUnsureAllowed && !bench.desk.IsUnsure());
    const Encoding::KeyGroup made{};
    bench.keys.onMade({.stage = RootKeyStage::Done}, &made);
    Assert::AreEqual(1, madeCount);
  }

  TEST_METHOD(TheKeyToPutInIsNamedAndAnEntryThatMayBeLeftIsSaid)
  {
    const Crypto::Hash256 known{1};
    Bench bench;
    bench.desk.Make(false, [](const Encoding::KeyGroup&) {});
    bench.keys.onMade({.stage = RootKeyStage::SwapKeys, .rootKey = known}, nullptr);
    Assert::IsTrue(bench.desk.Shown() == Views::ShownKeyStep{.rootKey = known, .isMaking = true, .stage = RootKeyStage::SwapKeys});
    bench.keys.onMade({.stage = RootKeyStage::Touch, .rootKey = std::nullopt, .mayLeaveEntry = true}, nullptr);
    Assert::IsTrue(bench.desk.Shown() == Views::ShownKeyStep{.rootKey = std::nullopt, .isMaking = true});
    bench.desk.GiveUp();
    Assert::IsTrue(bench.said.contains(ENTRY), L"what is given up may leave an entry too");
    bench.desk.Make(false, [](const Encoding::KeyGroup&) {});
    bench.desk.GiveUp();
    Assert::IsFalse(bench.said.contains(ENTRY), L"that was the time before");
  }

  TEST_METHOD(WhatIsNotPreparedAnyMoreIsPreparedAnewUnlessItWasGivenUp)
  {
    Bench bench;
    int againCount = 0;
    const auto sign = [&]
    { bench.desk.Sign({}, {}, [](const std::vector<std::uint8_t>&) { Assert::Fail(L"nothing was signed"); }, [&] { ++againCount; }); };
    sign();
    bench.keys.onSigned({.stage = RootKeyStage::NotPrepared}, nullptr);
    Assert::AreEqual(1, againCount);
    bench.keys.onSigned({.stage = RootKeyStage::NotPrepared}, nullptr);
    Assert::AreEqual(1, againCount, L"it had ended");
    sign();
    bench.desk.GiveUp();
    bench.keys.onSigned({.stage = RootKeyStage::NotPrepared}, nullptr);
    Assert::AreEqual(1, againCount, L"it was given up");
    sign();
    bench.keys.onSigned({.stage = RootKeyStage::NotAnswered}, nullptr);
    Assert::AreEqual(1, againCount);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
