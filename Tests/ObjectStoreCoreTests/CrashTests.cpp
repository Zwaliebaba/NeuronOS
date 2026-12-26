// Tests/ObjectStoreCoreTests/CrashTests.cpp
//
// The object store on a simulated platform that switches the machine off after any step, and whose byte store fails.
// What must hold then is what the store is for: an effect and its intent are both there or both absent, no change is
// there without its manifest and its chunks, and whatever anybody was told is still so.
#include "pch.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using ObjectStoreCore::StoreIndex;

constexpr std::uint8_t DEVICE = 0x11;

/// What a commit's caller may see of it afterwards, one for each thing it added.
struct Found
{
  std::size_t present = 0;
  std::size_t absent = 0;

  void Count(bool _isPresent)
  {
    ++(_isPresent ? present : absent);
  }
};

struct EntryFinder
{
  const StoreIndex& index;
  Found& found;

  void operator()(const Encoding::CommitChange& _entry) const
  {
    found.Count(index.FindChange(Crypto::HashOf(Crypto::HashKind::Change, _entry.change)) != nullptr);
  }
  void operator()(const Encoding::CommitKeyEvent& _entry) const
  {
    found.Count(index.HoldsRecord(KeyEventName(_entry.event)));
  }
  void operator()(const Encoding::CommitCredentials& _entry) const
  {
    const auto credentials = Encoding::ReadCredentials(_entry.credentials);
    for (const Encoding::Credential& credential : credentials->items)
    {
      found.Count(index.HoldsRecord(Encoding::NameOf(credential)));
      found.Count(index.FindSignatures(Encoding::NameOf(credential)) != nullptr);
    }
  }
  void operator()(const Encoding::CommitSignatures& _entry) const
  {
    found.Count(index.FindSignatures(Encoding::ReadSignatureRecord(_entry.signatures)->subject) != nullptr);
  }
  void operator()(const Encoding::CommitLink& _entry) const
  {
    found.Count(index.HoldsLink(ObjectStoreCore::LinkOf(_entry.device, _entry.entry)));
  }
  void operator()(const Encoding::CommitServedIntent& _entry) const
  {
    found.Count(index.FindIntent(_entry.served.intent) != nullptr);
  }
  void operator()(const Encoding::CommitKeptValue& _entry) const
  {
    const auto service =
      _entry.owner == Encoding::KeptValueOwner::Broker ? Encoding::KeepingService::Broker : Encoding::KeepingService::Runtime;
    found.Count(index.FindKeptValue(service, _entry.value.name) != nullptr);
  }
  void operator()(const Encoding::ForgetKeptValue&) const
  {
    Assert::Fail(L"the script forgets nothing");
  }
  void operator()(const Encoding::DropKeyEvents&) const
  {
    Assert::Fail(L"the script drops nothing");
  }
  void operator()(const Encoding::CommitKeyRecord& _entry) const
  {
    // The record is written ahead of the commit, as a manifest is: the commit is the link that names it.
    const Encoding::EpochHead head = Encoding::ReadEpochRecord(_entry.record)->head;
    const Hash256 name = Encoding::NameOfItem(Encoding::ItemKind::EpochRecord, _entry.record);
    found.Count(index.HoldsLink(ObjectStoreCore::LinkOf(
      head.signer.device,
      {.number = head.place.number, .kind = Encoding::LinkKind::EpochRecord, .item = name, .previous = head.place.previous})));
  }
};

[[nodiscard]] Found Find(const StoreIndex& _index, const Step& _step)
{
  Found found;
  if (const auto* broker = std::get_if<Encoding::BrokerToStore>(&_step))
  {
    if (const auto* commit = std::get_if<Encoding::CommitEntries>(broker))
    {
      for (const Encoding::CommitEntry& entry : commit->entries)
      {
        std::visit(EntryFinder{_index, found}, entry);
      }
    }
  }
  else if (const auto* runtime = std::get_if<Encoding::RuntimeToStore>(&_step))
  {
    if (const auto* keep = std::get_if<Encoding::KeepChunk>(runtime))
    {
      found.Count(_index.FindItem(Encoding::ItemKind::Chunk, ChunkName(keep->chunk)) != nullptr);
    }
    else if (const auto* values = std::get_if<Encoding::CommitKeptValues>(runtime))
    {
      for (const Encoding::KeptValue& value : values->set)
      {
        found.Count(_index.FindKeptValue(Encoding::KeepingService::Runtime, value.name) != nullptr);
      }
    }
  }
  return found;
}

/// How much of the script is there, which must be all of its first calls and nothing of the others.
[[nodiscard]] std::size_t DoneCount(const StoreIndex& _index, const Script& _script)
{
  std::size_t doneCount = 0;
  bool isOver = false;
  for (std::size_t step = 0; step < _script.size(); ++step)
  {
    const Found found = Find(_index, _script[step]);
    Assert::IsTrue(found.present == 0 || found.absent == 0, std::format(L"part of call {} is there", step).c_str());
    Assert::IsFalse(isOver && found.present != 0, std::format(L"call {} is there and one before it is not", step).c_str());
    isOver = isOver || found.absent != 0;
    doneCount += isOver ? 0u : 1u;
  }
  return doneCount;
}

/// Reads records as the store itself does after a restart.
[[nodiscard]] StoreIndex IndexOf(std::span<const Bytes> _records)
{
  StoreIndex index;
  for (const Bytes& record : _records)
  {
    Assert::IsTrue(index.TakeRecord(record).has_value(), L"a record is not taken again");
  }
  for (const auto& [name, object] : index.Objects())
  {
    for (const Hash256& write : object.writes)
    {
      const auto* change = index.FindChange(write);
      Assert::IsTrue(change != nullptr);
      const auto bytes = ItemIn(_records, index, Encoding::ItemKind::Manifest, change->manifest.value_or(Hash256{}));
      Assert::IsTrue(bytes.has_value(), L"a change is there without its manifest");
      const auto manifest = Encoding::ReadManifest(bytes.value_or(Bytes{}));
      Assert::IsTrue(manifest.has_value());
      for (const Encoding::ManifestChunk& chunk : manifest->chunks)
      {
        Assert::IsTrue(ItemIn(_records, index, Encoding::ItemKind::Chunk, chunk.address).has_value(), L"a change is there without a chunk");
      }
    }
  }
  return index;
}

/// Some of everything the store holds. The broker's last calls are made without waiting, so that several commits are on
/// their way to the disk together, with reads between them.
[[nodiscard]] Script SomeWork()
{
  Script script;
  const auto broker = [&script](std::vector<Encoding::CommitEntry> _entries)
  { script.emplace_back(Encoding::BrokerToStore{Encoding::CommitEntries{std::move(_entries)}}); };
  const auto readChain = [&script]
  { script.emplace_back(Encoding::BrokerToStore{Encoding::ReadChain{.device = Name(DEVICE), .after = 0}}); };
  const auto keepChunk = [&script](std::string_view _text)
  {
    script.emplace_back(Encoding::RuntimeToStore{Encoding::KeepChunk{.object = Name(0x01), .chunk = ChunkOf(_text)}});
    return ChunkName(ChunkOf(_text));
  };
  const auto signedChange = [](const MadeChange& _made) { return Encoding::CommitSignatures{SignaturesOver(_made.link)}; };

  DeviceChain device(DEVICE);
  const Bytes inception = Inception();
  broker({Encoding::CommitKeyEvent{inception}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(inception))}});
  const Hash256 one = keepChunk("one");
  const Hash256 two = keepChunk("two");
  const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
  broker({creation.entry, signedChange(creation), Encoding::CommitKeptValue{Encoding::KeptValueOwner::Broker, {Name(0x01), {1}}}});
  script.emplace_back(Encoding::RuntimeToStore{Encoding::CommitKeptValues{.set = {{Name(0x02), {2}}, {Name(0x03), {3}}}, .forget = {}}});
  broker(EpochEntries(creation.name));

  const MadeChange first = device.Write(creation.name, {creation.name}, {one}, Name(0x71));
  broker({first.entry, signedChange(first), Encoding::CommitServedIntent{Served(0x71)}});
  readChain();
  const MadeChange second = device.Write(creation.name, {first.name}, {one, two});
  const Encoding::Credential certificate = SomeCertificate(0x41);
  broker({second.entry, signedChange(second), Encoding::CommitCredentials{Written(Encoding::WriteCredentials({.items = {certificate}}))}});
  readChain();
  // What it has to read back, some of it while it is still on its way to the disk.
  script.emplace_back(Encoding::RuntimeToStore{Encoding::ReadChanges{.object = creation.name, .start = 0}});
  script.emplace_back(
    Encoding::RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = one, .object = creation.name}});
  script.emplace_back(
    Encoding::BrokerToStore{Encoding::ReadEpoch{.epoch = EpochOf(creation.name).name, .keyGroup = Name(0x57), .signedBy = Name(0x11)}});
  broker({device.Link(0x42, Encoding::LinkKind::Call), Encoding::CommitKeptValue{Encoding::KeptValueOwner::Runtime, {Name(0x04), {4}}}});
  const MadeChange third = device.Write(creation.name, {second.name}, {two}, Name(0x73));
  broker({third.entry, signedChange(third), Encoding::CommitServedIntent{Served(0x73)}});
  readChain();
  return script;
}

/// How long the chain is that somebody was told of.
[[nodiscard]] std::size_t LongestChainTold(const Progress& _progress)
{
  std::size_t longest = 0;
  for (const auto& answer : _progress.brokerAnswers)
  {
    if (answer.results)
    {
      if (const auto* read = std::get_if<Encoding::ChainRead>(&*answer.results))
      {
        longest = std::max(longest, read->stretch.items.size());
      }
    }
  }
  return longest;
}

/// Holds what is stored to what was told, and says how much of the script is done.
[[nodiscard]] std::size_t CheckAfterCrash(const Machine& _machine, const Script& _script)
{
  const Records records = _machine.Stored();
  const StoreIndex index = IndexOf(records);
  const std::size_t doneCount = DoneCount(index, _script);
  Assert::IsTrue(doneCount >= _machine.Told().AnsweredCount(), L"something that was answered is gone");
  const auto* chain = index.FindChain(Name(DEVICE));
  Assert::IsTrue(LongestChainTold(_machine.Told()) <= (chain == nullptr ? std::size_t{0} : chain->line.size()),
                 L"something that was read is gone");
  RequireAllDone(_machine.Told());
  return doneCount;
}

[[nodiscard]] Script Rest(const Script& _script, std::size_t _doneCount)
{
  return {_script.begin() + static_cast<std::ptrdiff_t>(_doneCount), _script.end()};
}

/// Switches off after so many steps, checks, and then does the rest of the work. False if the work was done before.
[[nodiscard]] bool CrashAfter(std::uint64_t _seed, std::size_t _stepCount, const Script& _script)
{
  Machine machine(_seed);
  machine.Start(_script);
  for (std::size_t step = 0; step < _stepCount; ++step)
  {
    machine.Simulation().Step();
  }
  const bool isOver = machine.Told().AnsweredCount() == _script.size();
  machine.SwitchOff();
  const std::size_t doneCount = CheckAfterCrash(machine, _script);

  machine.Start(Rest(_script, doneCount));
  Assert::IsTrue(machine.RunUntilAnswered(), L"the store does not go on after a crash");
  RequireAllDone(machine.Told());
  Assert::AreEqual(_script.size(), DoneCount(IndexOf(machine.Stored()), _script));
  return !isOver;
}

/// What the two names held at the moments the machine was switched off (ADR-114).
struct StatesSeen
{
  std::size_t halfCopyCount = 0; // a copy that was begun, beside the store
  std::size_t twoWholeCount = 0; // the copy is whole and the old store not yet removed
  std::size_t writtenAnewCount = 0;
};

/// How many calls there are for each of the work's when values that are forgotten again stand between them.
constexpr std::size_t CALLS_FOR_ONE = 3;
constexpr std::uint64_t REST_NANOSECONDS = 60'000'000'000;

/// The work with a value set and forgotten after each of its calls, so that most of the store is soon of no use.
[[nodiscard]] Script WithWaste(const Script& _work)
{
  Script script;
  std::uint8_t value = 0x80;
  for (const Step& step : _work)
  {
    script.push_back(step);
    const Hash256 name = Name(value++);
    script.emplace_back(Encoding::RuntimeToStore{Encoding::CommitKeptValues{.set = {{name, Bytes(3000, value)}}, .forget = {}}});
    script.emplace_back(Encoding::RuntimeToStore{Encoding::CommitKeptValues{.set = {}, .forget = {name}}});
  }
  return script;
}

/// As CrashAfter, for a store that is written anew while the work is done (ADR-114). Whatever is under the two names when
/// the machine goes off, one whole store opens, with all that anybody was told: Machine::Stored fails the test where none
/// is whole or two whole ones differ. A value that was set and forgotten is as absent as one that never was, so each call
/// waits for the one before it, and the work's own calls say how far it got.
[[nodiscard]] bool CrashWhileWrittenAnew(std::uint64_t _seed, std::size_t _stepCount, const Script& _work, StatesSeen& _seen)
{
  constexpr ObjectStoreCore::RewriteRule EAGER{.storeBytesMin = 1, .deadPercentMin = 30, .growthPercent = 10, .turnBytesMax = 2000};
  const Script script = WithWaste(_work);
  Machine machine(_seed, {}, ObjectStoreCore::HELD_BYTES_MAX, EAGER);
  machine.Start(script, {.waitsForEach = true});
  bool isOver = false;
  for (std::size_t step = 0; step < _stepCount && !isOver; ++step)
  {
    // After the last answer the store may still be written anew. Once a step is more than a minute after the one before it is not: what is left
    // is the hour after which the store keeps its count of days (ADR-130).
    const std::uint64_t before = machine.Simulation().NowNanoseconds();
    const bool isMore = machine.Simulation().Step();
    const bool isAtRest = !isMore || machine.Simulation().NowNanoseconds() - before > REST_NANOSECONDS;
    isOver = isAtRest && machine.Told().AnsweredCount() == script.size();
  }
  const std::size_t answeredCount = machine.Told().AnsweredCount();
  RequireAllDone(machine.Told());
  machine.SwitchOff();
  const TwoStores stores = machine.BothStores();
  _seen.halfCopyCount += stores.IsHalf(0) || stores.IsHalf(1) ? 1u : 0u;
  _seen.twoWholeCount += stores.isWhole[0] && stores.isWhole[1] ? 1u : 0u;
  _seen.writtenAnewCount += std::max(stores.indexes[0].Generation(), stores.indexes[1].Generation()) != 0 ? 1u : 0u;

  const StoreIndex index = IndexOf(machine.Stored());
  const std::size_t doneCount = DoneCount(index, _work);
  Assert::IsTrue(doneCount >= (answeredCount + CALLS_FOR_ONE - 1) / CALLS_FOR_ONE, L"something that was answered is gone");
  const auto* chain = index.FindChain(Name(DEVICE));
  Assert::IsTrue(LongestChainTold(machine.Told()) <= (chain == nullptr ? std::size_t{0} : chain->line.size()),
                 L"something that was read is gone");

  // A chunk that no change names yet is only safe from being left out for as long as the process lives that it was stored
  // with. So whoever goes on after a start stores its chunks again, which costs nothing where they still are.
  Script rest;
  for (std::size_t step = 0; step != doneCount * CALLS_FOR_ONE; ++step)
  {
    const auto* runtime = std::get_if<Encoding::RuntimeToStore>(&script[step]);
    if (runtime != nullptr && std::holds_alternative<Encoding::KeepChunk>(*runtime))
    {
      rest.push_back(script[step]);
    }
  }
  rest.insert(rest.end(), script.begin() + static_cast<std::ptrdiff_t>(doneCount * CALLS_FOR_ONE), script.end());
  machine.Start(rest, {.waitsForEach = true});
  Assert::IsTrue(machine.RunUntilAnswered(), L"the store does not go on after a crash");
  RequireAllDone(machine.Told());
  machine.Simulation().RunFor(MINUTE);
  Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
  machine.SwitchOff();
  Assert::AreEqual(_work.size(), DoneCount(IndexOf(machine.Stored()), _work));
  return !isOver;
}

void CrashAfterEveryStep(std::uint64_t _seed)
{
  const Script script = SomeWork();
  std::size_t stepCount = 0;
  while (CrashAfter(_seed, stepCount, script))
  {
    ++stepCount;
  }
  Assert::IsTrue(stepCount > 50, L"there was nothing to interrupt");
}

} // namespace

TEST_CLASS(CrashTests)
{
public:
  TEST_METHOD(EveryPrefixOfTheRecordsIsWhole)
  {
    // A crash after every append, without a simulation: what is left is some number of the records from the first on.
    Machine machine(1);
    const Script script = SomeWork();
    machine.Start(script);
    Assert::IsTrue(machine.RunUntilAnswered());
    RequireAllDone(machine.Told());
    const Records records = machine.Stored();
    std::size_t lastCount = 0;
    for (std::size_t count = 0; count <= records.size(); ++count)
    {
      const std::size_t doneCount = DoneCount(IndexOf(std::span(records).first(count)), script);
      Assert::IsTrue(doneCount >= lastCount);
      lastCount = doneCount;
    }
    Assert::AreEqual(script.size(), lastCount);
  }

  TEST_METHOD(SwitchedOffAfterEveryStep)
  {
    CrashAfterEveryStep(1);
  }
  TEST_METHOD(SwitchedOffAfterEveryStepInAnotherOrder)
  {
    CrashAfterEveryStep(2);
  }
  TEST_METHOD(SwitchedOffAfterEveryStepInAThirdOrder)
  {
    CrashAfterEveryStep(3);
  }

  TEST_METHOD(SwitchedOffAfterEveryStepWhileTheStoreIsWrittenAnew)
  {
    CrashAfterEveryStepWhileWrittenAnew(1);
  }
  TEST_METHOD(SwitchedOffAfterEveryStepWhileTheStoreIsWrittenAnewInAnotherOrder)
  {
    CrashAfterEveryStepWhileWrittenAnew(2);
  }

  static void CrashAfterEveryStepWhileWrittenAnew(std::uint64_t _seed)
  {
    const Script work = SomeWork();
    StatesSeen seen;
    std::size_t stepCount = 0;
    while (CrashWhileWrittenAnew(_seed, stepCount, work, seen))
    {
      ++stepCount;
    }
    Assert::IsTrue(seen.halfCopyCount > 10, L"the machine never went off while a copy was written");
    Assert::IsTrue(seen.twoWholeCount > 0, L"the machine never went off between the copy's end and the old store's");
    Assert::IsTrue(seen.writtenAnewCount > 20, L"the store was hardly ever written anew");
  }

  TEST_METHOD(ADropIsNeverKeptWithoutItsCause)
  {
    const Bytes inception = Inception();
    const Bytes spent = KeyEventAfter({KeyEventName(inception)}, 1'000);
    const Bytes cause = KeyEventAfter({KeyEventName(inception)}, 2'000);
    const auto commit = [](std::vector<Encoding::CommitEntry> _entries)
    { return Encoding::BrokerToStore{Encoding::CommitEntries{std::move(_entries)}}; };
    const auto commitEvent = [&commit](const Bytes& _event)
    { return commit({Encoding::CommitKeyEvent{_event}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(_event))}}); };
    const Script script{commitEvent(inception), commitEvent(spent), commitEvent(cause),
                        commit({Encoding::DropKeyEvents{.after = {KeyEventName(cause)}, .names = {KeyEventName(spent)}}})};
    std::size_t droppedCount = 0;
    bool isOver = false;
    for (std::size_t stepCount = 0; !isOver; ++stepCount)
    {
      Machine machine(0x5EED);
      machine.Start(script);
      for (std::size_t step = 0; step < stepCount; ++step)
      {
        machine.Simulation().Step();
      }
      const std::size_t answeredCount = machine.Told().AnsweredCount();
      isOver = answeredCount == script.size();
      machine.SwitchOff();
      const StoreIndex index = IndexOf(machine.Stored());
      const bool isSpentHere = index.HoldsRecord(KeyEventName(spent));
      const bool isCauseHere = index.HoldsRecord(KeyEventName(cause));
      Assert::IsTrue(isSpentHere || isCauseHere || answeredCount < 2, L"an event is gone and what it was dropped for too");
      Assert::IsTrue(!isOver || !isSpentHere, L"a drop that was answered is undone");
      droppedCount += isCauseHere && !isSpentHere ? 1u : 0u;
    }
    Assert::IsTrue(droppedCount != 0);
  }

  TEST_METHOD(AByteStoreThatFailsNowAndThen)
  {
    const Script script = SomeWork();
    std::size_t failureCount = 0;
    for (std::uint64_t seed = 1; seed <= 40; ++seed)
    {
      SimulatedPlatform::SimulationSettings settings;
      settings.store.failedPerMillion = 300'000;
      Machine machine(seed, settings);
      std::size_t doneCount = 0;
      for (int attempt = 0; attempt < 200 && doneCount != script.size(); ++attempt)
      {
        const Script rest = Rest(script, doneCount);
        machine.Start(rest);
        Assert::IsTrue(machine.RunUntilAnswered());
        const auto status = machine.Told().storeExitStatus;
        Assert::IsTrue(!status || *status == ObjectStoreCore::EXIT_STORE_FAILED);
        failureCount += status ? 1u : 0u;
        // What is there was told or was not. What was told is there.
        const std::size_t answeredCount = doneCount + machine.Told().AnsweredCount();
        machine.SwitchOff();
        RequireAllDone(machine.Told());
        doneCount = DoneCount(IndexOf(machine.Stored()), script);
        Assert::IsTrue(doneCount >= answeredCount, L"something that was answered is gone");
      }
      Assert::AreEqual(script.size(), doneCount);
    }
    Assert::IsTrue(failureCount > 40, L"the byte store hardly failed");
  }

  TEST_METHOD(AStoreThatIsAskedToStopHasItsWorkDone)
  {
    for (std::uint64_t seed = 1; seed <= 20; ++seed)
    {
      const Script script = SomeWork();
      Machine machine(seed);
      machine.Start(script, {.stopsAtEnd = true});
      Assert::IsTrue(machine.Simulation().RunUntil([&machine] { return machine.Told().storeExitStatus.has_value(); }, MINUTE));
      Assert::AreEqual(ObjectStoreCore::EXIT_STOPPED, machine.Told().storeExitStatus.value_or(99));
      Assert::AreEqual(script.size(), DoneCount(IndexOf(machine.Stored()), script));
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
