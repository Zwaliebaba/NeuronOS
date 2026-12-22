// Tests/ObjectStoreCoreTests/CrashTests.cpp
//
// The object store on a simulated platform that switches the machine off after any step, and whose byte store fails.
// What must hold then is what the store is for: an effect and its intent are both there or both absent, no change is
// there without its manifest and its chunks, and whatever anybody was told is still so.
#include "pch.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "Tests/ObjectStoreCoreTests/StoreClient.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using ObjectStoreCore::StoreIndex;
using Records = std::vector<Bytes>;

constexpr std::uint64_t MINUTE = 60'000'000'000;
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
      Assert::IsTrue(change != nullptr && change->manifest.has_value());
      const Bytes* bytes = index.FindItem(Encoding::ItemKind::Manifest, *change->manifest);
      Assert::IsNotNull(bytes, L"a change is there without its manifest");
      const auto manifest = Encoding::ReadManifest(*bytes);
      for (const Encoding::ManifestChunk& chunk : manifest->chunks)
      {
        Assert::IsNotNull(index.FindItem(Encoding::ItemKind::Chunk, chunk.address), L"a change is there without a chunk");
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
    script.emplace_back(Encoding::RuntimeToStore{Encoding::KeepChunk{.object = Name(0x01), .chunk = TextBytes(_text)}});
    return ChunkName(TextBytes(_text));
  };
  const auto signedChange = [](const MadeChange& _made) { return Encoding::CommitSignatures{SignaturesOver(_made.link)}; };

  DeviceChain device(DEVICE);
  const Bytes inception = Written(Encoding::WriteKeyEvent({.seen = {},
                                                           .body = Encoding::Inception{.rootKeys = {SomeKeys(0x31)},
                                                                                       .fallbackCommitment = Name(0x32),
                                                                                       .recoveryKey = SomeKeys(0x33),
                                                                                       .algorithms = {.signing = {1}, .wrapping = {257}}}}));
  broker({Encoding::CommitKeyEvent{inception}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(inception))}});
  const Hash256 one = keepChunk("one");
  const Hash256 two = keepChunk("two");
  const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
  broker({creation.entry, signedChange(creation), Encoding::CommitKeptValue{Encoding::KeptValueOwner::Broker, {Name(0x01), {1}}}});
  script.emplace_back(
    Encoding::RuntimeToStore{Encoding::CommitKeptValues{.set = {{Name(0x02), {2}}, {Name(0x03), {3}}}, .forget = {}}});

  const MadeChange first = device.Write(creation.name, {creation.name}, {one}, Name(0x71));
  broker({first.entry, signedChange(first), Encoding::CommitServedIntent{Served(0x71)}});
  readChain();
  const MadeChange second = device.Write(creation.name, {first.name}, {one, two});
  const Encoding::Credential certificate = SomeCertificate(0x41);
  broker({second.entry, signedChange(second),
          Encoding::CommitCredentials{Written(Encoding::WriteCredentials({.items = {certificate}}))}});
  readChain();
  broker({device.Link(0x42), Encoding::CommitKeptValue{Encoding::KeptValueOwner::Runtime, {Name(0x04), {4}}}});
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

class Machine
{
public:
  explicit Machine(std::uint64_t _seed, const SimulatedPlatform::SimulationSettings& _settings = {})
    : m_choices(_seed),
      m_simulation(m_choices, _settings)
  {
    const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, 1}, 0);
    m_machine = m_simulation.AddMachine({&address, 1});
    m_simulation.AddInstallation(m_machine, INSTALLATION);
    m_simulation.AddProgram("ObjectStore",
                            [](Platform::Port& _port) { return std::make_unique<ObjectStoreCore::ObjectStore>(_port); });
    m_simulation.AddProgram("Client", [this](Platform::Port& _port)
                            { return std::make_unique<StoreClient>(_port, m_script, m_progress, m_stopsAtEnd); });
  }

  /// Switches the machine on, with this to do.
  void Start(Script _script, bool _stopsAtEnd = false)
  {
    m_script = std::move(_script);
    m_stopsAtEnd = _stopsAtEnd;
    m_progress = {};
    m_simulation.Launch(m_machine, "Client", {});
  }

  void SwitchOff()
  {
    m_simulation.CutPower(m_machine);
  }

  [[nodiscard]] bool RunUntilAnswered()
  {
    return m_simulation.RunUntil([this] { return m_progress.AnsweredCount() == m_script.size() || m_progress.storeExitStatus; }, MINUTE);
  }

  [[nodiscard]] Records Stored() const
  {
    return m_simulation.StoreRecords(m_machine, INSTALLATION, Encoding::OBJECT_STORE_NAME);
  }

  [[nodiscard]] const Progress& Told() const
  {
    return m_progress;
  }
  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] SimulatedPlatform::MachineNumber Number() const
  {
    return m_machine;
  }

private:
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  Script m_script;
  Progress m_progress;
  bool m_stopsAtEnd = false;
};

void RequireAllDone(const Progress& _progress)
{
  for (const auto& answer : _progress.brokerAnswers)
  {
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, std::format(L"the broker was told detail {}", answer.detail).c_str());
  }
  for (const auto& answer : _progress.runtimeAnswers)
  {
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, std::format(L"the runtime was told detail {}", answer.detail).c_str());
  }
}

/// Holds what is stored to what was told, and says how much of the script is done.
[[nodiscard]] std::size_t CheckAfterCrash(const Machine& _machine, const Script& _script)
{
  const Records records = _machine.Stored();
  const StoreIndex index = IndexOf(records);
  const std::size_t doneCount = DoneCount(index, _script);
  Assert::IsTrue(doneCount >= _machine.Told().AnsweredCount(), L"something that was answered is gone");
  const auto* chain = index.FindChain(Name(DEVICE));
  Assert::IsTrue(LongestChainTold(_machine.Told()) <= (chain == nullptr ? std::size_t{0} : chain->line.size()), L"something that was read is gone");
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
      machine.Start(script, true);
      Assert::IsTrue(machine.Simulation().RunUntil([&machine] { return machine.Told().storeExitStatus.has_value(); }, MINUTE));
      Assert::AreEqual(ObjectStoreCore::EXIT_STOPPED, *machine.Told().storeExitStatus);
      Assert::AreEqual(script.size(), DoneCount(IndexOf(machine.Stored()), script));
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
