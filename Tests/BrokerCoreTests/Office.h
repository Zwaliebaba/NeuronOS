// Tests/BrokerCoreTests/Office.h
//
// The part of the broker that a person asks about tasks and agents, run in the broker's place on a simulated machine with
// a store beside it, so that a crash and a store without room can be tried.
#pragma once

#include "BrokerCore/IdentityReader.h"
#include "BrokerCore/TaskDecisions.h"
#include "CppUnitTest.h"
#include "Encoding/TaskRequests.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <array>
#include <deque>
#include <format>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::BrokerCoreTests
{

struct Talk
{
  struct Asked
  {
    Bytes request;
    std::optional<BrokerCore::TaskDecisions::Answered> answer = {};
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
class TaskDesk final : public Platform::Program
{
public:
  TaskDesk(Platform::Port& _port, Talk& _talk)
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
        committer(*_neighbors[2], identity->Self(), identity->signer.get(), identity->chains),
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
    BrokerCore::TaskDecisions tasks;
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
                                 [&asked](BrokerCore::TaskDecisions::Answered&& _answer)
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

/// The desk of one device of a household, and what a person does there.
struct Office
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;

  explicit Office(Household&& _house = {}, std::size_t _self = CENTER)
    : house(std::move(_house)),
      machine(house, {_self}, true, 1, [this](Platform::Port& _port) { return std::make_unique<TaskDesk>(_port, talk); })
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
  [[nodiscard]] BrokerCore::TaskDecisions::Answered Ask(const Encoding::TaskRequest& _request)
  {
    const Talk::Asked& asked = Begin(_request);
    Assert::IsTrue(machine.RunUntil([&asked] { return asked.answer.has_value(); }), L"it was not answered");
    Assert::AreEqual(std::size_t{1}, asked.answerCount);
    return Held(asked.answer);
  }
  template <class Result> [[nodiscard]] Result Done(const Encoding::TaskRequest& _request)
  {
    const BrokerCore::TaskDecisions::Answered answer = Ask(_request);
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, std::format(L"refused with {}", answer.detail).c_str());
    return ResultOf<Result>(answer);
  }
  void Refused(const Encoding::TaskRequest& _request, std::uint32_t _detail, PCode::Outcome _outcome = PCode::Outcome::Rejected)
  {
    const BrokerCore::TaskDecisions::Answered answer = Ask(_request);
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
  [[nodiscard]] Encoding::AllowHosting ForThe(std::size_t _host, std::vector<Hash256> _objects, std::uint64_t _days = 60) const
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

} // namespace Neuron::BrokerCoreTests
