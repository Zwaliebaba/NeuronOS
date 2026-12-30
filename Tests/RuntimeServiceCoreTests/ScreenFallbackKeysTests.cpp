// Tests/RuntimeServiceCoreTests/ScreenFallbackKeysTests.cpp: what the runtime asks of the screen for the fallback key, and
// what it makes of what the screen says (ADR-158).
#include "pch.h"
#include "CppUnitTest.h"

#include "Encoding/RuntimeScreenCalls.h"
#include "RuntimeServiceCore/ScreenFallbackKeys.h"

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using RuntimeServiceCore::ScreenFallbackKeys;

constexpr Crypto::Hash256 COMMITMENT{3};
constexpr Crypto::Hash256 NEXT{4};
constexpr Crypto::Hash256 NAME{5};

/// A screen that hears when the test says so.
struct Bench
{
  std::vector<std::pair<Encoding::RuntimeToScreen, ScreenFallbackKeys::OnHeard>> asked;
  std::uint32_t typedCount = 0;
  ScreenFallbackKeys keys{[this](const Encoding::RuntimeToScreen& _request, ScreenFallbackKeys::OnHeard _onHeard)
                          { asked.emplace_back(_request, std::move(_onHeard)); }, [this] { ++typedCount; }};
  std::uint32_t openedCount = 0;
  std::optional<Encoding::KeyGroup> opened;
  std::uint32_t nextCount = 0;
  std::optional<Crypto::Hash256> next;
  std::uint32_t signedCount = 0;
  std::optional<std::vector<std::uint8_t>> signedBy;

  void Open()
  {
    keys.Open({&COMMITMENT, 1},
              [this](const Encoding::KeyGroup* _group)
              {
                ++openedCount;
                opened = _group != nullptr ? std::optional(*_group) : std::nullopt;
              });
  }
  void MakeNext()
  {
    keys.MakeNext(
      [this](const Crypto::Hash256* _commitment)
      {
        ++nextCount;
        next = _commitment != nullptr ? std::optional(*_commitment) : std::nullopt;
      });
  }
  void Sign()
  {
    keys.Sign(NAME,
              [this](const std::vector<std::uint8_t>* _record)
              {
                ++signedCount;
                signedBy = _record != nullptr ? std::optional(*_record) : std::nullopt;
              });
  }
  template <typename T> [[nodiscard]] const T& Last() const
  {
    Assert::IsFalse(asked.empty(), L"nothing was asked");
    const T* const request = std::get_if<T>(&asked.back().first);
    Assert::IsNotNull(request, L"something else was asked");
    return *request;
  }
  void SayOpened()
  {
    keys.OnSaid(Encoding::FallbackKeyOpened{.algorithm = 3, .publicKey = {1, 2, 3}});
  }
};

} // namespace

TEST_CLASS(ScreenFallbackKeysTests)
{
public:
  TEST_METHOD(ItIsNoStandIn)
  {
    Bench bench;
    Assert::IsFalse(bench.keys.IsStandIn());
  }

  TEST_METHOD(AKeyThatWasTypedSaysThatSomebodyIsHereAndNothingElseOfASittingDoes)
  {
    // The idle lock goes by it (ADR-144). An open window alone says nothing: nobody may be at it.
    Bench bench;
    bench.SayOpened();
    Assert::AreEqual(0u, bench.typedCount, L"a key that nobody asked for counted as somebody's typing");
    bench.Open();
    bench.asked.back().second(true);
    Assert::AreEqual(0u, bench.typedCount, L"an open window counted as somebody being here");
    bench.SayOpened();
    Assert::AreEqual(1u, bench.typedCount);
    bench.MakeNext();
    bench.keys.OnSaid(Encoding::NextFallbackKeyMade{.commitment = NEXT});
    bench.Sign();
    bench.keys.OnSaid(Encoding::FallbackKeySigned{.record = {9, 8}});
    bench.Open();
    bench.keys.OnSaid(Encoding::FallbackKeyGivenUp{});
    bench.keys.OnScreenGone();
    Assert::AreEqual(1u, bench.typedCount, L"what the screen did by itself counted as somebody being here");
  }

  TEST_METHOD(TheScreenIsAskedAndWhatItSaysLaterIsTheAnswer)
  {
    Bench bench;
    bench.Open();
    Assert::IsTrue(bench.Last<Encoding::AskFallbackKey>().commitments == std::vector{COMMITMENT});
    bench.asked.back().second(true);
    Assert::AreEqual(0u, bench.openedCount, L"it was answered before the person typed");
    bench.SayOpened();
    Assert::AreEqual(1u, bench.openedCount);
    Assert::IsTrue(bench.opened && bench.opened->keys.size() == 1 && bench.opened->keys[0].algorithm == 3 &&
                   bench.opened->keys[0].bytes == std::vector<std::uint8_t>{1, 2, 3});

    bench.MakeNext();
    static_cast<void>(bench.Last<Encoding::AskNextFallbackKey>());
    bench.keys.OnSaid(Encoding::NextFallbackKeyMade{.commitment = NEXT});
    Assert::IsTrue(bench.nextCount == 1 && bench.next == NEXT);

    bench.Sign();
    Assert::IsTrue(bench.Last<Encoding::AskFallbackSignature>().name == NAME);
    bench.keys.OnSaid(Encoding::FallbackKeySigned{.record = {9, 8}});
    Assert::IsTrue(bench.signedCount == 1 && bench.signedBy == std::vector<std::uint8_t>{9, 8});
  }

  TEST_METHOD(AKeyThatWasOpenedIsNotTypedAgainUntilItHasSigned)
  {
    Bench bench;
    bench.Open();
    bench.SayOpened();
    const std::size_t asked = bench.asked.size();
    // Preparing the switch again asks the person nothing.
    bench.Open();
    Assert::AreEqual(2u, bench.openedCount);
    Assert::IsTrue(bench.opened.has_value());
    Assert::AreEqual(asked, bench.asked.size());
    // Once it has signed, the screen has forgotten it, and it is asked for again.
    bench.Sign();
    bench.keys.OnSaid(Encoding::FallbackKeySigned{.record = {9}});
    bench.Open();
    static_cast<void>(bench.Last<Encoding::AskFallbackKey>());
    Assert::AreEqual(2u, bench.openedCount);
    // A signature is asked of the screen also without an opened key: it keeps the one it made.
    bench.keys.OnSaid(Encoding::FallbackKeyGivenUp{});
    Assert::IsTrue(bench.openedCount == 3 && !bench.opened);
    bench.Sign();
    static_cast<void>(bench.Last<Encoding::AskFallbackSignature>());
    bench.keys.OnSaid(Encoding::FallbackKeySigned{.record = {}});
    Assert::IsTrue(bench.signedCount == 2 && !bench.signedBy, L"an empty record was taken for a signature");
  }

  TEST_METHOD(WhatTheScreenDoesNotHearOrGivesUpIsAnsweredWithNothing)
  {
    Bench bench;
    bench.Open();
    bench.asked.back().second(false);
    Assert::IsTrue(bench.openedCount == 1 && !bench.opened);
    // Without an opened key no next one is asked for.
    bench.MakeNext();
    Assert::IsTrue(bench.nextCount == 1 && !bench.next);
    // The person gives up while the next key is shown.
    bench.Open();
    bench.SayOpened();
    bench.MakeNext();
    bench.keys.OnSaid(Encoding::FallbackKeyGivenUp{});
    Assert::IsTrue(bench.nextCount == 2 && !bench.next);
    // And the key is no longer held as opened.
    bench.Open();
    static_cast<void>(bench.Last<Encoding::AskFallbackKey>());
    // The screen goes away while it is asked.
    bench.keys.OnScreenGone();
    Assert::IsTrue(bench.openedCount == 3 && !bench.opened);
  }

  TEST_METHOD(OneThingIsAskedAtATimeAndWhatNobodyAskedForIsNotTaken)
  {
    Bench bench;
    bench.Open();
    bench.Open();
    Assert::IsTrue(bench.openedCount == 1 && !bench.opened, L"a second question was asked beside the first");
    bench.Sign();
    Assert::IsTrue(bench.signedCount == 1 && !bench.signedBy);
    // A screen that says things nobody asked for changes nothing.
    bench.keys.OnSaid(Encoding::NextFallbackKeyMade{.commitment = NEXT});
    bench.keys.OnSaid(Encoding::FallbackKeySigned{.record = {1}});
    Assert::IsTrue(bench.nextCount == 0 && bench.signedCount == 1);
    // Giving up says so to the screen and answers nobody.
    bench.keys.GiveUp();
    static_cast<void>(bench.Last<Encoding::ForgetFallbackKey>());
    bench.SayOpened();
    Assert::AreEqual(1u, bench.openedCount);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
