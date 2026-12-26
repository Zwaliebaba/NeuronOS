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
      {.event = replacement, .kind = KIND_REPLACEMENT, .signer = NameOf(STOLEN), .subject = NameOf(FIRST), .counts = true},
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
  TEST_METHOD(WhatAKeyThatWasNotYoursBroughtInIsNotYoursEither)
  {
    const Scene scene;
    Desk desk;
    desk.switching.Begin();
    Assert::IsTrue(desk.Shown().isAsking);
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys.empty());
    desk.Answer(scene.Known());
    Assert::IsFalse(desk.Shown().isAsking);
    Assert::AreEqual(std::size_t{3}, desk.Shown().keys.size());
    // A suspension is signed by a device, and a switch can't leave it unnamed.
    Assert::AreEqual(std::size_t{4}, desk.Shown().events.size());
    Assert::IsTrue(desk.Key(Scene::FIRST).isHere);
    Assert::IsFalse(desk.Key(Scene::STOLEN).isHere);

    desk.switching.SayOfKey(NameOf(Scene::STOLEN), true);
    // The broker is asked anew, without what it kept of those keys: the stolen one and the one it brought in.
    std::vector<Hash256> named{NameOf(Scene::STOLEN), NameOf(Scene::FORGERS)};
    std::ranges::sort(named);
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys == named);
    desk.Answer(scene.Known());
    Assert::IsTrue(desk.Key(Scene::STOLEN).isNotYours);
    Assert::IsTrue(desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsFalse(desk.Key(Scene::FIRST).isNotYours || desk.Key(Scene::FIRST).isOfNotYours);
    // The replacement that brought the forger's key in, and what that key signed.
    Assert::IsTrue(desk.Event(scene.replacement).isOfNotYours);
    Assert::IsTrue(desk.Event(scene.forgersDevice).isOfNotYours);
    // What the stolen key signed while it was the owner's is theirs until they say otherwise.
    Assert::IsFalse(desk.Event(scene.ownRemoval).isOfNotYours || desk.Event(scene.ownRemoval).isNotYours);
    Assert::IsFalse(desk.Event(scene.inceptionDevice).isOfNotYours);

    // Taken back, nothing of it is left.
    desk.switching.SayOfKey(NameOf(Scene::STOLEN), false);
    Assert::IsTrue(desk.Last<Encoding::AskEvents>().notYourKeys.empty());
    desk.Answer(scene.Known());
    Assert::IsFalse(desk.Key(Scene::FORGERS).isOfNotYours);
    Assert::IsFalse(desk.Event(scene.replacement).isOfNotYours);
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
