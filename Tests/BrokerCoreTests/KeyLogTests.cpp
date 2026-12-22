// Tests/BrokerCoreTests/KeyLogTests.cpp
//
// What the key-event log, the credentials and the chains take in, and what they turn away: nothing is held whose
// signature does not hold, and nothing is lost for coming too early.
#include "pch.h"
#include "BrokerCore/KeyLog.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::KeyLog;
using Encoding::RecordVerdict;

void AreEqual(RecordVerdict _expected, RecordVerdict _verdict)
{
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(_verdict));
}

/// The household's log, up to and without the last `_missingCount` events.
[[nodiscard]] std::unique_ptr<KeyLog> LogOf(const Household& _house, std::size_t _missingCount = 0)
{
  auto log = std::make_unique<KeyLog>(_house.identity);
  for (std::size_t index = 0; index + _missingCount < _house.events.size(); ++index)
  {
    AreEqual(RecordVerdict::Taken, log->TakeEvent(_house.events[index]));
  }
  log->Judge();
  return log;
}

[[nodiscard]] RecordVerdict TakeOne(BrokerCore::CredentialBook& _book, const Credential& _credential)
{
  return _book.Take(Household::Together({_credential})).verdicts.front();
}

} // namespace

TEST_CLASS(KeyLogTests)
{
public:
  // ── Events ──

  TEST_METHOD(ALogNamesItsDevices)
  {
    const Household house;
    const auto log = LogOf(house);
    Assert::IsTrue(log->Judged().hasInception);
    Assert::AreEqual(DEVICE_COUNT, log->Members().size());
    Assert::IsTrue(log->Position() == house.position);
    Assert::IsTrue(log->FindDevice(house.devices[EDGE].name)->role == Encoding::DeviceRole::Node);
    Assert::IsFalse(log->IsAccepted(Filled(1)));
  }

  TEST_METHOD(AnotherIdentitysInceptionIsRefused)
  {
    const Household house;
    KeyLog log(Filled(1));
    Assert::IsFalse(log.TakeEvent(house.events[0]) == RecordVerdict::Taken);
    log.Judge();
    Assert::IsFalse(log.Judged().hasInception);
  }

  TEST_METHOD(AnEventThatIsNotSignedByARootKeyIsRefused)
  {
    const Household house;
    const auto log = LogOf(house);
    const Encoding::KeyEvent removal{.seen = house.position,
                                     .body = Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}}};
    Assert::IsFalse(log->TakeEvent(house.RootSigned(removal, house.strangeKey)) == RecordVerdict::Taken);
    Assert::IsFalse(log->TakeEvent(house.RootSigned(removal, house.devices[CENTER].deviceKey)) == RecordVerdict::Taken);
    log->Judge();
    Assert::IsTrue(log->IsAccepted(house.devices[EDGE].name));
  }

  TEST_METHOD(AnEventWithAnyByteChangedIsRefused)
  {
    const Household house;
    for (std::size_t byte = 0; byte < house.events.back().record.size(); ++byte)
    {
      const auto log = LogOf(house, 1);
      Encoding::SignedRecord changed = house.events.back();
      changed.record[byte] ^= 1u;
      Assert::IsFalse(log->TakeEvent(changed) == RecordVerdict::Taken);
    }
  }

  TEST_METHOD(AnEventWithoutAuthorityIsNotKept)
  {
    Household house;
    // One that did not know of the removal has authority by its own past. It is void, which can change, so it is kept.
    const Encoding::SignedRecord unaware = house.Suspension(LAPTOP, CENTER, {});
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}});
    const Books books(house);
    KeyLog* const log = &books.identity->log;
    const Encoding::LogPosition before = log->Position();

    // The removed laptop goes on, and a root event cites what it made. A sound event comes with them.
    const Encoding::SignedRecord junk = house.Suspension(LAPTOP, EDGE, {});
    const Encoding::KeyEvent onJunk{.seen = {Crypto::HashOf(Crypto::HashKind::KeyEvent, junk.record)},
                                    .body = Encoding::LowerTimeFloor{WALL_START}};
    const std::vector events{junk, house.RootSigned(onJunk, house.rootKeys[0]), unaware};
    const std::vector expected{RecordVerdict::Refused, RecordVerdict::Refused, RecordVerdict::Taken};
    Assert::IsTrue(log->TakeEvents(events) == expected);
    Assert::AreEqual(house.events.size() + 1, log->Judged().events.size());
    Assert::AreEqual(before.size() + 1, log->Position().size());
    Assert::IsTrue(log->IsAccepted(house.devices[CENTER].name) && log->IsAccepted(house.devices[EDGE].name));
    // Nor does it hold when it is offered again, by itself.
    Assert::IsTrue(log->TakeEvents(std::span(events).first(1)) == std::vector{RecordVerdict::Refused});
    Assert::AreEqual(house.events.size() + 1, log->Judged().events.size());
  }

  TEST_METHOD(ASignatureOfAnotherEventIsRefused)
  {
    const Household house;
    const auto log = LogOf(house, 1);
    // It names a key this log does not know for such an event, so it may have come too early for all that is known.
    AreEqual(RecordVerdict::NotYet, log->TakeEvent({.record = house.events.back().record, .signatures = house.events[1].signatures}));
    AreEqual(RecordVerdict::NotYet, log->TakeEvent({.record = house.events.back().record, .signatures = {}}));
    AreEqual(RecordVerdict::Refused, log->TakeEvent({.record = house.events.back().record, .signatures = Bytes(100, 0xFF)}));
  }

  TEST_METHOD(AnEventThatCitesWhatIsNotHereWaits)
  {
    const Household house;
    const auto log = LogOf(house, 2);
    AreEqual(RecordVerdict::NotYet, log->TakeEvent(house.events[house.events.size() - 1]));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(house.events[house.events.size() - 2]));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(house.events[house.events.size() - 1]));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(house.events[house.events.size() - 1])); // and again changes nothing
    log->Judge();
    Assert::AreEqual(house.events.size(), log->Judged().events.size());
  }

  TEST_METHOD(ASuspensionNeedsTheCertificateOfWhoSignedIt)
  {
    const Household house;
    const auto log = LogOf(house);
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, {});
    AreEqual(RecordVerdict::NotYet, log->TakeEvent(suspension));
    const Credential& certificate = house.devices[CENTER].certificate;
    AreEqual(RecordVerdict::Taken, log->TakeCertificate(certificate.item, certificate.signatures));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(suspension));
    log->Judge();
    Assert::IsFalse(log->IsAccepted(house.devices[LAPTOP].name));
    Assert::IsTrue(log->IsAccepted(house.devices[CENTER].name));
  }

  TEST_METHOD(AnEventShownWithoutItsSignatureWaits)
  {
    const Household house;
    const auto log = LogOf(house);
    AreEqual(RecordVerdict::Taken,
             log->TakeCertificate(house.devices[CENTER].certificate.item, house.devices[CENTER].certificate.signatures));
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, {});
    AreEqual(RecordVerdict::NotYet, log->TakeEvent({.record = suspension.record, .signatures = {}}));
    log->Judge();
    Assert::IsTrue(log->IsAccepted(house.devices[LAPTOP].name));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(suspension));
  }

  TEST_METHOD(ASuspensionUnderAnothersNameIsRefused)
  {
    // The laptop signs, and says that the center did.
    Household house;
    const auto log = LogOf(house);
    for (const Household::Device& device : house.devices)
    {
      AreEqual(RecordVerdict::Taken, log->TakeCertificate(device.certificate.item, device.certificate.signatures));
    }
    house.devices[CENTER].workingKey = house.devices[LAPTOP].workingKey;
    AreEqual(RecordVerdict::Refused, log->TakeEvent(house.Suspension(CENTER, EDGE, {})));
  }

  TEST_METHOD(ALogAtItsCeilingTakesNoMore)
  {
    Household house;
    while (house.events.size() <= Rules::KEY_EVENT_CEILING)
    {
      house.AddRootEvent(Encoding::LowerTimeFloor{WALL_START});
    }
    const auto log = LogOf(house, 1);
    Assert::IsFalse(log->TakeEvent(house.events.back()) == RecordVerdict::Taken);
  }

  // ── Credentials ──

  TEST_METHOD(ACredentialIsTakenOnceItsSignerIsKnown)
  {
    const Household house;
    const auto log = LogOf(house);
    BrokerCore::CredentialBook book(*log);
    const Credential token = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE);
    AreEqual(RecordVerdict::NotYet, TakeOne(book, token));
    // Together they are taken, in whatever order their names put them.
    const auto taken = book.Take(Household::Together({token, house.devices[CENTER].certificate}));
    Assert::AreEqual(std::size_t{2}, taken.added.items.size());
    Assert::IsNotNull(book.FindToken(Encoding::NameOf(token)));
    Assert::AreEqual(std::size_t{0}, book.Take(Household::Together({token})).added.items.size());
  }

  TEST_METHOD(ACredentialThatWasForgedIsRefused)
  {
    const Household house;
    const Books books(house);
    BrokerCore::CredentialBook& book = books.identity->credentials;
    const Credential token = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE);
    for (std::size_t byte = 0; byte < token.item.size(); ++byte)
    {
      Credential changed = token;
      changed.item[byte] ^= 1u;
      Assert::IsFalse(TakeOne(book, changed) == RecordVerdict::Taken);
    }
    // Signed by a key that is not of the device it names, though of one of yours.
    Household swapped = house;
    swapped.devices[CENTER].workingKey = house.devices[EDGE].workingKey;
    AreEqual(RecordVerdict::Refused,
             TakeOne(book, swapped.Token(CENTER, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE)));
    Credential other = token;
    other.kind = Encoding::CredentialKind::HostingDecision;
    AreEqual(RecordVerdict::Refused, TakeOne(book, other));
  }

  TEST_METHOD(ACertificateIsSignedByItsDevicesOwnKey)
  {
    const Household house;
    const auto log = LogOf(house);
    Household::Device forged = house.devices[EDGE];
    forged.deviceKey = house.devices[LAPTOP].deviceKey;
    house.Certify(forged, WALL_START, WALL_START + DAY);
    AreEqual(RecordVerdict::Refused, log->TakeCertificate(forged.certificate.item, forged.certificate.signatures));
    forged.deviceKey = house.strangeKey;
    house.Certify(forged, WALL_START, WALL_START + DAY);
    Assert::IsFalse(log->TakeCertificate(forged.certificate.item, forged.certificate.signatures) == RecordVerdict::Taken);
    Assert::IsNull(log->FindCertificate(forged.certificateName));
  }

  TEST_METHOD(WhatACallNeedsIsCollected)
  {
    Household house;
    Books books(house);
    const Hash256 hosting = books.Hold(house.Hosting(CENTER, house.starter, EDGE, house.task));
    const Hash256 token = books.Hold(house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE));
    const auto collected = books.identity->credentials.Collect(house.devices[EDGE].certificateName, {Encoding::Delegation{token, hosting}});
    Assert::IsTrue(collected.has_value());
    Assert::AreEqual(std::size_t{4}, Held(collected).items.size()); // the token, the decision, and the certificates of both signers
    Assert::IsTrue(Encoding::WriteCredentials(Held(collected)).has_value());
    Assert::IsFalse(
      books.identity->credentials.Collect(house.devices[EDGE].certificateName, {Encoding::Delegation{Filled(1), {}}}).has_value());
  }

  // ── Chains ──

  TEST_METHOD(AChainIsHeldUpToWhatItsDeviceSigned)
  {
    Household house;
    const Books books(house);
    BrokerCore::ChainBook& chains = books.identity->chains;
    const Hash256 center = house.devices[CENTER].name;
    const Encoding::ItemLink held = house.chains[CENTER].end;
    Assert::IsTrue(chains.EndOf(center) == held);

    // Whoever passes a chain on can add nothing to it.
    Assert::AreEqual(held.number, chains.Take(center, {.start = held, .items = {Filled(1)}}, {}));
    Assert::AreEqual(held.number, chains.Take(center, {.start = held, .items = {Filled(1)}}, Only(house.chains[CENTER].signatures)));
    Assert::IsTrue(chains.EndOf(center) == held);

    house.Extend(CENTER, Filled(2));
    const std::vector<Bytes> signatures = Only(house.chains[CENTER].signatures);
    Assert::AreEqual(held.number, chains.Take(center, {.start = held, .items = {Filled(1)}}, signatures));
    Assert::AreEqual(held.number + 1, chains.Take(center, {.start = held, .items = {Filled(2)}}, signatures));
    Assert::IsTrue(chains.EndOf(center) == house.chains[CENTER].end);
  }

  TEST_METHOD(AStretchThatLeavesAGapIsNotTaken)
  {
    Household house;
    const Books books(house);
    house.Extend(CENTER, Filled(1));
    const Encoding::ItemLink start = house.chains[CENTER].end;
    house.Extend(CENTER, Filled(2));
    Assert::AreEqual(std::uint64_t{0}, books.identity->chains.Take(house.devices[CENTER].name, {.start = start, .items = {Filled(2)}},
                                                                   Only(house.chains[CENTER].signatures)));
  }

  TEST_METHOD(TheFirstOfTwoBranchesStays)
  {
    Household house;
    Household forked = house;
    house.Extend(LAPTOP, Filled(1));
    forked.Extend(LAPTOP, Filled(2));
    forked.Extend(LAPTOP, Filled(3));
    const Books books(house);
    const auto take = [&books, &house](const Household& _from, std::size_t _count)
    {
      const std::vector<Hash256>& items = _from.chains[LAPTOP].items;
      return books.identity->chains.Take(house.devices[LAPTOP].name,
                                         {.start = {}, .items = {items.begin(), items.begin() + static_cast<std::ptrdiff_t>(_count)}},
                                         Only(_from.chains[LAPTOP].signatures));
    };
    // Its own signatures hold, and so do those of the branch that is held. Neither makes it the one to keep.
    Assert::AreEqual(std::uint64_t{0}, take(forked, forked.chains[LAPTOP].items.size()));
    Assert::AreEqual(std::uint64_t{0}, take(forked, forked.chains[LAPTOP].items.size() - 1));
    // The branch that is held is vouched for as often as it is shown.
    Assert::AreEqual(house.chains[LAPTOP].end.number, take(house, house.chains[LAPTOP].items.size()));
    Assert::AreEqual(house.chains[LAPTOP].end.number, take(house, house.chains[LAPTOP].items.size()));
    Assert::IsTrue(books.identity->chains.EndOf(house.devices[LAPTOP].name) == house.chains[LAPTOP].end);
  }

  // ── The keys ──

  TEST_METHOD(KeysThatAreNotThisDevicesOpenNothing)
  {
    const Household house;
    const Books books(house);
    const auto open = [&books](const Encoding::DeviceKeys& _keys)
    {
      std::string_view reason;
      const auto signer = BrokerCore::Signer::Open(_keys, books.identity->log, reason);
      Assert::AreEqual(signer == nullptr, !reason.empty());
      return signer != nullptr;
    };
    const Encoding::DeviceKeys keys = house.KeysOf(CENTER);
    Assert::IsTrue(open(keys));
    Encoding::DeviceKeys changed = keys;
    changed.device = Filled(1);
    Assert::IsFalse(open(changed));
    changed = keys;
    changed.device = house.devices[LAPTOP].name;
    Assert::IsFalse(open(changed));
    changed = keys;
    changed.certificate = house.devices[LAPTOP].certificateName;
    Assert::IsFalse(open(changed));
    changed = keys;
    changed.workingKeys = {house.strangeKey.Secret()};
    Assert::IsFalse(open(changed));
    changed = keys;
    changed.deviceKeys = {house.strangeKey.Secret()};
    Assert::IsFalse(open(changed));
  }

  // ── The clock ──

  TEST_METHOD(TheClockNeverGoesBehindItsFloor)
  {
    const Household house;
    Books books(house, CENTER, Encoding::TimeFloor{.timeNanoseconds = WALL_START + HOUR, .loweredToNanoseconds = 0});
    BrokerCore::TrustedClock& clock = books.identity->clock;
    Assert::IsTrue(clock.HasPassed(WALL_START + HOUR));
    Assert::IsTrue(clock.TakeSignedTime(WALL_START + 2 * HOUR));
    books.SetWallClock(WALL_START - 100 * DAY);
    Assert::IsTrue(clock.HasPassed(WALL_START + 2 * HOUR));
    Assert::IsFalse(clock.HasPassed(WALL_START + 3 * HOUR));
  }

  TEST_METHOD(ATimeThatIsTooFarAheadMovesNothing)
  {
    const Household house;
    const Books books(house);
    BrokerCore::TrustedClock& clock = books.identity->clock;
    Assert::IsFalse(clock.TakeSignedTime(WALL_START + BrokerCore::FRESHNESS_NANOSECONDS + HOUR));
    Assert::IsFalse(clock.HasPassed(WALL_START + HOUR));
  }

  TEST_METHOD(ARootKeyLowersTheFloorOnce)
  {
    Household house;
    house.AddRootEvent(Encoding::LowerTimeFloor{WALL_START + HOUR});
    const Books books(house, CENTER, Encoding::TimeFloor{.timeNanoseconds = WALL_START + 20 * HOUR, .loweredToNanoseconds = 0});
    BrokerCore::TrustedClock& clock = books.identity->clock;
    clock.TakeLowering(books.identity->log.Judged());
    Assert::IsFalse(clock.HasPassed(WALL_START + 2 * HOUR));
    // Later times raise it again, and what was done once is not done again, after a restart either.
    Assert::IsTrue(clock.TakeSignedTime(WALL_START + 3 * HOUR));
    clock.TakeLowering(books.identity->log.Judged());
    Assert::IsTrue(clock.HasPassed(WALL_START + 3 * HOUR));
    const auto kept = clock.FloorToKeep();
    Assert::IsTrue(kept.has_value());
    const Books restarted(house, CENTER, kept);
    restarted.identity->clock.TakeLowering(restarted.identity->log.Judged());
    Assert::IsTrue(restarted.identity->clock.HasPassed(WALL_START + 3 * HOUR));
  }
};

} // namespace Neuron::BrokerCoreTests
