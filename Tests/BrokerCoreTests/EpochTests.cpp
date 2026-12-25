// Tests/BrokerCoreTests/EpochTests.cpp
//
// The keys of the epochs of an object (ADR-072): who a key is wrapped for, when a new epoch begins, who is handed a key
// later, and that a machine put back to an earlier state gives no key and no wrap twice.
#include "pch.h"

#include "Crypto/ContentCipher.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/XWing.h"
#include "Encoding/EpochKey.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/PeerMessages.h"
#include "BrokerCore/EpochKeys.h"
#include "Crypto/SecretBytes.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <format>
#include <functional>
#include <set>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::ServiceDetail;
using PCode::Outcome;

[[nodiscard]] Household Prepared(const std::function<void(Household&)>& _prepare)
{
  Household house;
  if (_prepare)
  {
    _prepare(house);
  }
  return house;
}

/// One broker, on the center unless the test says otherwise, with the hosting decisions of the household's task.
struct Home
{
  explicit Home(std::size_t _self = CENTER, std::uint64_t _seed = 1, const std::function<void(Household&)>& _prepare = {})
    : house(Prepared(_prepare)),
      machine(house, {_self}, true, _seed)
  {
    Held(machine.around.stranger).device = _self == EDGE ? CENTER : EDGE;
    Store().credentials.push_back(starterHosting);
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Ask(const Hash256& _object, std::optional<Hash256> _epoch = {})
  {
    return machine.Ask(0, Encoding::FindEpoch{.object = _object, .epoch = _epoch});
  }
  [[nodiscard]] Encoding::EpochFound Find(const Hash256& _object, std::optional<Hash256> _epoch = {})
  {
    const auto answer = Ask(_object, _epoch);
    Assert::IsTrue(
      answer.outcome == Outcome::Done,
      std::format(L"no epoch was found: outcome {}, detail {}", static_cast<std::uint32_t>(answer.outcome), answer.detail).c_str());
    return ResultOf<Encoding::EpochFound>(answer);
  }

  [[nodiscard]] Encoding::CommitVersion Version(const Hash256& _object, std::uint32_t _type, const Encoding::EpochFound& _found) const
  {
    return {.object = _object,
            .follows = {_object},
            .delegation = {},
            .intent = {},
            .objectType = _type,
            .contentVersion = 1,
            .chunks = {{.address = Filled(1), .epoch = _found.epoch, .writer = _found.writer}},
            .served = {},
            .kept = {}};
  }

  /// Hands the broker the newest event of the household, as its store does when sync brought one.
  Hash256 Tell(const Encoding::KeyEventBody& _body)
  {
    const Hash256 name = house.AddRootEvent(_body);
    Store().events.push_back(house.events.back()); // the store keeps what the broker took
    const auto taken = machine.AskAsStore(0, Encoding::TakeKeyEvents{{house.events.back()}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    return name;
  }

  Household house;
  Credential starterHosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
  Machine machine;
};

[[nodiscard]] Encoding::EpochRecord RecordOf(const StoreStandIn& _store, const Hash256& _epoch)
{
  Assert::IsTrue(_store.epochs.contains(_epoch), L"the store holds no record of the epoch");
  return *Encoding::ReadEpochRecord(_store.epochs.at(_epoch));
}

[[nodiscard]] Bytes KeyBytes(const Encoding::EpochKey& _key)
{
  return {_key.View().begin(), _key.View().end()};
}

/// The key a record gives whoever holds the unwrapping key with this number, or nothing.
[[nodiscard]] std::optional<Bytes> OpenedBy(const Encoding::EpochRecord& _record, std::uint8_t _number)
{
  const Crypto::XWingPrivateKey reader(Household::UnwrappingSeed(_number));
  const Hash256 group = *Encoding::NameOf(Household::Wrapping(_number));
  const Hash256 context = *Encoding::WrapContextOf(_record.head);
  std::vector<Encoding::WrappedKey> wraps = _record.readers;
  wraps.push_back(_record.recovery);
  for (const Encoding::WrappedKey& wrap : wraps)
  {
    if (wrap.keyGroup != group)
    {
      continue;
    }
    if (const auto key = Encoding::OpenEpochKey(context, _record.head.keyCommitment, reader, wrap))
    {
      return KeyBytes(*key);
    }
  }
  return std::nullopt;
}

[[nodiscard]] std::set<Hash256> ReadersOf(const Encoding::EpochRecord& _record)
{
  std::set<Hash256> groups;
  for (const Encoding::WrappedKey& wrap : _record.readers)
  {
    groups.insert(wrap.keyGroup);
  }
  return groups;
}

[[nodiscard]] Bytes Of(const Encoding::SecretKeyBytes& _key)
{
  return {_key.begin(), _key.end()};
}

/// An epoch's record as another device makes one, with a key the test knows. Its wraps use randomness of the test.
struct MadeEpoch
{
  Bytes record;
  Hash256 name{};
  Bytes key;
};

[[nodiscard]] MadeEpoch MakeEpoch(const Household& _house, std::size_t _signer, const Hash256& _object,
                                  std::initializer_list<std::size_t> _readers, std::uint8_t _keyByte = 0x4B)
{
  Encoding::EpochKey key;
  std::ranges::fill(key.Fill(), _keyByte);
  const Household::Chain& chain = _house.chains[_signer];
  Encoding::EpochRecord record{.head = {.object = _object,
                                        .signer = _house.devices[_signer].Signer(),
                                        .place = {.number = chain.end.number + 1, .previous = chain.end.hash},
                                        .position = _house.position,
                                        .hostingDecisions = {},
                                        .keyCommitment = Crypto::CommitToEpochKey(key)},
                               .recovery = {},
                               .readers = {}};
  const Hash256 context = Encoding::WrapContextOf(record.head).value_or(Hash256{});
  std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
  random.fill(0x52);
  record.recovery =
    Encoding::WrapEpochKey(context, Household::Wrapping(Household::RECOVERY_KEY), key, random).value_or(Encoding::WrappedKey{});
  for (const std::size_t reader : _readers)
  {
    random.fill(static_cast<std::uint8_t>(0x60 + reader));
    record.readers.push_back(Encoding::WrapEpochKey(context, Household::Wrapping(Household::UnwrappingNumber(reader)), key, random)
                               .value_or(Encoding::WrappedKey{}));
  }
  std::ranges::sort(record.readers, {}, &Encoding::WrappedKey::keyGroup);
  MadeEpoch made{.record = *Encoding::WriteEpochRecord(record), .name = {}, .key = KeyBytes(key)};
  made.name = Crypto::HashOf(Crypto::HashKind::EpochRecord, made.record);
  return made;
}

void Refused(const Encoding::RuntimeToBrokerAnswer& _answer, ServiceDetail _detail, Outcome _outcome = Outcome::Rejected)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(_answer.outcome));
  Assert::AreEqual(static_cast<std::uint32_t>(_detail), _answer.detail);
}

} // namespace

TEST_CLASS(EpochTests)
{
public:
  TEST_METHOD(AnEpochIsStartedOnceAndEveryReaderOpensIt)
  {
    Home home;
    home.Start();
    const std::uint64_t before = home.Store().Number();
    const Encoding::EpochFound found = home.Find(home.house.counter);
    Assert::IsTrue(found.writer == home.house.devices[CENTER].name);
    Assert::AreEqual(before + 1, home.Store().Number(), L"the record is an item of the device's chain");
    Assert::IsFalse(home.Store().isBroken);

    const Encoding::EpochRecord record = RecordOf(home.Store(), found.epoch);
    Assert::IsTrue(record.head.object == home.house.counter && record.head.position == home.house.position);
    Assert::IsTrue(record.head.hostingDecisions.empty());
    // Your home devices read it, and the node that hosts nothing of it does not.
    Assert::IsTrue(ReadersOf(record) == std::set{Household::UnwrappingGroup(CENTER), Household::UnwrappingGroup(LAPTOP)});
    Assert::IsTrue(OpenedBy(record, Household::UnwrappingNumber(CENTER)) == Of(found.key));
    Assert::IsTrue(OpenedBy(record, Household::UnwrappingNumber(LAPTOP)) == Of(found.key));
    Assert::IsTrue(OpenedBy(record, Household::RECOVERY_KEY) == Of(found.key), L"the recovery key does not open it");
    Assert::IsFalse(OpenedBy(record, Household::UnwrappingNumber(EDGE)).has_value());
    // The key lies nowhere in what the store was given.
    const Bytes stored = home.Store().epochs.at(found.epoch);
    Assert::IsTrue(std::ranges::search(stored, found.key).empty(), L"the key is in the record as it is");

    // It is found again, and after a restart too: no second epoch and no second number.
    Assert::IsTrue(home.Find(home.house.counter) == found);
    home.machine.CutPower();
    home.Start();
    Assert::IsTrue(home.Find(home.house.counter) == found);
    Assert::IsTrue(home.Find(home.house.counter, found.epoch).key == found.key);
    Assert::AreEqual(before + 1, home.Store().Number());
    Assert::AreEqual(std::size_t{1}, home.Store().epochs.size());
  }

  TEST_METHOD(ANodeThatHostsReadsAndWrites)
  {
    Home home;
    home.Start();
    const Encoding::EpochFound found = home.Find(home.house.starter);
    const Encoding::EpochRecord record = RecordOf(home.Store(), found.epoch);
    Assert::IsTrue(ReadersOf(record) ==
                   std::set{Household::UnwrappingGroup(CENTER), Household::UnwrappingGroup(LAPTOP), Household::UnwrappingGroup(EDGE)});
    Assert::IsTrue(record.head.hostingDecisions == std::vector{Encoding::NameOf(home.starterHosting)});
    Assert::IsTrue(OpenedBy(record, Household::UnwrappingNumber(EDGE)) == Of(found.key));

    // The node itself starts one for what it hosts, and for nothing else.
    Home edge(EDGE);
    edge.Start();
    const Encoding::EpochFound own = edge.Find(edge.house.starter);
    Assert::IsTrue(own.writer == edge.house.devices[EDGE].name);
    Assert::IsTrue(ReadersOf(RecordOf(edge.Store(), own.epoch)) == ReadersOf(record));
    Refused(edge.Ask(edge.house.counter), ServiceDetail::NotAHost);
    Assert::IsTrue(edge.machine.Ask(0, edge.Version(edge.house.starter, 6, own)).outcome == Outcome::Done);
  }

  TEST_METHOD(ARemovedDeviceIsNotInTheNextEpoch)
  {
    Home home;
    home.Start();
    const Encoding::EpochFound first = home.Find(home.house.counter);
    Assert::IsTrue(home.machine.Ask(0, home.Version(home.house.counter, 2, first)).outcome == Outcome::Done);

    const Hash256 removal =
      home.Tell(Encoding::RemoveDevice{.device = home.house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    // What was sealed before the removal came in is not signed any more: the runtime finds an epoch again.
    const std::uint64_t before = home.Store().Number();
    const auto late = home.machine.Ask(0, home.Version(home.house.counter, 2, first));
    Assert::AreEqual(DetailOf(ServiceDetail::EpochEnded), late.detail);
    Assert::IsTrue(late.outcome == Outcome::Rejected);
    Assert::AreEqual(before, home.Store().Number());

    const Encoding::EpochFound second = home.Find(home.house.counter);
    Assert::IsTrue(second.epoch != first.epoch && second.key != first.key);
    const Encoding::EpochRecord record = RecordOf(home.Store(), second.epoch);
    Assert::IsTrue(ReadersOf(record) == std::set{Household::UnwrappingGroup(CENTER)});
    Assert::IsFalse(OpenedBy(record, Household::UnwrappingNumber(LAPTOP)).has_value(), L"the removed device opens the new epoch");
    Assert::IsTrue(record.head.position == Encoding::LogPosition{removal}, L"the record cites the removal and nothing else");
    Assert::IsTrue(home.machine.Ask(0, home.Version(home.house.counter, 2, second)).outcome == Outcome::Done);
    // What it wrote before is still read, by whoever holds the old key.
    Assert::IsTrue(home.Find(home.house.counter, first.epoch).key == first.key);
    // And the same after a restart, when the broker has to find it all in the store.
    home.machine.CutPower();
    home.Start();
    Assert::IsTrue(home.Find(home.house.counter) == second);
  }

  TEST_METHOD(AHostThatLeftIsNotInTheNextEpoch)
  {
    Home home;
    // A decision that runs out soon, for the same host.
    home.Store().credentials.clear();
    for (const Credential& certificate :
         {home.house.devices[CENTER].certificate, home.house.devices[EDGE].certificate, home.house.devices[LAPTOP].certificate})
    {
      home.Store().credentials.push_back(certificate);
    }
    home.Store().credentials.push_back(home.house.released);
    home.Store().credentials.push_back(
      home.house.Hosting(CENTER, home.house.starter, EDGE, home.house.task, {.expiresAtNanoseconds = WALL_START + HOUR}));
    home.Start();
    const Encoding::EpochFound first = home.Find(home.house.starter);
    Assert::IsTrue(ReadersOf(RecordOf(home.Store(), first.epoch)).contains(Household::UnwrappingGroup(EDGE)));
    home.machine.SetWallClock(WALL_START + 2 * HOUR);
    const Encoding::EpochFound second = home.Find(home.house.starter);
    Assert::IsTrue(second.epoch != first.epoch);
    const Encoding::EpochRecord record = RecordOf(home.Store(), second.epoch);
    Assert::IsFalse(ReadersOf(record).contains(Household::UnwrappingGroup(EDGE)), L"a node that hosts no longer reads the new epoch");
    Assert::IsTrue(record.head.hostingDecisions.empty());
  }

  TEST_METHOD(ARotatedRecoveryKeyBeginsAnEpoch)
  {
    Home home;
    home.Start();
    const Encoding::EpochFound first = home.Find(home.house.counter);
    home.Tell(Encoding::RotateRecoveryKey{.recoveryKey = Household::Wrapping(5)});
    const Encoding::EpochFound second = home.Find(home.house.counter);
    Assert::IsTrue(second.epoch != first.epoch);
    const Encoding::EpochRecord record = RecordOf(home.Store(), second.epoch);
    Assert::IsTrue(OpenedBy(record, 5) == Of(second.key));
    Assert::IsFalse(OpenedBy(record, Household::RECOVERY_KEY).has_value(), L"the old recovery key opens the new epoch");
  }

  TEST_METHOD(AnEpochAnotherDeviceStartedIsWrittenUnder)
  {
    MadeEpoch made;
    Home home(CENTER, 1,
              [&made](Household& _house)
              {
                made = MakeEpoch(_house, LAPTOP, _house.counter, {CENTER, LAPTOP});
                _house.Extend(LAPTOP, made.name, Encoding::LinkKind::EpochRecord);
              });
    static_cast<void>(home.Store().TakeEpoch(made.record));
    home.Start();
    const std::uint64_t before = home.Store().Number();
    const Encoding::EpochFound found = home.Find(home.house.counter);
    Assert::IsTrue(found.epoch == made.name && Of(found.key) == made.key && found.writer == home.house.devices[CENTER].name);
    Assert::AreEqual(before, home.Store().Number(), L"a second epoch was started");
    Assert::IsTrue(home.machine.Ask(0, home.Version(home.house.counter, 2, found)).outcome == Outcome::Done);
  }

  TEST_METHOD(AnEpochThatIsNotOnItsSignersChainIsReadAndNotWrittenUnder)
  {
    // Whoever made it holds its key. It may be a device that was removed since, or nobody of yours at all.
    const Household plain;
    const MadeEpoch offChain = MakeEpoch(plain, LAPTOP, plain.counter, {CENTER, LAPTOP});
    // One with a reader that the log does not name: somebody else reads what is written under it.
    MadeEpoch withStranger;
    Home home(
      CENTER, 1,
      [&withStranger](Household& _house)
      {
        Encoding::EpochRecord record = *Encoding::ReadEpochRecord(MakeEpoch(_house, LAPTOP, _house.counter, {CENTER, LAPTOP}, 0x4C).record);
        Encoding::EpochKey key;
        std::ranges::fill(key.Fill(), std::uint8_t{0x4C});
        std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
        random.fill(0x53);
        record.readers.push_back(*Encoding::WrapEpochKey(*Encoding::WrapContextOf(record.head), Household::Wrapping(77), key, random));
        std::ranges::sort(record.readers, {}, &Encoding::WrappedKey::keyGroup);
        withStranger.record = *Encoding::WriteEpochRecord(record);
        withStranger.name = Crypto::HashOf(Crypto::HashKind::EpochRecord, withStranger.record);
        _house.Extend(LAPTOP, withStranger.name, Encoding::LinkKind::EpochRecord);
      });
    static_cast<void>(home.Store().TakeEpoch(offChain.record));
    static_cast<void>(home.Store().TakeEpoch(withStranger.record));
    home.Start();
    const std::uint64_t before = home.Store().Number();
    const Encoding::EpochFound found = home.Find(home.house.counter);
    Assert::IsTrue(found.epoch != offChain.name && found.epoch != withStranger.name);
    Assert::AreEqual(before + 1, home.Store().Number());
    Assert::IsTrue(Of(home.Find(home.house.counter, offChain.name).key) == offChain.key);
    // A version that names one of them all the same is not signed.
    for (const Hash256& epoch : {offChain.name, withStranger.name})
    {
      static_cast<void>(home.Find(home.house.counter, epoch));
      const auto refused = home.machine.Ask(0, home.Version(home.house.counter, 2, {.epoch = epoch, .writer = found.writer, .key = {}}));
      Assert::AreEqual(DetailOf(ServiceDetail::EpochEnded), refused.detail);
    }
    // Nor one that another device is said to have sealed.
    const auto refused = home.machine.Ask(
      0, home.Version(home.house.counter, 2, {.epoch = found.epoch, .writer = home.house.devices[LAPTOP].name, .key = {}}));
    Assert::AreEqual(DetailOf(ServiceDetail::EpochEnded), refused.detail);
  }

  TEST_METHOD(AKeyIsHandedOutForItsOwnObjectAlone)
  {
    Home home;
    home.Start();
    const Encoding::EpochFound found = home.Find(home.house.counter);
    // Under another object's name it is not, whoever may read either.
    const auto other = home.Ask(home.house.starter, found.epoch);
    Assert::IsTrue(other.outcome == Outcome::Rejected && other.detail == DetailOf(PCode::Detail::BadValue));
    home.machine.CutPower();
    home.Start();
    const auto again = home.Ask(home.house.starter, found.epoch);
    Assert::IsTrue(again.outcome == Outcome::Rejected && again.detail == DetailOf(PCode::Detail::BadValue));
    Refused(home.Ask(home.house.counter, Filled(0x99)), ServiceDetail::NotHere);
    Refused(home.Ask(Filled(0x98), found.epoch), ServiceDetail::NotHere);
  }

  TEST_METHOD(ALaterHostIsGivenTheKeyByAHomeDevice)
  {
    // The counter's epoch began when only the center read it. Since then it was placed on the edge.
    MadeEpoch made;
    Household house = Prepared(
      [&made](Household& _house)
      {
        made = MakeEpoch(_house, CENTER, _house.counter, {CENTER});
        _house.Extend(CENTER, made.name, Encoding::LinkKind::EpochRecord);
      });
    const Credential hosting = house.Hosting(CENTER, house.counter, EDGE, house.task);
    Machine machine(house, {EDGE, CENTER});
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      machine.At(place).store.credentials.push_back(hosting);
      static_cast<void>(machine.At(place).store.TakeEpoch(made.record));
    }
    machine.Start();
    const StoreStandIn& edge = machine.At(0).store;
    const StoreStandIn& center = machine.At(1).store;
    const std::uint64_t before = center.Number();

    // The center has heard of the log from nobody but the asker, so it hands no key over yet.
    machine.ReadLogOf(1, house.devices[EDGE].name);
    const auto early = machine.Ask(0, Encoding::FindEpoch{.object = house.counter, .epoch = made.name});
    Assert::IsTrue(early.outcome != Outcome::Done && center.grants.empty(), L"a key was handed over on the asker's word alone");
    machine.ReadLogOf(1, house.devices[LAPTOP].name);

    const auto asked = machine.Ask(0, Encoding::FindEpoch{.object = house.counter, .epoch = made.name});
    Assert::IsTrue(asked.outcome == Outcome::Done, L"the host was not given the key");
    Assert::IsTrue(Of(ResultOf<Encoding::EpochFound>(asked).key) == made.key);
    // The grant is an item of the center's chain, and both keep it.
    Assert::AreEqual(before + 1, center.Number());
    Assert::AreEqual(std::size_t{1}, center.grants.size());
    Assert::IsTrue(edge.grants == center.grants);
    const auto grant = Encoding::ReadKeyGrant(edge.grants.begin()->second);
    Assert::IsTrue(grant->head.epoch == made.name && grant->head.hostingDecision == Encoding::NameOf(hosting));
    Assert::IsTrue(grant->reader.keyGroup == Household::UnwrappingGroup(EDGE));
    Assert::IsFalse(edge.isBroken || center.isBroken);

    // The host writes under it now, and after a restart it asks nobody again.
    const auto found = machine.Ask(0, Encoding::FindEpoch{.object = house.counter, .epoch = {}});
    Assert::IsTrue(ResultOf<Encoding::EpochFound>(found).epoch == made.name);
    machine.CutPower();
    machine.At(0).runtimeAsked.clear();
    machine.Start();
    const auto again = machine.Ask(0, Encoding::FindEpoch{.object = house.counter, .epoch = made.name});
    Assert::IsTrue(Of(ResultOf<Encoding::EpochFound>(again).key) == made.key);
    Assert::AreEqual(before + 1, center.Number(), L"a second grant was signed");
  }

  TEST_METHOD(TheStoreIsToldOfEveryGrantThatOpenedSinceTheStart)
  {
    // The store counts another device's grant as a key only once this broker has opened it (finding 46), and forgets that
    // when it ends.
    MadeEpoch made;
    Household house = Prepared(
      [&made](Household& _house)
      {
        made = MakeEpoch(_house, CENTER, _house.counter, {CENTER});
        _house.Extend(CENTER, made.name, Encoding::LinkKind::EpochRecord);
      });
    const Credential hosting = house.Hosting(CENTER, house.counter, EDGE, house.task);
    Machine machine(house, {EDGE, CENTER});
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      machine.At(place).store.credentials.push_back(hosting);
      static_cast<void>(machine.At(place).store.TakeEpoch(made.record));
    }
    machine.Start();
    machine.ReadLogOf(1, house.devices[LAPTOP].name);
    StoreStandIn& edge = machine.At(0).store;
    const auto ask = [&]
    {
      const auto found = machine.Ask(0, Encoding::FindEpoch{.object = house.counter, .epoch = made.name});
      Assert::IsTrue(Of(ResultOf<Encoding::EpochFound>(found).key) == made.key);
    };
    ask();
    Assert::AreEqual(std::size_t{1}, edge.grantsToldCount);
    ask();
    Assert::AreEqual(std::size_t{1}, edge.grantsToldCount, L"it was told of the same one twice");

    machine.CutPower();
    machine.At(0).runtimeAsked.clear();
    edge.refusesGrants = true;
    machine.Start();
    ask();
    Assert::AreEqual(std::size_t{2}, edge.grantsToldCount, L"the store was not told after the start");
    // It did not take it, and the key was handed out all the same. The next question tells it again.
    edge.refusesGrants = false;
    ask();
    ask();
    Assert::AreEqual(std::size_t{3}, edge.grantsToldCount);
  }

  TEST_METHOD(AKeyIsWrappedAgainOnlyForWhoMayRead)
  {
    // The test plays the edge, and asks the center.
    Home home;
    home.Start();
    const Encoding::EpochFound counter = home.Find(home.house.counter);
    const Encoding::EpochFound starter = home.Find(home.house.starter);
    const std::uint64_t before = home.Store().Number();
    const auto ask = [&home](const Hash256& _object, const Hash256& _epoch)
    {
      const auto ended =
        home.machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerKeyAsk{.object = _object, .epoch = _epoch}));
      Assert::IsTrue(ended.outcome == Session::RequestOutcome::Answered);
      return std::get<Encoding::PeerKeyAnswer>(*Encoding::ReadPeerAnswer(ended.answer));
    };
    // The counter is not placed on the edge, so its key is not for it. Nor under the name of an object that is.
    Assert::IsTrue(ask(home.house.counter, counter.epoch).outcome == Outcome::Rejected,
                   L"the key of an object that is not placed on the node was wrapped for it");
    Assert::IsTrue(ask(home.house.starter, counter.epoch).outcome == Outcome::Rejected);
    Assert::IsTrue(ask(home.house.starter, Filled(0x99)).outcome == Outcome::Rejected);
    Assert::AreEqual(before, home.Store().Number());

    // A key is handed over only while this device's view of the log is fresh, and the asker's own word does not make it so.
    const auto stale = ask(home.house.starter, starter.epoch);
    Assert::IsTrue(stale.outcome == Outcome::Rejected && stale.detail == DetailOf(ServiceDetail::ViewNotFresh));
    home.machine.ReadLogOf(0, home.house.devices[EDGE].name);
    Assert::IsTrue(ask(home.house.starter, starter.epoch).detail == DetailOf(ServiceDetail::ViewNotFresh));
    home.machine.ReadLogOf(0, home.house.devices[LAPTOP].name);
    const Encoding::PeerKeyAnswer granted = ask(home.house.starter, starter.epoch);
    Assert::IsTrue(granted.outcome == Outcome::Done);
    const auto grant = Encoding::ReadKeyGrant(granted.grant);
    const Crypto::XWingPrivateKey edge(Household::UnwrappingSeed(Household::UnwrappingNumber(EDGE)));
    const auto key = Encoding::OpenEpochKey(*Encoding::WrapContextOf(grant->head), RecordOf(home.Store(), starter.epoch).head.keyCommitment,
                                            edge, grant->reader);
    Assert::IsTrue(key.has_value() && KeyBytes(*key) == Of(starter.key));
    Assert::AreEqual(before + 1, home.Store().Number());
    // Asked again, it gives the same grant and signs nothing.
    Assert::IsTrue(ask(home.house.starter, starter.epoch).grant == granted.grant);
    // A day and more later, with no word of the log since, it gives nothing.
    home.machine.SetWallClock(WALL_START + 25 * HOUR);
    Assert::IsTrue(ask(home.house.starter, starter.epoch).detail == DetailOf(ServiceDetail::ViewNotFresh));
    home.machine.ReadLogOf(0, home.house.devices[LAPTOP].name);
    Assert::IsTrue(ask(home.house.starter, starter.epoch).grant == granted.grant);
    Assert::AreEqual(before + 1, home.Store().Number());
    Assert::IsFalse(home.Store().isBroken);

    // Once the edge is suspended it is given nothing.
    static_cast<void>(home.machine.AskAsStore(0, Encoding::TakeKeyEvents{{home.house.Suspension(LAPTOP, EDGE, {})}}));
    home.Store().grants.clear();
    const auto ended = home.machine.AskAsStranger(
      0, *Encoding::WritePeerRequest(Encoding::PeerKeyAsk{.object = home.house.starter, .epoch = starter.epoch}));
    // The broker no longer speaks with it at all, or answers that it gives nothing.
    Assert::IsTrue(ended.outcome != Session::RequestOutcome::Answered ||
                   std::get<Encoding::PeerKeyAnswer>(*Encoding::ReadPeerAnswer(ended.answer)).outcome == Outcome::Rejected);
    Assert::IsTrue(home.Store().grants.empty());
  }

  TEST_METHOD(ANodeHandsNoKeyOn)
  {
    Home edge(EDGE);
    edge.Start();
    const Encoding::EpochFound starter = edge.Find(edge.house.starter);
    const auto ended = edge.machine.AskAsStranger(
      0, *Encoding::WritePeerRequest(Encoding::PeerKeyAsk{.object = edge.house.starter, .epoch = starter.epoch}));
    Assert::IsTrue(std::get<Encoding::PeerKeyAnswer>(*Encoding::ReadPeerAnswer(ended.answer)).outcome == Outcome::Rejected);
  }

  TEST_METHOD(AGeneratorThatRepeatsGivesNoKeyAndNoWrapTwice)
  {
    // A machine that is put back to an earlier state may give the same random bytes again. Two runs from one seed do.
    const auto started = [](Home& _home)
    {
      _home.Start();
      const Encoding::EpochFound found = _home.Find(_home.house.counter);
      return std::pair{found, _home.Store().epochs.at(found.epoch)};
    };
    Home one(CENTER, 7);
    Home same(CENTER, 7);
    const auto first = started(one);
    Assert::IsTrue(started(same) == first, L"the simulated generator does not repeat itself, so this test shows nothing");

    // The same bytes again, on a chain that has gone on by one item: as after a store that kept more than the generator.
    Home later(CENTER, 7, [](Household& _house) { _house.Extend(CENTER, Filled(0x77), Encoding::LinkKind::Change); });
    const auto second = started(later);
    Assert::IsTrue(second.first.key != first.first.key, L"two epochs have one key");
    const Encoding::EpochRecord before = *Encoding::ReadEpochRecord(first.second);
    const Encoding::EpochRecord after = *Encoding::ReadEpochRecord(second.second);
    const auto encapsulation = [](const Encoding::WrappedKey& _wrap)
    { return Bytes(_wrap.bytes.begin(), _wrap.bytes.begin() + static_cast<std::ptrdiff_t>(Crypto::XWING_CIPHERTEXT_BYTES)); };
    std::set<Bytes> seen;
    for (const Encoding::EpochRecord* record : {&before, &after})
    {
      Assert::IsTrue(seen.insert(encapsulation(record->recovery)).second, L"two wraps were made with the same randomness");
      for (const Encoding::WrappedKey& wrap : record->readers)
      {
        Assert::IsTrue(seen.insert(encapsulation(wrap)).second, L"two wraps were made with the same randomness");
      }
    }
  }

  TEST_METHOD(AStoreThatWasPutBackGivesNoKeyAgainToOtherReaders)
  {
    // A machine put back to an earlier state starts the next epoch at a place of its chain that held another one, and its
    // generator may give the bytes it gave then. The key is then the same only if every reader is: a device that was
    // removed in between holds nothing that opens what is written afterwards.
    const std::array<std::uint8_t, Crypto::CONTENT_KEY_BYTES> fresh = Filled(0x41);
    Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES> hedging;
    std::ranges::copy(Filled(0x42), hedging.Fill().begin());
    const Hash256 draft = Filled(0x43);
    const Hash256 recovery = Filled(0x44);
    const std::vector<Hash256> both{Filled(0x45), Filled(0x46)};
    const auto key = [&](const Hash256& _draft, const Hash256& _recovery, const std::vector<Hash256>& _readers)
    {
      Encoding::EpochKey made;
      BrokerCore::EpochKeys::DeriveEpochKey(fresh, hedging, _draft, _recovery, _readers, made);
      return Bytes(made.View().begin(), made.View().end());
    };
    const Bytes first = key(draft, recovery, both);
    Assert::IsTrue(key(draft, recovery, both) == first, L"the same bytes, place and readers give the same key, which shows nothing new");
    Assert::IsTrue(key(draft, recovery, {both[0]}) != first, L"a reader fewer, and the key is the one that reader has");
    Assert::IsTrue(key(draft, recovery, {both[0], both[1], Filled(0x47)}) != first, L"a reader more");
    Assert::IsTrue(key(draft, Filled(0x48), both) != first, L"another recovery key");
    Assert::IsTrue(key(Filled(0x49), recovery, both) != first, L"another object, signer, place, position or hosting set");
    Assert::IsTrue(key(draft, both[0], {recovery, both[1]}) != first, L"the recovery key is not one of the readers");
  }

  TEST_METHOD(ThePowerFailsWhileAnEpochStarts)
  {
    bool isOver = false;
    // Every third step: each of them is a place where the power may fail, and a run of all takes a minute.
    for (std::size_t stepCount = 0; !isOver; stepCount += 3)
    {
      Home home;
      const std::uint64_t before = home.Store().Number();
      home.machine.Start();
      auto& asked = home.machine.At(0).runtimeAsked;
      asked.push_back({.request = Encoding::FindEpoch{.object = home.house.counter, .epoch = {}}, .timeLeftNanoseconds = 20 * SECOND});
      for (std::size_t step = 0; step < stepCount && asked.front().end.index() == 0; ++step)
      {
        static_cast<void>(home.machine.Simulation().Step());
      }
      isOver = asked.front().end.index() != 0;
      std::optional<Encoding::EpochFound> told;
      if (const auto* answer = std::get_if<Encoding::RuntimeToBrokerAnswer>(&asked.front().end))
      {
        told = ResultOf<Encoding::EpochFound>(*answer);
      }
      home.machine.CutPower();
      asked.clear();
      // What the runtime was told of is in the store, with its number.
      Assert::IsTrue(!told || home.Store().epochs.contains(told->epoch));
      home.Start();
      const Encoding::EpochFound found = home.Find(home.house.counter);
      Assert::IsTrue(!told || *told == found, L"an epoch that was handed out is not found again");
      Assert::AreEqual(std::size_t{1}, home.Store().epochs.size(), L"a crash left a second epoch");
      Assert::AreEqual(before + 1, home.Store().Number());
      Assert::IsTrue(home.machine.Ask(0, home.Version(home.house.counter, 2, found)).outcome == Outcome::Done);
      Assert::IsFalse(home.Store().isBroken);
    }
  }

  TEST_METHOD(TheKeepingKeyIsTheDevicesOwn)
  {
    const auto keeping = [](Home& _home)
    { return ResultOf<Encoding::KeepingKeyFound>(_home.machine.Ask(0, Encoding::FindKeepingKey{})).key; };
    Home center;
    center.Start();
    const Encoding::SecretKeyBytes first = keeping(center);
    Assert::IsTrue(first != Encoding::SecretKeyBytes{});
    center.machine.CutPower();
    center.Start();
    Assert::IsTrue(keeping(center) == first, L"what was kept before the restart can't be opened");
    Home edge(EDGE);
    edge.Start();
    Assert::IsTrue(keeping(edge) != first);
    Assert::AreEqual(std::size_t{0}, center.Store().epochs.size());
  }

  TEST_METHOD(ADeviceWithoutItsUnwrappingKeyDoesNotStart)
  {
    Home home;
    Encoding::DeviceKeys keys = home.house.KeysOf(CENTER);
    keys.unwrappingKeys = {Encoding::SigningSecret(Household::WRAPPING, Household::UnwrappingSeed(Household::UnwrappingNumber(LAPTOP)))};
    home.Store().brokerValues[Encoding::KEPT_DEVICE_KEYS] = *Encoding::WriteDeviceKeys(keys);
    home.machine.Start();
    Assert::IsTrue(home.machine.RunUntil([&home] { return home.machine.At(0).exitStatus.has_value(); }), L"it did not end");
    Assert::AreEqual(BrokerCore::EXIT_NOT_STARTED, Held(home.machine.At(0).exitStatus));
    Assert::IsTrue(home.machine.HasSaid("unwrapping key is not the one"));
  }
};

} // namespace Neuron::BrokerCoreTests
