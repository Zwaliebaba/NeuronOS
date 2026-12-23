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

/// The laptop's broker, in a household whose center has written the ledger it decides twice.
struct Heirs
{
  Heirs()
    : machine(Written(), {LAPTOP})
  {
    Store().writes[house.ledger] = {first, second};
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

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
    house.Extend(CENTER, NameOf(change));
    return change;
  }

  [[nodiscard]] static Hash256 NameOf(const Bytes& _change)
  {
    return Crypto::HashOf(Crypto::HashKind::Change, _change);
  }

  /// Removes the center with this device as its heir, as the person at the screen does with a root key.
  void Inherit()
  {
    const auto ask = [this](const Encoding::IdentityRequest& _request)
    {
      const auto answer = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                           {.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)})});
      const auto read = Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(read->outcome));
      return *Encoding::ReadIdentityResult(read->body);
    };
    const auto prepared = std::get<Encoding::EventPrepared>(
      ask(Encoding::AskPrepare{.rootKey = house.rootKeys[0].Name(),
                               .wish = Encoding::RemoveWish{.device = house.devices[CENTER].name, .isInherited = true, .keeps = {}}}));
    removal = *Encoding::ReadKeyEvent(prepared.event);
    const auto submitted = std::get<Encoding::EventSubmitted>(ask(Encoding::AskSubmit{Encoding::SignedRecord{
      .record = prepared.event, .signatures = house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event))}}));
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
  }

  /// A version of the ledger as the runtime asks for one, after what it read as the head.
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Write(const Hash256& _follows)
  {
    const auto epoch = machine.Ask(0, Encoding::FindEpoch{.object = house.ledger, .epoch = {}});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(epoch.outcome));
    const auto& found = ResultOf<Encoding::EpochFound>(epoch);
    return machine.Ask(0, Encoding::CommitVersion{.object = house.ledger,
                                                  .follows = {_follows},
                                                  .delegation = {},
                                                  .intent = {},
                                                  .objectType = 3,
                                                  .contentVersion = 1,
                                                  .chunks = {{.address = Filled(1), .epoch = found.epoch, .writer = found.writer}},
                                                  .served = {},
                                                  .kept = {}});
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

  Household house;
  Bytes first;
  Bytes second;
  Encoding::KeyEvent removal;
  Machine machine;

private:
  [[nodiscard]] const Household& Written()
  {
    first = CenterWrites(house.ledger);
    second = CenterWrites(NameOf(first));
    return house;
  }
};

} // namespace

TEST_CLASS(HeirTests)
{
public:
  TEST_METHOD(AnHeirWritesWhereTheDeviceBeforeItIsRefused)
  {
    Heirs heirs;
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

    const auto written = heirs.Write(second);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(written.outcome));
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

  TEST_METHOD(WhatTheRemovedDeviceWroteAboveTheHeirsStartIsHeld)
  {
    Heirs heirs;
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

  TEST_METHOD(AnHeirWithNothingOfTheRemovedDeviceBeginsAtTheObject)
  {
    Heirs heirs;
    heirs.Store().heldThrough[heirs.house.devices[CENTER].name] = 0;
    heirs.Start();
    heirs.Inherit();
    Assert::IsTrue(Held(std::get<Encoding::RemoveDevice>(heirs.removal.body).heir).start == Encoding::ItemLink{});
    Assert::IsTrue(heirs.Judge({heirs.first, heirs.second}) == std::vector{ChangeVerdict::Held, ChangeVerdict::Held});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(heirs.Write(heirs.house.ledger).outcome));
    Assert::IsTrue(heirs.Store().inheritedHeads == std::vector{heirs.house.ledger});
  }
};

} // namespace Neuron::BrokerCoreTests
