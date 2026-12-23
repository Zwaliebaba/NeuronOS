// Tests/BrokerCoreTests/ApprovalReviewTests.cpp
//
// The approvals of tasks (ADR-086, ADR-087) from an attacker's side. Each test says what has to hold and names a finding
// of the review; those marked so fail on the code they were written against.
#include "pch.h"
#include "BrokerCore/IdentityReader.h"
#include "BrokerCore/TaskDecisions.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/OwnerRequest.h"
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
        sessions(_port, *_neighbors[1], *identity, {}, [](Session::RequestArrived&&) {}),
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

/// So many hosting decisions of the laptop, about objects nobody has, that no more than a withdrawal finds room. The
/// laptop decides neither task, and may have been removed since.
void FillTheBook(Household& _house, std::vector<Credential>& _outHeld)
{
  const std::vector<Hash256> position = std::exchange(_house.position, {});
  for (std::size_t index = 0; index < Encoding::LOG_POSITION_EVENTS_MAX; ++index)
  {
    Hash256 name = Filled(0x11);
    name[0] = static_cast<std::uint8_t>(index);
    _house.position.push_back(name);
  }
  const std::size_t bytesMax = BrokerCore::CREDENTIAL_BYTES_HELD_MAX - BrokerCore::CREDENTIAL_BYTES_FOR_WITHDRAWALS;
  std::uint64_t expiry = WALL_START + DAY;
  const auto fill = [&_house, &_outHeld, &expiry](std::size_t _bytes)
  {
    while (true)
    {
      Credential item = _house.Hosting(LAPTOP, Filled(0x21), CENTER, _house.task, {.expiresAtNanoseconds = ++expiry});
      const std::size_t size = item.item.size() + item.signatures.size();
      if (size > _bytes)
      {
        return _bytes;
      }
      _bytes -= size;
      _outHeld.push_back(std::move(item));
    }
  };
  const std::size_t rest = fill(bytesMax - 16 * std::size_t{1024}); // what the household itself takes is less than this
  _house.position = position;
  static_cast<void>(fill(rest + 16 * std::size_t{1024}));
}

[[nodiscard]] bool IsDone(const TaskDecisions::Answered& _answer)
{
  return _answer.outcome == Outcome::Done;
}

} // namespace

TEST_CLASS(ApprovalReviewTests)
{
public:
  // Finding 1, fails: the laptop has not heard of the approval yet, says that the task is sensitive, and it is not.
  TEST_METHOD(ReviewATaskMarkedSensitiveStaysSoWhenItsApprovalArrivesLater)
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

  // Finding 1, fails: the same for a node that was told to stop.
  TEST_METHOD(ReviewStoppedHostingStaysStoppedWhenItsDecisionArrivesLater)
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

  // Finding 2, fails: a runtime says that the first touch did not work, keeps what was signed, and uses it later.
  TEST_METHOD(ReviewAnApprovalThatWasHeldBackIsNotTakenLater)
  {
    Office office;
    const Encoding::GiveApproval heldBack = office.SignedDraft(MarkNotSensitive{});
    office.Restart(WALL_START + HOUR);
    static_cast<void>(office.Approve(MarkNotSensitive{}));
    static_cast<void>(office.Done<Encoding::TaskMarkedSensitive>(Encoding::MarkSensitive{office.house.otherTask}));
    office.Restart(WALL_START + 30 * DAY);
    Assert::IsFalse(IsDone(office.Ask(heldBack)), L"the task was marked sensitive after this was signed");
  }

  // Finding 3, fails: a decision cut short by its approval is renewed for ever for as short a time.
  TEST_METHOD(ReviewAShortDecisionIsNotRenewedOverAndOver)
  {
    Office office;
    const Hash256& object = office.house.stranger;
    AllowHosting brief = office.ForThe(EDGE, {object});
    brief.expiresAtNanoseconds = WALL_START + 60 * SECOND;
    static_cast<void>(office.Approve(brief));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(object)));
    static_cast<void>(office.Approve(office.ForThe(EDGE, {object})));
    const std::size_t before = office.Store().credentials.size();
    static_cast<void>(office.machine.RunUntil([] { return false; }, 600 * SECOND));
    const std::size_t made = office.Store().credentials.size() - before;
    Assert::IsTrue(made <= 1, std::format(L"{} renewals in ten minutes", made).c_str());
  }

  // Finding 4, fails: what the book has no room for is committed again and again. Slow under Asan.
  TEST_METHOD(ReviewAFullBookDoesNotRenewWithoutEnd)
  {
    Household house;
    std::vector<Credential> flood;
    FillTheBook(house, flood);
    Office office(std::move(house));
    static_cast<void>(office.Done<Encoding::ObjectHosted>(office.Hosting(office.house.counter)));
    office.Store().credentials.insert(office.Store().credentials.end(), flood.begin(), flood.end());
    const std::size_t before = office.Store().credentials.size();
    office.Restart(WALL_START + 16 * DAY);
    Assert::IsFalse(office.machine.RunUntil([&] { return office.Store().credentials.size() > before + 4; }, 10 * SECOND),
                    L"one hosting was renewed five times within ten seconds");
  }

  // Finding 5, fails: whoever fills the room for withdrawals too keeps you from taking anything back. Slow under Asan.
  TEST_METHOD(ReviewAFullBookStillLetsYouTakeBack)
  {
    Household house;
    std::vector<Credential> flood;
    FillTheBook(house, flood);
    for (std::size_t index = 0; index < BrokerCore::CREDENTIALS_FOR_WITHDRAWALS; ++index)
    {
      std::vector<Hash256> names;
      for (std::size_t each = 0; each < Encoding::WITHDRAWN_NAMES_MAX; ++each)
      {
        Hash256 name = Filled(0x31);
        name[0] = static_cast<std::uint8_t>(each);
        name[1] = static_cast<std::uint8_t>(index);
        name[2] = static_cast<std::uint8_t>(index >> 8u);
        names.push_back(name);
      }
      flood.push_back(house.Withdrawn(LAPTOP, std::move(names)));
    }
    for (std::uint8_t index = 1; index <= 64; ++index) // what is left is less than one of those
    {
      flood.push_back(house.Withdrawn(LAPTOP, {Filled(index)}));
    }
    Office office(std::move(house));
    office.Store().credentials.insert(office.Store().credentials.end(), flood.begin(), flood.end());
    office.Restart();
    const auto answer = office.Ask(Encoding::MarkSensitive{office.house.task});
    Assert::IsTrue(IsDone(answer), std::format(L"refused with {}", answer.detail).c_str());
  }

  // Held: what was answered with Done stays so whenever the power goes, and what was not is done when asked again.
  TEST_METHOD(ReviewACrashAtAnyStepOfTakingBackLosesNothingThatWasAnswered)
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

  // Held: a deciding device that was removed gives nothing any more, also with a touch it had kept from before.
  TEST_METHOD(ReviewARemovedDecidingDeviceReleasesNothing)
  {
    const Household house;
    Books books(house, LAPTOP);
    const Credential before = house.Approved(house.otherTask, MarkNotSensitive{});
    const Credential heldBack = house.Approved(house.otherTask, MarkNotSensitive{}, 1);
    const Credential decision = house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(before)});
    books.Hold(before);
    books.Hold(decision);
    const BrokerCore::Authority& rules = books.identity->authority;
    Assert::IsTrue(rules.FindHosting(house.stranger, house.devices[EDGE].name).has_value());
    books.TakeEvent(house.RootEvent(Encoding::RemoveDevice{.device = house.devices[CENTER].name,
                                                           .cut = {},
                                                           .heir = Encoding::Heir{.device = house.devices[LAPTOP].name, .start = {}},
                                                           .keeps = {}}));
    static_cast<void>(books.identity->credentials.Take(Household::Together({heldBack})));
    Assert::IsTrue(rules.IsSensitive(house.otherTask) == true);
    Assert::IsFalse(rules.FindHosting(house.stranger, house.devices[EDGE].name).has_value());
  }
};

} // namespace Neuron::BrokerCoreTests
