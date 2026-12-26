// Tests/BrokerCoreTests/AuditLogTests.cpp
//
// What a device's broker writes about its agents (ADR-091): that every use is there, that a power cut hides nothing, and
// that nobody else writes it.
#include "pch.h"
#include "BrokerCore/AuditLog.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/AuditBatch.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/Manifest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/Team.h"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <random>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::AUDIT_ROWS_FOR_OPERATIONS;
using BrokerCore::DetailOf;
using Encoding::AuditUseKey;
using Encoding::AuditUseKind;
using Encoding::ServiceDetail;

constexpr std::uint32_t TOOL_OPERATION = 3; // what Workshop::Call calls

/// The log of the center, as a program that reads it finds it in the store.
struct Log
{
  explicit Log(Workshop& _shop)
    : shop(_shop)
  {
  }

  [[nodiscard]] const StoreStandIn& Store() const
  {
    return shop.machine->At(0).store;
  }
  [[nodiscard]] Encoding::AuditMark Mark() const
  {
    const auto kept = Store().brokerValues.find(Encoding::KEPT_AUDIT_MARK);
    return kept != Store().brokerValues.end() ? *Encoding::ReadAuditMark(kept->second) : Encoding::AuditMark{};
  }
  [[nodiscard]] std::size_t VersionCount() const
  {
    const auto log = Mark().log;
    return log && Store().writes.contains(*log) ? Store().writes.at(*log).size() : 0;
  }
  [[nodiscard]] bool AwaitVersions(std::size_t _count, std::uint64_t _nanosecondsMax = 20 * SECOND)
  {
    return shop.machine->RunUntil([&] { return VersionCount() >= _count; }, _nanosecondsMax);
  }
  /// All of it, each batch opened with the key that a reader is handed.
  [[nodiscard]] std::vector<Encoding::AuditBatch> Read()
  {
    std::vector<Encoding::AuditBatch> batches;
    const auto log = Mark().log;
    if (!log || !Store().writes.contains(*log))
    {
      return batches;
    }
    Hash256 last = *log;
    const std::vector<Bytes> writes = Store().writes.at(*log);
    for (const Bytes& written : writes)
    {
      const auto change = Encoding::ReadChange(written);
      const auto& write = std::get<Encoding::WriteObject>(change->body);
      Assert::IsTrue(write.follows == std::vector{last}, L"it is one line of versions");
      Assert::IsFalse(change->delegation.has_value() || change->intent.has_value());
      last = Crypto::HashOf(Crypto::HashKind::Change, written);
      const auto kept = std::ranges::find(Store().manifests, write.manifest,
                                          [](const Bytes& _bytes) { return Crypto::HashOf(Crypto::HashKind::Manifest, _bytes); });
      const auto manifest = Encoding::ReadManifest(*kept);
      Assert::AreEqual(std::size_t{1}, manifest->chunks.size());
      const Encoding::ManifestChunk& chunk = manifest->chunks.front();
      const auto epoch = shop.machine->Ask(0, Encoding::FindEpoch{.object = *log, .epoch = chunk.epoch});
      Encoding::EpochKey key;
      std::ranges::copy(ResultOf<Encoding::EpochFound>(epoch).key, key.Fill().begin());
      const auto content =
        Encoding::OpenChunk(Crypto::WriterKey{key, chunk.epoch, chunk.writer}, *Encoding::ReadChunk(Store().chunks.at(chunk.address)));
      Assert::IsTrue(content && content->front() == Encoding::CONTENT_FORM);
      batches.push_back(*Encoding::ReadAuditBatch(std::span(Held(content)).subspan(1)));
      Assert::AreEqual(static_cast<std::uint64_t>(batches.size()), batches.back().number);
    }
    return batches;
  }
  [[nodiscard]] std::map<AuditUseKey, std::uint64_t> Counts()
  {
    std::map<AuditUseKey, std::uint64_t> counts;
    for (const Encoding::AuditBatch& batch : Read())
    {
      Assert::IsTrue(batch.others.empty() && batch.uncounted == 0);
      for (const Encoding::AuditUse& use : batch.uses)
      {
        counts[use.key] += use.count;
      }
    }
    return counts;
  }
  /// As a person does who opens the trail on a screen.
  void Write(PCode::Outcome _expected = PCode::Outcome::Done)
  {
    const auto answer = shop.machine->Ask(
      0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
           {.desk = Encoding::OwnerDesk::Tasks, .body = *Encoding::WriteTaskRequest(Encoding::TaskRequest{Encoding::WriteTrail{}})})});
    Assert::IsTrue(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == _expected);
  }

  Workshop& shop;
};

struct SimulatedAgent
{
  /// Does one thing, and gives the row it has to be counted in.
  [[nodiscard]] AuditUseKey Act(std::mt19937_64& _random)
  {
    const Team& team = shop.team;
    const std::vector<Hash256> objects{team.own.page, shop.tool, team.other.page, team.own.task,
                                       Filled(static_cast<std::uint8_t>(_random() % 200))};
    const Hash256 object = objects[_random() % objects.size()];
    AuditUseKey key{.agent = team.own.agent, .task = team.own.task, .kind = AuditUseKind::Read, .object = {}, .operation = 0, .detail = 0};
    if (object == team.own.page || object == shop.tool || object == team.own.task)
    {
      key.object = object; // what it was given, and its task. It chose every other name by itself
    }
    Encoding::RuntimeToBrokerAnswer answer;
    switch (_random() % 3)
    {
    case 0:
      answer = shop.machine->Ask(0, Encoding::ReadAsAgent{.agent = team.own.agent, .object = object});
      Assert::AreEqual(object == team.own.page, answer.outcome == PCode::Outcome::Done);
      break;
    case 1:
      key.kind = AuditUseKind::Write;
      answer = shop.Write(object == shop.tool ? shop.tool : team.own.page, object == shop.tool ? 6 : 2);
      key.object = object == shop.tool ? shop.tool : team.own.page;
      break;
    default:
      key.kind = AuditUseKind::CallSent;
      answer = shop.machine->Ask(0, shop.Call(object));
      key.operation = object == shop.tool ? TOOL_OPERATION : 0;
      break;
    }
    key.detail = answer.detail;
    return key;
  }

  Workshop& shop;
};

} // namespace

TEST_CLASS(AuditLogTests)
{
public:
  TEST_METHOD(EveryUseThatAnAgentMakesIsInTheTrail)
  {
    Workshop shop;
    Log log(shop);
    SimulatedAgent agent{shop};
    std::mt19937_64 random = RandomFrom(29);
    std::map<AuditUseKey, std::uint64_t> expected;
    for (std::size_t count = 0; count < 150; ++count)
    {
      const AuditUseKey key = agent.Act(random);
      expected[key] += 1;
      if (key.kind == AuditUseKind::CallSent && key.detail == 0)
      {
        AuditUseKey served = key; // it was served here too
        served.kind = AuditUseKind::CallServed;
        expected[served] += 1;
      }
      if (count % 60 == 59)
      {
        log.Write();
      }
    }
    log.Write();
    const auto found = log.Counts();
    for (const auto& [key, count] : expected)
    {
      Assert::IsTrue(found.contains(key), std::format(L"kind {} detail {} is not there", static_cast<int>(key.kind), key.detail).c_str());
      Assert::AreEqual(count, found.at(key));
    }
    Assert::AreEqual(expected.size(), found.size());
    Assert::AreEqual(std::size_t{3}, log.VersionCount());
    Assert::IsFalse(log.Mark().openSinceNanoseconds.has_value());
    Assert::IsFalse(log.Store().isBroken || shop.machine->around.isBroken);
  }

  TEST_METHOD(ABatchIsWrittenAfterItsTimeAndNothingWhileNoAgentWorks)
  {
    Workshop shop;
    Log log(shop);
    const std::size_t changes = log.Store().changes.size();
    Assert::IsFalse(shop.machine->RunUntil([&] { return log.Mark() != Encoding::AuditMark{}; }, Machine::MINUTE));
    Assert::AreEqual(changes, log.Store().changes.size());

    Assert::IsTrue(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}).outcome == PCode::Outcome::Done);
    Assert::IsTrue(log.Mark().openSinceNanoseconds.has_value(), L"a use was let through before the mark was kept");
    const std::uint64_t asked = shop.machine->Simulation().NowNanoseconds();
    Assert::IsTrue(log.AwaitVersions(1, Encoding::AUDIT_BATCH_NANOSECONDS + 10 * SECOND));
    Assert::IsTrue(shop.machine->Simulation().NowNanoseconds() - asked > Encoding::AUDIT_BATCH_NANOSECONDS - 10 * SECOND);
    Assert::IsFalse(log.AwaitVersions(2, Machine::MINUTE), L"nothing was used since");
    Assert::IsFalse(log.Mark().openSinceNanoseconds.has_value());
  }

  TEST_METHOD(StoppingAnAgentWritesWhatItDid)
  {
    Workshop shop;
    Log log(shop);
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}));
    shop.Stop();
    Assert::IsTrue(log.AwaitVersions(1));
    const auto after = shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page});
    Workshop::Refuses(after, DetailOf(PCode::Detail::CapabilityRevoked));
    log.Write();
    const auto counts = log.Counts();
    Assert::AreEqual(std::size_t{2}, counts.size(), L"what it tried after that is there too");
  }

  // ── What a power cut takes ──

  TEST_METHOD(APowerCutTakesABatchAndNotThatThereWasOne)
  {
    Workshop shop;
    Log log(shop);
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}));
    const std::uint64_t opened = Held(log.Mark().openSinceNanoseconds);
    shop.machine->CutPower();
    shop.machine->Start();
    Assert::IsTrue(log.AwaitVersions(1), L"the gap is written at once");
    const auto batches = log.Read();
    Assert::IsTrue(batches[0].uses.empty());
    Assert::AreEqual(opened, Held(batches[0].gap).sinceNanoseconds);
    Assert::IsTrue(Held(batches[0].gap).untilNanoseconds >= opened);
    // It goes on from there, and tells of the gap once.
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}));
    log.Write();
    Assert::IsFalse(log.Read()[1].gap.has_value());
    Assert::AreEqual(std::size_t{1}, log.Counts().size());
  }

  /// Whenever the power is cut, each use that was let through is in a batch, or its time is in a gap.
  TEST_METHOD(NoUseIsLostWithoutAGap)
  {
    struct Done
    {
      std::uint64_t fromNanoseconds = 0;
      std::uint64_t untilNanoseconds = 0;
    };
    std::size_t gapCount = 0;
    std::size_t rowCount = 0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed)
    {
      Workshop shop;
      Log log(shop);
      std::mt19937_64 random(seed);
      std::vector<Done> uses;
      const auto now = [&shop] { return WALL_START + shop.machine->Simulation().NowNanoseconds(); };
      for (std::size_t round = 0; round < 12; ++round)
      {
        for (std::size_t count = random() % 4; count > 0; --count)
        {
          const std::uint64_t from = now();
          if (shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}).outcome == PCode::Outcome::Done)
          {
            uses.push_back({.fromNanoseconds = from, .untilNanoseconds = now()});
          }
        }
        if (random() % 3 == 0)
        {
          // Written, or on its way: the cut comes in the middle of it.
          shop.machine->around.installations[0]->runtimeAsked.push_back(RuntimeAsked{
            .request = Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
              {.desk = Encoding::OwnerDesk::Tasks, .body = *Encoding::WriteTaskRequest(Encoding::TaskRequest{Encoding::WriteTrail{}})})},
            .timeLeftNanoseconds = 20 * SECOND});
        }
        static_cast<void>(shop.machine->RunUntil([] { return false; }, random() % (SECOND / 100)));
        if (random() % 2 == 0)
        {
          shop.machine->CutPower();
          shop.machine->Start();
        }
      }
      shop.machine->CutPower();
      shop.machine->Start();
      static_cast<void>(log.AwaitVersions(log.Mark().nextNumber));
      log.Write();
      std::uint64_t counted = 0;
      std::vector<Encoding::AuditGap> gaps;
      for (const Encoding::AuditBatch& batch : log.Read())
      {
        for (const Encoding::AuditUse& use : batch.uses)
        {
          counted += use.count;
        }
        if (const std::optional<Encoding::AuditGap>& gap = batch.gap)
        {
          gaps.push_back(*gap);
        }
      }
      const auto inAGap = [&gaps](const Done& _use)
      {
        return std::ranges::any_of(
          gaps, [&_use](const Encoding::AuditGap& _gap)
          { return _gap.sinceNanoseconds <= _use.untilNanoseconds && _use.fromNanoseconds <= _gap.untilNanoseconds; });
      };
      const auto outside = static_cast<std::uint64_t>(std::ranges::count_if(uses, [&](const Done& _use) { return !inAGap(_use); }));
      Assert::IsTrue(counted >= outside, std::format(L"seed {}: {} counted, {} outside of every gap", seed, counted, outside).c_str());
      Assert::IsTrue(counted <= uses.size());
      gapCount += gaps.size();
      rowCount += counted;
    }
    Assert::IsTrue(gapCount > 3 && rowCount > 10, std::format(L"{} gaps, {} uses counted", gapCount, rowCount).c_str());
  }

  TEST_METHOD(NothingIsLetThroughThatCouldNotBeMarked)
  {
    Workshop shop;
    Log log(shop);
    shop.machine->At(0).store.keepsNoAuditMark = true;
    const std::uint32_t notKept = DetailOf(ServiceDetail::TrailNotKept);
    const std::size_t served = shop.machine->At(0).served.size();
    const std::size_t changes = log.Store().changes.size();
    Workshop::Refuses(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}), notKept);
    Workshop::Refuses(shop.machine->Ask(0, shop.Call(shop.tool)), notKept);
    Workshop::Refuses(shop.Write(shop.team.own.page), notKept);
    Assert::AreEqual(served, shop.machine->At(0).served.size());
    Assert::AreEqual(changes, log.Store().changes.size());
    shop.machine->At(0).store.keepsNoAuditMark = false;
    Assert::IsTrue(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}).outcome == PCode::Outcome::Done);
  }

  TEST_METHOD(ABatchThatCouldNotBeWrittenIsWrittenLater)
  {
    Workshop shop;
    Log log(shop);
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}));
    shop.machine->At(0).store.keepsNoAuditMark = true;
    log.Write(PCode::Outcome::NotCommitted); // whoever waits is told
    Assert::IsFalse(log.AwaitVersions(1, BrokerCore::AUDIT_RETRY_NANOSECONDS / 2));
    shop.machine->At(0).store.keepsNoAuditMark = false;
    Assert::IsTrue(log.AwaitVersions(1, 2 * BrokerCore::AUDIT_RETRY_NANOSECONDS));
    Assert::AreEqual(std::size_t{1}, log.Counts().size());
  }

  // ── Whose it is ──

  /// Its versions are a list and all of them have to stay. Its creation is what whoever drops old versions goes by, so
  /// it says nothing that could be read as a leave to drop one (ADR-130).
  TEST_METHOD(TheLogIsCreatedAsAListThatThisDeviceAloneWrites)
  {
    Workshop shop;
    Log log(shop);
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}));
    log.Write();
    const Hash256 name = Held(log.Mark().log);
    const auto created =
      std::ranges::find(log.Store().changes, name, [](const Bytes& _change) { return Crypto::HashOf(Crypto::HashKind::Change, _change); });
    Assert::IsTrue(created != log.Store().changes.end());
    const Encoding::CreateObject expected{.mode = Encoding::SingleWriter{shop.team.house.devices[CENTER].name},
                                          .objectType = Encoding::AUDIT_LOG_OBJECT_TYPE,
                                          .owningTask = {},
                                          .binding = {}};
    Assert::IsTrue(std::get<Encoding::CreateObject>(Encoding::ReadChange(*created)->body) == expected);
    // An audit log is a log: nothing of it is ever dropped as an old version (ADR-130).
    Assert::IsFalse(expected.isEachVersionWhole);
    Assert::IsFalse(Encoding::MayEachVersionBeWhole(expected));
  }

  TEST_METHOD(NoProgramAndNoAgentWritesInTheLog)
  {
    Workshop shop;
    Log log(shop);
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, shop.team.own.page}));
    log.Write();
    const Hash256 name = Held(log.Mark().log);
    const std::size_t versions = log.VersionCount();
    const auto epoch = shop.machine->Ask(0, Encoding::FindEpoch{.object = name, .epoch = {}});
    const auto& found = ResultOf<Encoding::EpochFound>(epoch);
    Encoding::CommitVersion version{.object = name,
                                    .follows = {Held(log.Mark().lastChange)},
                                    .delegation = {},
                                    .intent = {},
                                    .objectType = Encoding::AUDIT_LOG_OBJECT_TYPE,
                                    .contentVersion = 1,
                                    .chunks = {{.address = Filled(1), .epoch = found.epoch, .writer = found.writer}},
                                    .served = {},
                                    .kept = {}};
    Workshop::Refuses(shop.machine->Ask(0, version), DetailOf(PCode::Detail::BadValue));
    version.delegation = shop.ByDelegation();
    Workshop::Refuses(shop.machine->Ask(0, version), DetailOf(PCode::Detail::BadValue));
    Assert::AreEqual(versions, log.VersionCount());
    // And it can't read what is said about it.
    Assert::IsTrue(shop.machine->Ask(0, Encoding::ReadAsAgent{shop.team.own.agent, name}).outcome == PCode::Outcome::Rejected);
  }

  TEST_METHOD(ManyDifferentUsesAreCountedAndNotNamed)
  {
    // An interface with more operations than a batch has rows for one agent. What is over is counted.
    Workshop shop;
    Log log(shop);
    constexpr std::uint32_t OPERATIONS = 100;
    for (std::uint32_t operation = 1; operation <= OPERATIONS; ++operation)
    {
      Encoding::SendCall call = shop.Call(shop.tool);
      call.operation = operation;
      static_cast<void>(shop.machine->Ask(0, std::move(call)));
    }
    log.Write();
    const Encoding::AuditBatch batch = log.Read().at(0);
    // Each call is one that it sent and one that this device served. Those over are in one row of each kind.
    Assert::AreEqual(AUDIT_ROWS_FOR_OPERATIONS + 2, batch.uses.size());
    Assert::IsTrue(batch.others.empty());
    std::uint64_t counted = 0;
    for (const Encoding::AuditUse& use : batch.uses)
    {
      Assert::IsTrue(use.key.object == shop.tool);
      counted += use.count;
    }
    Assert::AreEqual(std::uint64_t{2} * OPERATIONS, counted);
  }

  TEST_METHOD(AnAgentDoesNotChooseWhatIsNotNamed)
  {
    // It makes many different calls first, so that what it does after them finds no row.
    Workshop shop;
    Log log(shop);
    for (std::uint32_t operation = 1; operation <= Encoding::AUDIT_USES_PER_AGENT_MAX; ++operation)
    {
      Encoding::SendCall call = shop.Call(shop.tool);
      call.operation = operation;
      static_cast<void>(shop.machine->Ask(0, std::move(call)));
    }
    Assert::IsTrue(shop.Write(shop.team.own.page).outcome == PCode::Outcome::Done);
    log.Write();
    const Encoding::AuditBatch batch = log.Read().at(0);
    Assert::IsTrue(std::ranges::any_of(batch.uses, [](const Encoding::AuditUse& _use) { return _use.key.kind == AuditUseKind::Write; }),
                   L"nothing says what it wrote");
  }

  TEST_METHOD(ANodeWritesNoRowsInAnAgentsName)
  {
    Workshop shop;
    const Team& team = shop.team;
    shop.machine = std::make_unique<Machine>(team.house, std::initializer_list<std::size_t>{CENTER}, true);
    Held(shop.machine->around.stranger).device = EDGE;
    shop.machine->At(0).store.credentials.push_back(shop.delegated);
    shop.machine->At(0).store.credentials.push_back(team.house.Hosting(CENTER, shop.tool, CENTER, team.own.task));
    shop.machine->Start();
    Assert::IsTrue(shop.machine->RunUntil([&] { return shop.machine->HasSaid("is ready"); }));
    Log log(shop);
    const Household::Device& edge = team.house.devices[EDGE];
    for (std::uint32_t operation = 1; operation <= Encoding::AUDIT_USES_PER_AGENT_MAX; ++operation)
    {
      const Encoding::CallRecord record{.interfaceHash = Filled(0x52),
                                        .operation = operation,
                                        .purpose = Encoding::ReadPurpose{},
                                        .evidence = Encoding::EvidencePolicy::Yours,
                                        .route = {.signer = edge.Signer(),
                                                  .place = {},
                                                  .receiver = team.house.devices[CENTER].name,
                                                  .signedAtNanoseconds = WALL_START,
                                                  .timeLeftNanoseconds = 10 * SECOND,
                                                  .answerBytesMax = 65536,
                                                  .capability = {.object = shop.tool, .delegation = shop.ByDelegation()},
                                                  .passedHandles = {}},
                                        .values = {}};
      const Bytes call = *Encoding::WriteCallRecord(record);
      const Encoding::PeerCall sent{.place = {},
                                    .call = call,
                                    .signatures = edge.workingKey.Sign(Crypto::HashOf(Crypto::HashKind::Call, call)),
                                    .credentials = *Encoding::WriteCredentials(Household::Together({edge.certificate}))};
      const Session::RequestEnded end = shop.machine->AskAsStranger(0, *Encoding::WritePeerRequest(sent));
      Assert::IsTrue(end.outcome == Session::RequestOutcome::Answered);
      const auto answer = std::get<Encoding::PeerCallAnswer>(*Encoding::ReadPeerAnswer(end.answer));
      Assert::IsTrue(Encoding::ReadAnswerRecord(answer.answer)->outcome == PCode::Outcome::Rejected);
    }
    static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{team.own.agent, team.own.page}));
    log.Write();
    const auto batches = log.Read();
    Assert::AreEqual(std::size_t{1}, batches.size());
    Assert::IsTrue(std::ranges::any_of(batches[0].uses, [](const Encoding::AuditUse& _use) { return _use.key.kind == AuditUseKind::Read; }),
                   L"what the agent did has no row, because a node used them up");
    Assert::AreEqual(std::size_t{1}, batches[0].uses.size(), L"a node's calls are written down as the agent's");
  }

  TEST_METHOD(NobodyAsksForAnEffectInAnAgentsName)
  {
    // A node, on which no agent works, asks the task whether data may leave, and says that the agent asks. The laptop is
    // there so that the center has heard of another device lately.
    for (const std::size_t asking : {EDGE})
    {
      Workshop shop;
      const Team& team = shop.team;
      shop.machine = std::make_unique<Machine>(team.house, std::initializer_list<std::size_t>{CENTER}, true);
      Held(shop.machine->around.stranger).device = asking;
      shop.machine->At(0).store.credentials.push_back(shop.delegated);
      shop.machine->Start();
      Assert::IsTrue(shop.machine->RunUntil([&] { return shop.machine->HasSaid("is ready"); }));
      Log log(shop);
      shop.machine->ReadLogOf(0, team.house.devices[LAPTOP].name); // so that the center's view is fresh
      const Household::Device& device = team.house.devices[asking];
      const Encoding::EffectOrder order{.caller = {.kind = Encoding::PrincipalKind::Agent, .name = team.own.agent},
                                        .kind = Encoding::EffectKind::SendData,
                                        .destination = Filled(0x71),
                                        .interfaceHash = Filled(0x72),
                                        .operation = 1,
                                        .costMicrocentsMax = 0,
                                        .decision = Filled(0x73),
                                        .approval = {},
                                        .fields = {}};
      const Encoding::CallRecord record{.interfaceHash = Encoding::EffectsInterface(),
                                        .operation = Encoding::EXPORT_OPERATION,
                                        .purpose = Encoding::ReadPurpose{},
                                        .evidence = Encoding::EvidencePolicy::Signed,
                                        .route = {.signer = device.Signer(),
                                                  .place = {},
                                                  .receiver = team.house.devices[CENTER].name,
                                                  .signedAtNanoseconds = WALL_START,
                                                  .timeLeftNanoseconds = 10 * SECOND,
                                                  .answerBytesMax = 65536,
                                                  .capability = {.object = team.own.task, .delegation = {}},
                                                  .passedHandles = {}},
                                        .values = *Encoding::WriteEffectOrder(order)};
      const Bytes call = *Encoding::WriteCallRecord(record);
      const Encoding::PeerCall sent{.place = {},
                                    .call = call,
                                    .signatures = device.workingKey.Sign(Crypto::HashOf(Crypto::HashKind::Call, call)),
                                    .credentials = *Encoding::WriteCredentials(Household::Together({device.certificate}))};
      const Session::RequestEnded end = shop.machine->AskAsStranger(0, *Encoding::WritePeerRequest(sent));
      Assert::IsTrue(end.outcome == Session::RequestOutcome::Answered);
      const auto answer = Encoding::ReadAnswerRecord(std::get<Encoding::PeerCallAnswer>(*Encoding::ReadPeerAnswer(end.answer)).answer);
      Assert::IsTrue(answer->outcome == PCode::Outcome::Rejected);
      static_cast<void>(shop.machine->Ask(0, Encoding::ReadAsAgent{team.own.agent, team.own.page}));
      log.Write();
      const auto batches = log.Read();
      const auto asked =
        std::ranges::count_if(batches[0].uses, [](const Encoding::AuditUse& _use) { return _use.key.kind == AuditUseKind::EffectAsked; });
      Assert::IsTrue(asked == 0,
                     std::format(L"device {}: {} rows in the agent's name, answer detail {}", asking, asked, answer->detail).c_str());
    }
  }
};

} // namespace Neuron::BrokerCoreTests
