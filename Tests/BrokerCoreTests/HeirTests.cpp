// Tests/BrokerCoreTests/HeirTests.cpp
//
// A device that decides after another was removed (ADR-077): where its order begins, what of the removed device's
// writes still counts, and what the broker tells the store with each write.
#include "pch.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/OwnerRequest.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::ChangeVerdict;
using Encoding::ServiceDetail;
using PCode::Outcome;

/// A household whose center has written the ledger it decides twice. Made once for a test, since signing takes most of
/// a run's time.
struct Written
{
  /// With other items: between the two writes the center sent a call, made a backup and handed a key on, each of which
  /// took a number of its chain and is an item that no other device's store keeps (ADR-129).
  explicit Written(bool _withOtherItems = false)
  {
    first = CenterWrites(house.ledger);
    if (_withOtherItems)
    {
      house.Extend(CENTER, Filled(0x71), Encoding::LinkKind::Call);
      house.Extend(CENTER, Filled(0x72), Encoding::LinkKind::BackupManifest);
      house.Extend(CENTER, Filled(0x73), Encoding::LinkKind::KeyGrant);
    }
    second = CenterWrites(Crypto::HashOf(Crypto::HashKind::Change, first));
  }

  Household house;
  Bytes first;
  Bytes second;

private:
  /// A write of the center's to the ledger, as the next link of its chain.
  [[nodiscard]] Bytes CenterWrites(const Hash256& _follows)
  {
    const Household::Chain& chain = house.chains[CENTER];
    Bytes change =
      *Encoding::WriteChange({.signer = house.devices[CENTER].Signer(),
                              .place = {.number = chain.end.number + 1, .previous = chain.end.hash},
                              .position = house.position,
                              .delegation = {},
                              .intent = {},
                              .body = Encoding::WriteObject{.object = house.ledger, .follows = {_follows}, .manifest = Filled(0x61)}});
    house.Extend(CENTER, Crypto::HashOf(Crypto::HashKind::Change, change), Encoding::LinkKind::Change);
    return change;
  }
};

/// The laptop's broker in that household.
struct Heirs
{
  explicit Heirs(const Written& _written)
    : house(_written.house),
      first(_written.first),
      second(_written.second),
      machine(house, {LAPTOP})
  {
    Store().writes[house.ledger] = {first, second};
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

  [[nodiscard]] static Hash256 NameOf(const Bytes& _change)
  {
    return Crypto::HashOf(Crypto::HashKind::Change, _change);
  }

  [[nodiscard]] static Bytes Request(const Encoding::IdentityRequest& _request)
  {
    return *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)});
  }
  [[nodiscard]] Encoding::IdentityResult Ask(const Encoding::IdentityRequest& _request)
  {
    const auto answer = machine.Ask(0, Encoding::OwnerAsks{Request(_request)});
    const auto read = Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(read->outcome));
    return *Encoding::ReadIdentityResult(read->body);
  }

  /// The removal of the center with this device as its heir, prepared by the broker and signed by a root key.
  [[nodiscard]] Encoding::SignedRecord SignedRemoval()
  {
    const auto prepared = std::get<Encoding::EventPrepared>(
      Ask(Encoding::AskPrepare{.rootKey = house.rootKeys[0].Name(),
                               .wish = Encoding::RemoveWish{.device = house.devices[CENTER].name, .isInherited = true, .keeps = {}}}));
    removal = *Encoding::ReadKeyEvent(prepared.event);
    return {.record = prepared.event, .signatures = house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event))};
  }

  /// Removes the center with this device as its heir, as the person at the screen does with a root key.
  void Inherit()
  {
    const auto submitted = std::get<Encoding::EventSubmitted>(Ask(Encoding::AskSubmit{SignedRemoval()}));
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
  }

  [[nodiscard]] Encoding::CommitVersion Version(const Hash256& _follows)
  {
    const auto epoch = machine.Ask(0, Encoding::FindEpoch{.object = house.ledger, .epoch = {}});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(epoch.outcome));
    const auto& found = ResultOf<Encoding::EpochFound>(epoch);
    return {.object = house.ledger,
            .follows = {_follows},
            .delegation = {},
            .intent = {},
            .objectType = 3,
            .contentVersion = 1,
            .chunks = {{.address = Filled(1), .epoch = found.epoch, .writer = found.writer}},
            .served = {},
            .kept = {}};
  }

  /// Asks without waiting, runs until the store has taken this many commits more or the answer is there, and cuts the
  /// power. Whether the answer was there first. The broker is started again either way.
  [[nodiscard]] bool CrashWhile(Encoding::RuntimeToBroker _request, std::size_t _commitCount)
  {
    const std::size_t before = Store().commitCount;
    auto& asked = machine.At(0).runtimeAsked;
    asked.push_back({.request = std::move(_request), .timeLeftNanoseconds = 20 * SECOND});
    const auto hasEnded = [&asked] { return asked.back().end.index() != 0; };
    static_cast<void>(machine.RunUntil([&] { return hasEnded() || Store().commitCount >= before + _commitCount; }));
    const bool wasAnswered = hasEnded();
    machine.CutPower();
    asked.clear(); // the runtime went with the power
    machine.Start();
    return wasAnswered;
  }

  /// The writes of this device to the ledger that the store holds.
  [[nodiscard]] std::vector<Bytes> Own() const
  {
    const std::vector<Bytes>& held = Store().writes.at(house.ledger);
    return {held.begin() + 2, held.end()};
  }

  /// A version of the ledger as the runtime asks for one, after what it read as the head.
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Write(const Hash256& _follows)
  {
    return machine.Ask(0, Version(_follows));
  }

  [[nodiscard]] std::vector<ChangeVerdict> Judge(std::vector<Bytes> _changes)
  {
    return ResultOf<Encoding::ChangesJudged>(machine.Ask(0, Encoding::JudgeChanges{std::move(_changes)})).verdicts;
  }

  /// The head of the ledger as the broker stated it to the store, which it does beside its answer.
  [[nodiscard]] Hash256 StatedHead()
  {
    Assert::IsTrue(machine.RunUntil([this] { return Store().statedHeads.contains(house.ledger); }), L"no head was stated");
    return Store().statedHeads.at(house.ledger);
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  const Household& house;
  const Bytes& first;
  const Bytes& second;
  Encoding::KeyEvent removal;
  Machine machine;
};

} // namespace

TEST_CLASS(HeirTests)
{
public:
  TEST_METHOD(AnHeirWritesWhereTheDeviceBeforeItIsRefused)
  {
    const Written written;
    Heirs heirs(written);
    heirs.Start();
    const Hash256 first = Heirs::NameOf(heirs.first);
    const Hash256 second = Heirs::NameOf(heirs.second);
    Assert::IsTrue(heirs.Judge({heirs.first, heirs.second}) == std::vector{ChangeVerdict::Admitted, ChangeVerdict::Admitted});
    Assert::AreEqual(DetailOf(ServiceDetail::NotDecidedHere), heirs.Write(second).detail);

    heirs.Inherit();
    // The heir begins where its store holds all that the center made, which here is all of it.
    const auto& removed = std::get<Encoding::RemoveDevice>(heirs.removal.body);
    const Encoding::Heir& heir = Held(removed.heir);
    Assert::IsTrue(heir.device == heirs.house.devices[LAPTOP].name);
    Assert::IsTrue(heir.start == heirs.house.chains[CENTER].end && removed.cut == heir.start);
    Assert::IsTrue(heirs.Judge({heirs.first, heirs.second}) == std::vector{ChangeVerdict::Admitted, ChangeVerdict::Admitted});

    // A version that does not follow the end of the order is told where that is, and so is the store.
    const auto missed = heirs.Write(first);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Conflict), static_cast<std::uint32_t>(missed.outcome));
    Assert::AreEqual(DetailOf(ServiceDetail::HeadsMoved), missed.detail);
    Assert::IsTrue(ResultOf<Encoding::VersionCommitted>(missed).refusal.heads == std::vector{second});
    Assert::IsTrue(heirs.StatedHead() == second);

    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(second).outcome));
    Assert::IsTrue(heirs.Store().inheritedHeads == std::vector{second});
    const Bytes own = heirs.Store().changes.back();
    Assert::IsTrue(Encoding::ReadChange(own)->position ==
                   Encoding::LogPosition{Crypto::HashOf(Crypto::HashKind::KeyEvent, *Encoding::WriteKeyEvent(heirs.removal))});
    Assert::IsTrue(heirs.Judge({own}) == std::vector{ChangeVerdict::Admitted});

    // The next one follows the heir's own, and a second after the same write is none.
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Conflict), static_cast<std::uint32_t>(heirs.Write(second).outcome));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(Heirs::NameOf(own)).outcome));
    Assert::IsTrue(heirs.Store().inheritedHeads == std::vector{second, Heirs::NameOf(own)});
    Assert::IsFalse(heirs.Store().isBroken);
  }

  // P48: the removed device sent a call, made a backup and handed a key on between its writes. Its chain is worked out
  // with what each item is, the heir starts at its end, and the heir's next write follows the removed device's last.
  TEST_METHOD(AnHeirGoesOnAfterACallABackupAndAGrantOfTheRemovedDevice)
  {
    const Written written(true);
    Heirs heirs(written);
    heirs.Start();
    const Hash256 second = Heirs::NameOf(heirs.second);
    const Household::Chain& chain = heirs.house.chains[CENTER];
    Assert::IsTrue(chain.items[chain.items.size() - 2].kind == Encoding::LinkKind::KeyGrant);
    heirs.Inherit();
    const auto& removed = std::get<Encoding::RemoveDevice>(heirs.removal.body);
    Assert::IsTrue(Held(removed.heir).start == chain.end && removed.cut == chain.end);
    Assert::IsTrue(heirs.Judge({heirs.first, heirs.second}) == std::vector{ChangeVerdict::Admitted, ChangeVerdict::Admitted});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(second).outcome));
    Assert::IsTrue(heirs.Store().inheritedHeads == std::vector{second});
    Assert::IsTrue(heirs.Judge({heirs.Store().changes.back()}) == std::vector{ChangeVerdict::Admitted});
    Assert::IsFalse(heirs.Store().isBroken);
  }

  TEST_METHOD(WhatTheRemovedDeviceWroteAboveTheHeirsStartIsHeld)
  {
    const Written written;
    Heirs heirs(written);
    // This device's store holds the center's chain as far as its first write and no further.
    const std::uint64_t firstNumber = heirs.house.chains[CENTER].end.number - 1;
    heirs.Store().heldThrough[heirs.house.devices[CENTER].name] = firstNumber;
    heirs.Start();
    heirs.Inherit();
    const auto& removed = std::get<Encoding::RemoveDevice>(heirs.removal.body);
    Assert::AreEqual(firstNumber, Held(removed.heir).start.number);
    Assert::AreEqual(firstNumber + 1, removed.cut.number);

    Assert::IsTrue(heirs.Judge({heirs.first, heirs.second}) == std::vector{ChangeVerdict::Admitted, ChangeVerdict::Held});
    // The store has the held write as the object's head, and the runtime read that.
    const Hash256 first = Heirs::NameOf(heirs.first);
    const auto missed = heirs.Write(Heirs::NameOf(heirs.second));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Conflict), static_cast<std::uint32_t>(missed.outcome));
    Assert::IsTrue(heirs.StatedHead() == first);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(first).outcome));
    Assert::IsTrue(heirs.Judge({heirs.second, heirs.Store().changes.back()}) == std::vector{ChangeVerdict::Held, ChangeVerdict::Admitted});
  }

  TEST_METHOD(AnHeirStartsBeyondVersionsWithoutContentOnlyIfTheLaterVersionIsAdmitted)
  {
    // The store holds the center's first write without its content, and counts it as held because the second is whole
    // (ADR-130). The broker admits the second, so the heir starts at the end.
    const Written written;
    const std::uint64_t firstNumber = written.house.chains[CENTER].end.number - 1;
    {
      Heirs heirs(written);
      heirs.Store().heldThrough[heirs.house.devices[CENTER].name] = firstNumber - 1;
      heirs.Store().heldWithLater[heirs.house.devices[CENTER].name] = {firstNumber + 1, {heirs.second}};
      heirs.Start();
      heirs.Inherit();
      Assert::AreEqual(firstNumber + 1, Held(std::get<Encoding::RemoveDevice>(heirs.removal.body).heir).start.number);
    }
    // A store that names a version the broker does not admit, here a write of the node's that is on no chain, gets the
    // place before the versions without content.
    {
      Heirs heirs(written);
      const Bytes stray = *Encoding::WriteChange(
        {.signer = heirs.house.devices[EDGE].Signer(),
         .place = {.number = 77, .previous = Filled(0x33)},
         .position = heirs.house.position,
         .delegation = {},
         .intent = {},
         .body = Encoding::WriteObject{.object = heirs.house.ledger, .follows = {Heirs::NameOf(heirs.first)}, .manifest = Filled(0x61)}});
      heirs.Store().heldThrough[heirs.house.devices[CENTER].name] = firstNumber - 1;
      heirs.Store().heldWithLater[heirs.house.devices[CENTER].name] = {firstNumber + 1, {heirs.second, stray}};
      heirs.Start();
      heirs.Inherit();
      Assert::AreEqual(firstNumber - 1, Held(std::get<Encoding::RemoveDevice>(heirs.removal.body).heir).start.number);
    }
    // And one that names none gets it too.
    {
      Heirs heirs(written);
      heirs.Store().heldThrough[heirs.house.devices[CENTER].name] = firstNumber - 1;
      heirs.Store().heldWithLater[heirs.house.devices[CENTER].name] = {firstNumber + 1, {}};
      heirs.Start();
      heirs.Inherit();
      Assert::AreEqual(firstNumber - 1, Held(std::get<Encoding::RemoveDevice>(heirs.removal.body).heir).start.number);
    }
  }

  TEST_METHOD(AnHeirWithNothingOfTheRemovedDeviceBeginsAtTheObject)
  {
    const Written written;
    Heirs heirs(written);
    heirs.Store().heldThrough[heirs.house.devices[CENTER].name] = 0;
    heirs.Start();
    heirs.Inherit();
    Assert::IsTrue(Held(std::get<Encoding::RemoveDevice>(heirs.removal.body).heir).start == Encoding::ItemLink{});
    Assert::IsTrue(heirs.Judge({heirs.first, heirs.second}) == std::vector{ChangeVerdict::Held, ChangeVerdict::Held});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(heirs.house.ledger).outcome));
    Assert::IsTrue(heirs.Store().inheritedHeads == std::vector{heirs.house.ledger});
  }

  TEST_METHOD(AnHeirIsNamedForADeviceThatWasRemovedWithoutOne)
  {
    const Written written;
    Heirs heirs(written);
    heirs.Start();
    const Hash256 second = Heirs::NameOf(written.second);
    // The center is removed elsewhere, and no heir is named. What it decided is frozen.
    const Encoding::SignedRecord removal = written.house.RootEvent(Encoding::RemoveDevice{
      .device = written.house.devices[CENTER].name, .cut = written.house.chains[CENTER].end, .heir = {}, .keeps = {}});
    const auto taken = heirs.machine.AskAsStore(0, Encoding::TakeKeyEvents{{removal}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    heirs.Store().events.push_back(removal);
    Assert::AreEqual(DetailOf(ServiceDetail::NotDecidedHere), heirs.Write(second).detail);

    // A root key names this device, and it goes on after what the center wrote.
    const auto prepared = std::get<Encoding::EventPrepared>(heirs.Ask(Encoding::AskPrepare{
      .rootKey = written.house.rootKeys[0].Name(), .wish = Encoding::HeirWish{.removedDevice = written.house.devices[CENTER].name}}));
    const Encoding::KeyEvent event = *Encoding::ReadKeyEvent(prepared.event);
    const auto& naming = std::get<Encoding::NameHeir>(event.body);
    Assert::IsTrue(naming.heir.device == written.house.devices[LAPTOP].name && naming.heir.start == written.house.chains[CENTER].end);
    const auto submitted = std::get<Encoding::EventSubmitted>(heirs.Ask(Encoding::AskSubmit{
      Encoding::SignedRecord{.record = prepared.event,
                             .signatures = written.house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event))}}));
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(second).outcome));
    Assert::IsTrue(heirs.Judge(heirs.Own()) == std::vector{ChangeVerdict::Admitted});
  }

  TEST_METHOD(ACrashAtAnyStepOfARemovalLeavesOneDecider)
  {
    const Written written;
    const Hash256 second = Heirs::NameOf(written.second);
    bool wasAnswered = false;
    for (std::size_t commitCount = 0; !wasAnswered; ++commitCount)
    {
      Heirs heirs(written);
      heirs.Start();
      const Encoding::SignedRecord removal = heirs.SignedRemoval();
      wasAnswered = heirs.CrashWhile(Encoding::OwnerAsks{Heirs::Request(Encoding::AskSubmit{removal})}, commitCount);

      // Either the store holds the removal, and this device decides, or it does not, and nobody but the center does.
      const bool isKept = std::ranges::any_of(heirs.Store().events,
                                              [&removal](const Encoding::SignedRecord& _held) { return _held.record == removal.record; });
      if (!isKept)
      {
        Assert::AreEqual(DetailOf(ServiceDetail::NotDecidedHere), heirs.Write(second).detail);
        const auto submitted = std::get<Encoding::EventSubmitted>(heirs.Ask(Encoding::AskSubmit{removal}));
        Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
      }
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(second).outcome));
      Assert::IsTrue(heirs.Store().inheritedHeads == std::vector{second});
      Assert::IsTrue(heirs.Judge(heirs.Own()) == std::vector{ChangeVerdict::Admitted});
      Assert::IsFalse(heirs.Store().isBroken);
    }
  }

  TEST_METHOD(ACrashAtAnyStepOfAnHeirsWriteLeavesOneOrder)
  {
    const Written written;
    const Hash256 second = Heirs::NameOf(written.second);
    bool wasAnswered = false;
    for (std::size_t commitCount = 0; !wasAnswered; ++commitCount)
    {
      Heirs heirs(written);
      heirs.Start();
      heirs.Inherit();
      wasAnswered = heirs.CrashWhile(heirs.Version(second), commitCount);

      // The write is held or it is not. Started again, the broker continues after whichever is the end, once.
      std::vector<Bytes> own = heirs.Own();
      Assert::IsTrue(own.size() <= 1);
      if (!own.empty())
      {
        Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Conflict), static_cast<std::uint32_t>(heirs.Write(second).outcome));
      }
      const Hash256 head = own.empty() ? second : Heirs::NameOf(own.back());
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(head).outcome));
      own = heirs.Own();
      Assert::IsTrue(heirs.Judge(own) == std::vector(own.size(), ChangeVerdict::Admitted));
      std::vector<Hash256> followed = heirs.Store().inheritedHeads;
      std::ranges::sort(followed);
      Assert::IsTrue(std::ranges::adjacent_find(followed) == followed.end(), L"two writes follow one");
      Assert::IsFalse(heirs.Store().isBroken);
    }
  }
};

} // namespace Neuron::BrokerCoreTests
