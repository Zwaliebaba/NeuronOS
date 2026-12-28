// Tests/BrokerCoreTests/BackedSuspensionsTests.cpp
//
// The key events in a home device's backup, as whole brokers (ADR-083). A node keeps no suspension in its log and a
// chain holds only their names, and a node's log drops what a later event makes void: so the backup carries the key
// events and the manifest names them. The rest of a backup has its tests in BackupTests.cpp.
#include "pch.h"
#include "CppUnitTest.h"

#include "Tests/BrokerCoreTests/BackupScene.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <set>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{

TEST_CLASS(BackedSuspensionsTests)
{
public:
  /// The laptop suspended the edge, and the center knows it from the laptop: what it holds of it, it backs up.
  [[nodiscard]] static Encoding::SignedRecord SuspendTheEdge(Scene& _scene)
  {
    Encoding::SignedRecord suspension = _scene.house.Suspension(LAPTOP, EDGE, _scene.house.chains[EDGE].end);
    _scene.machine.At(CENTER).store.events.push_back(suspension);
    return suspension;
  }
  /// The one record of suspensions that the center's backup names.
  [[nodiscard]] static NodeItemName SuspensionListOf(const Scene& _scene)
  {
    const auto manifests = _scene.Manifests(_scene.backup);
    Assert::AreEqual(std::size_t{1}, manifests.size());
    Assert::AreEqual(std::size_t{1}, manifests[0].suspensionLists.size(), L"the manifest does not name the suspensions");
    return {.kind = NodeItemKind::Record, .name = manifests[0].suspensionLists[0]};
  }

  TEST_METHOD(ASuspensionComesBackWithTheBackup)
  {
    // A node keeps no suspension in its log, and a chain holds its name alone. The backup carries it.
    Scene scene(true);
    const Encoding::SignedRecord suspension = SuspendTheEdge(scene);
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::IsFalse(std::ranges::contains(scene.backup.store.logs.at(scene.house.identity), suspension));
    static_cast<void>(SuspensionListOf(scene));

    scene.ComeBack();
    scene.TakeBack();
    const auto carry = [&scene](const Sync::SyncRequest& _request)
    {
      const auto answer =
        scene.machine.AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, *Sync::WriteSyncRequest(_request)});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"the backup did not answer");
      return *Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message);
    };
    const auto listed =
      std::get<Sync::RecordsListed>(carry(Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}}));
    Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(listed.names, name), L"the suspension is not among the key events");
    // With one of the node's log in one question, each once.
    const auto fetched =
      std::get<Sync::RecordsFetched>(carry(Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {listed.names.front(), name}}));
    Assert::AreEqual(std::size_t{2}, fetched.records.size());
    Assert::IsTrue(fetched.records[1].record == suspension.record && fetched.records[1].signatures == suspension.signatures);
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
    Assert::IsTrue(scene.Verdict().verdict == Encoding::BackupVerdict::Verified);
  }

  /// A switch by the fallback key and the first root key, which that key outlives, from the household's log as it stands.
  [[nodiscard]] static Encoding::SignedRecord SwitchOf(const Household& _house)
  {
    std::vector<Encoding::KeyGroup> keys{_house.rootKeys[0].Group(), TestKey(7).Group()};
    std::ranges::sort(keys, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
    const Encoding::SwitchRootKeys body{.fallbackKey = TestKey(3).Group(), .rootKeys = keys, .nextFallbackCommitment = TestKey(9).Name()};
    Encoding::SignedRecord made = _house.RootSigned(
      _house.author->WithLists({.restsOn = {}, .hadSeen = {}, .body = body}, _house.rootKeys[0].Name()), _house.rootKeys[0]);
    auto both = *Encoding::ReadSignatureRecord(made.signatures);
    both.groups.push_back(Encoding::ReadSignatureRecord(TestKey(3).Sign(both.subject))->groups.front());
    std::ranges::sort(both.groups, {}, &Encoding::GroupSignature::keyGroup);
    made.signatures = *Encoding::WriteSignatureRecord(both);
    return made;
  }

  /// How a recovery ends after this: the forger added a device, the center suspended it, and the switch left it out. The
  /// center's log keeps the void addition, because the suspension counts and rests on it. A node's log has no
  /// suspensions, so it drops the addition. The center's backup carries both.
  [[nodiscard]] static Encoding::BackupVerdict VerdictAfterASwitchLeftASuspendedDeviceOut(bool _isSuspensionHeld)
  {
    Scene scene(true);
    Household& house = scene.house;
    std::vector<Encoding::SignedRecord>& events = scene.machine.At(CENTER).store.events;
    const Encoding::AddDevice added{.role = Encoding::DeviceRole::Home,
                                    .nodePlace = {},
                                    .isInteractive = true,
                                    .signingKeys = TestKey(70).Group(),
                                    .unwrappingKeys = Household::Wrapping(70)};
    const Encoding::SignedRecord signedChange = SwitchOf(house);
    const Encoding::SignedRecord forged = house.RootEvent(added, 0);
    const Hash256 forgedName = Crypto::HashOf(Crypto::HashKind::KeyEvent, forged.record);
    const Household::Device edge = house.devices[EDGE];
    house.devices[EDGE].name = forgedName;
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, EDGE, {});
    house.devices[EDGE] = edge;
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    events.push_back(forged);
    events.push_back(suspension);
    events.push_back(signedChange);
    house.events.push_back(signedChange);
    StoreStandIn& store = scene.machine.At(CENTER).store;
    store.readForBackup = [listed = store.readForBackup,
                           suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      Encoding::BackupAnswer answer = listed(_question);
      auto* part = std::get_if<Encoding::BackupPart>(&answer);
      if (part != nullptr && part->isLast)
      {
        part->logFrontier.push_back(suspensionName);
        std::ranges::sort(part->logFrontier);
      }
      return answer;
    };
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::IsTrue(std::ranges::contains(events, forged), L"the center dropped the addition: the test is wrong");
    Assert::IsFalse(std::ranges::contains(scene.backup.store.logs.at(house.identity), forged), L"the node kept the addition");
    scene.ComeBack();
    scene.machine.At(NEWCOMER).store.readForBackup = [](const Encoding::BackupQuestion&) -> Encoding::BackupAnswer
    { return Encoding::BackupHeld{.missingCount = 1, .withoutContent = {}}; };
    scene.TakeBack();
    // The backup answers for both as the center's store would, though the node's log has neither.
    const auto carry = [&scene](const Sync::SyncRequest& _request)
    {
      const auto answer =
        scene.machine.AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, *Sync::WriteSyncRequest(_request)});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"the backup did not answer");
      return *Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message);
    };
    const auto listed =
      std::get<Sync::RecordsListed>(carry(Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}}));
    Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(listed.names, forgedName), L"the addition is not among the key events");
    Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(listed.names, suspensionName));
    const auto fetched =
      std::get<Sync::RecordsFetched>(carry(Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {forgedName, suspensionName}}));
    Assert::AreEqual(std::size_t{2}, fetched.records.size());
    Assert::IsTrue(fetched.records[0].record == forged.record && fetched.records[0].signatures == forged.signatures);
    Assert::IsTrue(fetched.records[1].record == suspension.record && fetched.records[1].signatures == suspension.signatures);
    // Each alone finds no hold, as on any device. Shown together, the log keeps both, as the center's does.
    const auto alone = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(alone).verdicts.at(0) == Encoding::RecordVerdict::NotYet);
    const auto spent = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{forged}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(spent).verdicts.at(0) == Encoding::RecordVerdict::Spent);
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{forged, suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts ==
                   std::vector{Encoding::RecordVerdict::Taken, Encoding::RecordVerdict::Taken});
    scene.machine.At(NEWCOMER).store.readForBackup =
      [suspensionName, _isSuspensionHeld](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      const bool isMissing = !_isSuspensionHeld && asked != nullptr && std::ranges::contains(asked->records, suspensionName);
      return Encoding::BackupHeld{.missingCount = isMissing ? 1u : 0u, .withoutContent = {}};
    };
    scene.Wait(600 * SECOND);
    return scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).verdict;
  }

  TEST_METHOD(ASuspensionOfADeviceThatASwitchLeftOutComesBackWithItsAddition)
  {
    // Finding 6 of the review of main: the backup named a suspension that the machine that came back could never take,
    // because nothing gave it the addition that the suspension rests on.
    Assert::IsTrue(VerdictAfterASwitchLeftASuspendedDeviceOut(true) == Encoding::BackupVerdict::Verified);
  }

  TEST_METHOD(ASuspensionOfADeviceThatASwitchLeftOutIsMissedWhenItIsNotHeld)
  {
    // It counts, so it is not passed over: a device that a later switch brings back has to come back suspended.
    Assert::IsTrue(VerdictAfterASwitchLeftASuspendedDeviceOut(false) == Encoding::BackupVerdict::NotYet);
  }

  /// How a recovery ends whose store does not hold an event of the second root key that the center's backup names. With
  /// the switch: it undid the event and reached the node, and everything was lost before the center backed up again.
  [[nodiscard]] static Encoding::BackupVerdict VerdictWithoutAnEventOfTheSecondRootKey(bool _isSwitched)
  {
    Scene scene(true);
    Household& house = scene.house;
    const Encoding::SignedRecord change = SwitchOf(house);
    const Encoding::SignedRecord forged = house.RootEvent(Encoding::LowerTimeFloor{WALL_START}, 1);
    scene.machine.At(CENTER).store.events.push_back(forged);
    house.events.push_back(forged); // the frontier of the center's backup
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    if (_isSwitched)
    {
      scene.backup.store.logs[house.identity].push_back(change);
    }
    scene.ComeBack();
    const Hash256 forgedName = Crypto::HashOf(Crypto::HashKind::KeyEvent, forged.record);
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{forged}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) ==
                   (_isSwitched ? Encoding::RecordVerdict::Spent : Encoding::RecordVerdict::Taken));
    scene.machine.At(NEWCOMER).store.readForBackup = [forgedName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      return Encoding::BackupHeld{.missingCount = asked != nullptr && std::ranges::contains(asked->records, forgedName) ? 1u : 0u,
                                  .withoutContent = {}};
    };
    scene.TakeBack();
    scene.Wait(600 * SECOND);
    return scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).verdict;
  }

  TEST_METHOD(AnEventThatASwitchMadeVoidKeepsNoRecoveryFromAVerdict)
  {
    // Finding 7 of the review of main: what the backup names is void, and no log holds it any more. The backup carries
    // it, and this device's own log says that it is void.
    Assert::IsTrue(VerdictWithoutAnEventOfTheSecondRootKey(true) == Encoding::BackupVerdict::Verified);
  }

  TEST_METHOD(AnEventThatCountsIsMissedWhenItIsNotHeld)
  {
    // The same event while nothing voids it: only what the log shows to be void is passed over.
    Assert::IsTrue(VerdictWithoutAnEventOfTheSecondRootKey(false) == Encoding::BackupVerdict::NotYet);
  }

  TEST_METHOD(ReviewTheSuspensionOfADeviceThatWasRemovedAndBroughtBackIsMissedWhenItIsNotHeld)
  {
    // The removal that ended it is void since the switch, so the suspension counts again.
    Assert::IsTrue(VerdictWithoutTheRemovedLaptopsSuspension(false, true) != Encoding::BackupVerdict::Verified);
  }

  TEST_METHOD(ReviewWhatWasPassedOverIsAskedAgainWhenTheLogHasChanged)
  {
    // Neither node has the switch that undid the laptop's removal in its log, and the backup node gives the laptop's backup
    // first. So the suspension is passed over as ended. The center's backup then brings the switch: it counts again.
    Assert::IsTrue(VerdictWithoutTheRemovedLaptopsSuspension(false, false, true) != Encoding::BackupVerdict::Verified,
                   L"a suspension that counts is missing from a verified backup");
  }

  TEST_METHOD(ReviewAStolenRootKeyDoesNotStopEveryBackup)
  {
    // Whoever holds one root key signs events that name as much as they may. The node takes them, and the backup went on.
    Scene scene(true);
    std::vector<Encoding::SignedRecord>& events = scene.machine.At(CENTER).store.events;
    for (std::uint64_t count = 0; count != 140; ++count)
    {
      Encoding::KeyEvent event = scene.house.author->WithLists(
        {.restsOn = {}, .hadSeen = {}, .body = Encoding::LowerTimeFloor{WALL_START - count * SECOND}}, scene.house.rootKeys[1].Name());
      for (std::uint32_t name = 0; event.hadSeen.size() < Encoding::HAD_SEEN_EVENTS_MAX; ++name)
      {
        Hash256 made = Filled(0x77);
        made[0] = static_cast<std::uint8_t>(name >> 8u);
        made[1] = static_cast<std::uint8_t>(name);
        event.hadSeen.push_back(made);
      }
      std::ranges::sort(event.hadSeen);
      events.push_back(scene.house.RootSigned(event, scene.house.rootKeys[1]));
    }
    scene.Start();
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Done,
                   std::format(L"standing {}, trouble {}", static_cast<int>(state.standing), static_cast<int>(state.trouble)).c_str());
  }

  TEST_METHOD(ReviewSuspendedDevicesWithLargeAdditionsDoNotStopEveryBackup)
  {
    // Whoever holds a root key adds devices with large events, and has them suspended: each suspension rests on one. Two
    // devices sign them here, 64 each at most. The forger's own devices do as well. The owner's suspension still goes.
    Scene scene(true);
    Household& house = scene.house;
    std::vector<Encoding::SignedRecord>& events = scene.machine.At(CENTER).store.events;
    const Encoding::SignedRecord owners = house.Suspension(CENTER, LAPTOP, {.number = 100, .hash = Filled(1)});
    events.push_back(owners);
    house.Extend(CENTER, Crypto::HashOf(Crypto::HashKind::KeyEvent, owners.record), Encoding::LinkKind::KeyEvent);
    for (std::size_t count = 0; count != 127; ++count)
    {
      Encoding::KeyEvent event = house.author->WithLists({.restsOn = {},
                                                          .hadSeen = {},
                                                          .body = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                      .nodePlace = {},
                                                                                      .isInteractive = true,
                                                                                      .signingKeys = TestKey(70).Group(),
                                                                                      .unwrappingKeys = Household::Wrapping(70)}},
                                                         house.rootKeys[1].Name());
      for (std::uint32_t name = 0; event.hadSeen.size() < Encoding::HAD_SEEN_EVENTS_MAX; ++name)
      {
        Hash256 made = Filled(static_cast<std::uint8_t>(count + 1));
        made[0] = static_cast<std::uint8_t>(name >> 8u);
        made[1] = static_cast<std::uint8_t>(name);
        event.hadSeen.push_back(made);
      }
      std::ranges::sort(event.hadSeen);
      events.push_back(house.RootSigned(event, house.rootKeys[1]));
      const std::size_t signer = count < 64 ? LAPTOP : CENTER;
      const Household::Device edge = house.devices[EDGE];
      house.devices[EDGE].name = Crypto::HashOf(Crypto::HashKind::KeyEvent, events.back().record);
      const Encoding::SignedRecord suspension = house.Suspension(signer, EDGE, {});
      house.devices[EDGE] = edge;
      events.push_back(suspension);
      house.Extend(signer, Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record), Encoding::LinkKind::KeyEvent);
    }
    scene.machine.At(CENTER).store.chains.at(house.devices[CENTER].name) = house.chains[CENTER];
    scene.Start();
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(
      state.standing == BackupStanding::Done,
      std::format(L"standing {}, trouble {}, events {}", static_cast<int>(state.standing), static_cast<int>(state.trouble), events.size())
        .c_str());
    bool isCarried = false;
    for (const Bytes& bytes : scene.Kept(scene.backup, NodeItemKind::Record))
    {
      const auto record = Encoding::ReadBackupRecord(bytes);
      const auto* carried = record ? std::get_if<Encoding::BackedSuspensions>(&*record) : nullptr;
      isCarried = isCarried || (carried != nullptr && std::ranges::contains(carried->events, owners));
    }
    Assert::IsTrue(isCarried, L"the owner's suspension was left out");
  }

  TEST_METHOD(ABackupWhoseSuspensionsAreGoneIsIncomplete)
  {
    // Nobody may be told that everything is back while it is not known who was suspended.
    Scene scene(true);
    static_cast<void>(SuspendTheEdge(scene));
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::AreEqual(std::size_t{1}, scene.backup.store.items.erase({scene.house.identity, SuspensionListOf(scene)}));
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Incomplete && state.isReadOnly);
  }

  TEST_METHOD(ABackupThatAKeyEventCameInTheMiddleOfIsGivenUp)
  {
    // The key events go to the node first. The store lists last which it holds, and by then there may be one more.
    Scene scene;
    StoreStandIn& store = scene.machine.At(CENTER).store;
    store.readForBackup = [listed = store.readForBackup](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      Encoding::BackupAnswer answer = listed(_question);
      auto* part = std::get_if<Encoding::BackupPart>(&answer);
      if (part != nullptr && part->isLast)
      {
        part->logFrontier = {TestKey(94).Name()};
      }
      return answer;
    };
    scene.Start();
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Failed && state.trouble == BackupTrouble::Changing);
    Assert::IsTrue(scene.Manifests(scene.backup).empty(), L"a manifest names a key event that no node was sent");
  }

  // ── What the review of the suspensions adds ──

  TEST_METHOD(ReviewALiftWhileReadingBringsTheOwnersBackupBack)
  {
    // The stolen laptop suspended the center below all its backups, and the center's own backup carries that. The person
    // comes back, sees it and lifts it, as ADR-083 says. From then on the center's backup has to answer again.
    Scene scene(true);
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, CENTER, scene.house.chains[CENTER].end);
    scene.machine.At(CENTER).store.events.push_back(suspension);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(SuspensionListOf(scene));
    scene.ComeBack();
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(Household::Together(
                                             {scene.house.devices[CENTER].certificate, scene.house.devices[LAPTOP].certificate}))})
                     .outcome == Outcome::Done);
    scene.Wait(30 * SECOND);
    const auto list = [&scene]
    {
      return scene.machine
        .AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name,
                                                  {},
                                                  *Sync::WriteSyncRequest(
                                                    Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}})})
        .outcome;
    };
    Assert::IsTrue(list() == Outcome::Done, L"the center's backup does not answer before the suspension is known");
    const auto take = [&scene](const Encoding::SignedRecord& _event)
    {
      const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{_event}});
      Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
    };
    take(suspension);
    Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Unknown && state.isReadOnly && state.suspended.size() == 1);
    scene.house.Show(suspension);
    take(scene.house.RootEvent(
      Encoding::LiftSuspension{.device = scene.house.devices[CENTER].name, .accepted = Encoding::AcceptEverything{}, .reaches = {}}));
    scene.Wait(60 * SECOND);
    state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.suspended.empty() && state.isReadOnly, L"the lift did not count");
    Assert::IsTrue(list() == Outcome::Done, L"the suspension is lifted and the center's backup is still passed over");
  }

  TEST_METHOD(ReviewASuspensionThatOnlyTheOwnersBackupNamesIsNotMissingFromAVerifiedOne)
  {
    // The center suspended the stolen laptop and backed that up. The backup node helps the thief: it holds back the center's
    // head. The laptop's own backup has the center's whole chain, and says of the suspension that it was not held. The
    // checkpoint node is honest and holds the center's head.
    Scene scene(true);
    const Household::Device& center = scene.house.devices[CENTER];
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, LAPTOP, scene.house.chains[LAPTOP].end);
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    scene.house.Extend(CENTER, suspensionName, Encoding::LinkKind::KeyEvent);
    StoreStandIn& store = scene.machine.At(CENTER).store;
    store.chains.at(center.name) = scene.house.chains[CENTER];
    store.events.push_back(suspension);
    store.readForBackup = [listed = store.readForBackup,
                           suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      Encoding::BackupAnswer answer = listed(_question);
      auto* part = std::get_if<Encoding::BackupPart>(&answer);
      if (part != nullptr && part->isLast)
      {
        part->logFrontier.push_back(suspensionName);
        std::ranges::sort(part->logFrontier);
      }
      return answer;
    };
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(SuspensionListOf(scene));
    const Encoding::BackupHead owners = scene.Heads(scene.backup).back();
    scene.Lose(scene.backup, NodeItemKind::Head, owners.generation);

    const auto keep = [&scene](NodeAt& _node, NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      _node.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const auto stretchOf = [](const Hash256& _device, const std::vector<Encoding::LinkedItem>& _items, const Bytes& _signatures)
    {
      Encoding::BackedChain stretch{.device = _device, .start = {}, .items = {}, .signatures = _signatures};
      for (const Encoding::LinkedItem& item : _items)
      {
        stretch.items.push_back({.name = item.name, .kind = item.kind, .held = Encoding::BackedAs::NotHeld});
      }
      return *Encoding::WriteBackupRecord(stretch);
    };
    std::vector<Encoding::LinkedItem> centerItems = scene.house.chains[CENTER].items;
    centerItems.push_back({.kind = Encoding::LinkKind::BackupManifest, .name = owners.entry.item});
    const Encoding::ItemLink centerEnd = *Encoding::FollowChain(center.name, {}, centerItems);
    Assert::AreEqual(owners.entry.number, centerEnd.number);
    const std::vector<Encoding::LinkedItem> laptopItems{{.kind = Encoding::LinkKind::Call, .name = TestKey(92).Name()}};
    const Encoding::ItemLink laptopEnd = *Encoding::FollowChain(laptop.name, {}, laptopItems);
    const Bytes laptopSigned = laptop.workingKey.Sign(laptopEnd.hash);
    std::vector<Encoding::BackedChainEnd> chains{
      {.device = laptop.name,
       .end = laptopEnd,
       .stretches = {keep(scene.backup, NodeItemKind::Record, stretchOf(laptop.name, laptopItems, laptopSigned))}},
      {.device = center.name,
       .end = centerEnd,
       .stretches = {keep(scene.backup, NodeItemKind::Record, stretchOf(center.name, centerItems, owners.signatures))}}};
    std::ranges::sort(chains, {}, &Encoding::BackedChainEnd::device);
    const Encoding::ChainPlace place{.number = laptopEnd.number + 1, .previous = laptopEnd.hash};
    const Hash256 manifest = keep(scene.backup, NodeItemKind::Record,
                                  *Encoding::WriteBackupRecord(Encoding::BackupManifest{
                                    .device = laptop.name,
                                    .generation = 1,
                                    .previous = {},
                                    .place = place,
                                    .takenAtNanoseconds = 1,
                                    .logFrontier = {Crypto::HashOf(Crypto::HashKind::KeyEvent, scene.house.events.back().record)},
                                    .credentialLists = {},
                                    .chains = chains,
                                    .objects = {},
                                    .lockRecords = {},
                                    .suspensionLists = {}}));
    const Bytes headSigned = laptop.workingKey.Sign(Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, manifest));
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = laptop.name,
       .generation = 1,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = manifest, .previous = place.previous},
       .signatures = headSigned});
    static_cast<void>(keep(scene.backup, NodeItemKind::Head, head));

    scene.ComeBack();
    // Its store holds everything but the suspension, which nothing hands over.
    scene.machine.At(NEWCOMER).store.readForBackup = [suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      return Encoding::BackupHeld{.missingCount = asked != nullptr && std::ranges::contains(asked->records, suspensionName) ? 1u : 0u,
                                  .withoutContent = {}};
    };
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(
                                             Household::Together({center.certificate, laptop.certificate}))})
                     .outcome == Outcome::Done);
    const auto take = [&scene](const Hash256& _device, const Encoding::ItemLink& _start, const std::vector<Encoding::LinkedItem>& _items,
                               const Bytes& _signed)
    {
      const Encoding::ItemLink end = *Encoding::FollowChain(_device, _start, _items);
      const auto taken = scene.machine.AskAsStore(
        NEWCOMER, Encoding::TakeChain{.device = _device, .stretch = {.start = _start, .items = _items}, .signatures = {_signed}});
      Assert::IsTrue(taken.outcome == Outcome::Done && ResultOf<Encoding::ChainTaken>(taken).signedUpTo == end.number);
    };
    take(center.name, {}, centerItems, owners.signatures);
    take(laptop.name, {}, laptopItems, laptopSigned);
    take(laptop.name, laptopEnd, {{.kind = Encoding::LinkKind::BackupManifest, .name = manifest}}, headSigned);
    scene.Wait(300 * SECOND);
    const auto state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.verdict != Encoding::BackupVerdict::Verified,
                   L"the owner suspended the stolen laptop, that is missing, and the laptop's backup is called verified");
  }

  TEST_METHOD(ReviewBulkySuspensionsAreReadUpToABoundForAHeadNobodySigned)
  {
    // The stolen laptop may store at the node. It puts a head there under the center's name, which nobody signed, whose
    // manifest names as many bulky records as it may. A manifest is read before it is proven.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Encoding::BackupHead owners = scene.Heads(scene.backup).back();
    const auto keep = [&scene](NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      scene.backup.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const Encoding::SignedRecord suspension = SuspendTheEdge(scene);
    Encoding::BackupManifest forged = scene.Manifests(scene.backup).back();
    std::size_t recordBytes = 0;
    // The center's own manifest names a record already: its key events.
    for (std::size_t list = forged.suspensionLists.size(); list != Encoding::BACKUP_SUSPENSION_LISTS_MAX; ++list)
    {
      const Bytes signatures(1'900'000, static_cast<std::uint8_t>(list + 1));
      const Bytes record =
        *Encoding::WriteBackupRecord(Encoding::BackedSuspensions{.events = {{.record = suspension.record, .signatures = signatures}}});
      recordBytes = record.size();
      forged.suspensionLists.push_back(keep(NodeItemKind::Record, record));
    }
    std::ranges::sort(forged.suspensionLists);
    forged.generation += 1;
    forged.previous = owners.entry.item;
    forged.place.number += 1;
    Encoding::BackupHead head = owners;
    head.generation = forged.generation;
    head.entry.number = forged.place.number;
    head.entry.item = keep(NodeItemKind::Record, *Encoding::WriteBackupRecord(forged));
    static_cast<void>(keep(NodeItemKind::Head, *Encoding::WriteBackupHead(head)));
    // The same record in two places is no manifest at all.
    Encoding::BackupManifest twice = forged;
    twice.suspensionLists.assign(2, forged.suspensionLists.front());
    Assert::IsFalse(Encoding::WriteBackupRecord(twice).has_value());

    StoreStandIn& node = scene.machine.At(BACKUP_NODE).store;
    std::size_t readCount = 0;
    node.serveNode = [&readCount, names = forged.suspensionLists, serve = node.serveNode](const Encoding::ServeNode& _asked)
    {
      const auto call = Encoding::ReadNodeStoreCall(_asked.call);
      const auto* get = call ? std::get_if<Encoding::NodeStoreGet>(&*call) : nullptr;
      readCount += get != nullptr && get->get.offsetBytes == 0 && std::ranges::contains(names, get->get.item.name) ? 1 : 0;
      return serve(_asked);
    };
    scene.ComeBack();
    scene.Wait(120 * SECOND);
    const std::size_t readMax = (Encoding::BACKUP_SUSPENSION_BYTES_MAX / recordBytes) + 1;
    Assert::IsTrue(readCount != 0 && readCount <= readMax, std::format(L"{} records were read for one unsigned head", readCount).c_str());
  }

  TEST_METHOD(MoreSuspensionsThanOneRecordHoldsAllComeBack)
  {
    Scene scene(true);
    std::vector<Encoding::SignedRecord>& events = scene.machine.At(CENTER).store.events;
    std::vector<Hash256> suspensions;
    for (const std::size_t signer : {LAPTOP, CENTER})
    {
      for (std::size_t count = 0; count != 40; ++count)
      {
        events.push_back(scene.house.Suspension(signer, EDGE, scene.house.chains[EDGE].end));
        suspensions.push_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, events.back().record));
        scene.house.Extend(signer, suspensions.back(), Encoding::LinkKind::KeyEvent);
      }
    }
    const Hash256 center = scene.house.devices[CENTER].name;
    scene.machine.At(CENTER).store.chains.at(center) = scene.house.chains[CENTER];
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::AreEqual(std::size_t{2}, scene.Manifests(scene.backup).at(0).suspensionLists.size());
    scene.ComeBack();
    // Not all is held until all of them came, so the backup goes on answering.
    scene.machine.At(NEWCOMER).store.readForBackup = [](const Encoding::BackupQuestion&) -> Encoding::BackupAnswer
    { return Encoding::BackupHeld{.missingCount = 1, .withoutContent = {}}; };
    scene.TakeBack();
    // Asked for as a store asks: all of them, and again for what one answer had no room for.
    std::set<Hash256> left(suspensions.begin(), suspensions.end());
    for (int round = 0; round != 8 && !left.empty(); ++round)
    {
      Sync::FetchRecords fetch{.list = Sync::RecordList::KeyEvents, .names = {left.begin(), left.end()}};
      fetch.names.resize(std::min(fetch.names.size(), Sync::FETCHED_RECORDS_MAX));
      const auto answer =
        scene.machine.AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, *Sync::WriteSyncRequest(fetch)});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"the backup did not answer");
      const auto fetched = std::get<Sync::RecordsFetched>(*Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message));
      for (const Sync::FetchedRecord& record : fetched.records)
      {
        Assert::AreEqual(std::size_t{1}, left.erase(Crypto::HashOf(Crypto::HashKind::KeyEvent, record.record)));
      }
    }
    Assert::IsTrue(left.empty(), std::format(L"{} suspensions did not come back", left.size()).c_str());
  }

  /// The center's backup as the program before this one wrote it: the manifest without its last list, which is empty.
  static void MakeOld(Scene& _scene)
  {
    const Household::Device& center = _scene.house.devices[CENTER];
    Encoding::BackupHead head = _scene.Heads(_scene.backup).back();
    Bytes manifest = *Encoding::WriteBackupRecord(_scene.Manifests(_scene.backup).back());
    manifest.resize(manifest.size() - 4);
    Assert::IsFalse(Encoding::ReadBackupRecord(manifest).has_value());
    for (NodeAt* node : {&_scene.backup, &_scene.checkpoint})
    {
      _scene.Lose(*node, NodeItemKind::Head, head.generation);
    }
    _scene.Lose(_scene.backup, NodeItemKind::Record);
    head.entry.item = Encoding::NameOfNodeItem(NodeItemKind::Record, manifest);
    head.signatures = center.workingKey.Sign(Encoding::LinkOf(center.name, {.number = head.entry.number, .previous = head.entry.previous},
                                                              Encoding::LinkKind::BackupManifest, head.entry.item));
    const Bytes headBytes = *Encoding::WriteBackupHead(head);
    const NodeItemName headName{.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, headBytes)};
    _scene.backup.store.items[{_scene.house.identity, {.kind = NodeItemKind::Record, .name = head.entry.item}}].bytes = manifest;
    _scene.backup.store.items[{_scene.house.identity, headName}].bytes = headBytes;
    _scene.checkpoint.store.items[{_scene.house.identity, headName}].bytes = headBytes;
  }

  TEST_METHOD(ReviewABackupFromBeforeThisIsNeverVerified)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    MakeOld(scene);
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Incomplete && state.isReadOnly);
  }

  TEST_METHOD(ReviewASuspensionThatARemovalEndedDoesNotKeepEveryRecoveryFromAVerdict)
  {
    Assert::IsTrue(VerdictWithoutTheRemovedLaptopsSuspension(false) == Encoding::BackupVerdict::Verified,
                   L"what a removal ended is waited for");
  }

  TEST_METHOD(ASuspensionThatTheRemovalKeepsIsStillMissedWhenItIsNotHeld)
  {
    Assert::IsTrue(VerdictWithoutTheRemovedLaptopsSuspension(true) != Encoding::BackupVerdict::Verified,
                   L"a suspension that is in force is missing from a verified backup");
  }

private:
  /// How a recovery ends whose store does not hold a suspension that the removed laptop signed.
  [[nodiscard]] static Encoding::BackupVerdict VerdictWithoutTheRemovedLaptopsSuspension(bool _isKept, bool _isBroughtBack = false,
                                                                                         bool _isSwitchLate = false)
  {
    // The laptop suspended the edge and backed up. Later the laptop was removed, and the suspension was not kept. Its own
    // backup from below the cut is still on the node, and names a suspension that no log has a use for any more.
    Scene scene(true);
    const Encoding::SignedRecord change = SwitchOf(scene.house);
    const Hash256 changeName = Crypto::HashOf(Crypto::HashKind::KeyEvent, change.record);
    if (_isSwitchLate)
    {
      scene.machine.At(CENTER).store.events.push_back(change); // the center's log and backup have it
      scene.house.events.push_back(change);
    }
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    if (_isSwitchLate)
    {
      std::erase(scene.backup.store.logs[scene.house.identity], change); // and neither node gives it with its log
      std::erase(scene.checkpoint.store.logs[scene.house.identity], change);
    }
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, EDGE, scene.house.chains[EDGE].end);
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    std::vector<Encoding::LinkedItem> items = scene.house.chains[LAPTOP].items;
    items.push_back({.kind = Encoding::LinkKind::KeyEvent, .name = suspensionName});
    const Encoding::ItemLink end = *Encoding::FollowChain(laptop.name, {}, items);
    Encoding::BackedChain stretch{.device = laptop.name, .start = {}, .items = {}, .signatures = suspension.signatures};
    for (const Encoding::LinkedItem& item : items)
    {
      stretch.items.push_back({.name = item.name,
                               .kind = item.kind,
                               .held = item.name == suspensionName ? Encoding::BackedAs::Held : Encoding::BackedAs::NotHeld});
    }
    const auto keep = [&scene](NodeAt& _node, NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      _node.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const Hash256 stretchName = keep(scene.backup, NodeItemKind::Record, *Encoding::WriteBackupRecord(stretch));
    const Hash256 listName =
      keep(scene.backup, NodeItemKind::Record, *Encoding::WriteBackupRecord(Encoding::BackedSuspensions{.events = {suspension}}));
    const Encoding::ChainPlace place{.number = end.number + 1, .previous = end.hash};
    const Hash256 manifest = keep(
      scene.backup, NodeItemKind::Record,
      *Encoding::WriteBackupRecord(Encoding::BackupManifest{.device = laptop.name,
                                                            .generation = 1,
                                                            .previous = {},
                                                            .place = place,
                                                            .takenAtNanoseconds = 1,
                                                            .logFrontier = {suspensionName},
                                                            .credentialLists = {},
                                                            .chains = {{.device = laptop.name, .end = end, .stretches = {stretchName}}},
                                                            .objects = {},
                                                            .lockRecords = {},
                                                            .suspensionLists = {listName}}));
    const Hash256 link = Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, manifest);
    const Bytes signedLink = laptop.workingKey.Sign(link);
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = laptop.name,
       .generation = 1,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = manifest, .previous = place.previous},
       .signatures = signedLink});
    static_cast<void>(keep(scene.backup, NodeItemKind::Head, head));
    static_cast<void>(keep(scene.checkpoint, NodeItemKind::Head, head));
    scene.backup.store.logs[scene.house.identity].push_back(
      scene.house.RootEvent(Encoding::RemoveDevice{.device = laptop.name,
                                                   .cut = {.number = place.number, .hash = link},
                                                   .heir = {},
                                                   .keeps = _isKept ? std::vector{suspensionName} : std::vector<Hash256>{}}));

    if (_isBroughtBack)
    {
      scene.backup.store.logs[scene.house.identity].push_back(SwitchOf(scene.house)); // it does not name the removal
    }
    scene.ComeBack();
    if (_isSwitchLate)
    {
      scene.machine.At(NEWCOMER).store.readForBackup = [](const Encoding::BackupQuestion&) -> Encoding::BackupAnswer
      { return Encoding::BackupHeld{.missingCount = 1, .withoutContent = {}}; };
    }
    scene.TakeBack();
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) ==
                     (_isKept || _isBroughtBack ? Encoding::RecordVerdict::Taken : Encoding::RecordVerdict::Spent),
                   L"suspension");
    // The store holds everything but that.
    scene.machine.At(NEWCOMER).store.readForBackup = [suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      return Encoding::BackupHeld{.missingCount = asked != nullptr && std::ranges::contains(asked->records, suspensionName) ? 1u : 0u,
                                  .withoutContent = {}};
    };
    bool isChangeHeld = false;
    if (_isSwitchLate)
    {
      scene.machine.At(NEWCOMER).store.readForBackup =
        [&, held = scene.machine.At(NEWCOMER).store.readForBackup](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
      {
        const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
        const bool isMissing = asked != nullptr && !isChangeHeld && std::ranges::contains(asked->records, changeName);
        return isMissing ? Encoding::BackupAnswer{Encoding::BackupHeld{.missingCount = 1, .withoutContent = {}}} : held(_question);
      };
    }
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeChain{.device = laptop.name,
                                                               .stretch = {.start = {}, .items = items},
                                                               .signatures = {suspension.signatures}})
                     .outcome == Outcome::Done);
    Assert::IsTrue(
      scene.machine
        .AskAsStore(NEWCOMER, Encoding::TakeChain{.device = laptop.name,
                                                  .stretch = {.start = end,
                                                              .items = {{.kind = Encoding::LinkKind::BackupManifest, .name = manifest}}},
                                                  .signatures = {signedLink}})
        .outcome == Outcome::Done);
    if (_isSwitchLate)
    {
      // The laptop's backup is read first. Then the center's gives the switch, and the center's is whole with it.
      scene.Wait(60 * SECOND);
      Assert::IsTrue(scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).verdict == Encoding::BackupVerdict::NotYet,
                     L"early verdict");
      const auto late = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{change}});
      Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(late).verdicts.at(0) == Encoding::RecordVerdict::Taken,
                     std::format(L"late {}", static_cast<int>(ResultOf<Encoding::KeyEventsTaken>(late).verdicts.at(0))).c_str());
      isChangeHeld = true;
    }
    scene.Wait(600 * SECOND);
    const auto state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    return state.verdict;
  }
};

} // namespace Neuron::BrokerCoreTests
