// Tests/BrokerCoreTests/ReceivedCallTests.cpp
//
// Calls that arrive at the center from the edge, which the test plays and which says what it likes. Every refusal has a
// test here, and none of the refused calls reaches the runtime.
#include "pch.h"
#include "BrokerCore/CheckRunner.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::RIGHT_INVOKE;
using Encoding::RIGHT_READ;
using Encoding::ServiceDetail;
using PCode::Detail;
using PCode::Outcome;

/// The center's broker, and the edge as the test plays it: it hosts the starter, which holds a token for the counter.
struct Scene
{
  Household house;
  Credential starterHosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
  Credential counterHosting = house.Hosting(CENTER, house.counter, CENTER, house.task);
  Credential token = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, RIGHT_INVOKE);
  std::vector<Credential> attached{house.devices[EDGE].certificate, starterHosting, token};
  /// What signs, which is the edge's working key unless a test says otherwise.
  TestKey signingKey = house.devices[EDGE].workingKey;
  Machine machine{house, {CENTER}, true};

  Scene()
  {
    Held(machine.around.stranger).device = EDGE;
    machine.At(0).store.credentials.push_back(counterHosting);
  }

  /// What hands `_holder` more objects than one check has rounds in which to ask the store for a creation. The store holds
  /// the creations, and the broker has not read them.
  [[nodiscard]] std::vector<Encoding::RemoteCapability> HandOver(const Hash256& _holder, std::vector<Credential>& _outTokens)
  {
    std::vector<Encoding::RemoteCapability> handles;
    for (const Hash256& object : house.CreateMany(BrokerCore::CHECK_ROUNDS_MAX + 5))
    {
      _outTokens.push_back(house.Token(CENTER, ObjectPrincipal(_holder), object, RIGHT_INVOKE));
      handles.push_back({object, Encoding::Delegation{Encoding::NameOf(_outTokens.back()), {}}});
    }
    machine.At(0).store.creations.insert(house.creations.begin(), house.creations.end());
    return handles;
  }

  [[nodiscard]] Encoding::Delegation ByToken() const
  {
    return {.token = Encoding::NameOf(token), .hostingDecision = Encoding::NameOf(starterHosting)};
  }

  [[nodiscard]] Encoding::CallRecord Call() const
  {
    return {.interfaceHash = Filled(0x52),
            .operation = 3,
            .purpose = Encoding::ReadPurpose{},
            .evidence = Encoding::EvidencePolicy::Yours,
            .route = {.signer = house.devices[EDGE].Signer(),
                      .place = {},
                      .receiver = house.devices[CENTER].name,
                      .signedAtNanoseconds = WALL_START,
                      .timeLeftNanoseconds = 10 * SECOND,
                      .answerBytesMax = 65536,
                      .capability = {.object = house.counter, .delegation = ByToken()},
                      .passedHandles = {}},
            .values = {1, 2, 3}};
  }

  [[nodiscard]] Encoding::PeerCall Sign(const Encoding::CallRecord& _call) const
  {
    Bytes call = *Encoding::WriteCallRecord(_call);
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, call);
    const Hash256 subject =
      _call.route.place ? Encoding::LinkOf(_call.route.signer.device, *_call.route.place, Encoding::LinkKind::Call, name) : name;
    return {.place = _call.route.place,
            .call = std::move(call),
            .signatures = signingKey.Sign(subject),
            .credentials = *Encoding::WriteCredentials(Household::Together(attached))};
  }

  void StartOnce()
  {
    if (!m_isStarted)
    {
      m_isStarted = true;
      machine.Start();
      Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
    }
  }

  [[nodiscard]] Encoding::AnswerRecord Send(const Encoding::PeerCall& _call)
  {
    StartOnce();
    const Session::RequestEnded end = machine.AskAsStranger(0, *Encoding::WritePeerRequest(_call));
    Assert::IsTrue(end.outcome == Session::RequestOutcome::Answered, L"the call was not answered");
    lastAnswer = std::get<Encoding::PeerCallAnswer>(*Encoding::ReadPeerAnswer(end.answer));
    Assert::IsFalse(machine.around.isBroken || machine.At(0).store.isBroken);
    return *Encoding::ReadAnswerRecord(lastAnswer.answer);
  }

  /// The same call as a question about what became of it, where it was first sent to this device.
  [[nodiscard]] Encoding::CallRecord LookUp(std::size_t _boundTo = CENTER) const
  {
    Encoding::CallRecord call = Call();
    call.purpose = Encoding::LookUp{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY, .boundTo = house.devices[_boundTo].name};
    return call;
  }

  void Refuses(const Encoding::PeerCall& _call, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected)
  {
    const Encoding::AnswerRecord answer = Send(_call);
    Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(answer.outcome));
    Assert::AreEqual(_detail, answer.detail);
    Assert::IsTrue(machine.At(0).served.empty(), L"a call that was refused reached the runtime");
  }
  void Refuses(const Encoding::CallRecord& _call, std::uint32_t _detail)
  {
    Refuses(Sign(_call), _detail);
  }

  Encoding::PeerCallAnswer lastAnswer;

private:
  bool m_isStarted = false;
};

} // namespace

TEST_CLASS(ReceivedCallTests)
{
public:
  TEST_METHOD(ACallReachesTheRuntimeWithWhatItIsAllowed)
  {
    Scene scene;
    const Encoding::CallRecord call = scene.Call();
    const Encoding::AnswerRecord answer = scene.Send(scene.Sign(call));
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::IsTrue(answer.values == call.values);
    Assert::AreEqual(std::size_t{1}, scene.machine.At(0).served.size());
    const Encoding::ServeCall& served = scene.machine.At(0).served.front();
    Assert::IsTrue(served.callerDevice == scene.house.devices[EDGE].name);
    Assert::IsTrue(served.caller == ObjectPrincipal(scene.house.starter));
    Assert::IsTrue(served.capability.capability == call.route.capability);
    Assert::AreEqual(RIGHT_INVOKE, served.capability.rights);
    Assert::IsTrue(served.fingerprint == *Encoding::FingerprintOf(call));
    Assert::AreEqual(call.operation, served.operation);
  }

  TEST_METHOD(ACallOnAHomeDevicesOwnAuthority)
  {
    Scene scene;
    Held(scene.machine.around.stranger).device = LAPTOP;
    scene.signingKey = scene.house.devices[LAPTOP].workingKey;
    Encoding::CallRecord call = scene.Call();
    call.route.signer = scene.house.devices[LAPTOP].Signer();
    call.route.capability.delegation.reset();
    Assert::IsTrue(scene.Send(scene.Sign(call)).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.At(0).served.front().caller == DevicePrincipal(scene.house.devices[LAPTOP].name));
  }

  TEST_METHOD(CredentialsThatCameAlongAreKept)
  {
    Scene scene;
    static_cast<void>(scene.Send(scene.Sign(scene.Call())));
    const std::vector<Credential>& kept = scene.machine.At(0).store.credentials;
    Assert::IsTrue(scene.machine.RunUntil([&kept, &scene] { return std::ranges::find(kept, scene.token) != kept.end(); }));
    // And from then on they need not come along.
    scene.attached.clear();
    scene.attached.push_back(scene.house.devices[EDGE].certificate);
    Assert::IsTrue(scene.Send(scene.Sign(scene.Call())).outcome == Outcome::Done);
  }

  // ── Who signed, and what ──

  TEST_METHOD(ACallSignedByAKeyThatIsNotYours)
  {
    Scene scene;
    scene.signingKey = scene.house.strangeKey;
    scene.Refuses(scene.Call(), DetailOf(ServiceDetail::TooFarBehind));
  }

  TEST_METHOD(ACallSignedByAnotherOfYourDevices)
  {
    Scene scene;
    scene.signingKey = scene.house.devices[LAPTOP].workingKey;
    scene.Refuses(scene.Call(), DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ACallThatNamesAnotherSignerThanTheSessions)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.route.signer = scene.house.devices[LAPTOP].Signer();
    scene.Refuses(call, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ACallUnderACertificateOfAnotherDevice)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.route.signer.certificate = scene.house.devices[LAPTOP].certificateName;
    scene.Refuses(call, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ACallWithAnyPartChanged)
  {
    Scene scene;
    const Encoding::PeerCall sound = scene.Sign(scene.Call());
    // Every seventh byte, so that every field is touched and the test stays short.
    for (std::size_t byte = 0; byte < sound.call.size(); byte += 7)
    {
      Encoding::PeerCall changed = sound;
      changed.call[byte] ^= 1u;
      scene.Refuses(changed, DetailOf(Detail::CapabilityInvalid));
    }
    Encoding::PeerCall changed = sound;
    changed.signatures.back() ^= 1u;
    scene.Refuses(changed, DetailOf(Detail::CapabilityInvalid));
    changed.signatures = {0};
    scene.Refuses(changed, DetailOf(Detail::CapabilityInvalid));
    // A place that the signature does not cover.
    changed = sound;
    changed.place = Encoding::ChainPlace{.number = 1, .previous = {}};
    scene.Refuses(changed, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ACallWhosePlaceIsNotItsOwn)
  {
    // Signed over a link in full honesty, with another place inside the call.
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.purpose = Encoding::FirstSend{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY};
    call.route.place = Encoding::ChainPlace{.number = 1, .previous = {}};
    Encoding::PeerCall signedCall = scene.Sign(call);
    signedCall.place = Encoding::ChainPlace{.number = 2, .previous = Filled(1)};
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Call, signedCall.call);
    signedCall.signatures =
      scene.signingKey.Sign(Encoding::LinkOf(scene.house.devices[EDGE].name, *signedCall.place, Encoding::LinkKind::Call, name));
    scene.Refuses(signedCall, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(AFirstSendIsSignedOverItsLink)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.purpose = Encoding::FirstSend{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY};
    call.route.place = Encoding::ChainPlace{.number = 1, .previous = {}};
    Encoding::PeerCall signedCall = scene.Sign(call);
    signedCall.signatures = scene.signingKey.Sign(Crypto::HashOf(Crypto::HashKind::Call, signedCall.call));
    scene.Refuses(signedCall, DetailOf(Detail::CapabilityInvalid));
    Assert::IsTrue(scene.Send(scene.Sign(call)).outcome == Outcome::Done);
  }

  TEST_METHOD(BytesThatAreNoCallThoughTheyAreSigned)
  {
    Scene scene;
    Encoding::PeerCall signedCall = scene.Sign(scene.Call());
    signedCall.call.push_back(0);
    signedCall.signatures = scene.signingKey.Sign(Crypto::HashOf(Crypto::HashKind::Call, signedCall.call));
    scene.Refuses(signedCall, DetailOf(Detail::BadValue));
    signedCall.call = {0xFF, 0xFF};
    signedCall.signatures = scene.signingKey.Sign(Crypto::HashOf(Crypto::HashKind::Call, signedCall.call));
    scene.Refuses(signedCall, 0, Outcome::UnsupportedVersion);
  }

  TEST_METHOD(CredentialsThatDoNotRead)
  {
    Scene scene;
    Encoding::PeerCall signedCall = scene.Sign(scene.Call());
    signedCall.credentials.push_back(0);
    scene.Refuses(signedCall, DetailOf(Detail::BadValue));
  }

  TEST_METHOD(ACallForAnotherReceiver)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.route.receiver = scene.house.devices[LAPTOP].name;
    scene.Refuses(call, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ACallFromAClockThatIsFarAhead)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.route.signedAtNanoseconds = WALL_START + 2 * DAY;
    scene.Refuses(call, DetailOf(Detail::BadValue));
    Assert::IsTrue(scene.machine.HasSaid("clock of the device that signed it is far ahead"));
    // It moved nothing: the token that would have run out by then is still good.
    Assert::IsTrue(scene.Send(scene.Sign(scene.Call())).outcome == Outcome::Done);
  }

  TEST_METHOD(ACallAfterItsSignersCertificateRanOut)
  {
    Scene scene;
    // The session is made while the certificate counts: with the clock ahead there would be none.
    Assert::IsTrue(scene.Send(scene.Sign(scene.Call())).outcome == Outcome::Done);
    scene.machine.At(0).served.clear();
    scene.machine.SetWallClock(WALL_START + 366 * DAY);
    scene.Refuses(scene.Call(), DetailOf(Detail::CapabilityExpired));
  }

  TEST_METHOD(ACallOfADeviceThatIsSuspendedOrRemoved)
  {
    for (const bool isSuspended : {true, false})
    {
      Scene scene;
      Assert::IsTrue(scene.Send(scene.Sign(scene.Call())).outcome == Outcome::Done);
      scene.machine.At(0).served.clear();
      const Encoding::SignedRecord event =
        isSuspended
          ? scene.house.Suspension(LAPTOP, EDGE, {})
          : scene.house.RootEvent(Encoding::RemoveDevice{.device = scene.house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}}, 1);
      const auto taken = scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{event}});
      Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{Encoding::RecordVerdict::Taken});
      // The session itself takes nothing from it any more, so the call ends without an answer, and so does a question
      // about what became of an earlier one.
      for (const Encoding::CallRecord& call : {scene.Call(), scene.LookUp()})
      {
        const auto end = scene.machine.AskAsStranger(0, *Encoding::WritePeerRequest(scene.Sign(call)));
        Assert::IsFalse(end.outcome == Session::RequestOutcome::Answered);
      }
      Assert::IsTrue(scene.machine.At(0).served.empty());
      Assert::IsFalse(scene.machine.At(0).viewsTold.empty(), L"the runtime was not told");
    }
  }

  // ── What it may do ──

  TEST_METHOD(ACallWithoutTheRightToInvoke)
  {
    Scene scene;
    scene.token = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_READ);
    scene.attached.back() = scene.token;
    scene.Refuses(scene.Call(), DetailOf(Detail::CapabilityInvalid));
    scene.Refuses(scene.LookUp(), DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ALookupReachesTheRuntimeAsWhatItIs)
  {
    Scene scene;
    Encoding::CallRecord first = scene.Call();
    first.purpose = Encoding::FirstSend{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY};
    first.route.place = Encoding::ChainPlace{.number = 1, .previous = {}};
    Assert::IsTrue(scene.Send(scene.Sign(first)).outcome == Outcome::Done);
    Assert::IsTrue(scene.Send(scene.Sign(scene.LookUp(CENTER))).outcome == Outcome::Done);
    Assert::IsTrue(scene.Send(scene.Sign(scene.LookUp(LAPTOP))).outcome == Outcome::Done);
    const auto& served = scene.machine.At(0).served;
    Assert::AreEqual(std::size_t{3}, served.size());
    Assert::IsTrue(served[1].purpose == scene.LookUp(CENTER).purpose && served[2].purpose == scene.LookUp(LAPTOP).purpose);
    Assert::IsTrue(served[0].fingerprint == served[1].fingerprint, L"it is about the request that was sent");
    Assert::IsTrue(served[0].isBoundHere && served[1].isBoundHere);
    Assert::IsFalse(served[2].isBoundHere, L"the caller says that it was sent to another device");
  }

  TEST_METHOD(TheRuntimeIsToldWhetherARetryWasFirstSentHere)
  {
    for (const std::size_t boundTo : {std::size_t{CENTER}, std::size_t{LAPTOP}})
    {
      Scene scene;
      Encoding::CallRecord retry = scene.Call();
      retry.purpose =
        Encoding::Retry{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY, .boundTo = scene.house.devices[boundTo].name};
      Assert::IsTrue(scene.Send(scene.Sign(retry)).outcome == Outcome::Done);
      Assert::AreEqual(boundTo == CENTER, scene.machine.At(0).served.back().isBoundHere);
    }
  }

  TEST_METHOD(ACallWhoseTokenIsNowhere)
  {
    Scene scene;
    scene.attached.pop_back();
    scene.Refuses(scene.Call(), DetailOf(ServiceDetail::TooFarBehind));
  }

  TEST_METHOD(ACallWhoseTokenRanOut)
  {
    Scene scene;
    scene.token = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_INVOKE,
                                    {.expiresAtNanoseconds = WALL_START - 1});
    scene.attached.back() = scene.token;
    scene.Refuses(scene.Call(), DetailOf(Detail::CapabilityExpired));
  }

  TEST_METHOD(ACallWhoseTokenComesFromASuspendedDevice)
  {
    Scene scene;
    scene.token = scene.house.Token(LAPTOP, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_INVOKE);
    scene.attached.back() = scene.token;
    scene.attached.push_back(scene.house.devices[LAPTOP].certificate);
    scene.machine.At(0).store.events.push_back(scene.house.Suspension(CENTER, LAPTOP, {}));
    scene.Refuses(scene.Call(), DetailOf(Detail::CapabilityRevoked));
  }

  TEST_METHOD(ANodeCallingWithoutAToken)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.route.capability.delegation.reset();
    scene.Refuses(call, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(ACallForAnObjectThatIsNotHostedHere)
  {
    Scene scene;
    scene.machine.At(0).store.credentials.pop_back();
    scene.Refuses(scene.Call(), DetailOf(ServiceDetail::NotAHost));
  }

  TEST_METHOD(ACallForAnObjectThatIsNotHere)
  {
    Scene scene;
    scene.machine.At(0).store.creations.erase(scene.house.counter);
    scene.Refuses(scene.Call(), DetailOf(ServiceDetail::NotHere));
  }

  TEST_METHOD(AHandleThatTheCalleeMayNotHave)
  {
    Scene scene;
    const Principal counter = ObjectPrincipal(scene.house.counter);
    const Credential good = scene.house.Token(CENTER, counter, scene.house.ledger, RIGHT_INVOKE);
    const Credential foreign = scene.house.Token(CENTER, counter, scene.house.stranger, RIGHT_INVOKE);
    scene.attached.push_back(good);
    scene.attached.push_back(foreign);
    Encoding::CallRecord call = scene.Call();
    call.route.passedHandles = {{scene.house.stranger, Encoding::Delegation{Encoding::NameOf(foreign), {}}}};
    scene.Refuses(call, DetailOf(Detail::CapabilityInvalid)); // of another task
    call.route.passedHandles = {{scene.house.counter, scene.ByToken()}};
    scene.Refuses(call, DetailOf(Detail::CapabilityInvalid)); // the caller's own, and not the callee's
    call.route.passedHandles = {{scene.house.ledger, Encoding::Delegation{Encoding::NameOf(good), {}}}};
    Assert::IsTrue(scene.Send(scene.Sign(call)).outcome == Outcome::Done);
    const auto& passed = scene.machine.At(0).served.front().passedHandles;
    Assert::AreEqual(std::size_t{1}, passed.size());
    Assert::IsTrue(Held(passed.front().capability.delegation).hostingDecision == Encoding::NameOf(scene.counterHosting));
  }

  TEST_METHOD(ACallThatHandsOverManyObjects)
  {
    Scene scene;
    Encoding::CallRecord call = scene.Call();
    call.route.passedHandles = scene.HandOver(scene.house.counter, scene.attached);
    Assert::IsTrue(scene.Send(scene.Sign(call)).outcome == Outcome::Done);
    Assert::AreEqual(call.route.passedHandles.size(), scene.machine.At(0).served.front().passedHandles.size());
  }

  // ── What comes back ──

  TEST_METHOD(ARuntimesRefusalComesBackAsItIs)
  {
    Scene scene;
    scene.machine.At(0).serve = [](const Encoding::ServeCall&)
    { return Encoding::BrokerToRuntimeAnswer{.outcome = Outcome::Conflict, .detail = 300, .results = {}}; };
    const Encoding::AnswerRecord answer = scene.Send(scene.Sign(scene.Call()));
    Assert::IsTrue(answer.outcome == Outcome::Conflict);
    Assert::AreEqual(300u, answer.detail);
  }

  TEST_METHOD(AnAnswerThatIsLargerThanTheCallersRoom)
  {
    for (const bool isRead : {true, false})
    {
      Scene scene;
      scene.machine.At(0).serve = [](const Encoding::ServeCall&)
      {
        return Encoding::BrokerToRuntimeAnswer{.outcome = Outcome::Done,
                                               .detail = 0,
                                               .results = Encoding::CallServed{.isWorkOwed = false, .handles = {}, .values = Bytes(1000)}};
      };
      Encoding::CallRecord call = scene.Call();
      call.route.answerBytesMax = 1010; // the runtime's answer fits in it, and the record of it does not
      if (!isRead)
      {
        call.purpose =
          Encoding::Retry{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY, .boundTo = scene.house.devices[CENTER].name};
      }
      const Encoding::AnswerRecord answer = scene.Send(scene.Sign(call));
      Assert::IsFalse(answer.outcome == Outcome::Done);
      Assert::IsTrue(answer.values.empty());
      // Whether something happened is never made to look like nothing did.
      Assert::IsTrue(isRead || PCode::EffectOf(answer.outcome) == PCode::Effect::Unknown);
    }
  }

  TEST_METHOD(AHandleThatComesBackIsTheCallers)
  {
    Scene scene;
    const Credential result = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.ledger, RIGHT_INVOKE);
    scene.machine.At(0).store.credentials.push_back(result);
    scene.machine.At(0).store.credentials.push_back(scene.starterHosting);
    const auto answerWith = [&scene](const Encoding::RemoteCapability& _handle)
    {
      scene.machine.At(0).serve = [_handle](const Encoding::ServeCall&)
      {
        return Encoding::BrokerToRuntimeAnswer{
          .outcome = Outcome::Done, .detail = 0, .results = Encoding::CallServed{.isWorkOwed = false, .handles = {_handle}, .values = {}}};
      };
      return scene.Send(scene.Sign(scene.Call()));
    };
    const Encoding::AnswerRecord good = answerWith({scene.house.ledger, Encoding::Delegation{Encoding::NameOf(result), {}}});
    Assert::IsTrue(good.outcome == Outcome::Done);
    Assert::AreEqual(std::size_t{1}, good.handles.size());
    const auto sent = Encoding::ReadCredentials(scene.lastAnswer.credentials);
    Assert::IsTrue(sent.has_value() && std::ranges::find(sent->items, result) != sent->items.end());

    const Encoding::AnswerRecord bad = answerWith({scene.house.ledger, Encoding::Delegation{Filled(1), {}}});
    Assert::IsTrue(bad.outcome == Outcome::Rejected);
    Assert::IsTrue(bad.handles.empty() && bad.values.empty());
  }

  TEST_METHOD(AnAnswerThatHandsBackManyObjects)
  {
    Scene scene;
    const std::vector<Encoding::RemoteCapability> handles = scene.HandOver(scene.house.starter, scene.machine.At(0).store.credentials);
    scene.machine.At(0).store.credentials.push_back(scene.starterHosting);
    scene.machine.At(0).serve = [&handles](const Encoding::ServeCall&)
    {
      return Encoding::BrokerToRuntimeAnswer{
        .outcome = Outcome::Done, .detail = 0, .results = Encoding::CallServed{.isWorkOwed = false, .handles = handles, .values = {}}};
    };
    const Encoding::AnswerRecord answer = scene.Send(scene.Sign(scene.Call()));
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::AreEqual(handles.size(), answer.handles.size());
  }

  // ── Another store ──

  TEST_METHOD(SyncIsHandedToTheStore)
  {
    Scene scene;
    scene.StartOnce();
    scene.machine.At(0).store.syncAnswer = {.objects = {scene.house.starter}, .described = {}, .message = {7}};
    scene.machine.At(0).store.credentials.push_back(scene.starterHosting);
    const auto ask = [&scene]
    {
      const auto end = scene.machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerSync{10 * SECOND, {5, 6}}));
      return std::get<Encoding::PeerSyncAnswer>(*Encoding::ReadPeerAnswer(end.answer));
    };
    // The edge is a node, and the broker has not been shown yet that the starter is hosted there.
    const auto withheld = ask();
    Assert::IsTrue(withheld.outcome == Outcome::Rejected && withheld.message.empty());
    Assert::AreEqual(DetailOf(ServiceDetail::EgressRefused), withheld.detail);

    const auto taken =
      scene.machine.AskAsStore(0, Encoding::TakeCredentials{*Encoding::WriteCredentials(Household::Together({scene.starterHosting}))});
    Assert::IsTrue(taken.outcome == Outcome::Done);
    const auto answer = ask();
    Assert::IsTrue(answer.outcome == Outcome::Done && answer.message == Bytes{7});
    Assert::IsTrue(scene.machine.At(0).store.syncsServed.back().device == scene.house.devices[EDGE].name);
    Assert::IsTrue(scene.machine.At(0).store.syncsServed.back().message == Bytes{5, 6});

    const auto& scope = scene.machine.At(0).store.syncsServed.back().scope;
    Assert::IsTrue(std::ranges::find(std::get<Encoding::NamedObjects>(scope).objects, scene.house.starter,
                                     &Encoding::ScopedObject::object) != std::get<Encoding::NamedObjects>(scope).objects.end());

    scene.machine.At(0).store.syncAnswer.described = {scene.house.task};
    Assert::IsTrue(ask().outcome == Outcome::Done);
    scene.machine.At(0).store.syncAnswer.described = {scene.house.stranger};
    Assert::AreEqual(DetailOf(ServiceDetail::EgressRefused), ask().detail);
    scene.machine.At(0).store.syncAnswer.described = {};
    scene.machine.At(0).store.syncAnswer.objects = {scene.house.counter};
    Assert::AreEqual(DetailOf(ServiceDetail::EgressRefused), ask().detail);
  }

  TEST_METHOD(ARequestThatIsNoMessageIsNotAnswered)
  {
    Scene scene;
    scene.StartOnce();
    const auto end = scene.machine.AskAsStranger(0, Bytes{9, 9, 9});
    Assert::IsTrue(end.outcome == Session::RequestOutcome::TimedOut);
    Assert::IsTrue(scene.Send(scene.Sign(scene.Call())).outcome == Outcome::Done);
  }
};

} // namespace Neuron::BrokerCoreTests
