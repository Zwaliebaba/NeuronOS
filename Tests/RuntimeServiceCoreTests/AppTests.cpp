// Tests/RuntimeServiceCoreTests/AppTests.cpp
//
// Which publication of an app runs, and that none runs that you did not publish or whose links do not match (ADR-096,
// ADR-097). Every refusal is seen from outside, by the caller of the object the app's component stands behind.
#include "pch.h"

#include "Crypto/SigningKey.h"
#include "Encoding/Keys.h"
#include "PCode/ComponentFile.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/AppPublication.h"
#include "RuntimeServiceCore/AppVersions.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <algorithm>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

/// Calls the object's first operation as a new write, and answers with what the caller was told.
[[nodiscard]] CallerAnswer Write(World& _world, const Crypto::Hash256& _object, const Crypto::Hash256& _interfaceHash,
                                 std::uint64_t _waitNanoseconds = 10 * ONE_SECOND)
{
  Rig rig(_world);
  const Encoding::CallPurpose purpose =
    Encoding::FirstSend{.intent = INTENT, .endsAtNanoseconds = rig.WallNanoseconds() + 3600 * ONE_SECOND};
  const std::uint64_t call = rig.Serve(CallFor(_object, _interfaceHash, RECORD, purpose, Bytes64(5)), _waitNanoseconds);
  rig.Run(20 * ONE_SECOND);
  const CallerAnswer* const answer = rig.AnswerOf(call);
  Assert::IsTrue(answer != nullptr, L"every call is answered by its deadline");
  return answer == nullptr ? CallerAnswer{} : *answer;
}

[[nodiscard]] CallerAnswer WriteTally(World& _world)
{
  return Write(_world, TALLY, TALLY_INTERFACE);
}

void ExpectRan(World& _world, const wchar_t* _message)
{
  _world.tallyApp = TallyApp;
  const CallerAnswer answer = WriteTally(_world);
  Assert::IsTrue(answer.outcome == PCode::Outcome::Done, _message);
}

/// That the call is refused with this answer, and that nothing was started, written or sent for it.
void ExpectRefused(World& _world, const Crypto::Hash256& _object, const Crypto::Hash256& _interfaceHash, PCode::Outcome _outcome,
                   PCode::Detail _detail, const wchar_t* _message)
{
  _world.tallyApp = TallyApp;
  const CallerAnswer answer = Write(_world, _object, _interfaceHash);
  Assert::IsTrue(answer.outcome == _outcome, _message);
  Assert::IsTrue(answer.detail == static_cast<std::uint32_t>(_detail), _message);
  Assert::IsTrue(PCode::EffectOf(answer.outcome) == PCode::Effect::None, L"the answer says that nothing happened");
  Assert::IsTrue(_world.started.empty() && _world.instances.empty(), L"no instance was handed a component");
  Assert::IsTrue(_world.VersionCount(_object) == 0 && _world.ledger.posts.empty(), L"nothing was written and nothing was sent");
}

void ExpectTallyRefused(World& _world, PCode::Outcome _outcome, PCode::Detail _detail, const wchar_t* _message)
{
  ExpectRefused(_world, TALLY, TALLY_INTERFACE, _outcome, _detail, _message);
}

[[nodiscard]] std::uint32_t PlaceOf(const AppToPublish& _app, std::uint8_t _component)
{
  const std::vector<std::uint8_t> file{_component};
  return static_cast<std::uint32_t>(std::ranges::find(_app.files, file) - _app.files.begin());
}

/// The link for this import of the app of every component.
[[nodiscard]] Encoding::AppLink& LinkOf(AppToPublish& _app, std::uint8_t _importer, const Crypto::Hash256& _interfaceHash)
{
  const std::uint32_t importer = PlaceOf(_app, _importer);
  const auto found = std::ranges::find_if(_app.manifest.links, [&](const Encoding::AppLink& _link)
                                          { return _link.importer == importer && _link.interfaceHash == _interfaceHash; });
  Assert::IsTrue(found != _app.manifest.links.end(), L"the app has that link");
  return *found;
}

/// Somebody else who publishes apps: a key group with one key.
class Publisher
{
public:
  explicit Publisher(std::uint8_t _seed)
    : m_seed(Filled(_seed)),
      m_key(m_seed)
  {
    const auto key = m_key.PublicKey();
    m_group.keys = {
      {.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = {key.bytes.begin(), key.bytes.end()}}};
  }

  [[nodiscard]] Crypto::Hash256 Name() const
  {
    return Encoding::NameOf(m_group).value_or(Crypto::Hash256{});
  }

  [[nodiscard]] Encoding::PublisherSignature Sign(const Encoding::AppManifest& _manifest) const
  {
    const auto bytes = Encoding::WriteAppManifest(_manifest);
    Assert::IsTrue(bytes.has_value(), L"the manifest can be written");
    const Crypto::Hash256 subject = Crypto::HashOf(Crypto::HashKind::AppManifest, *bytes);
    std::vector<std::uint8_t> signature(Crypto::ED25519_SIGNATURE_BYTES);
    Assert::IsTrue(m_key.Sign(subject, signature), L"the key signs");
    const Encoding::SignatureRecord record{
      .subject = subject,
      .groups = {{.keyGroup = Name(),
                  .signatures = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = signature}}}}};
    return {.keys = m_group, .signatures = Encoding::WriteSignatureRecord(record).value_or(std::vector<std::uint8_t>{})};
  }

private:
  [[nodiscard]] static std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> Filled(std::uint8_t _byte)
  {
    std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> seed{};
    seed.fill(_byte);
    return seed;
  }

  std::array<std::uint8_t, Crypto::ED25519_SEED_BYTES> m_seed;
  Crypto::SigningKey m_key;
  Encoding::KeyGroup m_group;
};

[[nodiscard]] AppToPublish AppOf(const Publisher& _publisher)
{
  AppToPublish app = MakeApp(EveryComponent());
  app.manifest.publisher = Encoding::AppPublisher{.keys = _publisher.Name(), .name = "Somebody else"};
  app.publisher = _publisher.Sign(app.manifest);
  return app;
}

/// Posts through the helper's handle and counts through it, as if the two members of the front's instance did.
[[nodiscard]] AppStep FrontApp(std::uint32_t, std::uint32_t, std::span<const std::uint8_t> _values, const std::vector<AppReply>& _replies)
{
  if (_replies.empty())
  {
    return AppCall{.handle = HELPER_LEDGER_HANDLE, .operation = 0, .values = {_values.begin(), _values.end()}, .isSplittable = true};
  }
  if (_replies.size() == 1)
  {
    return AppCall{.handle = HELPER_COUNTER_HANDLE, .operation = 0, .values = {_values.begin(), _values.end()}, .isSplittable = false};
  }
  return AppReturn{.outcome = _replies[1].outcome, .values = _replies[0].values};
}

[[nodiscard]] Encoding::GrantedCapability Granted(const Crypto::Hash256& _object)
{
  return {
    .capability = {.object = _object, .delegation = std::nullopt}, .rights = Encoding::RIGHT_INVOKE, .expiresAtNanoseconds = std::nullopt};
}

} // namespace

TEST_CLASS(AppTests)
{
public:
  // ── Which publication counts ──

  TEST_METHOD(AnAppNobodyPublishedDoesNotStart)
  {
    World world;
    world.Unpublish();
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"there is nothing to run");
  }

  TEST_METHOD(AnAppThatYouDidNotSignDoesNotStart)
  {
    // The version is in the store, with everything in it as it should be. The broker does not admit its signature.
    World world;
    world.Unpublish();
    world.verdicts[world.Publish(MakeApp(EveryComponent()))] = Encoding::ChangeVerdict::Refused;
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"an unsigned app is refused");

    World held;
    held.Unpublish();
    held.verdicts[held.Publish(MakeApp(EveryComponent()))] = Encoding::ChangeVerdict::Held;
    ExpectTallyRefused(held, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"and so is one that is held for you to decide on");
  }

  TEST_METHOD(AnAppThatCanNotBeJudgedYetIsNotAvailable)
  {
    World world;
    world.Unpublish();
    world.verdicts[world.Publish(MakeApp(EveryComponent()))] = Encoding::ChangeVerdict::NotYet;
    ExpectTallyRefused(world, PCode::Outcome::NotAvailableOffline, PCode::Detail::None, L"it may run once the signer is known here");
  }

  TEST_METHOD(AVersionThatIsNotYoursChangesNothing)
  {
    // It follows the newest one, and it leaves the tally's component out. Were it to count, the app would be another.
    World world;
    AppToPublish forged = MakeApp({{VAULT_COMPONENT}}, 2);
    world.verdicts[world.Publish(forged)] = Encoding::ChangeVerdict::Refused;
    ExpectRan(world, L"yours goes on running");
  }

  TEST_METHOD(YourNextVersionIsFoundBeyondOneThatIsNotYours)
  {
    World world;
    world.verdicts[world.Publish(MakeApp(EveryComponent(), 2))] = Encoding::ChangeVerdict::Refused;
    AppToPublish broken = MakeApp(EveryComponent(), 3);
    LinkOf(broken, TALLY_COMPONENT, LEDGER_INTERFACE).exporter = PlaceOf(broken, VAULT_COMPONENT);
    world.Publish(broken);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"the third is the newest, and it is the one read");
  }

  TEST_METHOD(OfTwoPublishedApartNeitherRunsUntilOneFollowsBoth)
  {
    World world;
    const std::vector<Crypto::Hash256> first = world.objects[APP].heads;
    AppToPublish broken = MakeApp(EveryComponent(), 2);
    LinkOf(broken, TALLY_COMPONENT, LEDGER_INTERFACE).exporter = PlaceOf(broken, VAULT_COMPONENT);
    world.Publish(broken, first);
    world.Publish(broken, first);
    ExpectRan(world, L"what both of them follow goes on running");

    world.Restart();
    world.started.clear();
    const std::uint64_t postCount = world.ledger.posts.size();
    world.Publish(broken);
    Rig rig(world);
    const Encoding::CallPurpose purpose =
      Encoding::FirstSend{.intent = NameOf(10, 2), .endsAtNanoseconds = rig.WallNanoseconds() + 3600 * ONE_SECOND};
    const std::uint64_t call = rig.Serve(CallFor(TALLY, TALLY_INTERFACE, RECORD, purpose, Bytes64(5)), 10 * ONE_SECOND);
    rig.Run(20 * ONE_SECOND);
    const CallerAnswer* const answer = rig.AnswerOf(call);
    Assert::IsTrue(answer != nullptr && answer->detail == static_cast<std::uint32_t>(PCode::Detail::LinkMismatch),
                   L"the one that follows both is the newest, and it is the one read");
    Assert::IsTrue(world.started.empty() && world.ledger.posts.size() == postCount);
  }

  TEST_METHOD(TwoFirstVersionsPublishedApartRunNeither)
  {
    World world;
    world.Unpublish();
    const std::vector<Crypto::Hash256> creation = world.objects[APP].heads;
    world.Publish(MakeApp(EveryComponent(), 1), creation);
    world.Publish(MakeApp(EveryComponent(), 1), creation);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"nothing says which of the two is meant");
    world.Publish(MakeApp(EveryComponent(), 2));
    ExpectRan(world, L"and the one that follows both runs");
  }

  TEST_METHOD(AnObjectWhoseComponentWasLeftOutGoesOnWithTheLastVersionThatHadIt)
  {
    World world;
    world.Publish(MakeApp({{VAULT_COMPONENT}, {CALLER_COMPONENT}}, 2));
    ExpectRan(world, L"an object is bound to its component for good");
  }

  TEST_METHOD(AComponentThatIsInNoVersionDoesNotRun)
  {
    World world;
    world.Unpublish();
    world.Publish(MakeApp({{VAULT_COMPONENT}}));
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"you published no such component");
  }

  TEST_METHOD(ANumberDoesNotMakeAVersionTheNewest)
  {
    World world;
    AppToPublish broken = MakeApp(EveryComponent(), 1);
    LinkOf(broken, TALLY_COMPONENT, LEDGER_INTERFACE).exporter = PlaceOf(broken, VAULT_COMPONENT);
    world.Unpublish();
    world.Publish(MakeApp(EveryComponent(), 9));
    world.Publish(broken);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"what you published last is read, whatever it says");
  }

  // ── What is in a publication ──

  TEST_METHOD(ANewestVersionThatCanNotBeReadIsNotPassedOver)
  {
    World world;
    world.PublishContents({{1, 0, 3}});
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"going back to the last one would hide it");

    World later;
    later.PublishContents({{1, 0, 3}}, {}, Encoding::APP_CONTENT_VERSION + 1);
    ExpectTallyRefused(later, PCode::Outcome::UnsupportedVersion, PCode::Detail::None, L"and one from a later build says so");
  }

  TEST_METHOD(AContentThatIsNotHereIsNotAvailable)
  {
    World world;
    world.Unpublish();
    const AppToPublish app = MakeApp(EveryComponent());
    world.Publish(app);
    const auto manifest = Encoding::ReadManifest(world.objects[APP].versions.back().manifest);
    Assert::IsTrue(manifest.has_value());
    if (manifest)
    {
      world.chunks.erase(manifest->chunks[1 + std::size_t{PlaceOf(app, TALLY_COMPONENT)}].address);
    }
    ExpectTallyRefused(world, PCode::Outcome::NotAvailableOffline, PCode::Detail::None, L"it runs once the rest has come");
  }

  TEST_METHOD(ABuildThatIsNotTheOneNamedIsRefused)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    app.files[PlaceOf(app, VAULT_COMPONENT)] = {TALLY_COMPONENT};
    world.Publish(app);
    World other = world;
    ExpectRefused(world, VAULT, VAULT_INTERFACE, PCode::Outcome::Rejected, PCode::Detail::NotPublished,
                  L"what is to run is held against its name");
    ExpectRan(other, L"and what is not to run is not read");
  }

  TEST_METHOD(AComponentThatDoesNotVerifyDoesNotStart)
  {
    // Nobody but its own instance can tell (ADR-142), and that is before anything of it ran.
    World world;
    const Creation broken = ActiveObject(7, Encoding::MergeMode{}, LEDGER_INTERFACE, WRONG_COMPONENT);
    world.AddObject(broken, WRONG_COMPONENT);
    std::vector<std::vector<std::uint8_t>> files = EveryComponent();
    files.push_back({WRONG_COMPONENT});
    AppToPublish app = MakeApp(files, 2);
    app.manifest.components[PlaceOf(app, WRONG_COMPONENT)].interfaces = {
      app.manifest.components[PlaceOf(app, LEDGER_COMPONENT)].interfaces[0]};
    world.Publish(app);
    World other = world;
    const CallerAnswer answer = Write(world, broken.name, LEDGER_INTERFACE);
    Assert::IsTrue(PCode::EffectOf(answer.outcome) == PCode::Effect::None && answer.outcome != PCode::Outcome::Done,
                   L"the answer says that nothing happened");
    Assert::AreEqual(std::size_t{1}, world.started.size(), L"an instance was handed it");
    Assert::IsTrue(world.VersionCount(broken.name) == 0, L"and nothing was written");
    ExpectRan(other, L"the app's other components are none the worse");
  }

  TEST_METHOD(AComponentThatIsNotWhatItsManifestSaysDoesNotStart)
  {
    const auto expect = [](const auto& _lie, const wchar_t* _message)
    {
      World world;
      world.tallyApp = TallyApp;
      AppToPublish app = MakeApp({{TALLY_COMPONENT}, {VAULT_COMPONENT}}, 2); // nobody here says anything else of the tally
      _lie(app.manifest.components[PlaceOf(app, TALLY_COMPONENT)]);
      world.Publish(app);
      const CallerAnswer answer = WriteTally(world);
      Assert::IsTrue(answer.outcome == PCode::Outcome::Rejected, _message);
      Assert::IsTrue(answer.detail == static_cast<std::uint32_t>(PCode::Detail::LinkMismatch), _message);
      Assert::AreEqual(std::size_t{1}, world.started.size(), L"its instance is who said so");
      Assert::IsTrue(world.recordEnterCount == 0, L"and it was not entered");
      Assert::IsTrue(world.VersionCount(TALLY) == 0 && world.ledger.posts.empty(), L"nothing was written and nothing was sent");
    };
    expect([](Encoding::AppComponent& _tally) { ++_tally.builds[0].memoryBytes; }, L"another memory");
    expect([](Encoding::AppComponent& _tally) { --_tally.builds[0].frameSlotCount; }, L"fewer frame slots");
    expect([](Encoding::AppComponent& _tally) { std::swap(_tally.interfaces[1], _tally.interfaces[2]); }, L"another order");
    expect([](Encoding::AppComponent& _tally) { _tally.interfaces[TALLY_EXPORT].operations[1] = PCode::OperationKind::Write; },
           L"a read that is called a write");
  }

  TEST_METHOD(ABuildForALaterPCodeIsNotTakenForOneOfThis)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    app.manifest.components[PlaceOf(app, VAULT_COMPONENT)].builds[0].pcodeVersion = PCode::PCODE_VERSION + 1;
    world.Publish(app);
    ExpectRefused(world, VAULT, VAULT_INTERFACE, PCode::Outcome::UnsupportedVersion, PCode::Detail::None,
                  L"the app has no build of it for this one");
  }

  // ── A store that hands over something else ──

  TEST_METHOD(AManifestOrAChunkThatIsNotTheOneNamedIsRefused)
  {
    // The first version runs. The second is the same but for one link, and the store shows a part of the first in its
    // place, so that everything it shows fits together and would run.
    for (const bool isManifest : {true, false})
    {
      World world;
      const Encoding::StoredVersion first = world.objects[APP].versions.back();
      AppToPublish other = MakeApp(EveryComponent(), 2);
      LinkOf(other, TALLY_COMPONENT, LEDGER_INTERFACE).exporter = PlaceOf(other, VAULT_COMPONENT);
      world.Publish(other);
      Encoding::StoredVersion& second = world.objects[APP].versions.back();
      const auto before = Encoding::ReadManifest(first.manifest);
      const auto after = Encoding::ReadManifest(second.manifest);
      Assert::IsTrue(before.has_value() && after.has_value());
      if (isManifest)
      {
        second.manifest = first.manifest;
      }
      else if (before && after)
      {
        world.chunks[after->chunks[0].address] = world.chunks[before->chunks[0].address];
      }
      ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"your signature is on something else");
    }
  }

  TEST_METHOD(AWriteToAnotherObjectIsNoVersionOfTheApp)
  {
    // A node may write the tally, and the broker admits that. Shown as a version of the app it would run what the node
    // chose.
    World world;
    Encoding::StoredVersion version = world.objects[APP].versions.back();
    auto change = Encoding::ReadChange(version.change);
    auto* const write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
    Assert::IsTrue(write != nullptr);
    if (write != nullptr)
    {
      write->object = TALLY;
      version.change = Encoding::WriteChange(*change).value_or(std::vector<std::uint8_t>{});
    }
    world.Unpublish();
    world.objects[APP].versions.push_back(version);
    world.objects[APP].versionIntents.emplace_back();
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"it writes something else");
  }

  TEST_METHOD(ACreationThatIsNotTheObjectsIsRefused)
  {
    World world;
    world.objects[TALLY].creation = FRONT_CREATION.change;
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::None, L"what the tally runs is in its own creation");

    World other;
    other.objects[APP].creation = CreationOf(9, APP_CREATION.created).change;
    ExpectTallyRefused(other, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"and that it is an app is in the app's");
  }

  // ── What the next version follows ──

  TEST_METHOD(ForgedVersionsDoNotStopTheNextOne)
  {
    // One forged version follows yours, so yours is a head no more, and more others than a change may name are heads.
    World world;
    const Crypto::Hash256 yours = world.objects[APP].heads.front();
    std::vector<RuntimeServiceCore::AppVersion> versions{{.change = yours, .follows = {}, .isAdmitted = true}};
    const auto forge = [&world, &versions](const Crypto::Hash256& _follows, std::vector<std::size_t> _places)
    {
      const Crypto::Hash256 forged = world.Publish(MakeApp({{VAULT_COMPONENT}}, versions.size() + 1), {_follows});
      world.verdicts[forged] = Encoding::ChangeVerdict::Refused;
      versions.push_back({.change = forged, .follows = std::move(_places), .isAdmitted = false});
    };
    forge(yours, {0});
    for (std::size_t count = 0; count <= Encoding::FOLLOWED_CHANGES_MAX; ++count)
    {
      forge(APP, {});
    }
    Assert::IsFalse(std::ranges::contains(world.objects[APP].heads, yours));
    const std::vector<Crypto::Hash256> follows = RuntimeServiceCore::WhatToFollow(APP, versions);
    Assert::IsTrue(follows == std::vector{yours}, L"what you published last, and nothing that is forged");
    AppToPublish broken = MakeApp(EveryComponent(), 2);
    LinkOf(broken, TALLY_COMPONENT, LEDGER_INTERFACE).exporter = PlaceOf(broken, VAULT_COMPONENT);
    world.Publish(broken, follows);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"the new one is the newest, and it is the one read");
  }

  TEST_METHOD(TheNextVersionFollowsAllThatNoOtherOfYoursFollows)
  {
    const auto name = [](std::uint8_t _number) { return NameOf(30, _number); };
    using RuntimeServiceCore::WhatToFollow;
    Assert::IsTrue(WhatToFollow(APP, {}) == std::vector{APP}, L"the first follows the creation");
    // 0 and 1 were published apart; 2 is forged and follows 1; 3 is yours and follows 2, and so comes after 1.
    const std::vector<RuntimeServiceCore::AppVersion> versions{{.change = name(9), .follows = {}, .isAdmitted = true},
                                                               {.change = name(2), .follows = {}, .isAdmitted = true},
                                                               {.change = name(3), .follows = {1}, .isAdmitted = false},
                                                               {.change = name(4), .follows = {2}, .isAdmitted = true}};
    Assert::IsTrue(WhatToFollow(APP, versions) == std::vector{name(4), name(9)}, L"in the order of their names");
    Assert::IsTrue(RuntimeServiceCore::VersionsInLine(versions).empty(), L"and until then none of the three runs");
  }

  // ── Links ──

  TEST_METHOD(ALinkToAComponentThatDoesNotExportItIsRefused)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    LinkOf(app, TALLY_COMPONENT, LEDGER_INTERFACE).exporter = PlaceOf(app, VAULT_COMPONENT);
    world.Publish(app);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"the vault has no ledger");
  }

  TEST_METHOD(ALinkForAnImportThatIsNotThereIsRefused)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    LinkOf(app, TALLY_COMPONENT, LEDGER_INTERFACE).interfaceHash = NameOf(3, 9);
    world.Publish(app);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"the tally asks for no such thing");
  }

  TEST_METHOD(ALinkOfTheOtherKindIsRefused)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    LinkOf(app, TALLY_COMPONENT, LEDGER_INTERFACE).kind = PCode::LinkKind::Fused;
    world.Publish(app);
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"a splittable interface is never fused");
  }

  TEST_METHOD(AFusedImportThatNothingStandsBehindIsRefused)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    const std::uint32_t front = PlaceOf(app, FRONT_COMPONENT);
    std::erase_if(app.manifest.links, [front](const Encoding::AppLink& _link) { return _link.importer == front; });
    world.Publish(app);
    ExpectRefused(world, FRONT, FRONT_INTERFACE, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"the helper is not linked");
    ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, L"and that stops the app's other components too");
  }

  TEST_METHOD(WhatIsSaidOfOneInterfaceIsTheSameEverywhere)
  {
    const auto expect = [](std::uint8_t _component, const Crypto::Hash256& _interface, const auto& _lie, const wchar_t* _message)
    {
      World world;
      AppToPublish app = MakeApp(EveryComponent(), 2);
      std::vector<PCode::InterfaceShape>& interfaces = app.manifest.components[PlaceOf(app, _component)].interfaces;
      const auto entry = std::ranges::find(interfaces, _interface, &PCode::InterfaceShape::hash);
      Assert::IsTrue(entry != interfaces.end());
      _lie(*entry);
      world.Publish(app);
      ExpectTallyRefused(world, PCode::Outcome::Rejected, PCode::Detail::LinkMismatch, _message);
    };
    const auto readForWrite = [](PCode::InterfaceShape& _entry) { _entry.operations[0] = PCode::OperationKind::Read; };
    expect(TALLY_COMPONENT, TestInterfaces().counter, readForWrite, L"NeuronCore knows that the counter's first operation writes");
    expect(TALLY_COMPONENT, LEDGER_INTERFACE, readForWrite, L"and the ledger says so of its own");
    expect(LEDGER_COMPONENT, LEDGER_INTERFACE, readForWrite, L"also where the other end is the one that lies");
    expect(
      TALLY_COMPONENT, TestInterfaces().kept, [](PCode::InterfaceShape& _entry) { _entry.operations.clear(); },
      L"an export that NeuronCore calls is known too");
    expect(
      TALLY_COMPONENT, TestInterfaces().console, [](PCode::InterfaceShape& _entry) { _entry.linkKind = PCode::LinkKind::Splittable; },
      L"and the kind of each link");
  }

  TEST_METHOD(ALinkLeadsOnlyToAnObjectOfItsOwnApp)
  {
    // The decoy exports the same interface and is granted first. It belongs to a component the app has nothing of.
    World world;
    world.grantedFirst = {Granted(DECOY)};
    ExpectRan(world, L"the ledger is found behind it");
    Assert::IsFalse(world.ledger.sawWrongReceiver, L"the decoy was called");
  }

  TEST_METHOD(AnImportWithoutALinkLeadsOutOfTheApp)
  {
    World world;
    world.Publish(MakeApp({{TALLY_COMPONENT}, {VAULT_COMPONENT}}, 2));
    ExpectRan(world, L"to the first object it was granted that exports it");
  }

  TEST_METHOD(ComponentsWithAFusedLinkRunInOneInstance)
  {
    World world;
    world.frontApp = FrontApp;
    const CallerAnswer answer = Write(world, FRONT, FRONT_INTERFACE);
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, L"the front serves its call");
    Assert::IsTrue(world.CounterValue(FRONT) == 5 && world.ledger.total == 5, L"through what its helper was handed");
    Assert::AreEqual(std::size_t{1}, world.started.size());
    const Encoding::StartInstance& start = world.started[0];
    Assert::AreEqual(std::size_t{2}, start.members.size());
    Assert::IsTrue(start.members[0].component == std::vector<std::uint8_t>{FRONT_COMPONENT}, L"the one that was called is first");
    Assert::IsTrue(start.members[1].component == std::vector<std::uint8_t>{HELPER_COMPONENT}, L"and its helper is beside it");
    const auto* const link = std::get_if<Encoding::MemberImport>(start.members[0].imports.data());
    Assert::IsTrue(link != nullptr && link->memberIndex == 1 && link->interfaceIndex == 2, L"the import leads to the helper's export");
    const auto* const counter = std::get_if<Encoding::ProvidedImport>(start.members[1].imports.data());
    Assert::IsTrue(counter != nullptr && counter->handle == HELPER_COUNTER_HANDLE, L"the handles go on from the front's");
    Assert::AreEqual(std::size_t{3}, start.provided.size());
    Assert::AreEqual(std::uint64_t{4096 + 8192}, start.memoryBytesMax, L"each has a memory of its own");
    Assert::AreEqual(std::uint64_t{64}, start.frameSlotCountMax);
  }

  TEST_METHOD(AProgramOfAnAppThatWasNotPublishedIsNotStarted)
  {
    World world;
    world.StartCaller();
    world.Unpublish();
    Rig rig(world);
    rig.Run(60 * ONE_SECOND);
    Assert::IsTrue(world.started.empty() && world.instances.empty(), L"the caller's component was started");
    Assert::AreEqual(std::size_t{1}, world.console.size());
    Assert::IsTrue(world.console[0].starts_with("program 1 did not run to its end"));
  }

  TEST_METHOD(AProgramIsHandedOnlyWhatItsLinksLeadTo)
  {
    // The record names an object that exports the tally's interface and is no object of this app.
    World world;
    world.StartCaller();
    const auto record = world.kept.find(Encoding::STARTED_PROGRAMS_NAME);
    Assert::IsTrue(record != world.kept.end());
    if (record == world.kept.end())
    {
      return;
    }
    auto programs = Encoding::ReadStartedPrograms(record->second);
    Assert::IsTrue(programs.has_value() && programs->programs.size() == 1);
    if (!programs)
    {
      return;
    }
    for (Encoding::ProgramImport& import : programs->programs[0].imports)
    {
      if (auto* const object = std::get_if<Encoding::ActiveObjectImport>(&import))
      {
        object->capability.object = DECOY;
      }
    }
    record->second = Encoding::WriteStartedPrograms(*programs).value_or(std::vector<std::uint8_t>{});
    Rig rig(world);
    rig.Run(60 * ONE_SECOND);
    Assert::IsTrue(world.started.empty(), L"the caller was handed something that is not the tally");
    Assert::AreEqual(std::size_t{1}, world.console.size());
    Assert::IsTrue(world.console[0].starts_with("program 1 did not run to its end"));
  }

  // ── Somebody else's app ──

  TEST_METHOD(AnotherPublishersAppRunsOnceYouCountersigned)
  {
    const Publisher publisher(0x11);
    World world;
    world.Unpublish();
    const Crypto::Hash256 version = world.Publish(AppOf(publisher));
    World unsignedWorld = world;
    ExpectRan(world, L"both signed it");
    unsignedWorld.verdicts[version] = Encoding::ChangeVerdict::Refused;
    ExpectTallyRefused(unsignedWorld, PCode::Outcome::Rejected, PCode::Detail::NotPublished,
                       L"the publisher's signature alone runs nothing");
  }

  TEST_METHOD(YourCountersignatureAloneDoesNotMakeItThePublishers)
  {
    const Publisher publisher(0x11);
    const Publisher other(0x12);
    const auto expect = [](const AppToPublish& _app, PCode::Outcome _outcome, PCode::Detail _detail, const wchar_t* _message)
    {
      World world;
      world.Publish(_app);
      ExpectTallyRefused(world, _outcome, _detail, _message);
    };
    AppToPublish app = AppOf(publisher);
    app.publisher.reset();
    expect(app, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"it names a publisher who did not sign");

    app = AppOf(publisher);
    app.publisher = other.Sign(app.manifest);
    expect(app, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"somebody else signed");

    app = AppOf(publisher);
    ++app.manifest.version;
    expect(app, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"the publisher signed another manifest");

    app = AppOf(publisher);
    app.manifest.publisher.reset();
    expect(app, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"a signature for a publisher nobody names");

    // The keys of one publisher under the name of another.
    app = AppOf(publisher);
    app.manifest.publisher = Encoding::AppPublisher{.keys = other.Name(), .name = "Somebody else"};
    app.publisher = publisher.Sign(app.manifest);
    expect(app, PCode::Outcome::Rejected, PCode::Detail::NotPublished, L"the keys are not the named publisher's");
  }

  // ── Making a publication ──

  TEST_METHOD(APublicationIsMadeInPiecesAndReadBack)
  {
    std::vector<std::uint8_t> large(Encoding::APP_PIECE_BYTES * 2 + 1, 0x5A);
    const std::vector<std::uint8_t> small{TALLY_COMPONENT};
    Encoding::AppManifest manifest;
    manifest.name = "A large one and a small one";
    manifest.mark = NameOf(6, 2);
    manifest.version = 1;
    std::vector<std::span<const std::uint8_t>> builds{large, small};
    std::ranges::sort(builds, {}, [](std::span<const std::uint8_t> _file) { return Crypto::HashOf(Crypto::HashKind::Component, _file); });
    for (const std::span<const std::uint8_t> file : builds)
    {
      manifest.components.push_back(
        {.interfaces = {},
         .builds = {{.pcodeVersion = PCode::PCODE_VERSION, .component = Crypto::HashOf(Crypto::HashKind::Component, file)}}});
    }
    const auto contents = RuntimeServiceCore::ComposePublication(manifest, std::nullopt, builds);
    Assert::IsTrue(contents.has_value() && contents->size() == 5, L"the publication, three pieces and one");
    if (!contents)
    {
      return;
    }
    const auto read = RuntimeServiceCore::ReadPublication(contents->front(), contents->size());
    Assert::IsTrue(read.has_value() && read->manifest == manifest && read->builds.size() == 2);
    Assert::IsFalse(RuntimeServiceCore::ReadPublication(contents->front(), contents->size() - 1).has_value(), L"a piece is missing");
    Assert::IsFalse(RuntimeServiceCore::ReadPublication(contents->front(), contents->size() + 1).has_value(), L"one is too many");

    std::ranges::reverse(builds);
    const auto swapped = RuntimeServiceCore::ComposePublication(manifest, std::nullopt, builds);
    Assert::IsTrue(!swapped && swapped.error() == RuntimeServiceCore::PublicationFault::BuildDiffers, L"the builds are held against it");
  }

  TEST_METHOD(NobodyCountersignsWhatWasNotSigned)
  {
    const Publisher publisher(0x11);
    AppToPublish app = AppOf(publisher);
    const std::vector<std::span<const std::uint8_t>> builds(app.files.begin(), app.files.end());
    Assert::IsTrue(RuntimeServiceCore::ComposePublication(app.manifest, app.publisher, builds).has_value());
    const auto unsignedOne = RuntimeServiceCore::ComposePublication(app.manifest, std::nullopt, builds);
    Assert::IsTrue(!unsignedOne && unsignedOne.error() == RuntimeServiceCore::PublicationFault::PublisherUnsigned);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
