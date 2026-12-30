// Tests/BrokerCoreTests/ServiceScene.h
//
// One broker with the other machine played by the test, for the tests of what a broker does for the services of its
// own machine: ServiceTests.cpp, and LockedStartTests.cpp for a device whose keys are under a lock (ADR-144).
#pragma once

#include "BrokerCore/CheckRunner.h"
#include "BrokerCore/ServingParts.h"
#include "BrokerCore/SessionProofs.h"
#include "CppUnitTest.h"
#include "Crypto/SigningKey.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/AppManifest.h"
#include "Encoding/CallRecord.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/LockDesk.h"
#include "Encoding/Manifest.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/UnderLock.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Neuron::BrokerCoreTests::OfService
{

using BrokerCore::DetailOf;
using Encoding::RIGHT_INVOKE;
using Encoding::RIGHT_READ;
using Encoding::RIGHT_WRITE;
using Encoding::ServiceDetail;
using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
using PCode::Detail;
using PCode::Outcome;

template <class Answer> void Refused(const Answer& _answer, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(_answer.outcome));
  Assert::AreEqual(_detail, _answer.detail);
}

/// One broker, on the edge unless a test says otherwise, with the other machine played by the test as the center.
struct Scene
{
  explicit Scene(std::size_t _self = EDGE)
    : machine(house, {_self}, true)
  {
    Held(machine.around.stranger).device = _self == EDGE ? CENTER : EDGE;
    Held(machine.around.stranger).answer = [](const Session::RequestArrived& _request) { return Echo(_request); };
    for (const Credential& credential : {starterHosting, counterHosting, invoke})
    {
      Store().credentials.push_back(credential);
    }
  }

  /// Answers a call with its own values, and a message of a store with itself.
  [[nodiscard]] static std::optional<Bytes> Echo(const Session::RequestArrived& _request)
  {
    const auto request = Encoding::ReadPeerRequest(_request.request);
    if (const auto* sync = std::get_if<Encoding::PeerSync>(&*request))
    {
      return *Encoding::WritePeerAnswer(Encoding::PeerSyncAnswer{.outcome = Outcome::Done, .detail = 0, .message = sync->message});
    }
    const auto call = Encoding::ReadCallRecord(std::get<Encoding::PeerCall>(*request).call);
    return *Encoding::WritePeerAnswer(Encoding::PeerCallAnswer{
      .answer =
        *Encoding::WriteAnswerRecord({.outcome = Outcome::Done, .detail = 0, .isWorkOwed = false, .handles = {}, .values = call->values}),
      .credentials = *Encoding::WriteCredentials({})});
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

  [[nodiscard]] Encoding::SendCall Send() const
  {
    return {.caller = ObjectPrincipal(house.starter),
            .receiver = house.devices[CENTER].name,
            .capability = {.object = house.counter,
                           .delegation = Encoding::Delegation{Encoding::NameOf(invoke), Encoding::NameOf(starterHosting)}},
            .interfaceHash = Filled(0x52),
            .operation = 3,
            .purpose = Encoding::ReadPurpose{},
            .evidence = Encoding::EvidencePolicy::Yours,
            .passedHandles = {},
            .values = {1, 2, 3},
            .kept = {},
            .task = {}};
  }
  [[nodiscard]] Encoding::SendCall FirstSend(std::uint8_t _intent = 5) const
  {
    Encoding::SendCall send = Send();
    send.purpose = Encoding::FirstSend{.intent = Filled(_intent), .endsAtNanoseconds = WALL_START + DAY};
    send.kept = {{.name = Filled(_intent), .bytes = {_intent}}};
    return send;
  }
  /// A version as the runtime asks for one: its chunk is under the epoch the broker found for it. Where the broker finds
  /// none, the version names one that is not, and the broker has its reason to refuse it.
  [[nodiscard]] Encoding::CommitVersion Version(const Hash256& _object, std::uint32_t _type)
  {
    Encoding::ManifestChunk chunk{.address = Filled(1), .epoch = Filled(2), .writer = Filled(3)};
    const auto epoch = machine.Ask(0, Encoding::FindEpoch{.object = _object, .epoch = {}});
    if (epoch.outcome == Outcome::Done)
    {
      const auto& found = ResultOf<Encoding::EpochFound>(epoch);
      chunk.epoch = found.epoch;
      chunk.writer = found.writer;
    }
    return {.object = _object,
            .follows = {_object},
            .delegation = {},
            .intent = {},
            .objectType = _type,
            .contentVersion = 1,
            .chunks = {chunk},
            .served = {},
            .kept = {}};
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

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }
  [[nodiscard]] std::vector<Session::RequestArrived>& Left()
  {
    return Held(machine.around.stranger).arrived;
  }
  [[nodiscard]] Encoding::PeerCall LastCall()
  {
    return std::get<Encoding::PeerCall>(*Encoding::ReadPeerRequest(Left().back().request));
  }
  void RefusesToSend(const Encoding::SendCall& _send, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected)
  {
    const std::uint64_t before = Store().Number();
    Refused(machine.Ask(0, _send), _detail, _outcome);
    Assert::IsTrue(Left().empty(), L"it left all the same");
    Assert::AreEqual(before, Store().Number(), L"it took a number all the same");
  }

  Household house;
  Credential starterHosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
  Credential counterHosting = house.Hosting(CENTER, house.counter, CENTER, house.task);
  Credential invoke = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, RIGHT_INVOKE);
  Machine machine;
};

/// The broker does not start, and says why.
inline void EndsWith(Scene& _scene, std::string_view _words)
{
  _scene.machine.Start();
  Assert::IsTrue(_scene.machine.RunUntil([&_scene] { return _scene.machine.At(0).exitStatus.has_value(); }), L"it did not end");
  Assert::AreEqual(BrokerCore::EXIT_NOT_STARTED, Held(_scene.machine.At(0).exitStatus));
  Assert::IsTrue(_scene.machine.HasSaid(_words), L"it did not say why");
}

} // namespace Neuron::BrokerCoreTests::OfService
