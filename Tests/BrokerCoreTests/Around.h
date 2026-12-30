// Tests/BrokerCoreTests/Around.h
//
// The process that plays everything around the brokers of a simulated machine: the launcher that starts them, the network
// gates and the network between them, the object stores and the runtimes. Another machine may be played too, by a
// session that the test speaks through, so that it can say what no broker would.
//
// What the test asks and what was answered lie outside this process, and so do the stores: all of that outlives a
// power cut.
#pragma once

#include "LauncherCore/SecurityKeyLimit.h"
#include "Encoding/SecurityKeyRecords.h"
#include "BrokerCore/PeerSessions.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/Datagram.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Program.h"
#include "Session/Endpoint.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/HouseholdIdentity.h"
#include "Tests/BrokerCoreTests/StoreStandIn.h"

#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCoreTests
{

inline constexpr std::string_view INSTALLATION = "tests";

/// How a call that the test made ended: its answer, or how it ended without one.
template <class Answer> using Ended = std::variant<std::monostate, Answer, Ipc::CallEnd>;

/// One call to a broker, as the runtime or as the store, and what became of it.
template <class Request, class Answer> struct Asked
{
  Request request;
  std::uint64_t timeLeftNanoseconds = 0; // zero for no deadline
  Ended<Answer> end = {};
  bool isMade = false;
};
using RuntimeAsked = Asked<Encoding::RuntimeToBroker, Encoding::RuntimeToBrokerAnswer>;
using StoreAsked = Asked<Encoding::StoreToBroker, Encoding::StoreToBrokerAnswer>;

/// One installation: its device, what its store holds, and what its runtime was asked.
struct Installation
{
  Installation(const Household& _household, std::size_t _device)
    : device(_device),
      store(_household, _device)
  {
  }

  std::size_t device;
  StoreStandIn store;
  std::deque<RuntimeAsked> runtimeAsked;
  std::deque<StoreAsked> storeAsked;
  std::vector<Encoding::ServeCall> served;
  std::vector<std::uint64_t> viewsTold;
  /// What its runtime answers a call with. Unless a test says otherwise the values go back as they came.
  std::function<Encoding::BrokerToRuntimeAnswer(const Encoding::ServeCall&)> serve = [](const Encoding::ServeCall& _call)
  {
    return Encoding::BrokerToRuntimeAnswer{.outcome = PCode::Outcome::Done,
                                           .detail = 0,
                                           .results = Encoding::CallServed{.isWorkOwed = false, .handles = {}, .values = _call.values}};
  };
  std::vector<Encoding::CheckResult> checked;
  /// What its runtime says of a result that is to be run again. Unless a test says otherwise it has no room to do it.
  std::function<Encoding::BrokerToRuntimeAnswer(const Encoding::CheckResult&)> check = [](const Encoding::CheckResult&)
  { return Encoding::BrokerToRuntimeAnswer{.outcome = PCode::Outcome::Busy, .detail = 0, .results = {}}; };
  std::optional<std::uint32_t> exitStatus;
  bool isStopAsked = false;
  bool isRestartAsked = false; // once it has ended, it is started again, as the launcher does
  /// The gate is to be replaced, with its new channel handed over before the old one closes or after it.
  enum class GateChange : std::uint8_t
  {
    None,
    NewFirst,
    OldFirst
  };
  GateChange gateChange = GateChange::None;
  std::optional<std::uint64_t> strayLabel; // a channel is to be handed over under this label
  bool isStrayClosed = false;
  bool isUnplugged = false; // its gate passes nothing on, either way
  /// What the broker last told its gate about places (ADR-152), and which addresses its gate told it of since it asked.
  std::optional<Encoding::PlaceName> waitsAt;
  std::optional<Encoding::PlaceName> asksFor;
  std::vector<Encoding::PeerAddress> placeAnswers;
  std::uint32_t localNetwork = 0; // a question for a place is heard only on the network it was asked on
  /// What the security key that is plugged in says to an ask. Without one the launcher answers that there is no screen.
  std::function<Bytes(std::span<const std::uint8_t>)> securityKey;
  bool isNobodyTouching = false; // nobody touches it, and Windows's window stays
  std::size_t openAskCount = 0;  // the windows that stand
  /// The launcher's own limit on how often a security key is asked. Without one it always asks.
  std::optional<LauncherCore::SecurityKeyLimit> securityKeyLimit;
  bool isKeyAnswered = false; // what the last process that asked would end with
};

/// The machine that the test plays, by its session.
struct Stranger
{
  std::size_t device = LAPTOP; // the one it says it is
  /// With this it is no device: a machine that has this key and shows it.
  std::optional<TestKey> machineKey;
  /// It is the device, locked (ADR-144): it shows a standing key and not the working key.
  bool isLocked = false;
  /// Whom it takes for a peer beside the household's devices.
  std::vector<Session::PeerName> alsoPeers;
  /// Set while it stands on the way to the broker at this place, in whose stead it is reached.
  std::optional<std::size_t> standsAt;
  /// Another machine speaks from now on, with the key above. The one before says no more, and ends nothing.
  bool isAnotherMachine = false;
  /// What it is to ask, and what came back.
  struct Request
  {
    std::size_t to;
    Bytes bytes;
    bool isMade = false;
    std::optional<Session::RequestEnded> end = {};
    std::optional<Session::PeerName> peer = {}; // whom it asks for there; the installation's device unless it says
    bool isReach = false;                       // it asks nothing, and only makes the session
    std::optional<bool> isReached = {};
  };
  std::deque<Request> requests;
  /// What was asked of it. It answers with this.
  std::vector<Session::RequestArrived> arrived;
  std::function<std::optional<Bytes>(const Session::RequestArrived&)> answer = [](const Session::RequestArrived&)
  { return std::optional<Bytes>(); };
};

/// Everything that outlives the process.
struct Surroundings
{
  explicit Surroundings(const Household& _household)
    : household(_household)
  {
  }

  const Household& household;
  std::vector<std::unique_ptr<Installation>> installations;
  std::optional<Stranger> stranger;
  bool isBroken = false; // something was sent that does not read
  /// Addresses on every local network that say they wait at whatever place is asked for.
  std::vector<Encoding::PeerAddress> alsoAtEveryPlace;
  /// The test asks nothing for now and only lets time pass (Machine::Wait). What stands around the brokers then looks
  /// for something asked a hundred times less often: at five thousand looks a second, a simulated minute in which
  /// nothing happens costs 300,000 steps. What a broker sends is an event and is taken at once all the same.
  bool isQuiet = false;
  /// Called when something has left a broker for a runtime or for the other machine.
  std::function<void()> onLeft = [] {};
  /// Called with each batch of datagrams a broker has its gate send, and where to.
  std::function<void(const Encoding::PeerAddress&, std::size_t)> onSent = [](const Encoding::PeerAddress&, std::size_t) {};
};

/// Where a broker's gate is, by its place. The machine that the test plays is at the place after the last.
[[nodiscard]] inline Encoding::PeerAddress AddressAt(std::size_t _place)
{
  Encoding::PeerAddress address{.ipv6 = {}, .portNumber = 4000};
  address.ipv6[15] = static_cast<std::uint8_t>(_place + 1);
  return address;
}

class Around final : public Platform::Program
{
public:
  Around(Platform::Port& _port, Surroundings& _state) noexcept
    : m_port(_port),
      m_state(_state),
      m_randomness(_port)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    static_cast<void>(
      m_port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size()}).has_value());
    m_ends.resize(m_state.installations.size());
    for (std::size_t place = 0; place < m_ends.size(); ++place)
    {
      StartBroker(place);
    }
    if (m_state.stranger)
    {
      MakeStranger();
    }
    return EndTurn();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    for (std::size_t place = 0; place < m_ends.size(); ++place)
    {
      const auto* ended = std::get_if<Platform::ProcessEnded>(&_event);
      if (ended != nullptr && ended->process == m_ends[place].process)
      {
        m_state.installations[place]->exitStatus = ended->exitStatus;
      }
      const auto* closed = std::get_if<Platform::ChannelClosed>(&_event);
      if (closed != nullptr && closed->channel == m_ends[place].stray)
      {
        m_state.installations[place]->isStrayClosed = true;
      }
      TakeAsk(place, _event);
      for (const auto& link : m_ends[place].links)
      {
        link->Handle(_event);
      }
    }
    return EndTurn();
  }

private:
  static constexpr std::size_t LAUNCHER = 0;
  static constexpr std::size_t GATE = 1;
  static constexpr std::size_t STORE = 2;
  static constexpr std::size_t RUNTIME = 3;
  static constexpr std::size_t NEIGHBOR_COUNT = 4;
  static constexpr Ipc::Window WINDOW{.callCountMax = 256, .callBytesMax = Ipc::WINDOW_BYTES_MAX, .answerBytesMax = Ipc::WINDOW_BYTES_MAX};
  static constexpr std::uint32_t ANSWER_BYTES_MAX = std::uint32_t{4} << 20u;
  static constexpr std::uint64_t POLL_NANOSECONDS = 200'000;          // how soon it sees what the test asks
  static constexpr std::uint64_t QUIET_POLL_NANOSECONDS = 20'000'000; // and while the test said that it asks nothing

  using OnAnswer = std::function<void(const Ipc::CallEvent&)>;
  struct Ends
  {
    Platform::ProcessId process{};
    std::array<std::unique_ptr<Ipc::ChannelLink>, NEIGHBOR_COUNT> links;
    std::array<std::map<Ipc::OutgoingCallId, OnAnswer>, NEIGHBOR_COUNT> made;
    std::optional<Platform::ChannelId> stray;
    std::vector<Platform::ChannelId> asking; // the processes that ask a security key
    bool isStopMade = false;
    std::vector<Ipc::CallArrived> slow; // what its store has not answered yet (StoreStandIn::isSlowToServe)
  };
  struct Travelling
  {
    std::size_t from;
    std::size_t to;
    Bytes bytes;
  };

  [[nodiscard]] static Encoding::PeerAddress AddressOf(std::size_t _place)
  {
    return AddressAt(_place);
  }

  void StartBroker(std::size_t _place) noexcept
  {
    using Encoding::InstallationProcess;
    Ends& ends = m_ends[_place];
    std::array<Platform::ChannelId, NEIGHBOR_COUNT> given{};
    for (std::size_t index = 0; index < NEIGHBOR_COUNT; ++index)
    {
      const auto pair = m_port.CreateChannelPair();
      ends.links[index] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, WINDOW);
      given[index] = pair->second;
    }
    // The first stage knows of one other installation. Here that is the next one, or the machine that the test plays.
    const std::size_t placeCount = m_ends.size() + (m_state.stranger ? 1 : 0);
    Encoding::ServiceStart start{.service = InstallationProcess::Broker,
                                 .channels = {InstallationProcess::Launcher, InstallationProcess::Gate, InstallationProcess::ObjectStore,
                                              InstallationProcess::RuntimeService},
                                 .ownAddress = {},
                                 .peerAddress = {}};
    if (placeCount > 1)
    {
      const Encoding::PeerAddress other = AddressOf((_place + 1) % placeCount);
      start.peerAddress = Encoding::NetworkAddress{.ipv6 = other.ipv6, .portNumber = other.portNumber};
    }
    const Bytes bytes = *Encoding::WriteServiceStart(start);
    ends.process =
      *m_port.StartProcess({.program = "Broker", .channels = given, .startupBytes = bytes, .grants = {.receivesChannels = true}});
  }

  [[nodiscard]] Platform::NextTurn EndTurn() noexcept
  {
    for (std::size_t place = 0; place < m_ends.size(); ++place)
    {
      Installation& installation = *m_state.installations[place];
      if (installation.isRestartAsked && installation.exitStatus)
      {
        installation.isRestartAsked = false;
        installation.exitStatus.reset();
        for (auto& made : m_ends[place].made)
        {
          made.clear();
        }
        m_ends[place].isStopMade = false;
        StartBroker(place);
      }
      ReplaceGate(place);
      TakeEvents(place);
      MakeCalls(place);
    }
    TurnStranger();
    for (const Travelling& datagram : std::exchange(m_onTheWay, {}))
    {
      Deliver(datagram);
    }
    AnswerPlaces();
    std::uint64_t next = m_port.MonotonicNanoseconds() + (m_state.isQuiet ? QUIET_POLL_NANOSECONDS : POLL_NANOSECONDS);
    for (Ends& ends : m_ends)
    {
      for (const auto& link : ends.links)
      {
        link->SendWaiting();
        next = std::min(next, link->Calls().NextDeadlineNanoseconds());
      }
    }
    return {.deadlineNanoseconds = m_onTheWay.empty() ? next : 0};
  }

  // ── The launcher, the store and the runtime ──

  void ReplaceGate(std::size_t _place) noexcept
  {
    Installation& installation = *m_state.installations[_place];
    Ends& ends = m_ends[_place];
    if (const auto label = std::exchange(installation.strayLabel, std::nullopt); label)
    {
      const auto pair = m_port.CreateChannelPair();
      static_cast<void>(m_port.HandChannel(pair->second, ends.process, *label).has_value());
      ends.stray = pair->first;
    }
    const auto change = std::exchange(installation.gateChange, Installation::GateChange::None);
    if (change == Installation::GateChange::None)
    {
      return;
    }
    if (change == Installation::GateChange::OldFirst)
    {
      ends.links[GATE]->Close();
    }
    const auto pair = m_port.CreateChannelPair();
    static_cast<void>(m_port.HandChannel(pair->second, ends.process, Encoding::LabelOf(Encoding::InstallationProcess::Gate)).has_value());
    ends.links[GATE] = std::make_unique<Ipc::ChannelLink>(m_port, pair->first, WINDOW);
    ends.made[GATE].clear();
  }

  void TakeEvents(std::size_t _place) noexcept
  {
    for (std::size_t neighbor = 0; neighbor < NEIGHBOR_COUNT; ++neighbor)
    {
      Ipc::Connection& calls = m_ends[_place].links[neighbor]->Calls();
      while (const auto event = calls.NextEvent())
      {
        if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
        {
          const Installation& installation = *m_state.installations[_place];
          const bool isSlow = neighbor == STORE && (installation.store.isSlowToServe || installation.store.isSlowToCommit);
          if (const auto request = Encoding::ReadBrokerToStore(isSlow ? arrived->record : Bytes{});
              request && ((installation.store.isSlowToServe && std::holds_alternative<Encoding::ServeSync>(*request)) ||
                          (installation.store.isSlowToCommit && std::holds_alternative<Encoding::CommitEntries>(*request))))
          {
            m_ends[_place].slow.push_back(*arrived);
            continue;
          }
          auto answer = Serve(_place, neighbor, arrived->record);
          m_state.isBroken = m_state.isBroken || !answer;
          static_cast<void>(calls.Answer(arrived->call, std::move(answer).value_or(Bytes{})).has_value());
        }
        else if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&*event))
        {
          m_ends[_place].made[neighbor].extract(answered->call).mapped()(*event);
        }
        else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
        {
          m_ends[_place].made[neighbor].extract(ended->call).mapped()(*event);
        }
      }
    }
  }

  [[nodiscard]] std::expected<Bytes, Encoding::EncodingFault> Serve(std::size_t _place, std::size_t _neighbor, const Bytes& _record)
  {
    Installation& installation = *m_state.installations[_place];
    if (_neighbor == STORE)
    {
      const auto request = Encoding::ReadBrokerToStore(_record);
      return request ? Encoding::WriteBrokerToStoreAnswer(installation.store.Serve(*request)) : std::unexpected(request.error());
    }
    if (_neighbor == RUNTIME)
    {
      const auto request = Encoding::ReadBrokerToRuntime(_record);
      if (!request)
      {
        return std::unexpected(request.error());
      }
      if (const auto* view = std::get_if<Encoding::ViewChanged>(&*request))
      {
        installation.viewsTold.push_back(view->view);
        return Encoding::WriteBrokerToRuntimeAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::ViewTaken{}});
      }
      if (const auto* check = std::get_if<Encoding::CheckResult>(&*request))
      {
        installation.checked.push_back(*check);
        return Encoding::WriteBrokerToRuntimeAnswer(installation.check(*check));
      }
      installation.served.push_back(*std::get_if<Encoding::ServeCall>(&*request));
      m_state.onLeft();
      return Encoding::WriteBrokerToRuntimeAnswer(installation.serve(installation.served.back()));
    }
    if (_neighbor == GATE)
    {
      const auto request = Encoding::ReadBrokerToGate(_record);
      if (!request)
      {
        return std::unexpected(request.error());
      }
      if (!std::holds_alternative<Encoding::SendDatagrams>(*request))
      {
        if (const auto* wait = std::get_if<Encoding::WaitAtPlace>(&*request))
        {
          installation.waitsAt = wait->place;
        }
        else if (const auto* ask = std::get_if<Encoding::AskForPlace>(&*request))
        {
          installation.asksFor = ask->place;
          installation.placeAnswers.clear();
        }
        else
        {
          installation.waitsAt.reset();
          installation.asksFor.reset();
        }
        return Encoding::WriteBrokerToGateAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::PlacesNoted{}});
      }
      const auto& send = *std::get_if<Encoding::SendDatagrams>(&*request);
      m_state.onSent(send.address, send.datagrams.size());
      const std::size_t to = std::size_t{send.address.ipv6[15]} - 1;
      // Nobody is at an address beyond the machine that the test plays, and what goes there is lost.
      for (const Bytes& datagram :
           to <= m_ends.size() && send.address.portNumber == AddressAt(to).portNumber ? send.datagrams : std::vector<Bytes>{})
      {
        m_onTheWay.push_back({.from = _place, .to = to, .bytes = datagram});
      }
      return Encoding::WriteBrokerToGateAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::DatagramsSent{}});
    }
    // All that a broker asks of the launcher is a process that asks a security key.
    const auto call = Encoding::ReadLauncherCall(_record);
    const auto* const ask = call ? std::get_if<Encoding::AskSecurityKeyProcess>(&*call) : nullptr;
    if (ask == nullptr)
    {
      return std::unexpected(Encoding::EncodingFault::UnknownNumber);
    }
    if (!installation.securityKey)
    {
      return Encoding::WriteLauncherAnswer(Encoding::LauncherAnswer::NoScreen);
    }
    if (installation.securityKeyLimit)
    {
      if (installation.openAskCount != 0)
      {
        return Encoding::WriteLauncherAnswer(Encoding::LauncherAnswer::TooMany);
      }
      if (!installation.securityKeyLimit->MayStart(m_port.MonotonicNanoseconds()))
      {
        return Encoding::WriteLauncherAnswer(Encoding::LauncherAnswer::TooSoon);
      }
      installation.securityKeyLimit->OnStarted(m_port.MonotonicNanoseconds());
      installation.isKeyAnswered = false;
    }
    const auto pair = m_port.CreateChannelPair();
    static_cast<void>(m_port.HandChannel(pair->second, m_ends[_place].process, ask->question).has_value());
    m_ends[_place].asking.push_back(pair->first);
    ++installation.openAskCount;
    return Encoding::WriteLauncherAnswer(Encoding::LauncherAnswer::Done);
  }

  /// Plays the process that asks a security key: the ask comes, the answer goes, and a closed channel ends it.
  void TakeAsk(std::size_t _place, const Platform::Event& _event) noexcept
  {
    Installation& installation = *m_state.installations[_place];
    std::vector<Platform::ChannelId>& asking = m_ends[_place].asking;
    if (const auto* message = std::get_if<Platform::MessageArrived>(&_event);
        message != nullptr && std::ranges::contains(asking, message->channel) && !installation.isNobodyTouching)
    {
      const Bytes said = installation.securityKey(message->bytes);
      const auto answer = Encoding::ReadSecurityKeyAnswer(said);
      installation.isKeyAnswered = answer && answer->outcome == Encoding::SecurityKeyOutcome::Answered;
      static_cast<void>(m_port.Send(message->channel, said).has_value());
    }
    if (const auto* closed = std::get_if<Platform::ChannelClosed>(&_event); closed != nullptr)
    {
      const std::size_t endedCount = std::erase(asking, closed->channel);
      installation.openAskCount -= endedCount;
      if (endedCount != 0 && installation.securityKeyLimit)
      {
        installation.securityKeyLimit->OnEnded(installation.isKeyAnswered, m_port.MonotonicNanoseconds());
      }
    }
  }

  void MakeCalls(std::size_t _place) noexcept
  {
    Installation& installation = *m_state.installations[_place];
    for (const Ipc::CallArrived& late : installation.store.isSlowToServe || installation.store.isSlowToCommit
                                          ? std::vector<Ipc::CallArrived>{}
                                          : std::exchange(m_ends[_place].slow, {}))
    {
      static_cast<void>(m_ends[_place].links[STORE]->Calls().Answer(late.call, *Serve(_place, STORE, late.record)).has_value());
    }
    for (RuntimeAsked& asked : installation.runtimeAsked)
    {
      Make(_place, RUNTIME, asked, &Encoding::WriteRuntimeToBroker, &Encoding::ReadRuntimeToBrokerAnswer);
    }
    for (StoreAsked& asked : installation.storeAsked)
    {
      Make(_place, STORE, asked, &Encoding::WriteStoreToBroker, &Encoding::ReadStoreToBrokerAnswer);
    }
    if (installation.isStopAsked && !m_ends[_place].isStopMade)
    {
      // Its answer may be lost with the process that gave it, so what counts is how the broker ends.
      m_ends[_place].isStopMade =
        CallBroker(_place, LAUNCHER, *Encoding::WriteServiceCall(Encoding::StopService{}), 0, [](const Ipc::CallEvent&) {});
    }
  }

  template <class Request, class Answer, class Write, class Read>
  void Make(std::size_t _place, std::size_t _neighbor, Asked<Request, Answer>& _asked, Write _write, Read _read) noexcept
  {
    if (_asked.isMade)
    {
      return;
    }
    _asked.isMade = CallBroker(_place, _neighbor, *_write(_asked.request), _asked.timeLeftNanoseconds,
                               [this, &_asked, _read](const Ipc::CallEvent& _end)
                               {
                                 if (const auto* ended = std::get_if<Ipc::CallEnded>(&_end))
                                 {
                                   _asked.end = ended->end;
                                   return;
                                 }
                                 auto answer = _read(std::get<Ipc::AnswerArrived>(_end).record);
                                 m_state.isBroken = m_state.isBroken || !answer || !Encoding::AnswersRequest(*answer, _asked.request);
                                 _asked.end = std::move(answer).value_or(Answer{});
                               });
  }

  /// False when the broker has no room for it yet, or has not said how much it has.
  bool CallBroker(std::size_t _place, std::size_t _neighbor, const Bytes& _record, std::uint64_t _timeLeft, OnAnswer _onAnswer) noexcept
  {
    const std::uint64_t deadline = _timeLeft == 0 ? Ipc::NO_DEADLINE : m_port.MonotonicNanoseconds() + _timeLeft;
    const bool isService = _neighbor == STORE || _neighbor == RUNTIME;
    const auto call = m_ends[_place].links[_neighbor]->Calls().Call(_record, isService ? ANSWER_BYTES_MAX : 256, deadline);
    if (call)
    {
      m_ends[_place].made[_neighbor][*call] = std::move(_onAnswer);
    }
    return call.has_value();
  }

  // ── The network gates and the network ──

  /// The machine that the test plays, with no session yet.
  void MakeStranger() noexcept
  {
    if (!m_state.stranger)
    {
      return;
    }
    Stranger& stranger = *m_state.stranger;
    stranger.isAnotherMachine = false;
    m_requests.clear();
    m_endpoint.reset();
    Session::PeerName self{.kind = Session::PeerKind::Device, .name = m_state.household.devices[stranger.device].name};
    if (stranger.machineKey)
    {
      m_identity.emplace(*stranger.machineKey);
      self = {.kind = Session::PeerKind::Machine, .name = stranger.machineKey->Name()};
    }
    else
    {
      m_identity.emplace(m_state.household, stranger.device, stranger.isLocked);
    }
    m_endpoint = std::make_unique<Session::Endpoint>(self, *m_identity, m_randomness);
    SetStrangersPeers();
  }

  void SetStrangersPeers() noexcept
  {
    if (!m_state.stranger)
    {
      return;
    }
    std::vector<Session::PeerName> peers = m_state.stranger->alsoPeers;
    m_peerCount = peers.size();
    for (const Household::Device& device : m_state.household.devices)
    {
      peers.push_back({.kind = Session::PeerKind::Device, .name = device.name});
    }
    m_endpoint->SetPeers(peers);
  }

  void TurnStranger() noexcept
  {
    if (!m_endpoint || !m_state.stranger)
    {
      return;
    }
    if (m_state.stranger->isAnotherMachine)
    {
      MakeStranger();
    }
    Stranger& stranger = *m_state.stranger;
    const std::uint64_t now = m_port.MonotonicNanoseconds();
    if (m_peerCount != stranger.alsoPeers.size())
    {
      SetStrangersPeers(); // the test has learnt of another one
    }
    for (Stranger::Request& request : stranger.requests)
    {
      if (!request.isMade)
      {
        const Session::PeerName device = request.peer.value_or(Session::PeerName{
          .kind = Session::PeerKind::Device, .name = m_state.household.devices[m_state.installations[request.to]->device].name});
        const auto id = request.isReach ? m_endpoint->Reach(device, AddressOf(request.to), now + 30 * SECOND, now)
                                        : m_endpoint->Ask(device, AddressOf(request.to), Bytes(request.bytes), now + 30 * SECOND, now);
        request.isMade = true;
        m_requests[*id] = &request;
      }
    }
    m_endpoint->Advance(now);
    for (Session::SessionEvent& event : m_endpoint->TakeEvents())
    {
      if (auto* ended = std::get_if<Session::RequestEnded>(&event))
      {
        m_requests.at(ended->id)->end = std::move(*ended);
      }
      else if (const auto* reached = std::get_if<Session::ReachEnded>(&event))
      {
        m_requests.at(reached->id)->isReached = reached->isReached;
      }
      else if (const auto* arrived = std::get_if<Session::RequestArrived>(&event))
      {
        stranger.arrived.push_back(*arrived);
        m_state.onLeft();
        if (auto answer = stranger.answer(*arrived))
        {
          static_cast<void>(m_endpoint->Answer(arrived->exchange, std::move(*answer), now + 30 * SECOND));
        }
      }
    }
    m_endpoint->Advance(now);
    for (Session::OutgoingDatagram& datagram : m_endpoint->TakeDatagrams())
    {
      m_onTheWay.push_back({.from = m_ends.size(), .to = std::size_t{datagram.address.ipv6[15]} - 1, .bytes = std::move(datagram.bytes)});
    }
  }

  /// What the gates do about places (GateCore/Places.h): a gate that asks tells its broker once of each address on its
  /// local network that waits at that place, of a few at most. The real gate asks again every second, so who began does
  /// not matter here either.
  void AnswerPlaces() noexcept
  {
    for (std::size_t place = 0; place < m_ends.size(); ++place)
    {
      Installation& asking = *m_state.installations[place];
      if (!asking.asksFor || asking.isUnplugged)
      {
        continue;
      }
      std::vector<Encoding::PeerAddress> answering;
      for (std::size_t other = 0; other < m_ends.size(); ++other)
      {
        const Installation& waiting = *m_state.installations[other];
        if (other != place && waiting.waitsAt == asking.asksFor && !waiting.isUnplugged && waiting.localNetwork == asking.localNetwork)
        {
          answering.push_back(AddressOf(other));
        }
      }
      answering.insert(answering.end(), m_state.alsoAtEveryPlace.begin(), m_state.alsoAtEveryPlace.end());
      for (const Encoding::PeerAddress& address : answering)
      {
        if (asking.placeAnswers.size() < Encoding::GATE_PLACE_ANSWERS_MAX &&
            std::ranges::find(asking.placeAnswers, address) == asking.placeAnswers.end())
        {
          asking.placeAnswers.push_back(address);
          const Encoding::PlaceAnswered answered{.place = *asking.asksFor, .address = address};
          static_cast<void>(CallBroker(place, GATE, *Encoding::WriteGateToBroker(answered), 0, [](const Ipc::CallEvent&) {}));
        }
      }
    }
  }

  /// What the gate at the other end does: it answers a knock with a cookie, checks the cookie of a hello, and passes a
  /// handshake message on when all its pieces are there.
  void Deliver(Travelling _datagram) noexcept
  {
    const std::optional<std::size_t> standsAt = m_state.stranger ? m_state.stranger->standsAt : std::nullopt;
    if (standsAt && _datagram.to == *standsAt)
    {
      _datagram.to = m_ends.size();
    }
    const auto isUnplugged = [this](std::size_t _place) { return _place < m_ends.size() && m_state.installations[_place]->isUnplugged; };
    const auto read = Encoding::ReadDatagram(_datagram.bytes);
    if (!read || isUnplugged(_datagram.from) || isUnplugged(_datagram.to))
    {
      m_state.isBroken = m_state.isBroken || !read;
      return;
    }
    Encoding::Cookie cookie{};
    cookie.fill(0xC0);
    if (const auto* knock = std::get_if<Encoding::KnockDatagram>(&*read))
    {
      m_onTheWay.push_back({.from = _datagram.to,
                            .to = _datagram.from,
                            .bytes = *Encoding::WriteDatagram(Encoding::CookieDatagram{.starterId = knock->starterId, .cookie = cookie})});
    }
    else if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&*read))
    {
      m_state.isBroken = m_state.isBroken || hello->cookie != cookie;
      Collect(_datagram, hello->starterId, hello->place, read->index());
    }
    else if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&*read))
    {
      Collect(_datagram, reply->answererId, reply->place, read->index());
    }
    else if (const auto* finish = std::get_if<Encoding::FinishDatagram>(&*read))
    {
      Collect(_datagram, finish->answererId, finish->place, read->index());
    }
    else
    {
      PassOn(_datagram, {_datagram.bytes});
    }
  }

  void Collect(const Travelling& _datagram, Encoding::ConnectionId _id, Encoding::PiecePlace _place, std::size_t _kind) noexcept
  {
    const std::tuple key{_datagram.from, _datagram.to, _id, _kind};
    auto& pieces = m_pieces[key];
    pieces[_place.index] = _datagram.bytes;
    if (pieces.size() < _place.count)
    {
      return;
    }
    std::vector<Bytes> message;
    for (const auto& [index, bytes] : pieces)
    {
      message.push_back(bytes);
    }
    m_pieces.erase(key);
    PassOn(_datagram, std::move(message));
  }

  void PassOn(const Travelling& _datagram, std::vector<Bytes>&& _message) noexcept
  {
    if (_datagram.to >= m_ends.size())
    {
      m_endpoint->Receive(AddressOf(_datagram.from), _message, m_port.MonotonicNanoseconds());
      TurnStranger();
      return;
    }
    const std::optional<std::size_t> standsAt = m_state.stranger ? m_state.stranger->standsAt : std::nullopt;
    const Encoding::MessageArrived arrived{
      .address = AddressOf(_datagram.from == m_ends.size() ? standsAt.value_or(_datagram.from) : _datagram.from),
      .datagrams = std::move(_message)};
    static_cast<void>(CallBroker(_datagram.to, GATE, *Encoding::WriteGateToBroker(arrived), 0, [](const Ipc::CallEvent&) {}));
  }

  Platform::Port& m_port;
  Surroundings& m_state;
  BrokerCore::PortRandomness m_randomness;
  std::vector<Ends> m_ends;
  std::vector<Travelling> m_onTheWay;
  std::map<std::tuple<std::size_t, std::size_t, Encoding::ConnectionId, std::size_t>, std::map<std::uint32_t, Bytes>> m_pieces;
  std::optional<HouseholdIdentity> m_identity;
  std::unique_ptr<Session::Endpoint> m_endpoint;
  std::size_t m_peerCount = 0;
  std::map<Session::RequestId, Stranger::Request*> m_requests;
};

} // namespace Neuron::BrokerCoreTests
