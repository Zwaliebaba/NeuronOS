// Tests/BrokerCoreTests/KeyLogTests.cpp
//
// What the key-event log, the credentials and the chains take in, and what they turn away: nothing is held whose
// signature does not hold, and nothing is lost for coming too early.
#include "pch.h"
#include "BrokerCore/KeyLog.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/NodeStoreStandIn.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::KeyLog;
using Encoding::RecordVerdict;

constexpr std::uint8_t FALLBACK = 3; // the key the household commits to (Tests/BrokerCoreTests/Household.h)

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
    Assert::IsTrue(log->PositionOf(house.devices[CENTER].name).empty(), L"a device that is no heir has nothing to name");
    Assert::IsTrue(log->FindDevice(house.devices[EDGE].name)->role == Encoding::DeviceRole::Node);
    Assert::IsFalse(log->IsAccepted(Filled(1)));
  }

  TEST_METHOD(OnlyASwitchThatTheCommittedFallbackKeySignedIsOneByTheFallbackKey)
  {
    // What a void device goes by when a machine it only kept the addition of hands it key events (ADR-148): whoever
    // holds a root key and not the fallback key makes none of these.
    const Household house;
    const auto log = LogOf(house);
    const auto switchBy = [&house](const TestKey& _shown, const TestKey& _signing, Hash256 _next)
    {
      std::vector<Encoding::KeyGroup> groups{TestKey(82).Group(), TestKey(83).Group()};
      std::ranges::sort(groups, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
      const Encoding::KeyEvent event = house.author->WithLists(
        {.restsOn = {},
         .hadSeen = {},
         .body = Encoding::SwitchRootKeys{.fallbackKey = _shown.Group(), .rootKeys = std::move(groups), .nextFallbackCommitment = _next}},
        house.rootKeys[0].Name());
      Bytes record = *Encoding::WriteKeyEvent(event);
      Bytes signatures = SignedByAll(Crypto::HashOf(Crypto::HashKind::KeyEvent, record), {house.rootKeys[0], _signing});
      return Encoding::SignedRecord{.record = std::move(record), .signatures = std::move(signatures)};
    };
    const Encoding::SignedRecord yours = switchBy(TestKey(FALLBACK), TestKey(FALLBACK), TestKey(81).Name());
    Assert::IsTrue(log->IsByTheFallbackKey(yours));
    // A key of the forger's own that nothing committed to, and the committed key shown without its signature.
    Assert::IsFalse(log->IsByTheFallbackKey(switchBy(TestKey(66), TestKey(66), TestKey(81).Name())));
    Assert::IsFalse(log->IsByTheFallbackKey(switchBy(TestKey(FALLBACK), TestKey(66), TestKey(81).Name())));
    // No other kind, whoever signed it.
    Assert::IsFalse(log->IsByTheFallbackKey(house.events.back()));
    Encoding::SignedRecord changed = yours;
    changed.record.back() ^= 1u;
    Assert::IsFalse(log->IsByTheFallbackKey(changed));
    // A second switch is signed by the key that the first committed to, which the log need not hold yet.
    const Encoding::SignedRecord second = switchBy(TestKey(81), TestKey(81), TestKey(84).Name());
    Assert::IsFalse(log->IsByTheFallbackKey(second));
    const std::vector<Hash256> committed{TestKey(81).Name()};
    Assert::IsTrue(log->IsByTheFallbackKey(second, committed));
    Assert::IsTrue(log->Judged().events.size() == house.events.size(), L"asking took something");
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
    const Encoding::KeyEvent removal =
      log->WithLists({.restsOn = {},
                      .hadSeen = {},
                      .body = Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}}},
                     house.rootKeys[0].Name());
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

  TEST_METHOD(AnEventTheRulesLeaveOutIsNotKept)
  {
    Household house;
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    const Hash256 replacement =
      house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    const Books books(house);
    KeyLog* const log = &books.identity->log;
    const std::uint64_t before = log->Revision();

    // The removed laptop goes on. What it signs is void while the removal stands, which can change, so it is spent and
    // not refused. The replaced root key signs an event that rests on its own replacement: by what it rests on it is no
    // root key, and that never changes.
    const Encoding::SignedRecord junk = house.Suspension(LAPTOP, EDGE, {});
    const Encoding::KeyEvent baseless{.restsOn = {replacement}, .hadSeen = {}, .body = Encoding::LowerTimeFloor{WALL_START}};
    const Encoding::SignedRecord sound = house.RootEvent(Encoding::LowerTimeFloor{WALL_START - SECOND});
    const std::vector events{junk, house.RootSigned(baseless, house.rootKeys[1]), sound};
    const std::vector expected{RecordVerdict::Spent, RecordVerdict::Refused, RecordVerdict::Taken};
    Assert::IsTrue(log->TakeEvents(events) == expected);
    Assert::AreEqual(house.events.size() + 1, log->Judged().events.size());
    Assert::IsTrue(log->Revision() > before);
    Assert::IsTrue(log->IsAccepted(house.devices[CENTER].name) && log->IsAccepted(house.devices[EDGE].name));
    // The store never held them, so there is nothing to have it drop.
    Assert::IsFalse(log->HasSpentEvents());
    // Nor does it hold when it is offered again, by itself.
    Assert::IsTrue(log->TakeEvents(std::span(events).first(1)) == std::vector{RecordVerdict::Spent});
    Assert::AreEqual(house.events.size() + 1, log->Judged().events.size());
  }

  TEST_METHOD(AnEventThatIsNotHeldIsSaidToBeVoidOnlyWhenTheLogItselfShowsIt)
  {
    // What a backup carried and no log holds any more (ADR-083). The second root key signed two events, and then the
    // first replaced it without having seen them.
    Household house;
    const Encoding::SignedRecord forged = house.RootEvent(Encoding::LowerTimeFloor{WALL_START}, 1);
    const Hash256 forgedName = Crypto::HashOf(Crypto::HashKind::KeyEvent, forged.record);
    const Encoding::SignedRecord above = house.RootSigned(
      Encoding::KeyEvent{.restsOn = {forgedName}, .hadSeen = {}, .body = Encoding::LowerTimeFloor{WALL_START - SECOND}}, house.rootKeys[1]);
    const Hash256 aboveName = Crypto::HashOf(Crypto::HashKind::KeyEvent, above.record);
    const Encoding::SignedRecord sound = house.RootEvent(Encoding::LowerTimeFloor{WALL_START - 2 * SECOND});
    const Hash256 soundName = Crypto::HashOf(Crypto::HashKind::KeyEvent, sound.record);
    house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    const Books books(house);
    const KeyLog* const log = &books.identity->log;
    const std::uint64_t before = log->Revision();
    const std::size_t heldCount = log->Judged().events.size();

    const std::map<Hash256, Encoding::SignedRecord> carried{{forgedName, forged}, {aboveName, above}, {soundName, sound}};
    Assert::IsTrue(log->IsVoidWith(forgedName, carried), L"the replacement voids what its key signed unseen");
    Assert::IsTrue(log->IsVoidWith(aboveName, carried), L"and what rests on that");
    // An event that would count is asked for, and so is one of which nothing can be said.
    Assert::IsFalse(log->IsVoidWith(soundName, carried));
    Assert::IsFalse(log->IsVoidWith(forgedName, {}), L"it was not shown");
    Assert::IsFalse(log->IsVoidWith(aboveName, {{aboveName, above}}), L"what it rests on was not shown");
    Assert::IsFalse(log->IsVoidWith(house.identity, carried), L"it is held");
    // Other bytes under a name are not that event.
    Assert::IsFalse(log->IsVoidWith(forgedName, {{forgedName, {.record = forged.record, .signatures = sound.signatures}}}));
    Assert::IsFalse(log->IsVoidWith(forgedName, {{forgedName, {.record = forged.record, .signatures = {}}}}));
    // Asking changed nothing.
    Assert::AreEqual(before, log->Revision());
    Assert::AreEqual(heldCount, log->Judged().events.size());
  }

  TEST_METHOD(ASuspensionThatIsNotHeldIsVoidWhenItsSignerIsRemovedAndNotWhenItsDeviceIsLeftOut)
  {
    Household house;
    const Encoding::SignedRecord ended = house.Suspension(LAPTOP, EDGE, {});
    const Hash256 endedName = Crypto::HashOf(Crypto::HashKind::KeyEvent, ended.record);
    // A device that the second root key added, which the center suspends.
    const Encoding::SignedRecord added = house.RootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                             .nodePlace = {},
                                                                             .isInteractive = true,
                                                                             .signingKeys = TestKey(70).Group(),
                                                                             .unwrappingKeys = Household::Wrapping(70)},
                                                         1);
    const Hash256 addedName = Crypto::HashOf(Crypto::HashKind::KeyEvent, added.record);
    const Household::Device edge = house.devices[EDGE];
    house.devices[EDGE].name = addedName;
    const Encoding::SignedRecord standing = house.Suspension(CENTER, EDGE, {});
    house.devices[EDGE] = edge;
    const Hash256 standingName = Crypto::HashOf(Crypto::HashKind::KeyEvent, standing.record);
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    const Books books(house);
    KeyLog* const log = &books.identity->log;

    const std::map<Hash256, Encoding::SignedRecord> carried{{endedName, ended}, {addedName, added}, {standingName, standing}};
    Assert::IsTrue(log->IsVoidWith(endedName, carried), L"the removal ended it");
    Assert::IsTrue(log->IsSuspensionEndedByRemoval(endedName, house.devices[LAPTOP].name));
    Assert::IsTrue(log->IsVoidWith(addedName, {{addedName, added}}), L"alone, the addition is void and nothing holds it");
    // The suspension counts whatever became of its device, and holds the addition: a log that is shown both keeps both.
    Assert::IsFalse(log->IsVoidWith(standingName, carried));
    Assert::IsTrue(log->TakeEvents(std::vector{added, standing}) == std::vector{RecordVerdict::Taken, RecordVerdict::Taken});
  }

  TEST_METHOD(AnEventThatALaterOneMakesSpentIsNamedToTheStore)
  {
    Household house;
    const Books books(house);
    KeyLog* const log = &books.identity->log;
    const Encoding::SignedRecord suspension = house.Suspension(LAPTOP, EDGE, {});
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    Assert::IsTrue(log->TakeEvents({&suspension, 1}) == std::vector{RecordVerdict::Taken});
    Assert::IsFalse(log->IsAccepted(house.devices[EDGE].name));
    Assert::IsFalse(log->HasSpentEvents());

    // The laptop is removed, and the removal keeps none of what it signed.
    const Encoding::SignedRecord removal =
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    const Hash256 removalName = Crypto::HashOf(Crypto::HashKind::KeyEvent, removal.record);
    Assert::IsTrue(log->TakeEvents({&removal, 1}) == std::vector{RecordVerdict::Taken});
    Assert::IsTrue(log->IsAccepted(house.devices[EDGE].name));
    Assert::IsTrue(Rules::FindEvent(log->Judged(), suspensionName) == Rules::NO_EVENT);

    // The store drops it once it holds the removal, and is told again if it did not.
    Assert::IsTrue(log->HasSpentEvents());
    KeyLog::SpentEvents spent = log->TakeSpentEvents(1024);
    Assert::IsTrue(spent.names == std::vector{suspensionName});
    Assert::IsTrue(std::ranges::contains(spent.after, removalName));
    Assert::IsFalse(log->HasSpentEvents());
    log->ReturnSpentEvents(std::move(spent));
    Assert::IsTrue(log->HasSpentEvents());
    spent = log->TakeSpentEvents(1024);
    Assert::IsTrue(spent.names == std::vector{suspensionName} && std::ranges::contains(spent.after, removalName));
  }

  TEST_METHOD(AStolenDeviceCannotFillTheLogWithSuspensions)
  {
    Household house;
    const Books books(house);
    KeyLog* const log = &books.identity->log;
    // More suspensions than one device may have in force, each of its own cut.
    std::vector<Encoding::SignedRecord> flood;
    for (std::uint8_t number = 1; number <= Rules::SUSPENSIONS_PER_DEVICE_CEILING + 16; ++number)
    {
      flood.push_back(house.Suspension(LAPTOP, EDGE, {.number = number, .hash = Filled(number)}));
    }
    const std::vector<RecordVerdict> verdicts = log->TakeEvents(flood);
    Assert::AreEqual(static_cast<std::ptrdiff_t>(Rules::SUSPENSIONS_PER_DEVICE_CEILING),
                     std::ranges::count(verdicts, RecordVerdict::Taken));
    Assert::AreEqual(std::ptrdiff_t{16}, std::ranges::count(verdicts, RecordVerdict::Spent));
    Assert::AreEqual(house.events.size() + Rules::SUSPENSIONS_PER_DEVICE_CEILING, log->Judged().events.size());

    // The removal of the device is taken whatever it has signed, and nothing of the flood stays.
    const Encoding::SignedRecord removal =
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    Assert::IsTrue(log->TakeEvents({&removal, 1}) == std::vector{RecordVerdict::Taken});
    Assert::AreEqual(house.events.size() + 1, log->Judged().events.size());
    Assert::IsTrue(log->IsAccepted(house.devices[EDGE].name));
    Assert::AreEqual(Rules::SUSPENSIONS_PER_DEVICE_CEILING, log->TakeSpentEvents(1024).names.size());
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

  TEST_METHOD(AnEventWaitsForWhatItRestsOn)
  {
    // The removal of the laptop rests on the event that added it, which was added last.
    Household house;
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    const auto log = LogOf(house, 2);
    AreEqual(RecordVerdict::NotYet, log->TakeEvent(house.events[house.events.size() - 1]));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(house.events[house.events.size() - 2]));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(house.events[house.events.size() - 1]));
    AreEqual(RecordVerdict::Taken, log->TakeEvent(house.events[house.events.size() - 1])); // and again changes nothing
    log->Judge();
    Assert::AreEqual(house.events.size(), log->Judged().events.size());
    Assert::IsFalse(log->IsAccepted(house.devices[LAPTOP].name));
  }

  TEST_METHOD(AnEventDoesNotWaitForWhatItOnlySaysItHadSeen)
  {
    // The event that added the laptop names the others as seen and rests on the inception alone.
    const Household house;
    KeyLog log(house.identity);
    AreEqual(RecordVerdict::Taken, log.TakeEvent(house.events.front()));
    AreEqual(RecordVerdict::Taken, log.TakeEvent(house.events.back()));
    log.Judge();
    Assert::IsTrue(log.IsAccepted(house.devices[LAPTOP].name));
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

  TEST_METHOD(AFullLayerTakesNoMoreAndLeavesRoomForTheLayerAboveIt)
  {
    // Whoever holds a root key fills the layer of what a root key signs.
    Household house;
    const std::size_t ceiling = Rules::KEY_EVENT_LAYER_CEILINGS[Rules::LayerOf(Rules::KeyEventKind::LowerTimeFloor)];
    std::vector<Encoding::SignedRecord> flood;
    for (std::uint64_t number = 0; number != ceiling; ++number)
    {
      flood.push_back(house.RootEvent(Encoding::LowerTimeFloor{WALL_START + number * SECOND}, 1));
    }
    const Books books(house);
    KeyLog* const log = &books.identity->log;
    const std::vector<RecordVerdict> verdicts = log->TakeEvents(flood);
    Assert::AreEqual(static_cast<std::ptrdiff_t>(ceiling - DEVICE_COUNT), std::ranges::count(verdicts, RecordVerdict::Taken));
    Assert::AreEqual(static_cast<std::ptrdiff_t>(DEVICE_COUNT), std::ranges::count(verdicts, RecordVerdict::NotYet));

    // The replacement of that key is of the layer above, and what the key signed without knowing of it is void.
    const Encoding::SignedRecord replacement =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()});
    Assert::IsTrue(log->TakeEvents({&replacement, 1}) == std::vector{RecordVerdict::Taken});
    Assert::AreEqual(house.events.size() + 1, log->Judged().events.size());
    Assert::AreEqual(ceiling - DEVICE_COUNT, log->TakeSpentEvents(1024).names.size());
  }

  TEST_METHOD(ARemovedRootKeyContestsTheIdentityAndAddsNothingElse)
  {
    // Whoever kept a root key that was replaced signs with it as if it had not been. What it signs in the layer of what
    // a root key signs is void by the replacement and is never kept. Its own replacements of the other key are kept and
    // contest the identity, which is the cost of two equal keys (Identity.md, rule 6); their layer bounds them, as the
    // test of a full layer shows. Each event that is kept has every device ask again for what it dropped, so that is
    // bounded with them.
    Household house;
    constexpr std::uint64_t FLOOD = 24;
    std::vector<Encoding::SignedRecord> lowered;
    std::vector<Encoding::SignedRecord> rivals;
    for (std::uint64_t number = 0; number != FLOOD; ++number)
    {
      lowered.push_back(house.RootEvent(Encoding::LowerTimeFloor{WALL_START + number * SECOND}, 1));
      Bytes key(32, 0x77);
      key[0] = static_cast<std::uint8_t>(number);
      key[1] = static_cast<std::uint8_t>(number >> 8u);
      rivals.push_back(house.RootEvent(
        Encoding::ReplaceRootKey{
          .removedKey = house.rootKeys[0].Name(),
          .addedKey = {.keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::move(key)}}}},
        1));
    }
    house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()});
    const Books books(house);
    KeyLog* const log = &books.identity->log;

    const std::uint64_t revision = log->Revision();
    const std::vector<RecordVerdict> spent = log->TakeEvents(lowered);
    Assert::IsTrue(std::ranges::all_of(spent, [](RecordVerdict _verdict) { return _verdict == RecordVerdict::Spent; }));
    Assert::AreEqual(revision, log->Revision(), L"an event that was never kept changed the log");
    Assert::IsFalse(log->HasSpentEvents());

    // In one call: each call judges the log, and under the sanitizer a call for each would take minutes.
    const std::vector<RecordVerdict> kept = log->TakeEvents(rivals);
    const auto keptCount = static_cast<std::size_t>(std::ranges::count(kept, RecordVerdict::Taken));
    Assert::AreEqual(static_cast<std::size_t>(FLOOD), keptCount);
    Assert::IsFalse(log->HasSpentEvents());
    Assert::IsTrue(log->Judged().isContested);
  }

  TEST_METHOD(ThreeReplacementsOfOneRootKeyLeaveEveryLogWithTheSameRootKeys)
  {
    // One root key signs three replacements of the other. The first two know nothing of each other, and the second has
    // the lower hash. The third names the first and has the lowest hash. As the rules were, each was void beside one of
    // the others, all the way round, and a log that took them one by one dropped one each time and ended with whichever
    // came last: four devices, four pairs of root keys. Now the lowest hash stands whatever a replacement names, and no
    // replacement is forgotten because of another (ADR-151).
    const Household house;
    const auto replacement = [&](std::uint8_t _number, std::optional<Hash256> _names)
    {
      Bytes key(32, 0x66);
      key[0] = _number;
      Encoding::KeyEvent event = house.author->WithLists(
        {.restsOn = {},
         .hadSeen = {},
         .body =
           Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(),
                                    .addedKey = {.keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519),
                                                           .bytes = std::move(key)}}}}},
        house.rootKeys[0].Name());
      if (_names)
      {
        event.hadSeen.push_back(*_names);
        std::ranges::sort(event.hadSeen);
      }
      return house.RootSigned(event, house.rootKeys[0]);
    };
    const auto nameOf = [](const Encoding::SignedRecord& _event) { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record); };
    // The hashes are real, so the three are looked for: a first, a second below it, and a third below both that names
    // the first. Whoever holds the key does the same in a few tries.
    const Encoding::SignedRecord first = replacement(0, {});
    std::optional<Encoding::SignedRecord> secondMade;
    std::optional<Encoding::SignedRecord> thirdMade;
    for (std::uint8_t number = 1; number != 0 && !thirdMade; ++number)
    {
      Encoding::SignedRecord made = replacement(number, secondMade ? std::optional{nameOf(first)} : std::nullopt);
      if (!secondMade && nameOf(made) < nameOf(first))
      {
        secondMade = std::move(made);
      }
      else if (secondMade && nameOf(made) < nameOf(*secondMade))
      {
        thirdMade = std::move(made);
      }
    }
    if (!secondMade.has_value() || !thirdMade.has_value())
    {
      Assert::Fail(L"no three replacements with falling hashes");
      return;
    }
    const Encoding::SignedRecord& second = *secondMade;
    const Encoding::SignedRecord& third = *thirdMade;

    const auto keyOf = [](const KeyLog& _log)
    {
      return _log.Judged().rootKeys[0] < _log.Judged().rootKeys[1] ? _log.Judged().rootKeys
                                                                   : std::array{_log.Judged().rootKeys[1], _log.Judged().rootKeys[0]};
    };
    const auto heldOf = [&](const KeyLog& _log)
    {
      std::vector<bool> held;
      for (const Encoding::SignedRecord* event : {&first, &second, &third})
      {
        held.push_back(Rules::FindEvent(_log.Judged(), nameOf(*event)) != Rules::NO_EVENT);
      }
      return held;
    };

    // Three devices of yours hear of the three in three orders, one event in each call.
    const auto laptop = LogOf(house);
    for (const Encoding::SignedRecord* event : {&first, &second, &third})
    {
      static_cast<void>(laptop->TakeEvents({event, 1}));
    }
    const auto phone = LogOf(house);
    for (const Encoding::SignedRecord* event : {&second, &third, &first})
    {
      static_cast<void>(phone->TakeEvents({event, 1}));
    }
    const auto node = LogOf(house);
    for (const Encoding::SignedRecord* event : {&third, &first, &second})
    {
      static_cast<void>(node->TakeEvents({event, 1}));
    }
    // And a fourth hears of all three in one call.
    const auto tablet = LogOf(house);
    const std::vector all{first, second, third};
    static_cast<void>(tablet->TakeEvents(all));

    const Hash256 thirdKey =
      *Encoding::NameOf(std::get<Encoding::ReplaceRootKey>(Held(Encoding::ReadKeyEvent(third.record)).body).addedKey);
    for (const KeyLog* log : {laptop.get(), phone.get(), node.get(), tablet.get()})
    {
      Assert::IsTrue(heldOf(*log) == std::vector{true, true, true});
      Assert::IsFalse(log->Judged().isContested);
      Assert::IsTrue(keyOf(*log) == keyOf(*laptop));
      Assert::IsTrue(std::ranges::contains(log->Judged().rootKeys, thirdKey));
      Assert::IsFalse(log->HasSpentEvents());
    }

    // Offering them again changes nothing.
    const std::uint64_t revision = laptop->Revision();
    for (const Encoding::SignedRecord* event : {&first, &second, &third})
    {
      AreEqual(RecordVerdict::Taken, laptop->TakeEvents({event, 1}).front());
    }
    Assert::AreEqual(revision, laptop->Revision());
    Assert::IsTrue(heldOf(*laptop) == std::vector{true, true, true});
  }

  TEST_METHOD(AnEventThatRestsOnARefusedEventIsNotTakenHoweverItArrives)
  {
    // A root key signs an event that nobody had the authority to sign: it replaces itself. Alone it is refused, for
    // good. The same key then adds a device and writes that the addition rests on that event, which is made up: no
    // device writes such a list. As the rules were, a log that was given the two in one call held both and took the
    // device for yours, and a log that was given them apart never did. Now what rests on a refused event is refused
    // (ADR-151).
    const Household house;
    Bytes key(32, 0x55);
    const Encoding::SignedRecord baseless = house.RootEvent(Encoding::ReplaceRootKey{
      .removedKey = house.rootKeys[0].Name(),
      .addedKey = {.keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::move(key)}}}});
    const Hash256 baselessName = Crypto::HashOf(Crypto::HashKind::KeyEvent, baseless.record);
    Encoding::KeyEvent adding = house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                   .nodePlace = {},
                                   .isInteractive = true,
                                   .signingKeys = TestKey(40).Group(),
                                   .unwrappingKeys = house.author->FindDevice(house.devices[LAPTOP].name)->unwrappingKeys}},
      house.rootKeys[0].Name());
    adding.restsOn.push_back(baselessName);
    std::ranges::sort(adding.restsOn);
    const Encoding::SignedRecord addition = house.RootSigned(adding, house.rootKeys[0]);
    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, addition.record);

    // In one call, the baseless one first.
    const auto laptop = LogOf(house);
    const std::vector together{baseless, addition};
    Assert::IsTrue(laptop->TakeEvents(together) == std::vector{RecordVerdict::Refused, RecordVerdict::Refused});
    Assert::IsFalse(laptop->IsAccepted(device));
    Assert::IsFalse(laptop->HasSpentEvents());

    // One by one, and the other way round in one call: the addition waits for what it rests on, which never comes.
    const auto phone = LogOf(house);
    AreEqual(RecordVerdict::Refused, phone->TakeEvents({&baseless, 1}).front());
    AreEqual(RecordVerdict::NotYet, phone->TakeEvents({&addition, 1}).front());
    Assert::IsFalse(phone->IsAccepted(device));
    const auto node = LogOf(house);
    const std::vector reversed{addition, baseless};
    Assert::IsTrue(node->TakeEvents(reversed) == std::vector{RecordVerdict::NotYet, RecordVerdict::Refused});
    Assert::IsFalse(node->IsAccepted(device));
    Assert::IsTrue(laptop->Judged().events.size() == phone->Judged().events.size() &&
                   laptop->Judged().events.size() == node->Judged().events.size());
  }

  // ── Credentials ──

  TEST_METHOD(ACredentialIsTakenOnceItsSignerIsKnown)
  {
    const Household house;
    const auto log = LogOf(house);
    const Books books(house); // for its clock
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
    Assert::AreEqual(std::size_t{5}, Held(collected).items.size()); // the token, the decision, its approval, and both certificates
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
    Assert::AreEqual(held.number,
                     chains.Take(center, {.start = held, .items = {{.kind = Encoding::LinkKind::Change, .name = Filled(1)}}}, {}));
    Assert::AreEqual(held.number, chains.Take(center, {.start = held, .items = {{.kind = Encoding::LinkKind::Change, .name = Filled(1)}}},
                                              Only(house.chains[CENTER].signatures)));
    Assert::IsTrue(chains.EndOf(center) == held);

    house.Extend(CENTER, Filled(2), Encoding::LinkKind::Change);
    const std::vector<Bytes> signatures = Only(house.chains[CENTER].signatures);
    Assert::AreEqual(held.number,
                     chains.Take(center, {.start = held, .items = {{.kind = Encoding::LinkKind::Change, .name = Filled(1)}}}, signatures));
    Assert::AreEqual(held.number + 1,
                     chains.Take(center, {.start = held, .items = {{.kind = Encoding::LinkKind::Change, .name = Filled(2)}}}, signatures));
    Assert::IsTrue(chains.EndOf(center) == house.chains[CENTER].end);
  }

  TEST_METHOD(AStretchThatLeavesAGapIsNotTaken)
  {
    Household house;
    const Books books(house);
    house.Extend(CENTER, Filled(1), Encoding::LinkKind::Change);
    const Encoding::ItemLink start = house.chains[CENTER].end;
    house.Extend(CENTER, Filled(2), Encoding::LinkKind::Change);
    Assert::AreEqual(std::uint64_t{0},
                     books.identity->chains.Take(house.devices[CENTER].name,
                                                 {.start = start, .items = {{.kind = Encoding::LinkKind::Change, .name = Filled(2)}}},
                                                 Only(house.chains[CENTER].signatures)));
  }

  TEST_METHOD(TheFirstOfTwoBranchesStays)
  {
    Household house;
    Household forked = house;
    house.Extend(LAPTOP, Filled(1), Encoding::LinkKind::Change);
    forked.Extend(LAPTOP, Filled(2), Encoding::LinkKind::Change);
    forked.Extend(LAPTOP, Filled(3), Encoding::LinkKind::Change);
    const Books books(house);
    const auto take = [&books, &house](const Household& _from, std::size_t _count)
    {
      const std::vector<Encoding::LinkedItem>& items = _from.chains[LAPTOP].items;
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
