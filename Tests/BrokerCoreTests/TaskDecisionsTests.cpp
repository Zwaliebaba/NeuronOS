// Tests/BrokerCoreTests/TaskDecisionsTests.cpp
//
// What the broker does when it is asked about a task (ADR-087): it drafts, takes and records an approval, lets a device
// host and stops it, and renews. The part runs in the broker's place, on a simulated machine with a store beside it, so
// that a crash and a store without room can be tried.
#include "pch.h"
#include "BrokerCore/IdentityReader.h"
#include "BrokerCore/TaskDecisions.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <array>
#include <deque>
#include <format>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using BrokerCore::Refusal;
using BrokerCore::TaskDecisions;
using Encoding::AllowHosting;
using Encoding::MarkNotSensitive;
using Encoding::ServiceDetail;
using PCode::Outcome;

struct Talk
{
  struct Asked
  {
    Bytes request;
    std::optional<TaskDecisions::Answered> answer = {};
    std::size_t answerCount = 0;
    bool isMade = false;
  };
  std::deque<Asked> asked;
  bool isReady = false;
  bool hasHeardOfOthers = true;                   // of another device's key events, when it starts
  bool isBookFull = false;                        // once it has been read
  std::vector<Encoding::SignedRecord> heard = {}; // the key events it hears of then
};

/// The one part of the broker under test, with what it needs around it and nothing else.
class Desk final : public Platform::Program
{
public:
  Desk(Platform::Port& _port, Talk& _talk)
    : m_port(_port),
      m_talk(_talk)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    m_talk.isReady = false;
    const auto channels = m_port.StartupChannels(); // in the order Around gives them: the launcher, gate, store and runtime
    for (std::size_t index = 0; index < m_neighbors.size(); ++index)
    {
      m_neighbors[index] = std::make_unique<BrokerCore::Neighbor>(m_port, channels[index], WINDOW);
    }
    m_reader = std::make_unique<BrokerCore::IdentityReader>(m_port, Store(),
                                                            [this](std::unique_ptr<BrokerCore::LocalIdentity>&& _identity, std::string_view)
                                                            {
                                                              if (_identity != nullptr)
                                                              {
                                                                m_service =
                                                                  std::make_unique<Service>(m_port, m_neighbors, std::move(_identity));
                                                                HearOfOthers();
                                                                m_talk.isReady = true;
                                                              }
                                                            });
    m_reader->Start();
    return EndTurn();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    for (const auto& neighbor : m_neighbors)
    {
      neighbor->Handle(_event);
    }
    return EndTurn();
  }

private:
  static constexpr Ipc::Window WINDOW{
    .callCountMax = 64, .callBytesMax = std::uint64_t{32} << 20u, .answerBytesMax = Ipc::WINDOW_BYTES_MAX};
  static constexpr std::uint64_t POLL_NANOSECONDS = SECOND / 100;
  using Neighbors = std::array<std::unique_ptr<BrokerCore::Neighbor>, 4>;

  struct Service
  {
    Service(Platform::Port& _port, const Neighbors& _neighbors, std::unique_ptr<BrokerCore::LocalIdentity>&& _identity)
      : identity(std::move(_identity)),
        committer(*_neighbors[2], *identity->signer, identity->chains),
        checks(*_neighbors[2], identity->creations, identity->orders),
        sessions(_port, *_neighbors[1], BrokerCore::SessionSelf{.identity = identity.get(), .machine = nullptr, .clock = &identity->clock},
                 {}, [](Session::RequestArrived&&) {}),
        watch(_port, sessions),
        view(*_neighbors[3]),
        parts{.port = _port,
              .store = *_neighbors[2],
              .runtime = *_neighbors[3],
              .identity = *identity,
              .committer = committer,
              .checks = checks,
              .sessions = sessions,
              .watch = watch,
              .view = view},
        tasks(parts)
    {
    }

    std::unique_ptr<BrokerCore::LocalIdentity> identity;
    BrokerCore::Committer committer;
    BrokerCore::CheckRunner checks;
    BrokerCore::PeerSessions sessions;
    BrokerCore::DeviceWatch watch;
    BrokerCore::IdentityView view;
    BrokerCore::ServingParts parts;
    TaskDecisions tasks;
  };

  void HearOfOthers()
  {
    BrokerCore::LocalIdentity& identity = *m_service->identity;
    static_cast<void>(identity.log.TakeEvents(m_talk.heard));
    if (m_talk.isBookFull)
    {
      identity.credentials.Limit({.itemsMax = 0});
    }
    if (m_talk.hasHeardOfOthers)
    {
      identity.syncs.Note(identity.PeerDevices().front(), identity.clock.NowNanoseconds());
    }
  }

  [[nodiscard]] BrokerCore::Neighbor& Store() const
  {
    return *m_neighbors[2];
  }

  [[nodiscard]] Platform::NextTurn EndTurn() noexcept
  {
    const std::uint64_t now = m_port.MonotonicNanoseconds();
    for (const auto& neighbor : m_neighbors)
    {
      while (const auto call = neighbor->NextCall())
      {
        neighbor->Refuse(call->call);
      }
    }
    std::uint64_t next = now + POLL_NANOSECONDS;
    if (m_service)
    {
      for (Talk::Asked& asked : m_talk.asked)
      {
        if (!std::exchange(asked.isMade, true))
        {
          m_service->tasks.Serve(asked.request, now + 20 * SECOND,
                                 [&asked](TaskDecisions::Answered&& _answer)
                                 {
                                   asked.answer = std::move(_answer);
                                   ++asked.answerCount;
                                 });
        }
      }
      m_service->tasks.Turn();
      m_service->committer.Turn();
      next = m_service->committer.IsDue() ? now : std::min(next, m_service->tasks.NextWakeNanoseconds());
    }
    for (const auto& neighbor : m_neighbors)
    {
      neighbor->Send(now);
      next = neighbor->IsDue() ? now : next;
    }
    return {.deadlineNanoseconds = next};
  }

  Platform::Port& m_port;
  Talk& m_talk;
  Neighbors m_neighbors;
  std::unique_ptr<BrokerCore::IdentityReader> m_reader;
  std::unique_ptr<Service> m_service;
};

struct Office
{
  explicit Office(Household&& _house = {}, std::size_t _self = CENTER)
    : house(std::move(_house)),
      machine(house, {_self}, true, 1, [this](Platform::Port& _port) { return std::make_unique<Desk>(_port, talk); })
  {
    Start();
  }

  void Start()
  {
    talk.isReady = false;
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return talk.isReady; }), L"it did not start");
  }
  void Restart(std::uint64_t _wallNanoseconds = WALL_START)
  {
    machine.CutPower();
    machine.SetWallClock(_wallNanoseconds);
    Start();
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  Talk::Asked& Begin(const Encoding::TaskRequest& _request)
  {
    return talk.asked.emplace_back(Talk::Asked{.request = *Encoding::WriteTaskRequest(_request)});
  }
  [[nodiscard]] TaskDecisions::Answered Ask(const Encoding::TaskRequest& _request)
  {
    const Talk::Asked& asked = Begin(_request);
    Assert::IsTrue(machine.RunUntil([&asked] { return asked.answer.has_value(); }), L"it was not answered");
    Assert::AreEqual(std::size_t{1}, asked.answerCount);
    return Held(asked.answer);
  }
  template <class Result> [[nodiscard]] Result Done(const Encoding::TaskRequest& _request)
  {
    const TaskDecisions::Answered answer = Ask(_request);
    Assert::IsTrue(answer.outcome == Outcome::Done, std::format(L"refused with {}", answer.detail).c_str());
    return ResultOf<Result>(answer);
  }
  void Refused(const Encoding::TaskRequest& _request, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected)
  {
    const TaskDecisions::Answered answer = Ask(_request);
    Assert::AreEqual(_detail, answer.detail);
    Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(answer.outcome));
    Assert::IsFalse(answer.results.has_value());
  }

  /// What a person does: have the approval drafted, sign it with a root key, and give it back.
  [[nodiscard]] Hash256 Approve(const Encoding::ApprovalBody& _body, std::uint8_t _rootKey = 1)
  {
    return Done<Encoding::ApprovalGiven>(SignedDraft(_body, _rootKey)).approval;
  }
  [[nodiscard]] Encoding::GiveApproval SignedDraft(const Encoding::ApprovalBody& _body, std::uint8_t _rootKey = 1)
  {
    const TestKey rootKey(_rootKey);
    Bytes approval =
      Done<Encoding::ApprovalDrafted>(Encoding::DraftApproval{.task = house.otherTask, .rootKey = rootKey.Name(), .body = _body}).approval;
    Bytes signatures = rootKey.Sign(Crypto::HashOf(Crypto::HashKind::Approval, approval));
    return {.approval = std::move(approval), .signatures = std::move(signatures)};
  }
  [[nodiscard]] AllowHosting ForThe(std::size_t _host, std::vector<Hash256> _objects, std::uint64_t _days = 60) const
  {
    std::ranges::sort(_objects);
    return {.host = house.devices[_host].name, .objects = std::move(_objects), .expiresAtNanoseconds = WALL_START + _days * DAY};
  }
  [[nodiscard]] Encoding::HostObject Hosting(const Hash256& _object, std::size_t _host = EDGE, std::uint64_t _days = 30) const
  {
    return {.object = _object,
            .host = house.devices[_host].name,
            .issuedAtNanoseconds = WALL_START,
            .expiresAtNanoseconds = WALL_START + _days * DAY};
  }
  [[nodiscard]] Encoding::StopHosting Stopping(const Hash256& _object, std::size_t _host = EDGE) const
  {
    return {.object = _object, .host = house.devices[_host].name};
  }

  /// What another device makes of all that the store kept: the decision by which a device hosts, if it does.
  [[nodiscard]] std::optional<Encoding::HostingDecision> SeenElsewhere(const Hash256& _object, std::size_t _host = EDGE,
                                                                       std::uint64_t _wallNanoseconds = WALL_START) const
  {
    Books books(house);
    books.SetWallClock(_wallNanoseconds);
    for (const Credential& credential : Store().credentials)
    {
      books.Hold(credential);
    }
    const auto hosting = books.identity->authority.FindHosting(_object, house.devices[_host].name);
    return hosting ? std::optional(*books.identity->credentials.FindHostingDecision(*hosting)) : std::nullopt;
  }

  Household house;
  Talk talk;
  Machine machine;
};

} // namespace

TEST_CLASS(TaskDecisionsTests)
{
public:
  TEST_METHOD(ANodeHostsAfterARootKeyApproved)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    office.Refused(office.Hosting(object), DetailOf(ServiceDetail::ApprovalNeeded), Outcome::WaitingForApproval);
    const Encoding::GiveApproval given = office.SignedDraft(office.ForThe(EDGE, {object}));
    const Hash256 approval = office.Done<Encoding::ApprovalGiven>(given).approval;
    const Hash256 decision = office.Done<Encoding::ObjectHosted>(office.Hosting(object)).decision;
    const auto seen = office.SeenElsewhere(object);
    Assert::IsTrue(seen.has_value() && Held(seen).approval == approval && !Held(seen).renewalOf);

    // Asked again, also after a crash, it says the same and keeps nothing more.
    const std::size_t kept = office.Store().credentials.size();
    office.Restart();
    Assert::IsTrue(office.Done<Encoding::ApprovalGiven>(given).approval == approval);
    Assert::IsTrue(office.Done<Encoding::ObjectHosted>(office.Hosting(object)).decision == decision);
    Assert::AreEqual(kept, office.Store().credentials.size());
  }

  TEST_METHOD(WhatIsKnownOfATaskIsToldAsItStands)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    const auto ask = [&office](std::vector<Hash256> _tasks)
    {
      std::ranges::sort(_tasks);
      return office.Done<Encoding::TasksKnown>(Encoding::AskTasks{.tasks = std::move(_tasks)});
    };
    // A name that is no task here is left out, and nothing is said of an object that is none.
    Encoding::TasksKnown known = ask({office.house.otherTask, office.house.stranger, Filled(9)});
    Assert::AreEqual(std::size_t{1}, known.tasks.size());
    Assert::IsTrue(known.tasks[0] == Encoding::KnownTask{.task = office.house.otherTask, .isSensitive = true, .isDecidedHere = true});
    Assert::IsTrue(known.hostings.empty());

    const Hash256 approval = office.Approve(office.ForThe(EDGE, {object}));
    const Hash256 decision = office.Done<Encoding::ObjectHosted>(office.Hosting(object)).decision;
    known = ask({office.house.otherTask});
    Assert::IsTrue(known.hostings == std::vector{Encoding::KnownHosting{.decision = decision,
                                                                        .task = office.house.otherTask,
                                                                        .object = object,
                                                                        .host = office.house.devices[EDGE].name,
                                                                        .approval = approval,
                                                                        .expiresAtNanoseconds = WALL_START + 30 * DAY}});

    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(object)));
    static_cast<void>(office.Approve(MarkNotSensitive{}));
    known = ask({office.house.otherTask});
    Assert::IsTrue(known.hostings.empty() && !known.tasks.at(0).isSensitive);
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{.task = office.house.otherTask}));
    Assert::IsTrue(ask({office.house.otherTask}).tasks.at(0).isSensitive);
  }

  TEST_METHOD(WhatRestsOnARootKeyIsToldBeforeAndAfterItIsReplaced)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    const Hash256& task = office.house.otherTask;
    const auto restsOn = [&office](std::optional<Hash256> _key)
    {
      auto resting = office.Done<Encoding::WhatRestsOn>(Encoding::AskWhatRestsOn{.rootKey = _key});
      // The household's first key marked its other task from the start.
      const auto isOfTheHouse = [&office](const auto& _one) { return _one.task == office.house.task; };
      resting.approvalCount -= static_cast<std::uint32_t>(std::erase_if(resting.approvals, isOfTheHouse));
      resting.hostingCount -= static_cast<std::uint32_t>(std::erase_if(resting.hostings, isOfTheHouse));
      return resting;
    };
    const Hash256 one = TestKey(1).Name();
    const Hash256 two = TestKey(2).Name();
    Assert::IsTrue(restsOn(one) == Encoding::WhatRestsOn{});

    const AllowHosting allowed = office.ForThe(EDGE, {object});
    const Hash256 hosting = office.Approve(allowed, 1);
    const Hash256 decision = office.Done<Encoding::ObjectHosted>(office.Hosting(object)).decision;
    Encoding::AllowSpending spending{.who = {.kind = Encoding::PrincipalKind::Device, .name = office.house.devices[CENTER].name},
                                     .kind = 4,
                                     .destination = Filled(9),
                                     .costMicrocentsMax = 100,
                                     .expiresAtNanoseconds = WALL_START + 5 * DAY};
    const Hash256 paying = office.Approve(spending, 1);
    spending.costMicrocentsMax = 7;
    const Hash256 other = office.Approve(spending, 2);
    // Each amount ends with its own key, also where the other key approved one beside it.
    Encoding::WhatRestsOn resting = restsOn(one);
    std::vector<Hash256> names{hosting, paying};
    std::ranges::sort(names);
    Assert::IsTrue(resting.approvalCount == 2 && resting.approvals.at(0).approval == names[0] &&
                   resting.approvals.at(1).approval == names[1]);
    Assert::IsTrue(resting.hostingCount == 1 && resting.hostings.at(0).decision == decision && resting.hostings.at(0).approval == hosting);
    resting = restsOn(two);
    Assert::IsTrue(resting.approvalCount == 1 && resting.approvals.at(0).approval == other && resting.hostingCount == 0);
    Assert::IsTrue(restsOn(std::nullopt) == Encoding::WhatRestsOn{}, L"both keys count, so nothing waits");
    Assert::IsTrue(restsOn(TestKey(5).Name()) == Encoding::WhatRestsOn{}, L"that is no root key");

    // The other key allows the same: then the approval doesn't stop anything. The decision that goes by it still does.
    const Hash256 same = office.Approve(allowed, 2);
    resting = restsOn(one);
    Assert::IsTrue(resting.approvalCount == 1 && resting.approvals.at(0).approval == paying && resting.hostingCount == 1);
    // What you took back yourself is no loss.
    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(object)));
    resting = restsOn(one);
    Assert::IsTrue(resting.approvalCount == 1 && resting.hostingCount == 0);
    Assert::IsFalse(std::ranges::contains(restsOn(two).approvals, same, &Encoding::RestingApproval::approval));

    const Hash256 marked = office.Approve(MarkNotSensitive{}, 1);
    static_cast<void>(office.Done<Encoding::ObjectHosted>({Encoding::HostObject{.object = object,
                                                                                .host = office.house.devices[EDGE].name,
                                                                                .issuedAtNanoseconds = WALL_START + 1,
                                                                                .expiresAtNanoseconds = WALL_START + 30 * DAY}}));
    const Encoding::WhatRestsOn before = restsOn(one);
    Assert::IsTrue(before.approvalCount == 2 && std::ranges::contains(before.approvals, marked, &Encoding::RestingApproval::approval));
    Assert::AreEqual(1u, before.hostingCount);
    const auto known = [&] { return office.Done<Encoding::TasksKnown>(Encoding::AskTasks{.tasks = {task}}); };
    const std::vector<Encoding::KnownHosting> hostedBefore = known().hostings;
    Assert::IsFalse(known().tasks.at(0).isSensitive);

    // The first key is replaced. The same list now waits for another approval, but for the money, of which some may be spent.
    office.talk.heard = {
      office.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = office.house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1)};
    office.Restart();
    const Encoding::WhatRestsOn after = restsOn(std::nullopt);
    Assert::IsTrue(after.approvalCount == 1 &&
                   after.approvals.at(0) == Encoding::RestingApproval{.approval = marked, .task = task, .body = MarkNotSensitive{}});
    Assert::IsTrue(after.hostings == before.hostings);
    // And what the list said is what really stopped, no less and no more.
    std::vector<Encoding::KnownHosting> stopped = hostedBefore;
    std::erase_if(stopped, [still = known().hostings](const Encoding::KnownHosting& _one)
                  { return std::ranges::contains(still, _one.decision, &Encoding::KnownHosting::decision); });
    Assert::IsTrue(stopped == before.hostings && known().tasks.at(0).isSensitive);
    // The other key gives it again.
    static_cast<void>(office.Approve(MarkNotSensitive{}, 2));
    Assert::AreEqual(0u, restsOn(std::nullopt).approvalCount);
    Assert::AreEqual(1u, restsOn(std::nullopt).hostingCount, L"nobody let the node run it anew");
  }

  /// The other key lets the node host for a day only, and the replaced one for much longer: that stops, a day from now.
  TEST_METHOD(AnApprovalThatEndsSoonerHidesNothingThatStops)
  {
    Office office;
    AllowHosting allowed = office.ForThe(EDGE, {office.house.stranger});
    const Hash256 lasting = office.Approve(allowed, 1);
    allowed.expiresAtNanoseconds = WALL_START + 1 * DAY;
    static_cast<void>(office.Approve(allowed, 2));
    const auto resting = office.Done<Encoding::WhatRestsOn>(Encoding::AskWhatRestsOn{.rootKey = TestKey(1).Name()});
    Assert::IsTrue(std::ranges::contains(resting.approvals, lasting, &Encoding::RestingApproval::approval),
                   L"what stops with the key is not on the list");
  }

  /// What the screen asks for where the key is in hand: each thing approved by the other one first, for longer.
  TEST_METHOD(WhatTheOtherKeyApprovedFirstGoesOnWithoutAStop)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    // One way: the task is not sensitive, and what the node runs rests on that.
    static_cast<void>(office.Approve(MarkNotSensitive{}, 1));
    const Hash256 old = office.Done<Encoding::ObjectHosted>(office.Hosting(object, EDGE, 60)).decision;
    Assert::IsFalse(office.machine.RunUntil([] { return false; }, SECOND)); // the second is given later, by the clock
    static_cast<void>(office.Approve(MarkNotSensitive{}, 2));
    Encoding::HostObject again = office.Hosting(object, EDGE, 61);
    again.issuedAtNanoseconds += 1;
    const Hash256 decision = office.Done<Encoding::ObjectHosted>(again).decision;
    Assert::IsTrue(decision != old);
    const auto isOfTheTask = [&office](const auto& _one) { return _one.task == office.house.otherTask; };
    const auto resting = office.Done<Encoding::WhatRestsOn>(Encoding::AskWhatRestsOn{.rootKey = TestKey(1).Name()});
    Assert::IsTrue(std::ranges::none_of(resting.approvals, isOfTheTask) && resting.hostingCount == 0);

    office.talk.heard = {
      office.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = office.house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1)};
    office.Restart();
    const auto known = office.Done<Encoding::TasksKnown>(Encoding::AskTasks{.tasks = {office.house.otherTask}});
    Assert::IsFalse(known.tasks.at(0).isSensitive);
    Assert::IsTrue(known.hostings.size() == 1 && known.hostings.at(0).decision == decision && known.hostings.at(0).object == object);
    const auto waiting = office.Done<Encoding::WhatRestsOn>(Encoding::AskWhatRestsOn{});
    Assert::IsTrue(std::ranges::none_of(waiting.approvals, isOfTheTask) && waiting.hostingCount == 0);
  }

  /// The approval is here and its task isn't yet. It may count, so nobody is told that nothing stops.
  TEST_METHOD(WhatCannotBeJudgedIsCountedAndNotNamed)
  {
    Office office;
    static_cast<void>(office.Approve(office.ForThe(EDGE, {office.house.stranger}), 1));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(office.house.stranger)));
    static_cast<void>(office.Approve(MarkNotSensitive{}, 1));
    const Encoding::AskWhatRestsOn ask{.rootKey = TestKey(1).Name()};
    const auto known = office.Done<Encoding::WhatRestsOn>(ask);
    // The household's first key marked its other task from the start, which makes three.
    Assert::IsTrue(known.approvals.size() == 3 && known.approvalCount == 3 && known.hostings.size() == 1 && known.hostingCount == 1);
    office.Store().creations.erase(office.house.otherTask);
    office.Restart();
    const auto resting = office.Done<Encoding::WhatRestsOn>(ask);
    Assert::IsTrue(resting.approvals.size() == 1 && resting.approvals.at(0).task == office.house.task && resting.hostings.empty());
    Assert::AreEqual(3u, resting.approvalCount);
    Assert::AreEqual(1u, resting.hostingCount);
  }

  TEST_METHOD(NoClickReplacesARootKey)
  {
    Office office;
    const Encoding::GiveApproval good = office.SignedDraft(MarkNotSensitive{});
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::Approval, good.approval);
    Encoding::GiveApproval bad = good;
    bad.signatures = office.house.devices[CENTER].workingKey.Sign(name);
    office.Refused(bad, DetailOf(ServiceDetail::TooFarBehind)); // it is no root key that anybody named
    bad.signatures = TestKey(2).Sign(name);
    office.Refused(bad, DetailOf(PCode::Detail::BadValue)); // a root key, and not the one it names
    bad.signatures = TestKey(1).Sign(Filled(3));
    office.Refused(bad, DetailOf(PCode::Detail::BadValue)); // for something else
    bad = good;
    bad.approval.back() ^= 1u;
    office.Refused(bad, DetailOf(PCode::Detail::BadValue)); // not what was signed
    bad = good;
    bad.signatures.back() ^= 1u;
    office.Refused(bad, DetailOf(PCode::Detail::CapabilityInvalid));
    Assert::IsTrue(office.Done<Encoding::ApprovalGiven>(good).approval == name);
  }

  TEST_METHOD(ARentedNodeIsRefusedASensitiveTask)
  {
    Office office(WithNode(Encoding::NodePlace::Rented));
    const Hash256& object = office.house.stranger;
    office.Refused(office.Hosting(object, LAPTOP), DetailOf(ServiceDetail::TaskSensitive));
    office.Refused(Encoding::DraftApproval{.task = office.house.otherTask,
                                           .rootKey = office.house.rootKeys[0].Name(),
                                           .body = office.ForThe(LAPTOP, {object})},
                   DetailOf(ServiceDetail::TaskSensitive));
    static_cast<void>(office.Approve(MarkNotSensitive{}));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object, LAPTOP)));
    Assert::IsTrue(office.SeenElsewhere(object, LAPTOP).has_value());
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{office.house.otherTask}));
    Assert::IsFalse(office.SeenElsewhere(object, LAPTOP).has_value(), L"the task is sensitive again");
    Encoding::HostObject again = office.Hosting(object, LAPTOP);
    office.Refused(again, DetailOf(ServiceDetail::AlreadyEnded));
    again.issuedAtNanoseconds += SECOND;
    office.Refused(again, DetailOf(ServiceDetail::TaskSensitive));
  }

  TEST_METHOD(AnotherDeviceTakesAwayAndGivesNothing)
  {
    Office office({}, LAPTOP);
    const Household& house = office.house;
    office.Store().credentials.push_back(house.Hosting(CENTER, house.starter, EDGE, house.task));
    office.Restart();
    office.Refused(office.Hosting(house.stranger, LAPTOP), DetailOf(ServiceDetail::NotDecidedHere));
    office.Refused(Encoding::DraftApproval{.task = house.otherTask, .rootKey = house.rootKeys[0].Name(), .body = MarkNotSensitive{}},
                   DetailOf(ServiceDetail::NotDecidedHere));
    Assert::IsTrue(office.Done<Encoding::HostingStopped>(office.Stopping(house.starter)).objects == std::vector{house.starter});
    Assert::IsFalse(office.SeenElsewhere(house.starter).has_value());
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{house.task}));
  }

  TEST_METHOD(ANodeTakesNothingAway)
  {
    Office office({}, EDGE);
    office.Refused(office.Stopping(office.house.starter), DetailOf(PCode::Detail::CapabilityInvalid));
    office.Refused(Encoding::MarkSensitive{office.house.task}, DetailOf(PCode::Detail::CapabilityInvalid));
  }

  TEST_METHOD(StoppingEndsTheApprovalAsAWhole)
  {
    Household house;
    const Hash256 second = house.Create({.mode = Encoding::MergeMode{}, .objectType = 2, .owningTask = house.otherTask, .binding = {}});
    Office office(std::move(house));
    const Hash256& first = office.house.stranger;
    const Encoding::GiveApproval given = office.SignedDraft(office.ForThe(EDGE, {first, second}));
    static_cast<void>(office.Done<Encoding::ApprovalGiven>(given));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(first)));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(second)));
    std::vector<Hash256> both{first, second};
    std::ranges::sort(both);
    Assert::IsTrue(office.Done<Encoding::HostingStopped>(office.Stopping(first)).objects == both, L"both rested on the one approval");
    Assert::IsFalse(office.SeenElsewhere(first).has_value());
    Assert::IsFalse(office.SeenElsewhere(second).has_value());

    // Asked again it says the same, and nothing that was asked before brings it back.
    Assert::IsTrue(office.Done<Encoding::HostingStopped>(office.Stopping(first)).objects == both);
    office.Refused(given, DetailOf(ServiceDetail::AlreadyEnded));
    office.Refused(office.Hosting(first), DetailOf(ServiceDetail::AlreadyEnded));
    Encoding::HostObject anew = office.Hosting(first);
    anew.issuedAtNanoseconds += SECOND;
    office.Refused(anew, DetailOf(ServiceDetail::ApprovalNeeded), Outcome::WaitingForApproval);
  }

  TEST_METHOD(StoppingLeavesTheTaskNotSensitive)
  {
    Office office;
    const Hash256& object = office.house.counter; // of the task that is marked not sensitive
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object)));
    Assert::IsTrue(office.Done<Encoding::HostingStopped>(office.Stopping(object)).objects == std::vector{object});
    Assert::IsFalse(office.SeenElsewhere(object).has_value());
    Encoding::HostObject anew = office.Hosting(object);
    anew.issuedAtNanoseconds += SECOND;
    static_cast<void>(office.Done<Encoding::ObjectHosted>(anew));
    Assert::IsTrue(office.SeenElsewhere(object).has_value(), L"it takes a new decision and no key");
  }

  TEST_METHOD(ADecisionIsRenewedWhileItsApprovalLasts)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    const Hash256 approval = office.Approve(office.ForThe(EDGE, {object}, 60));
    const Hash256 first = office.Done<Encoding::ObjectHosted>(office.Hosting(object)).decision;
    const std::size_t kept = office.Store().credentials.size();
    office.Restart(WALL_START + 14 * DAY);
    Assert::IsFalse(office.machine.RunUntil([&] { return office.Store().credentials.size() != kept; }, SECOND), L"it is not due yet");
    // Each is made with half of the last one's time left, and names the first.
    std::uint64_t expiry = WALL_START + 30 * DAY;
    for (const std::uint64_t day : {16, 32})
    {
      const std::size_t before = office.Store().credentials.size();
      office.Restart(WALL_START + day * DAY);
      Assert::IsTrue(office.machine.RunUntil([&] { return office.Store().credentials.size() == before + 1; }), L"it was not renewed");
      const auto seen = office.SeenElsewhere(object, EDGE, WALL_START + day * DAY);
      Assert::IsTrue(Held(seen).approval == approval && Held(seen).renewalOf == first);
      Assert::IsTrue(Held(seen).expiresAtNanoseconds > expiry);
      expiry = Held(seen).expiresAtNanoseconds;
    }
    // The last one ends with the approval, or before it, and nothing goes on after that.
    office.Restart(WALL_START + 59 * DAY);
    static_cast<void>(office.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsTrue(Held(office.SeenElsewhere(object, EDGE, WALL_START + 59 * DAY)).expiresAtNanoseconds == WALL_START + 60 * DAY);
    office.Restart(WALL_START + 60 * DAY);
    static_cast<void>(office.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsFalse(office.SeenElsewhere(object, EDGE, WALL_START + 60 * DAY).has_value());
  }

  // ── What an attacker would try ──

  // The laptop has not heard of the approval yet.
  TEST_METHOD(ATaskMarkedSensitiveStaysSoWhenItsApprovalArrivesLater)
  {
    Office office({}, LAPTOP);
    const Household& house = office.house;
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{house.otherTask}));
    const Credential approval = house.Approved(house.otherTask, MarkNotSensitive{});
    office.Store().credentials.push_back(approval);
    office.Store().credentials.push_back(
      house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(approval)}));
    Assert::IsFalse(office.SeenElsewhere(house.stranger).has_value(), L"it was released before it was marked sensitive");
  }

  TEST_METHOD(StoppedHostingStaysStoppedWhenItsDecisionArrivesLater)
  {
    Office office({}, LAPTOP);
    const Household& house = office.house;
    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(house.stranger)));
    const Credential approval = house.Approved(house.otherTask, office.ForThe(EDGE, {house.stranger}));
    office.Store().credentials.push_back(approval);
    office.Store().credentials.push_back(
      house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(approval)}));
    Assert::IsFalse(office.SeenElsewhere(house.stranger).has_value(), L"it was hosted before it was stopped");
  }

  // A runtime says that the first touch did not work, keeps what was signed, and uses it later.
  TEST_METHOD(AnApprovalThatWasHeldBackIsNotTakenLater)
  {
    Office office;
    const Encoding::GiveApproval heldBack = office.SignedDraft(MarkNotSensitive{});
    office.Restart(WALL_START + HOUR);
    static_cast<void>(office.Approve(MarkNotSensitive{}));
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{office.house.otherTask}));
    office.Restart(WALL_START + 30 * DAY);
    office.Refused(heldBack, DetailOf(ServiceDetail::AlreadyEnded));
  }

  TEST_METHOD(AnOldSignatureApprovesNothing)
  {
    Office office;
    const Encoding::GiveApproval heldBack = office.SignedDraft(MarkNotSensitive{});
    office.Restart(WALL_START + 2 * DAY);
    office.Refused(heldBack, DetailOf(PCode::Detail::BadValue));
  }

  // The laptop's clock is behind, so the approval it has not heard of is dated after its withdrawal.
  TEST_METHOD(ADeviceWhoseClockIsBehindStillTakesBack)
  {
    Office office({}, LAPTOP);
    const Household& house = office.house;
    office.Restart(WALL_START - 20 * HOUR);
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{house.otherTask}));
    const Credential approval = house.Approved(house.otherTask, MarkNotSensitive{});
    office.Store().credentials.push_back(approval);
    office.Store().credentials.push_back(
      house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(approval)}));
    Assert::IsFalse(office.SeenElsewhere(house.stranger).has_value());
  }

  TEST_METHOD(ATaskIsReleasedAgainAtOnce)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{office.house.otherTask}));
    static_cast<void>(office.Approve(MarkNotSensitive{}));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object)));
    Assert::IsTrue(office.SeenElsewhere(object).has_value());
  }

  // A decision that its approval cut short.
  TEST_METHOD(AShortDecisionIsNotRenewedOverAndOver)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    AllowHosting brief = office.ForThe(EDGE, {object});
    brief.expiresAtNanoseconds = WALL_START + 60 * SECOND;
    static_cast<void>(office.Approve(brief));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object)));
    static_cast<void>(office.Approve(office.ForThe(EDGE, {object})));
    const std::size_t before = office.Store().credentials.size();
    static_cast<void>(office.machine.RunUntil([] { return false; }, 120 * SECOND));
    const std::size_t made = office.Store().credentials.size() - before;
    Assert::IsTrue(made <= 1, std::format(L"{} renewals in two minutes", made).c_str());
  }

  // Whoever fills the book can't have the store fill up with what the book does not take.
  TEST_METHOD(AFullBookKeepsNothingMore)
  {
    Office office;
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(office.house.counter)));
    const Encoding::GiveApproval drafted = office.SignedDraft(MarkNotSensitive{});
    const std::size_t before = office.Store().credentials.size();
    office.talk.isBookFull = true;
    office.Restart();
    office.Refused(drafted, DetailOf(ServiceDetail::NoRoom));
    office.Refused(office.Hosting(office.house.starter, LAPTOP), DetailOf(ServiceDetail::NoRoom));
    office.Restart(WALL_START + 16 * DAY);
    static_cast<void>(office.machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::AreEqual(before, office.Store().credentials.size(), L"a renewal is due, and there is no room for one");
    // What takes away has a room of its own.
    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(office.house.counter)));
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{office.house.task}));
    Assert::IsFalse(office.SeenElsewhere(office.house.counter, EDGE, WALL_START + 16 * DAY).has_value());
  }

  TEST_METHOD(ACrashWhileTakingBackLosesNothingThatWasAnswered)
  {
    std::size_t answeredCount = 0;
    constexpr std::uint64_t STEP_COUNT = 24;
    for (std::uint64_t step = 0; step < STEP_COUNT; ++step)
    {
      Office office;
      const Household& house = office.house;
      static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(house.counter)));
      const Talk::Asked& asked = office.Begin(Encoding::MarkSensitive{house.task});
      static_cast<void>(office.machine.RunUntil([] { return false; }, step * SECOND / 1000));
      const bool isAnswered = asked.answer.has_value();
      answeredCount += isAnswered ? 1 : 0;
      office.Restart();
      Assert::IsTrue(!isAnswered || !office.SeenElsewhere(house.counter), std::format(L"after {} ms", step).c_str());
      static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{house.task}));
      Assert::IsFalse(office.SeenElsewhere(house.counter).has_value());
    }
    Assert::IsTrue(answeredCount > 0 && answeredCount < STEP_COUNT, L"the power went on one side only");
  }

  // Dated ahead, it would stand against a device that stops it today.
  TEST_METHOD(ARequestFromTheFutureIsRefused)
  {
    Office office;
    Encoding::HostObject hosted = office.Hosting(office.house.counter);
    hosted.issuedAtNanoseconds = WALL_START + HOUR;
    office.Refused(hosted, DetailOf(PCode::Detail::BadValue));
    hosted.issuedAtNanoseconds = WALL_START + 60 * SECOND;
    static_cast<void>(office.Done<Encoding::ObjectHosted>(hosted));
  }

  TEST_METHOD(NothingIsWithdrawnThatIsNotThere)
  {
    Office office;
    office.Refused(Encoding::MarkSensitive{Filled(9)}, DetailOf(ServiceDetail::NotHere));
    office.Refused(Encoding::StopHosting{.object = Filled(9), .host = office.house.devices[EDGE].name}, DetailOf(ServiceDetail::NotHere));
    office.Refused(Encoding::StopHosting{.object = office.house.counter, .host = Filled(9)}, DetailOf(ServiceDetail::DeviceUnknown));
  }

  // ── The second look of the review ──

  // The machine's battery is empty, so it starts with an old clock. Its withdrawal is dated in time to come, and counts
  // all the same.
  TEST_METHOD(ReviewAnOldClockAtTheStartReleasesNothing)
  {
    Office office;
    static_cast<void>(office.Approve(MarkNotSensitive{}));
    office.Restart(WALL_START + 60 * DAY);
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{office.house.otherTask}));
    office.Restart(WALL_START + 10 * DAY);
    Encoding::HostObject hosted = office.Hosting(office.house.stranger);
    hosted.issuedAtNanoseconds = WALL_START + 10 * DAY;
    hosted.expiresAtNanoseconds = WALL_START + 90 * DAY;
    const TaskDecisions::Answered answer = office.Ask(hosted);
    Assert::IsTrue(answer.detail == DetailOf(ServiceDetail::ApprovalNeeded),
                   std::format(L"the task is marked sensitive: {}", answer.detail).c_str());
  }

  // The deciding device's clock was three days ahead. The laptop holds the approval when it takes it back.
  TEST_METHOD(ReviewAnApprovalFromAheadIsEndedByWhoeverKnowsOfIt)
  {
    Office office({}, LAPTOP);
    const Household& house = office.house;
    const Credential approval = house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START + 3 * DAY);
    office.Store().credentials.push_back(approval);
    office.Restart();
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{house.otherTask}));
    office.Store().credentials.push_back(
      house.Hosting(CENTER, house.stranger, EDGE, house.otherTask,
                    {.issuedAtNanoseconds = WALL_START + 3 * DAY, .approval = Encoding::NameOf(approval)}));
    Assert::IsFalse(office.SeenElsewhere(house.stranger, EDGE, WALL_START + 4 * DAY).has_value(), L"it was taken back by name");
  }

  // The deciding device's clock is almost a day ahead. The laptop, ten minutes behind, holds the decision and stops it.
  TEST_METHOD(ReviewADecisionFromAheadIsStoppedByWhoeverKnowsOfIt)
  {
    Office office;
    const Hash256& object = office.house.counter;
    office.Restart(WALL_START + DAY - SECOND);
    Encoding::HostObject hosted = office.Hosting(object);
    hosted.issuedAtNanoseconds = WALL_START + DAY - SECOND;
    hosted.expiresAtNanoseconds = WALL_START + 3 * DAY;
    static_cast<void>(office.Done<Encoding::ObjectHosted>(hosted));
    Office laptop({}, LAPTOP);
    laptop.Store().credentials = office.Store().credentials;
    laptop.Restart(WALL_START - std::uint64_t{10} * 60 * SECOND);
    static_cast<void>(laptop.Done<Encoding::HostingStopped>(laptop.Stopping(object)));
    Assert::IsFalse(laptop.SeenElsewhere(object, EDGE, WALL_START + DAY).has_value(), L"it was stopped, and is hosted a day later");
  }

  // Its root key, or the node, may have been removed without this device having heard (ADR-077).
  TEST_METHOD(NothingIsGivenToANodeWithoutAFreshView)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    const Encoding::ApprovalBody body = office.ForThe(EDGE, {object}, 60);
    static_cast<void>(office.Approve(body));
    const Encoding::GiveApproval another = office.SignedDraft(MarkNotSensitive{});
    office.talk.hasHeardOfOthers = false;
    office.Restart();
    office.Refused(another, DetailOf(ServiceDetail::ViewNotFresh));
    office.Refused(office.Hosting(object), DetailOf(ServiceDetail::ViewNotFresh));
    // What only takes away waits for nobody.
    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(object)));

    // A renewal waits too, and is made once the device has heard.
    const Hash256& released = office.house.counter;
    office.talk.hasHeardOfOthers = true;
    office.Restart();
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(released)));
    const std::size_t kept = office.Store().credentials.size();
    office.talk.hasHeardOfOthers = false;
    office.Restart(WALL_START + 16 * DAY);
    Assert::IsFalse(office.machine.RunUntil([&] { return office.Store().credentials.size() != kept; }, SECOND));
    office.talk.hasHeardOfOthers = true;
    office.Restart(WALL_START + 16 * DAY);
    Assert::IsTrue(office.machine.RunUntil([&] { return office.Store().credentials.size() == kept + 1; }), L"it was not renewed");
  }

  TEST_METHOD(WhileTheIdentityIsContestedNothingIsApproved)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    const Encoding::GiveApproval drafted = office.SignedDraft(MarkNotSensitive{});
    // Each root key replaces the other, neither knowing of the other's event.
    const Household& house = office.house;
    office.talk.heard = {
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()}, 0),
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1)};
    office.Restart();
    office.Refused(
      Encoding::DraftApproval{.task = house.otherTask, .rootKey = house.rootKeys[0].Name(), .body = office.ForThe(EDGE, {object})},
      DetailOf(ServiceDetail::IdentityContested));
    office.Refused(drafted, DetailOf(ServiceDetail::IdentityContested));
    // What needs no root key carries on.
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object, LAPTOP)));
    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(object, LAPTOP)));
  }

  TEST_METHOD(WhatWasStoppedIsNotRenewed)
  {
    Office office;
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(office.house.counter)));
    static_cast<void>(office.Done<Encoding::HostingStopped>(office.Stopping(office.house.counter)));
    const std::size_t kept = office.Store().credentials.size();
    office.Restart(WALL_START + 20 * DAY);
    Assert::IsFalse(office.machine.RunUntil([&] { return office.Store().credentials.size() != kept; }, SECOND));
  }

  TEST_METHOD(AWithdrawalIsDoneOnlyOnceItIsKept)
  {
    Office office;
    const Hash256& object = office.house.counter;
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object)));
    office.Store().isFullOfCredentials = true;
    office.Refused(office.Stopping(object), DetailOf(ServiceDetail::NoRoom), Outcome::NotCommitted);
    // It is ended here already, and to ask again must not take that for kept.
    office.Refused(office.Stopping(object), DetailOf(ServiceDetail::NoRoom), Outcome::NotCommitted);
    office.Store().isFullOfCredentials = false;
    Assert::IsTrue(office.Done<Encoding::HostingStopped>(office.Stopping(object)).objects == std::vector{object});
    Assert::IsFalse(office.SeenElsewhere(object).has_value());
  }

  TEST_METHOD(WhatIsStoppedOnItsWayDoesNotArrive)
  {
    Office office;
    const Hash256& object = office.house.counter;
    const Talk::Asked& hosted = office.Begin(office.Hosting(object));
    const Talk::Asked& stopped = office.Begin(office.Stopping(object));
    Assert::IsTrue(office.machine.RunUntil([&] { return hosted.answer.has_value() && stopped.answer.has_value(); }));
    // Either order may come out, and what is answered is what every device then sees.
    const bool isHosted = Held(hosted.answer).outcome == Outcome::Done;
    Assert::AreEqual(isHosted, office.SeenElsewhere(object).has_value());
  }

  TEST_METHOD(ARequestThatIsOldOrTooLongIsRefused)
  {
    Office office;
    Encoding::HostObject hosted = office.Hosting(office.house.counter);
    hosted.issuedAtNanoseconds -= 2 * DAY;
    office.Refused(hosted, DetailOf(PCode::Detail::BadValue));
    hosted = office.Hosting(office.house.counter, EDGE, 91);
    office.Refused(hosted, DetailOf(PCode::Detail::BadValue));
    hosted.expiresAtNanoseconds = WALL_START + HOUR;
    office.Refused(hosted, DetailOf(PCode::Detail::BadValue));
    office.Refused(office.Hosting(Filled(1)), DetailOf(ServiceDetail::NotHere));
    office.Refused(office.Hosting(office.house.ledger), DetailOf(PCode::Detail::CapabilityInvalid)); // it has one place
  }

  // The same by way of the whole broker: the runtime brings the request to the owner's door (ADR-076).
  TEST_METHOD(TheBrokerTakesRequestsAtTheOwnersDoorAndRenewsByItself)
  {
    const Household house;
    Machine machine(house, {CENTER});
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("is ready"); }), L"the broker did not start");
    const auto ask = [&machine](Bytes _body)
    {
      const auto answer =
        machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Tasks, .body = std::move(_body)})});
      return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
    };
    const Encoding::HostObject hosted{.object = house.counter,
                                      .host = house.devices[EDGE].name,
                                      .issuedAtNanoseconds = WALL_START,
                                      .expiresAtNanoseconds = WALL_START + 30 * DAY};
    Assert::AreEqual(DetailOf(ServiceDetail::ViewNotFresh), ask(*Encoding::WriteTaskRequest(hosted)).detail);
    machine.ReadLogOf(0, house.devices[LAPTOP].name);
    const Encoding::OwnerAnswer answer = ask(*Encoding::WriteTaskRequest(hosted));
    Assert::IsTrue(answer.outcome == Outcome::Done);
    const auto results = Encoding::ReadTaskAnswer(answer.body);
    Assert::IsTrue(results.has_value() && std::holds_alternative<Encoding::ObjectHosted>(*results));

    const Encoding::OwnerAnswer unread = ask({1, 0, 99});
    Assert::IsTrue(unread.outcome == Outcome::Rejected && unread.body.empty());

    const std::size_t keptCount = machine.At(0).store.credentials.size();
    machine.CutPower();
    machine.SetWallClock(WALL_START + 16 * DAY);
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("is ready"); }));
    machine.ReadLogOf(0, house.devices[LAPTOP].name);
    Assert::IsTrue(machine.RunUntil([&] { return machine.At(0).store.credentials.size() > keptCount; }, std::uint64_t{11} * 60 * SECOND),
                   L"it did not renew");
  }
};

} // namespace Neuron::BrokerCoreTests
