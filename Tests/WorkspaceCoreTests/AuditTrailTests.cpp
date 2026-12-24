// Tests/WorkspaceCoreTests/AuditTrailTests.cpp: the logs of all devices put together, and what is said of what is not there.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/AuditTrail.h"

#include <algorithm>
#include <random>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using Encoding::AuditBatch;
using Encoding::AuditEffect;
using Encoding::AuditUse;
using Encoding::JournalStep;
using WorkspaceCore::AuditTrail;
using WorkspaceCore::LogVersion;
using WorkspaceCore::TakenIntent;
using WorkspaceCore::TrailDevice;
using WorkspaceCore::TrailEffect;
using WorkspaceCore::TrailSpan;
using WorkspaceCore::TrailState;

constexpr std::uint64_t MINUTE = 60'000'000'000ULL;
constexpr std::uint64_t START = 1'000 * MINUTE;
constexpr Hash256 DESK = Name(0x11);
constexpr Hash256 LAPTOP = Name(0x14);
constexpr Hash256 AGENT = Name(0x98);
constexpr Hash256 TASK = Name(0x93);

[[nodiscard]] AuditUse Use(std::uint64_t _at, std::uint8_t _object = 0x91)
{
  return {.key = {.agent = AGENT, .task = TASK, .kind = Encoding::AuditUseKind::Read, .object = Name(_object), .operation = 0, .detail = 0},
          .count = 2,
          .firstNanoseconds = _at,
          .lastNanoseconds = _at + 1};
}

[[nodiscard]] AuditEffect Effect(std::uint8_t _intent, std::uint64_t _at, JournalStep _step, PCode::Outcome _outcome = PCode::Outcome::Done)
{
  return {.task = TASK,
          .intent = Name(_intent),
          .caller = {.kind = Encoding::PrincipalKind::Agent, .name = AGENT},
          .fromDevice = DESK,
          .kind = Encoding::EffectKind::Booking,
          .destination = Name(0x70),
          .approval = Name(0x71),
          .reservedMicrocents = 5,
          .atNanoseconds = _at,
          .step = _step,
          .outcome = _outcome,
          .detail = 0,
          .spentMicrocents = 0};
}

/// The batch that a device wrote in the hour of its number.
[[nodiscard]] AuditBatch Batch(std::uint64_t _number, std::vector<AuditUse> _uses, std::vector<AuditEffect> _effects = {})
{
  const std::uint64_t opened = START + _number * 60 * MINUTE;
  return {.number = _number,
          .openedAtNanoseconds = opened,
          .closedAtNanoseconds = opened + 10 * MINUTE,
          .gap = {},
          .uses = std::move(_uses),
          .effects = std::move(_effects),
          .others = {},
          .uncounted = 0};
}

[[nodiscard]] LogVersion Version(const Hash256& _device, const AuditBatch& _batch)
{
  Hash256 log = _device;
  log[0] = static_cast<std::uint8_t>(~static_cast<std::uint32_t>(log[0]));
  return {.log = log, .device = _device, .batch = *Encoding::WriteAuditBatch(_batch)};
}

[[nodiscard]] std::vector<TrailSpan> SpansOf(const AuditTrail& _trail, const Hash256& _device)
{
  const auto found = std::ranges::find(_trail.devices, _device, &WorkspaceCore::DeviceTrail::device);
  Assert::IsTrue(found != _trail.devices.end());
  return found->spans;
}

} // namespace

TEST_CLASS(AuditTrailTests)
{
public:
  TEST_METHOD(TheLogsOfAllDevicesAreOneListByTime)
  {
    std::vector<LogVersion> versions{Version(DESK, Batch(1, {Use(START + 61 * MINUTE)})),
                                     Version(DESK, Batch(2, {Use(START + 125 * MINUTE)})),
                                     Version(LAPTOP, Batch(1, {Use(START + 64 * MINUTE)}))};
    const std::vector<TrailDevice> devices{{.device = DESK, .heardUntilNanoseconds = START + 300 * MINUTE, .isRemoved = false},
                                           {.device = LAPTOP, .heardUntilNanoseconds = START + 65 * MINUTE, .isRemoved = false}};
    for (std::uint64_t seed = 1; seed <= 6; ++seed)
    {
      std::mt19937_64 random(seed);
      const AuditTrail trail = WorkspaceCore::ReadTrail(versions, devices, {});
      Assert::AreEqual(std::size_t{3}, trail.entries.size());
      Assert::IsTrue(trail.entries[0].device == DESK && trail.entries[1].device == LAPTOP && trail.entries[2].device == DESK);
      Assert::IsTrue(std::get<AuditUse>(trail.entries[2].what) == Use(START + 125 * MINUTE));
      // Up to when it was heard, less the time a batch may still be open. The laptop's own batch says more than that.
      Assert::IsTrue(SpansOf(trail, DESK) == std::vector{TrailSpan{TrailState::Complete, 0, START + 290 * MINUTE}});
      Assert::IsTrue(SpansOf(trail, LAPTOP) == std::vector{TrailSpan{TrailState::Complete, 0, START + 70 * MINUTE}});
      std::ranges::shuffle(versions, random);
    }
  }

  TEST_METHOD(WhatIsNotThereIsShown)
  {
    AuditBatch afterCut = Batch(3, {});
    afterCut.gap = Encoding::AuditGap{.sinceNanoseconds = START + 130 * MINUTE, .untilNanoseconds = START + 180 * MINUTE};
    afterCut.uncounted = 4;
    afterCut.others = {{.agent = AGENT, .count = 3}};
    // The second and the fourth are not here, the fifth can't be opened, and nor can one that came after it.
    LogVersion closed = Version(DESK, Batch(1, {}));
    closed.batch.reset();
    const std::vector<LogVersion> versions{
      Version(DESK, Batch(1, {})), Version(DESK, afterCut), Version(DESK, Batch(6, {})), closed, closed, closed, closed};
    const AuditTrail trail =
      WorkspaceCore::ReadTrail(versions, std::vector{TrailDevice{.device = DESK, .heardUntilNanoseconds = 0, .isRemoved = true}}, {});
    const std::vector<TrailSpan> expected{{TrailState::Missing, START + 70 * MINUTE, START + 180 * MINUTE},
                                          {TrailState::Interrupted, START + 130 * MINUTE, START + 180 * MINUTE},
                                          {TrailState::Missing, START + 190 * MINUTE, START + 360 * MINUTE},
                                          {TrailState::Missing, START + 370 * MINUTE, 0},
                                          {TrailState::Complete, 0, START + 370 * MINUTE},
                                          {TrailState::Lost, START + 370 * MINUTE, 0}};
    Assert::IsTrue(SpansOf(trail, DESK) == expected);
    Assert::AreEqual(std::uint64_t{7}, trail.devices[0].uncounted);
  }

  TEST_METHOD(ADeviceThatWasLostBeforeItsLogCame)
  {
    const std::vector<TrailDevice> devices{{.device = LAPTOP, .heardUntilNanoseconds = START, .isRemoved = true}, {.device = DESK}};
    const AuditTrail trail = WorkspaceCore::ReadTrail({}, devices, {});
    Assert::IsTrue(SpansOf(trail, DESK) == std::vector{TrailSpan{TrailState::NeverHeard, 0, 0}});
    Assert::IsTrue(SpansOf(trail, LAPTOP) ==
                   std::vector{TrailSpan{TrailState::NeverHeard, 0, 0}, TrailSpan{TrailState::Lost, START - 10 * MINUTE, 0}});
  }

  TEST_METHOD(AnEffectIsShownOnceAndConfirmedOnlyIfItsEndIsKnown)
  {
    const std::uint64_t at = START + 61 * MINUTE;
    const std::vector<LogVersion> versions{
      Version(DESK,
              Batch(1, {},
                    {Effect(1, at, JournalStep::Dispatching), Effect(2, at + 1, JournalStep::Dispatching),
                     Effect(3, at + 2, JournalStep::Dispatching), Effect(3, at + 3, JournalStep::Ended, PCode::Outcome::NeedsChecking)})),
      Version(DESK, Batch(2, {}, {Effect(1, at + 4, JournalStep::Ended)}))};
    const std::vector<TakenIntent> taken{{TASK, Name(1), DESK}, {TASK, Name(4), DESK}};
    const AuditTrail trail = WorkspaceCore::ReadTrail(versions, {}, taken);
    Assert::AreEqual(std::size_t{4}, trail.entries.size());
    const auto shown = [&trail](std::size_t _index) { return std::get<TrailEffect>(trail.entries[_index].what); };
    // The log says nothing of the fourth. That it was taken is in the task's own writes.
    Assert::IsTrue(shown(0).effect.intent == Name(4) && !shown(0).hasRow && !shown(0).isConfirmed);
    Assert::IsTrue(shown(1).effect.intent == Name(2) && shown(1).hasRow && !shown(1).isConfirmed);
    Assert::IsTrue(shown(2).effect.intent == Name(3) && shown(2).effect.step == JournalStep::Ended && !shown(2).isConfirmed);
    Assert::IsTrue(shown(3).effect.intent == Name(1) && shown(3).isConfirmed);
  }
};

} // namespace Neuron::WorkspaceCoreTests
