// Tests/RuntimeServiceCoreTests/SwitchingTests.cpp: the steps of a switch at the screen, with a broker that answers what
// the test says (ADR-078, ADR-148).
#include "pch.h"
#include "CppUnitTest.h"

#include "RuntimeServiceCore/Switching.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Crypto::Hash256;
using RuntimeServiceCore::Switching;
using Views::ShownSwitch;
using Views::ShownSwitchEvent;
using Views::ShownSwitchKey;
using Views::SwitchStage;

constexpr std::uint8_t KIND_ADD_DEVICE = 2;
constexpr std::uint8_t KIND_SUSPENSION = 3;
constexpr std::uint8_t KIND_REMOVAL = 5;
constexpr std::uint8_t KIND_REPLACEMENT = 7;

[[nodiscard]] Hash256 Filled(std::uint8_t _byte)
{
  Hash256 hash;
  hash.fill(_byte);
  return hash;
}

[[nodiscard]] Encoding::KeyGroup GroupOf(std::uint8_t _byte)
{
  return {.keys = {{.algorithm = 1, .bytes = std::vector<std::uint8_t>(32, _byte)}}};
}

[[nodiscard]] Hash256 NameOf(std::uint8_t _byte)
{
  return *Encoding::NameOf(GroupOf(_byte));
}

/// A household after a forgery: the stolen key replaced the first root key by the forger's, which then added a device.
/// The owner's own device was added by the first key, and a removal of theirs was signed by the stolen one.
struct Scene
{
  static constexpr std::uint8_t FIRST = 1;
  static constexpr std::uint8_t STOLEN = 2;
  static constexpr std::uint8_t FORGERS = 3;
  Hash256 inceptionDevice = Filled(0x10);
  Hash256 replacement = Filled(0x20);
  Hash256 forgersDevice = Filled(0x30);
  Hash256 ownRemoval = Filled(0x40);
  Hash256 suspension = Filled(0x50);

  [[nodiscard]] Encoding::EventsKnown Known() const
  {
    Encoding::EventsKnown known;
    known.events = {
      {.event = inceptionDevice, .kind = KIND_ADD_DEVICE, .signer = NameOf(FIRST), .subject = inceptionDevice, .counts = false},
      {.event = replacement,
       .kind = KIND_REPLACEMENT,
       .signer = NameOf(STOLEN),
       .subject = NameOf(FIRST),
       .added = NameOf(FORGERS),
       .counts = true},
      {.event = forgersDevice, .kind = KIND_ADD_DEVICE, .signer = NameOf(FORGERS), .subject = forgersDevice, .counts = true},
      {.event = ownRemoval, .kind = KIND_REMOVAL, .signer = NameOf(STOLEN), .subject = Filled(0x11), .counts = true},
      {.event = suspension, .kind = KIND_SUSPENSION, .signer = inceptionDevice, .subject = forgersDevice, .counts = true}};
    known.rootKeys = {{.group = GroupOf(FIRST), .counts = false},
                      {.group = GroupOf(STOLEN), .counts = true},
                      {.group = GroupOf(FORGERS), .counts = true, .namedBy = replacement, .broughtInBy = NameOf(STOLEN)}};
    std::ranges::sort(known.rootKeys, {}, [](const Encoding::KnownRootKey& _key) { return *Encoding::NameOf(_key.group); });
    return known;
  }
};

/// A broker that keeps what it was asked, for the test to answer.
struct Desk
{
  Desk()
    : switching({.ask =
                   [this](const Encoding::IdentityRequest& _request, Switching::OnIdentity _then)
                 {
                   asked.push_back(_request);
                   then = std::move(_then);
                 },
                 .keysHere = [this] { return here; },
                 .onChanged = [this] { ++changes; },
                 .sayRefused = [this](const Encoding::OwnerAnswer& _answer) { refused = _answer.detail; }})
  {
  }

  void Answer(const Encoding::IdentityResult& _result)
  {
    const Switching::OnIdentity answer = std::exchange(then, {});
    Assert::IsTrue(static_cast<bool>(answer), L"nothing was asked");
    answer({.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &_result);
  }
  void Refuse(std::uint32_t _detail)
  {
    const Switching::OnIdentity answer = std::exchange(then, {});
    Assert::IsTrue(static_cast<bool>(answer), L"nothing was asked");
    answer({.outcome = PCode::Outcome::Rejected, .detail = _detail, .body = {}}, nullptr);
  }
  [[nodiscard]] const ShownSwitch& Shown() const
  {
    const std::optional<ShownSwitch>& shown = switching.Shown();
    if (!shown)
    {
      Assert::Fail(L"no switch is shown");
    }
    return *shown;
  }
  [[nodiscard]] const ShownSwitchKey& Key(std::uint8_t _byte) const
  {
    const auto found = std::ranges::find(Shown().keys, NameOf(_byte), &ShownSwitchKey::rootKey);
    Assert::IsTrue(found != Shown().keys.end());
    return *found;
  }
  [[nodiscard]] const ShownSwitchEvent& Event(const Hash256& _event) const
  {
    const auto found = std::ranges::find(Shown().events, _event, &ShownSwitchEvent::event);
    Assert::IsTrue(found != Shown().events.end());
    return *found;
  }
  template <class Request> [[nodiscard]] const Request& Last() const
  {
    Assert::IsFalse(asked.empty());
    Assert::IsTrue(std::holds_alternative<Request>(asked.back()));
    return std::get<Request>(asked.back());
  }

  std::vector<Hash256> here{NameOf(Scene::FIRST)};
  std::vector<Encoding::IdentityRequest> asked;
  Switching::OnIdentity then;
  std::uint32_t changes = 0;
  std::optional<std::uint32_t> refused;
  Switching switching; // last: its host is the members above
};

} // namespace

TEST_CLASS(SwitchingTests)
{
public:
  TEST_METHOD(OfAKeyThatWasNotYoursThePersonSaysWhatItSignedAndWhatThatBroughtInFollows)
  {
    const Scene scene;
    Desk desk;
    desk.here = {NameOf(Scene::FIRST), NameOf(Scene::FIRST)};
    desk.switching.Begin();
    Assert::IsTrue(desk.Shown().isAsking);
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys.empty());
    // The broker is told which keys are at hand, so that it tells of them where the list is cut.
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().keysHere == std::vector{NameOf(Scene::FIRST)});
    Encoding::EventsKnown known = scene.Known();
    known.rootKeysLeftOut = 7;
    desk.Answer(known);
    Assert::IsFalse(desk.Shown().isAsking);
    Assert::AreEqual(std::uint32_t{7}, desk.Shown().keysLeftOut);
    Assert::AreEqual(std::size_t{3}, desk.Shown().keys.size());
    // A suspension is signed by a device, and a switch can't leave it unnamed.
    Assert::AreEqual(std::size_t{4}, desk.Shown().events.size());
    Assert::IsTrue(desk.Key(Scene::FIRST).isHere);
    Assert::IsFalse(desk.Key(Scene::STOLEN).isHere);

    desk.switching.SayOfKey(NameOf(Scene::STOLEN), true);
    // Nothing follows from naming the key: it was the owner's once. The broker is asked anew without what it kept of it.
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys == std::vector{NameOf(Scene::STOLEN)});
    desk.Answer(scene.Known());
    Assert::IsTrue(desk.Key(Scene::STOLEN).isNotYours);
    Assert::IsFalse(desk.Key(Scene::FORGERS).isOfNotYours);
    // But of everything it signed the person is to say whose it was, and until then no switch is prepared.
    Assert::IsTrue(desk.Event(scene.replacement).isToBeSaid && desk.Event(scene.ownRemoval).isToBeSaid);
    Assert::IsFalse(desk.Event(scene.inceptionDevice).isToBeSaid || desk.Event(scene.forgersDevice).isToBeSaid);
    desk.switching.Keep(NameOf(Scene::FIRST), true);
    desk.switching.AddNew(GroupOf(9));
    Assert::IsFalse(desk.switching.CanPrepare(), L"a switch is prepared while a replacement by the stolen key is unanswered");

    // The replacement was not theirs: the key it brought in follows, and what that key signed.
    desk.switching.SayOfEvent(scene.replacement, true);
    std::vector<Hash256> named{NameOf(Scene::STOLEN), NameOf(Scene::FORGERS)};
    std::ranges::sort(named);
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys == named);
    desk.Answer(scene.Known());
    Assert::IsTrue(desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsTrue(desk.Event(scene.forgersDevice).isOfNotYours);
    Assert::IsFalse(desk.Key(Scene::FIRST).isNotYours || desk.Key(Scene::FIRST).isOfNotYours);
    Assert::IsFalse(desk.Event(scene.inceptionDevice).isOfNotYours);
    Assert::IsFalse(desk.switching.CanPrepare(), L"the removal is unanswered");
    // The removal was theirs, and saying so is an answer.
    desk.switching.SayOfEvent(scene.ownRemoval, false);
    Assert::IsFalse(desk.Event(scene.ownRemoval).isToBeSaid || desk.Event(scene.ownRemoval).isNotYours);
    Assert::IsTrue(desk.switching.CanPrepare());

    // The key was theirs after all: nothing waits for an answer, and what was said of its events stays said.
    desk.switching.SayOfKey(NameOf(Scene::STOLEN), false);
    desk.Answer(scene.Known());
    Assert::IsTrue(desk.Event(scene.replacement).isNotYours && desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsTrue(std::ranges::none_of(desk.Shown().events, &ShownSwitchEvent::isToBeSaid));
  }

  TEST_METHOD(TheRestOfWhatAKeySignedIsAnsweredAtOnce)
  {
    const Scene scene;
    Desk desk;
    desk.switching.Begin();
    desk.Answer(scene.Known());
    desk.switching.SayOfKey(NameOf(Scene::STOLEN), true);
    desk.Answer(scene.Known());
    desk.switching.SayOfEvent(scene.ownRemoval, false);
    desk.switching.SayOfRest(NameOf(Scene::STOLEN), true);
    desk.Answer(scene.Known()); // the forger's key follows, and the broker is asked anew
    Assert::IsTrue(desk.Event(scene.replacement).isNotYours, L"the rest was not marked");
    Assert::IsFalse(desk.Event(scene.ownRemoval).isNotYours, L"what was answered before was changed");
    Assert::IsTrue(desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsTrue(std::ranges::none_of(desk.Shown().events, &ShownSwitchEvent::isToBeSaid));
    // Of another key's events it says nothing.
    Assert::IsFalse(desk.Event(scene.inceptionDevice).isNotYours);
  }

  TEST_METHOD(TheKeyThatTheStolenKeyBroughtInWhileItWasYoursCanStillStay)
  {
    // Long before the theft the owner replaced a lost root key by their first key, and the other root key signed that,
    // as it must: there are two. That other key is stolen later. Naming it does not take the first key away.
    const Scene scene;
    Desk desk;
    Encoding::EventsKnown known = scene.Known();
    const Hash256 ownReplacement = Filled(0x60);
    known.events.push_back({.event = ownReplacement,
                            .kind = KIND_REPLACEMENT,
                            .signer = NameOf(Scene::STOLEN),
                            .subject = NameOf(9),
                            .added = NameOf(Scene::FIRST),
                            .counts = true});
    for (Encoding::KnownRootKey& key : known.rootKeys)
    {
      if (key.group == GroupOf(Scene::FIRST))
      {
        key.namedBy = ownReplacement;
        key.broughtInBy = NameOf(Scene::STOLEN);
      }
    }
    desk.switching.Begin();
    desk.Answer(known);
    desk.switching.Keep(NameOf(Scene::FIRST), true);
    desk.switching.SayOfKey(NameOf(Scene::STOLEN), true);
    desk.Answer(known);
    Assert::IsFalse(desk.Key(Scene::FIRST).isOfNotYours);
    Assert::IsTrue(desk.Key(Scene::FIRST).stays, L"the owner's own key can't stay, and can't sign the switch");
    // Each replacement is asked about. The forged one takes the forger's key with it, and the owner's own one nothing.
    desk.switching.SayOfEvent(scene.replacement, true);
    desk.Answer(known);
    desk.switching.SayOfEvent(ownReplacement, false);
    desk.switching.SayOfEvent(scene.ownRemoval, false);
    Assert::IsTrue(desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsTrue(desk.Key(Scene::FIRST).stays && !desk.Key(Scene::FIRST).isOfNotYours);
    desk.switching.AddNew(GroupOf(9));
    Assert::IsTrue(desk.switching.CanPrepare());
    // Had the person said that their own replacement was not theirs, the key would be gone, and they can take it back.
    desk.switching.SayOfEvent(ownReplacement, true);
    desk.Answer(known);
    Assert::IsTrue(desk.Key(Scene::FIRST).isOfNotYours && !desk.Key(Scene::FIRST).stays);
    desk.switching.SayOfEvent(ownReplacement, false);
    desk.Answer(known);
    Assert::IsFalse(desk.Key(Scene::FIRST).isOfNotYours);
  }

  TEST_METHOD(ReviewAKeyThatWasCutFromTheListBringsInNoKeyOfYours)
  {
    // The stolen key brought in A, and A brought in B. The forger made so many keys that A, which counts no more, was
    // cut from the list of root keys. The person says that the stolen key's replacement was not theirs.
    Desk desk;
    const std::uint8_t stolen = 2;
    const std::uint8_t cut = 3;
    const std::uint8_t last = 4;
    Encoding::EventsKnown known;
    known.events = {{.event = Filled(0x21),
                     .kind = KIND_REPLACEMENT,
                     .signer = NameOf(stolen),
                     .subject = NameOf(1),
                     .added = NameOf(cut),
                     .counts = true},
                    {.event = Filled(0x22),
                     .kind = KIND_REPLACEMENT,
                     .signer = NameOf(cut),
                     .subject = NameOf(stolen),
                     .added = NameOf(last),
                     .counts = true},
                    {.event = Filled(0x30), .kind = KIND_ADD_DEVICE, .signer = NameOf(last), .subject = Filled(0x30), .counts = true}};
    known.rootKeys = {{.group = GroupOf(1), .counts = false},
                      {.group = GroupOf(stolen), .counts = false},
                      {.group = GroupOf(last), .counts = true, .namedBy = Filled(0x22), .broughtInBy = NameOf(cut)}};
    known.rootKeysLeftOut = 1;
    std::ranges::sort(known.rootKeys, {}, [](const Encoding::KnownRootKey& _key) { return *Encoding::NameOf(_key.group); });
    desk.switching.Begin();
    desk.Answer(known);
    desk.switching.SayOfEvent(Filled(0x21), true);
    if (desk.Shown().isAsking)
    {
      desk.Answer(known);
    }
    Assert::IsTrue(desk.Key(last).isOfNotYours, L"the key that the forger's cut key brought in is one of yours");
    Assert::IsTrue(desk.Event(Filled(0x30)).isOfNotYours, L"the forger's device is still named by the switch");
  }

  TEST_METHOD(KeysThatOnlyBroughtEachOtherInAreNoneOfYours)
  {
    // The stolen key brought in A, A brought in B, and B named A again. Once the stolen key's replacement is not
    // yours, A and B rest on each other alone, whichever of the replacements the broker tells of first.
    Desk desk;
    const std::uint8_t stolen = 2;
    const std::uint8_t first = 3;
    const std::uint8_t second = 4;
    Encoding::EventsKnown known;
    known.events = {{.event = Filled(0x20),
                     .kind = KIND_REPLACEMENT,
                     .signer = NameOf(second),
                     .subject = NameOf(9),
                     .added = NameOf(first),
                     .counts = false},
                    {.event = Filled(0x21),
                     .kind = KIND_REPLACEMENT,
                     .signer = NameOf(stolen),
                     .subject = NameOf(1),
                     .added = NameOf(first),
                     .counts = true},
                    {.event = Filled(0x22),
                     .kind = KIND_REPLACEMENT,
                     .signer = NameOf(first),
                     .subject = NameOf(stolen),
                     .added = NameOf(second),
                     .counts = true},
                    {.event = Filled(0x30), .kind = KIND_ADD_DEVICE, .signer = NameOf(first), .subject = Filled(0x30), .counts = true}};
    known.rootKeys = {{.group = GroupOf(1), .counts = false},
                      {.group = GroupOf(stolen), .counts = false},
                      {.group = GroupOf(first), .counts = true, .namedBy = Filled(0x20), .broughtInBy = NameOf(second)},
                      {.group = GroupOf(second), .counts = true, .namedBy = Filled(0x22), .broughtInBy = NameOf(first)}};
    std::ranges::sort(known.rootKeys, {}, [](const Encoding::KnownRootKey& _key) { return *Encoding::NameOf(_key.group); });
    desk.switching.Begin();
    desk.Answer(known);
    Assert::IsFalse(desk.Key(first).isOfNotYours || desk.Key(second).isOfNotYours);
    desk.switching.SayOfEvent(Filled(0x21), true);
    desk.Answer(known);
    Assert::IsTrue(desk.Key(first).isOfNotYours, L"the key that the stolen key brought in is still one of yours");
    Assert::IsTrue(desk.Key(second).isOfNotYours);
    Assert::IsTrue(desk.Event(Filled(0x30)).isOfNotYours, L"the forger's device is still named by the switch");
    Assert::IsFalse(desk.Key(1).isOfNotYours || desk.Key(stolen).isOfNotYours);
  }

  TEST_METHOD(AnEventThatWasNotYoursBroughtInNoKeyOfYours)
  {
    const Scene scene;
    Desk desk;
    desk.switching.Begin();
    desk.Answer(scene.Known());
    desk.switching.SayOfEvent(scene.replacement, true);
    // The forger's key follows, and the broker is asked anew for it.
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys == std::vector{NameOf(Scene::FORGERS)});
    desk.Answer(scene.Known());
    Assert::IsTrue(desk.Event(scene.replacement).isNotYours);
    Assert::IsTrue(desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsTrue(desk.Event(scene.forgersDevice).isOfNotYours);
    Assert::IsFalse(desk.Key(Scene::STOLEN).isNotYours || desk.Key(Scene::STOLEN).isOfNotYours);

    // An event that brings in no key asks the broker nothing.
    const std::size_t askedBefore = desk.asked.size();
    desk.switching.SayOfEvent(scene.ownRemoval, true);
    Assert::AreEqual(askedBefore, desk.asked.size());
    Assert::IsTrue(desk.Event(scene.ownRemoval).isNotYours);
  }

  TEST_METHOD(ASwitchIsPreparedWithWhatThePersonSaidAndHandedInAsSigned)
  {
    const Scene scene;
    Desk desk;
    desk.switching.Begin();
    desk.Answer(scene.Known());
    desk.switching.SayOfKey(NameOf(Scene::STOLEN), true);
    desk.Answer(scene.Known());
    desk.switching.SayOfEvent(scene.replacement, true);
    desk.Answer(scene.Known());
    desk.switching.SayOfEvent(scene.ownRemoval, true);

    // A key that is none of yours stays for nothing, and one key is not enough.
    desk.switching.Keep(NameOf(Scene::FORGERS), true);
    Assert::IsFalse(desk.Key(Scene::FORGERS).stays);
    desk.switching.Keep(NameOf(Scene::FIRST), true);
    Assert::IsFalse(desk.switching.CanPrepare());
    desk.switching.AddNew(GroupOf(9));
    Assert::IsTrue(desk.Key(9).isNew && desk.Key(9).stays);
    Assert::IsTrue(desk.switching.CanPrepare());

    const std::size_t askedBefore = desk.asked.size();
    desk.switching.Prepare(GroupOf(0x70), Filled(0x71));
    Assert::AreEqual(askedBefore + 1, desk.asked.size());
    const Encoding::AskPrepare asked = desk.Last<Encoding::AskPrepare>();
    Assert::IsTrue(asked.rootKey == NameOf(Scene::FIRST), L"the key that signs is not the one of yours that is here");
    const auto& wish = std::get<Encoding::SwitchWish>(asked.wish);
    Assert::IsTrue(wish.fallbackKey == GroupOf(0x70));
    Assert::IsTrue(wish.nextFallbackCommitment == Filled(0x71));
    Assert::AreEqual(std::size_t{2}, wish.rootKeys.size());
    Assert::IsTrue(std::ranges::is_sorted(wish.rootKeys, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); }));
    Assert::IsTrue(std::ranges::contains(wish.rootKeys, GroupOf(Scene::FIRST)) && std::ranges::contains(wish.rootKeys, GroupOf(9)));
    Assert::IsTrue(wish.notYours == std::vector{scene.replacement, scene.forgersDevice, scene.ownRemoval});
    std::vector<Hash256> named{NameOf(Scene::STOLEN), NameOf(Scene::FORGERS)};
    std::ranges::sort(named);
    Assert::IsTrue(wish.notYourKeys == named);
    Assert::IsTrue(wish.broughtBack.empty());
    // It writes as the wire takes it.
    Assert::IsTrue(Encoding::WriteIdentityRequest(asked).has_value());

    const Encoding::SwitchPrepared prepared{.event = {1, 2, 3},
                                            .rootKeys = {},
                                            .rootKeysEnded = {},
                                            .devicesLost = {},
                                            .devicesBack = {},
                                            .devicesHeld = {Filled(0x11)},
                                            .eventsVoided = {}};
    desk.Answer(prepared);
    Assert::IsTrue(desk.Shown().stage == SwitchStage::Prepared);
    Assert::IsTrue(desk.switching.Event() == std::vector<std::uint8_t>{1, 2, 3});
    Assert::IsTrue(desk.switching.Signer() == NameOf(Scene::FIRST));
    Assert::IsTrue(desk.switching.ToShow() == std::vector{NameOf(9)});

    // A device that was held is brought back, and the switch is prepared anew with it. One that was not listed is not.
    desk.switching.BringBack(Filled(0x12), true);
    Assert::IsTrue(desk.Shown().broughtBack.empty());
    desk.switching.BringBack(Filled(0x11), true);
    Assert::IsTrue(std::get<Encoding::SwitchWish>(desk.Last<Encoding::AskPrepare>().wish).broughtBack == std::vector{Filled(0x11)});
    Encoding::SwitchPrepared again = prepared;
    again.event = {4, 5};
    again.devicesHeld.clear();
    again.devicesBack = {Filled(0x11)};
    desk.Answer(again);
    Assert::IsTrue(desk.switching.Event() == std::vector<std::uint8_t>{4, 5});

    desk.switching.Submit({7}, {8});
    const Encoding::AskSubmitSwitch handedIn = desk.Last<Encoding::AskSubmitSwitch>();
    Assert::IsTrue(handedIn.event.record == std::vector<std::uint8_t>{4, 5});
    Assert::IsTrue(handedIn.event.signatures == std::vector<std::uint8_t>{7} && handedIn.shown == std::vector<std::uint8_t>{8});
    desk.Answer(Encoding::EventSubmitted{.verdict = Encoding::RecordVerdict::Taken, .counts = true});
    Assert::IsTrue(desk.Shown().stage == SwitchStage::Taken);
    Assert::IsFalse(desk.refused.has_value());
  }

  TEST_METHOD(WhatThePersonChangesTakesBackWhatWasPrepared)
  {
    const Scene scene;
    Desk desk;
    desk.switching.Begin();
    desk.Answer(scene.Known());
    desk.switching.Keep(NameOf(Scene::FIRST), true);
    desk.switching.AddNew(GroupOf(9));
    desk.switching.Prepare(GroupOf(0x70), Filled(0x71));
    Encoding::SwitchPrepared prepared;
    prepared.event = {1};
    desk.Answer(prepared);
    Assert::IsFalse(desk.switching.Event().empty());

    desk.switching.SayOfEvent(scene.ownRemoval, true);
    Assert::IsTrue(desk.Shown().stage == SwitchStage::Choosing);
    Assert::IsTrue(desk.switching.Event().empty(), L"a switch that was prepared for another choice can still be signed");
    const std::size_t askedBefore = desk.asked.size();
    desk.switching.Submit({7}, {});
    Assert::AreEqual(askedBefore, desk.asked.size());
  }

  TEST_METHOD(ARefusalLeavesTheChoiceAndAnAnswerToWhatWasStoppedGoesNowhere)
  {
    const Scene scene;
    Desk desk;
    desk.switching.Begin();
    desk.Answer(scene.Known());
    desk.switching.Keep(NameOf(Scene::FIRST), true);
    desk.switching.AddNew(GroupOf(9));
    desk.switching.Prepare(GroupOf(0x70), Filled(0x71));
    desk.Refuse(222);
    Assert::IsTrue(desk.refused == std::optional<std::uint32_t>(222));
    Assert::IsTrue(desk.Shown().stage == SwitchStage::Choosing);
    Assert::IsTrue(desk.Key(Scene::FIRST).stays && desk.Key(9).stays);

    // Without a key of yours here, nothing is prepared.
    desk.here.clear();
    desk.switching.Begin();
    const Switching::OnIdentity old = desk.then;
    desk.Answer(scene.Known());
    desk.switching.Keep(NameOf(Scene::FIRST), true);
    desk.switching.AddNew(GroupOf(9));
    Assert::IsFalse(desk.switching.CanPrepare());

    desk.switching.Stop();
    Assert::IsFalse(desk.switching.Shown().has_value());
    const Encoding::IdentityResult late = scene.Known();
    old({.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &late);
    Assert::IsFalse(desk.switching.Shown().has_value());
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
