// Tests/RuntimeServiceCoreTests/ContentCallTests.cpp
//
// What an app gets of Apps/Nc/NcContent.h (ADR-126): content in parts that is as it was written, committed as one or not
// at all, whatever ends before that. Which chunks an edit makes is LargeContentTests' to test.
#include "pch.h"

#include "RuntimeServiceCore/LargeContent.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

/// The places of the interface's operations.
constexpr std::uint32_t SIZE_OPERATION = 0;
constexpr std::uint32_t READ_OPERATION = 1;
constexpr std::uint32_t REPLACE_OPERATION = 2;

/// Pieces of a few KiB, and little that is held before they are sealed.
[[nodiscard]] RuntimeServiceCore::RuntimeSettings SmallPieces()
{
  RuntimeServiceCore::RuntimeSettings settings;
  settings.cutBounds = {.pieceBytesMin = 256, .pieceBytesMax = 4'095, .odds = 1'024};
  settings.openContentBytesMax = 6'000;
  return settings;
}

[[nodiscard]] Bytes MadeContent(std::size_t _size, std::uint64_t _seed)
{
  Bytes content(_size);
  for (std::uint8_t& byte : content)
  {
    _seed = (_seed * 6'364'136'223'846'793'005u) + 1'442'695'040'888'963'407u;
    byte = static_cast<std::uint8_t>(_seed >> 56u);
  }
  return content;
}

void AppendNumber(Bytes& _bytes, std::uint64_t _value, std::size_t _count)
{
  const Bytes number = Bytes64(_value);
  _bytes.insert(_bytes.end(), number.begin(), number.begin() + static_cast<std::ptrdiff_t>(_count));
}

[[nodiscard]] AppCall Replace(std::uint64_t _offset, std::uint64_t _removed, std::span<const std::uint8_t> _put)
{
  AppCall call{.handle = CONTENT_HANDLE, .operation = REPLACE_OPERATION, .values = Bytes64(_offset)};
  AppendNumber(call.values, _removed, 8);
  AppendNumber(call.values, _put.size(), 4);
  call.values.insert(call.values.end(), _put.begin(), _put.end());
  return call;
}

[[nodiscard]] AppCall ReadAt(std::uint64_t _offset, std::uint32_t _room)
{
  AppCall call{.handle = CONTENT_HANDLE, .operation = READ_OPERATION, .values = Bytes64(_offset)};
  AppendNumber(call.values, _room, 4);
  return call;
}

/// An app that makes these calls one after another, and ends as the first one that is not done, or as the last.
[[nodiscard]] App Making(std::vector<AppCall> _calls)
{
  return [calls = std::move(_calls)](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>,
                                     const std::vector<AppReply>& _replies) -> AppStep
  {
    if (!_replies.empty() && (_replies.back().outcome != PCode::Outcome::Done || _replies.size() == calls.size()))
    {
      return AppReturn{.outcome = _replies.back().outcome, .values = _replies.back().values};
    }
    return calls[_replies.size()];
  };
}

/// The calls that write the content in parts, each behind the one before it.
[[nodiscard]] std::vector<AppCall> WritingOf(std::span<const std::uint8_t> _content, std::size_t _part = 3'000)
{
  std::vector<AppCall> calls;
  for (std::size_t done = 0; done < _content.size(); done += _part)
  {
    calls.push_back(Replace(done, 0, _content.subspan(done, std::min(_part, _content.size() - done))));
  }
  return calls;
}

[[nodiscard]] CallerAnswer AskOnce(Rig& _rig, std::uint32_t _operation, Encoding::CallPurpose _purpose)
{
  const std::uint64_t call = _rig.Serve(CallFor(VAULT, VAULT_INTERFACE, _operation, _purpose, {}), 10 * ONE_SECOND);
  _rig.Run(20 * ONE_SECOND);
  const CallerAnswer* answer = _rig.AnswerOf(call);
  Assert::IsTrue(answer != nullptr, L"every call is answered by its deadline");
  return *answer;
}

[[nodiscard]] Encoding::CallPurpose First(const Rig& _rig, std::uint8_t _intent)
{
  return Encoding::FirstSend{.intent = NameOf(10, _intent), .endsAtNanoseconds = _rig.WallNanoseconds() + (3600 * ONE_SECOND)};
}

[[nodiscard]] CallerAnswer Write(World& _world, Rig& _rig, std::uint8_t _intent, std::vector<AppCall> _calls)
{
  _world.vaultApp = Making(std::move(_calls));
  return AskOnce(_rig, RECORD, First(_rig, _intent));
}

[[nodiscard]] CallerAnswer Look(World& _world, Rig& _rig, std::vector<AppCall> _calls)
{
  _world.vaultApp = Making(std::move(_calls));
  return AskOnce(_rig, READ, Encoding::ReadPurpose{});
}

/// All of it, read in parts by one activation after another.
[[nodiscard]] Bytes ReadAll(World& _world, Rig& _rig)
{
  const CallerAnswer size = Look(_world, _rig, {{.handle = CONTENT_HANDLE, .operation = SIZE_OPERATION, .values = {}}});
  Assert::IsTrue(size.outcome == PCode::Outcome::Done && size.values.size() == 8);
  Bytes all;
  while (all.size() < Number64(size.values))
  {
    const CallerAnswer part = Look(_world, _rig, {ReadAt(all.size(), 7'000)});
    Assert::IsTrue(part.outcome == PCode::Outcome::Done && part.values.size() > 4);
    Assert::IsTrue(part.values.size() == 4 + std::min<std::size_t>(7'000, Number64(size.values) - all.size()), L"the room is filled");
    all.insert(all.end(), part.values.begin() + 4, part.values.end());
  }
  return all;
}

[[nodiscard]] Bytes Edited(Bytes _content, std::size_t _offset, std::size_t _removed, std::span<const std::uint8_t> _put)
{
  const auto at = _content.begin() + static_cast<std::ptrdiff_t>(_offset);
  _content.insert(_content.erase(at, at + static_cast<std::ptrdiff_t>(_removed)), _put.begin(), _put.end());
  return _content;
}

} // namespace

TEST_CLASS(ContentCallTests)
{
public:
  TEST_METHOD(ContentIsWrittenAndReadInParts)
  {
    World world;
    Rig rig(world, SmallPieces());
    Assert::IsTrue(ReadAll(world, rig).empty(), L"an object nobody has written has none");
    const Bytes content = MadeContent(60'000, 1);
    Assert::IsTrue(Write(world, rig, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
    Assert::AreEqual(std::size_t{1}, world.VersionCount(VAULT), L"one version, however many parts");
    Assert::IsTrue(ReadAll(world, rig) == content);
    Assert::IsTrue(Look(world, rig, {ReadAt(content.size(), 100)}).values == Bytes(4, 0), L"nothing at its end");
    Assert::IsTrue(Look(world, rig, {ReadAt(~std::uint64_t{0}, 100)}).values == Bytes(4, 0), L"nor far behind it");

    // An activation sees what it has changed, and the next run of the service sees what was committed.
    const Bytes put = MadeContent(10, 2);
    const CallerAnswer seen = Write(world, rig, 2, {Replace(30'000, 10, put), ReadAt(29'999, 12)});
    const Bytes changed = Edited(content, 30'000, 10, put);
    Assert::IsTrue(std::ranges::equal(std::span(seen.values).subspan(4), std::span(changed).subspan(29'999, 12)));
    rig.Crash();
    Assert::IsTrue(ReadAll(world, rig) == changed);
    Assert::IsTrue(Write(world, rig, 3, {Replace(20'000, 40'000, {})}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(ReadAll(world, rig) == Bytes(changed.begin(), changed.begin() + 20'000));
  }

  TEST_METHOD(ContentTheStoreGaveUpIsSaidToBeNotKept)
  {
    World world;
    Rig rig(world, SmallPieces());
    const Bytes content = MadeContent(60'000, 1);
    const auto before = world.chunks;
    Assert::IsTrue(Write(world, rig, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
    std::set<Crypto::Hash256> written;
    for (const auto& [name, chunk] : world.chunks)
    {
      if (!before.contains(name))
      {
        written.insert(name);
      }
    }
    // What the app is told of its read, with nothing of the content in memory.
    std::uint32_t detail = ~std::uint32_t{0};
    const auto look = [&world, &rig, &detail]
    {
      rig.Crash();
      world.vaultApp = [&detail](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>,
                                 const std::vector<AppReply>& _replies) -> AppStep
      {
        if (_replies.empty())
        {
          return ReadAt(0, 7'000);
        }
        detail = _replies.back().detail;
        return AppReturn{.outcome = _replies.back().outcome, .values = {}};
      };
      return AskOnce(rig, READ, Encoding::ReadPurpose{}).outcome;
    };
    world.givenUpChunks = written;
    Assert::IsTrue(look() == PCode::Outcome::NotAvailableOffline);
    Assert::AreEqual(static_cast<std::uint32_t>(Encoding::ServiceDetail::NotKept), detail, L"the app is told that waiting brings nothing");
    // A chunk that is only not here says nothing of the kind.
    world.givenUpChunks.clear();
    const auto kept = world.chunks;
    std::erase_if(world.chunks, [&written](const auto& _chunk) { return written.contains(_chunk.first); });
    Assert::IsTrue(look() == PCode::Outcome::NotAvailableOffline);
    Assert::AreEqual(std::uint32_t{0}, detail);
    world.chunks = kept;
    Assert::IsTrue(ReadAll(world, rig) == content);
  }

  TEST_METHOD(AnEditReadsAndStoresAFewPieces)
  {
    World world;
    Rig rig(world, SmallPieces());
    const Bytes content = MadeContent(120'000, 1);
    Assert::IsTrue(Write(world, rig, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
    const std::size_t held = world.chunks.size();
    Assert::IsTrue(held > 40, L"the content is cut too seldom to show anything");
    world.reads.clear();
    Assert::IsTrue(Write(world, rig, 2, {Replace(60'000, 10, MadeContent(10, 2))}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(world.chunks.size() <= held + 4);
    Assert::IsTrue(world.reads.size() <= 4);
  }

  TEST_METHOD(WhatIsNotAnEditOfTheContentIsRefused)
  {
    World world;
    std::vector<AppReply> replies;
    const auto refuse = [&](std::vector<AppCall> _calls, bool _isWrite, PCode::Detail _detail, const wchar_t* _what)
    {
      Rig rig(world, SmallPieces());
      const App app = Making(std::move(_calls));
      world.vaultApp = [&replies, app](std::uint32_t _export, std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                       const std::vector<AppReply>& _replies)
      {
        replies = _replies;
        return app(_export, _operation, _values, _replies);
      };
      const Encoding::CallPurpose purpose = _isWrite ? First(rig, 9) : Encoding::ReadPurpose{};
      Assert::IsTrue(AskOnce(rig, _isWrite ? RECORD : READ, purpose).outcome == PCode::Outcome::Rejected, _what);
      Assert::AreEqual(static_cast<std::uint32_t>(_detail), replies.back().detail, _what);
    };
    const Bytes ten(10, 1);
    refuse({Replace(1, 0, ten)}, true, PCode::Detail::BadValue, L"behind the end");
    refuse({Replace(0, 0, ten), Replace(5, 6, {})}, true, PCode::Detail::BadValue, L"more than there is");
    refuse({Replace(0, ~std::uint64_t{0}, ten)}, true, PCode::Detail::BadValue, L"far more");
    refuse({Replace(0, 0, Bytes((512 * 1024) + 1))}, true, PCode::Detail::TooLarge, L"too much at once");
    refuse({Replace(0, 0, ten)}, false, PCode::Detail::OutOfOrder, L"a write in a read");
    AppCall cutOff = Replace(0, 0, ten);
    cutOff.values.pop_back();
    refuse({cutOff}, true, PCode::Detail::BadValue, L"fewer bytes than it says");
    const AppCall value{.handle = VALUE_HANDLE, .operation = 1, .values = {1, 0, 0, 0, 7}};
    refuse({value, Replace(0, 0, ten)}, true, PCode::Detail::OutOfOrder, L"two contents");
    refuse({Replace(0, 0, ten), value}, true, PCode::Detail::OutOfOrder, L"and the other way round");
    Assert::AreEqual(std::size_t{0}, world.VersionCount(VAULT), L"nothing of it is committed");
  }

  TEST_METHOD(AValueIsReadInPartsAndPartsAreNoValue)
  {
    World world;
    Rig rig(world, SmallPieces());
    const AppCall writeValue{.handle = VALUE_HANDLE, .operation = 1, .values = {3, 0, 0, 0, 7, 8, 9}};
    const AppCall readValue{.handle = VALUE_HANDLE, .operation = 0, .values = {64, 0, 0, 0}};
    Assert::IsTrue(Write(world, rig, 1, {writeValue}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(ReadAll(world, rig) == Bytes{7, 8, 9});
    Assert::IsTrue(Write(world, rig, 2, {Replace(1, 1, Bytes{1, 2})}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(ReadAll(world, rig) == Bytes{7, 1, 2, 9});
    Assert::IsTrue(Look(world, rig, {readValue}).outcome == PCode::Outcome::Rejected, L"it is not answered with the older value");
    Assert::IsTrue(Write(world, rig, 3, {writeValue}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(Look(world, rig, {readValue}).values == writeValue.values, L"a value takes the place of all of it");
  }

  TEST_METHOD(OnlyTheLastVersionThatCountsIsRead)
  {
    World world;
    Rig rig(world, SmallPieces());
    for (std::uint8_t number = 1; number <= 9; ++number)
    {
      Assert::IsTrue(Write(world, rig, number, {Replace(0, number == 1 ? 0 : 1, Bytes{number})}).outcome == PCode::Outcome::Done);
    }
    // However many behind it the broker does not admit.
    for (std::size_t refused = 0; refused < 9; ++refused)
    {
      Assert::IsTrue(ReadAll(world, rig) == Bytes{static_cast<std::uint8_t>(9 - refused)});
      const Bytes& change = world.objects.at(VAULT).versions[8 - refused].change;
      world.verdicts[Crypto::HashOf(Crypto::HashKind::Change, change)] = Encoding::ChangeVerdict::Refused;
    }
    Assert::IsTrue(ReadAll(world, rig).empty());
  }

  TEST_METHOD(ARemovedDeviceHasAllOfItSealedAgain)
  {
    const Bytes content = MadeContent(60'000, 1);
    const Bytes put = MadeContent(10, 2);
    // The epoch ends before the write, or between its sealing and its commit.
    for (const bool isBetween : {false, true})
    {
      World world;
      Rig rig(world, SmallPieces());
      Assert::IsTrue(Write(world, rig, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
      world.hasLaterEpoch = !isBetween;
      world.commitsBeforeLaterEpoch = world.commitCount + 1;
      Assert::IsTrue(Write(world, rig, 2, {Replace(30'000, 10, put)}).outcome == PCode::Outcome::Done);
      Assert::AreEqual(std::size_t{2}, world.VersionCount(VAULT));
      Assert::IsTrue(ReadAll(world, rig) == Edited(content, 30'000, 10, put));
    }
  }

  TEST_METHOD(PiecesThatACacheDeviceLetGoAreFetchedForACommit)
  {
    World world;
    Rig rig(world, SmallPieces());
    const Bytes content = MadeContent(60'000, 1);
    Assert::IsTrue(Write(world, rig, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
    for (const auto& [name, chunk] : world.chunks)
    {
      world.droppedChunks.insert(name);
    }
    const Bytes put = MadeContent(10, 2);
    Assert::IsTrue(Write(world, rig, 2, {Replace(30'000, 10, put)}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(ReadAll(world, rig) == Edited(content, 30'000, 10, put));
  }

  TEST_METHOD(ACrashAnywhereLeavesTheOldContentOrTheNew)
  {
    const Bytes content = MadeContent(20'000, 1);
    const Bytes put = MadeContent(9'000, 2);
    const Bytes changed = Edited(Edited(content, 5'000, 10, put), 100, 0, put);
    const std::vector<AppCall> edits{Replace(5'000, 10, put), Replace(100, 0, put)};
    std::uint64_t lastStep = 1;
    std::size_t oldCount = 0;
    for (std::uint64_t step = 1; step <= lastStep; ++step)
    {
      World world;
      Rig rig(world, SmallPieces());
      Assert::IsTrue(Write(world, rig, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
      const std::uint64_t before = rig.stepCount;
      rig.crashSteps.insert(before + step);
      const CallerAnswer first = Write(world, rig, 2, edits);
      if (step == 1)
      {
        // A run that is not ended says how many steps there are.
        World quiet;
        Rig other(quiet, SmallPieces());
        Assert::IsTrue(Write(quiet, other, 1, WritingOf(content)).outcome == PCode::Outcome::Done);
        const std::uint64_t begun = other.stepCount;
        Assert::IsTrue(Write(quiet, other, 2, edits).outcome == PCode::Outcome::Done);
        lastStep = other.stepCount - begun;
        Assert::IsTrue(lastStep > 30, L"the edits take too few steps to show anything");
      }
      const Bytes left = ReadAll(world, rig);
      Assert::IsTrue(left == content || left == changed, std::to_wstring(step).c_str());
      oldCount += left == content ? 1 : 0;
      Assert::IsTrue(first.isLost || left == changed, L"done was answered, and it is not there");

      // Asked again under the same intent, it is there once.
      world.vaultApp = Making(edits);
      const Settled settled = CallUntilSettled(rig, VAULT, VAULT_INTERFACE, NameOf(10, 2), {});
      Assert::IsTrue(settled.answer && settled.answer->outcome == PCode::Outcome::Done);
      Assert::IsTrue(ReadAll(world, rig) == changed && world.VersionCount(VAULT) == 2);
    }
    Assert::IsTrue(oldCount > 0 && oldCount < lastStep);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
