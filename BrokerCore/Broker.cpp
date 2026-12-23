// BrokerCore/Broker.cpp
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/KeyRenewal.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/TaskRequests.h"

#include <algorithm>
#include <string>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::InstallationProcess;

constexpr Ipc::Window LAUNCHER_WINDOW{.callCountMax = 4, .callBytesMax = 4096, .answerBytesMax = 4096};
constexpr Ipc::Window SERVICE_WINDOW{
  .callCountMax = 256, .callBytesMax = std::uint64_t{48} << 20u, .answerBytesMax = Ipc::WINDOW_BYTES_MAX};
/// The gate shares what it is given among everyone who sends it something, so this is no less than it counts on (ADR-051).
constexpr Ipc::Window GATE_WINDOW{.callCountMax = Encoding::GATE_MESSAGES_WAITING_MAX,
                                  .callBytesMax = Encoding::GATE_MESSAGE_BYTES_WAITING_MAX,
                                  .answerBytesMax = std::uint64_t{1} << 20u};

/// How often the clock is looked at when nothing happens, for the time floor and for a wall clock that was moved.
constexpr std::uint64_t MAINTENANCE_NANOSECONDS = 600 * NANOSECONDS_PER_SECOND;

} // namespace

Broker::Service::Service(Platform::Port& _port, Neighbor& _store, Neighbor& _runtime, Neighbor& _gate,
                         std::unique_ptr<LocalIdentity>&& _identity, const std::optional<Encoding::PeerAddress>& _peerAddress) noexcept
  : identity(std::move(_identity)),
    committer(_store, *identity->signer, identity->chains),
    checks(_store, identity->creations, identity->orders),
    sessions(_port, _gate, *identity, _peerAddress, [this](Session::RequestArrived&& _request) { OnRequest(std::move(_request)); }),
    watch(_port, sessions),
    view(_runtime),
    parts{.port = _port,
          .store = _store,
          .runtime = _runtime,
          .identity = *identity,
          .committer = committer,
          .checks = checks,
          .sessions = sessions,
          .watch = watch,
          .view = view,
          .epochs = nullptr},
    epochs(parts),
    runtimeQuestions(parts),
    versions(parts),
    newObjects(parts),
    receiving(parts),
    sending(parts, receiving),
    storeQuestions(parts),
    door(parts),
    tasks(parts)
{
  parts.epochs = &epochs;
  // What the log was judged to leave out when it was read: a drop that a crash kept from the store.
  DropSpentKeyEvents(parts);
  const std::vector<Crypto::Hash256> peers = identity->PeerDevices();
  sessions.SetPeers(peers);
  for (const Crypto::Hash256& peer : peers)
  {
    watch.Look(peer);
  }
  door.SetTasksDesk(
    [this](std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OwnerDoor::OnAnswer&& _onAnswer)
    {
      tasks.Serve(_body, _deadlineNanoseconds,
                  [onAnswer = std::move(_onAnswer)](TaskDecisions::Answered&& _answered)
                  {
                    Encoding::OwnerAnswer answer{.outcome = _answered.outcome, .detail = _answered.detail, .body = {}};
                    if (_answered.results)
                    {
                      if (auto body = Encoding::WriteTaskAnswer(*_answered.results))
                      {
                        answer.body = std::move(*body);
                      }
                    }
                    onAnswer(std::move(answer));
                  });
    });
  RenewWorkingKeyIfLifted(parts);
  door.ReadInbox();
}

void Broker::Service::OnRequest(Session::RequestArrived&& _request) noexcept
{
  // The answer is sent for as long as the connection lasts. When the asker's own deadline passes, it stops waiting.
  const auto answer = [this, exchange = _request.exchange](const Encoding::PeerAnswer& _answer)
  {
    if (auto record = Encoding::WritePeerAnswer(_answer))
    {
      sessions.Answer(exchange, std::move(*record), parts.port.MonotonicNanoseconds() + 60 * NANOSECONDS_PER_SECOND);
    }
  };
  auto request = Encoding::ReadPeerRequest(_request.request);
  if (!request)
  {
    return; // from another version, or from nobody that this broker speaks with. The asker times out
  }
  if (auto* call = std::get_if<Encoding::PeerCall>(&*request))
  {
    receiving.Receive(_request.device, std::move(*call), [answer](Encoding::PeerCallAnswer&& _answer) { answer(std::move(_answer)); });
  }
  else if (auto* sync = std::get_if<Encoding::PeerSync>(&*request))
  {
    storeQuestions.Receive(_request.device, std::move(*sync), [answer](Encoding::PeerSyncAnswer&& _answer) { answer(std::move(_answer)); });
  }
  else if (const auto* key = std::get_if<Encoding::PeerKeyAsk>(&*request))
  {
    epochs.Receive(_request.device, *key, [answer](Encoding::PeerKeyAnswer&& _answer) { answer(std::move(_answer)); });
  }
}

Broker::Broker(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

Broker::~Broker() = default;

void Broker::Say(std::string_view _line) noexcept
{
  // A console that takes nothing loses the line, and the broker goes on.
  static_cast<void>(m_port.WriteLine(_line).has_value());
}

Platform::NextTurn Broker::Start() noexcept
{
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  const auto channels = m_port.StartupChannels();
  if (!start || start->service != InstallationProcess::Broker || start->channels.size() != channels.size())
  {
    return {.exitStatus = EXIT_NOT_STARTED};
  }
  for (std::size_t index = 0; index < channels.size(); ++index)
  {
    switch (start->channels[index])
    {
    case InstallationProcess::Launcher:
      m_launcher = std::make_unique<Neighbor>(m_port, channels[index], LAUNCHER_WINDOW);
      break;
    case InstallationProcess::Gate:
      m_gate = std::make_unique<Neighbor>(m_port, channels[index], GATE_WINDOW);
      break;
    case InstallationProcess::ObjectStore:
      m_store = std::make_unique<Neighbor>(m_port, channels[index], SERVICE_WINDOW);
      break;
    case InstallationProcess::RuntimeService:
      m_runtime = std::make_unique<Neighbor>(m_port, channels[index], SERVICE_WINDOW);
      break;
    case InstallationProcess::Broker:
    case InstallationProcess::Placement:
    case InstallationProcess::Screen:
      break; // nobody the broker speaks with
    }
  }
  if (!m_launcher || !m_gate || !m_store || !m_runtime)
  {
    return {.exitStatus = EXIT_NOT_STARTED};
  }
  if (start->peerAddress)
  {
    m_peerAddress = Encoding::PeerAddress{.ipv6 = start->peerAddress->ipv6, .portNumber = start->peerAddress->portNumber};
  }
  m_reader = std::make_unique<IdentityReader>(m_port, *m_store, [this](std::unique_ptr<LocalIdentity>&& _identity, std::string_view _reason)
                                              { OnIdentityRead(std::move(_identity), _reason); });
  m_reader->Start();
  return EndTurn();
}

Platform::NextTurn Broker::OnEvent(const Platform::Event& _event) noexcept
{
  if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&_event))
  {
    TakeChannel(*handed);
  }
  for (Neighbor* neighbor : {m_launcher.get(), m_gate.get(), m_store.get(), m_runtime.get()})
  {
    neighbor->Handle(_event);
  }
  return EndTurn();
}

void Broker::TakeChannel(const Platform::ChannelHandedIn& _handed) noexcept
{
  // The gate is the one neighbor that is replaced while the broker runs (ADR-057). Only the launcher can hand a channel
  // over, and any other than that would be a mistake of its own.
  if (_handed.label != Encoding::LabelOf(InstallationProcess::Gate))
  {
    m_port.CloseChannel(_handed.channel);
    return;
  }
  // The sessions with other devices stay. They end here and not in the gate, which passes on the datagrams of a
  // connection it doesn't know (ADR-051). A handshake under way is begun again by the session itself.
  m_gate->Replace(_handed.channel);
}

void Broker::OnIdentityRead(std::unique_ptr<LocalIdentity>&& _identity, std::string_view _reason) noexcept
{
  if (_identity == nullptr)
  {
    // A store that is gone ends the installation by itself, and says so itself.
    if (!m_store->IsClosed())
    {
      Say("The identity broker can't start: " + std::string(_reason) + ".");
      m_exitStatus = EXIT_NOT_STARTED;
    }
    return;
  }
  m_service = std::make_unique<Service>(m_port, *m_store, *m_runtime, *m_gate, std::move(_identity), m_peerAddress);
  Say("The identity broker is ready. This is a first-stage build: its keys are fixture keys that lie open in the store,");
  Say("and no independent expert has reviewed how objects and sessions are encrypted. Don't use it for real data.");
}

Platform::NextTurn Broker::EndTurn() noexcept
{
  TakeCalls();
  if (m_service)
  {
    if (m_service->sessions.NextWakeNanoseconds() <= m_port.MonotonicNanoseconds())
    {
      m_service->sessions.Turn();
    }
    m_service->watch.Turn();
    Maintain();
    m_service->tasks.Turn();
    m_service->committer.Turn();
    m_service->view.Turn();
    if (m_service->committer.IsLost() && !m_store->IsClosed())
    {
      Say("The identity broker stops: it does not know what became of its last commit, and starts again from the store.");
      m_exitStatus = EXIT_LOST;
    }
    else if (m_service->parts.hasNewKey && !m_store->IsClosed())
    {
      Say("The identity broker stops: a suspension of this device was lifted, and it starts again under a new working key.");
      m_exitStatus = EXIT_RENEWED;
    }
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  for (Neighbor* neighbor : {m_launcher.get(), m_gate.get(), m_store.get(), m_runtime.get()})
  {
    neighbor->Send(now);
  }
  if (m_launcher->IsClosed())
  {
    m_exitStatus = m_exitStatus.value_or(EXIT_STOPPED); // whoever started it is gone
  }
  if (m_exitStatus)
  {
    return {.exitStatus = m_exitStatus};
  }
  return {.deadlineNanoseconds = NextWakeNanoseconds()};
}

void Broker::TakeCalls() noexcept
{
  while (auto call = m_launcher->NextCall())
  {
    TakeLauncherCall(*call);
  }
  // The store's answers first: a commit that is durable goes ahead of new work.
  while (auto call = m_store->NextCall())
  {
    m_held.emplace_back(m_store.get(), std::move(*call));
  }
  while (auto call = m_gate->NextCall())
  {
    TakeGateCall(*call);
  }
  while (auto call = m_runtime->NextCall())
  {
    m_held.emplace_back(m_runtime.get(), std::move(*call));
  }
  // What each may hold here at once is bounded by its window.
  while (m_service && !m_held.empty())
  {
    auto [neighbor, call] = std::move(m_held.front());
    m_held.pop_front();
    if (call.deadlineNanoseconds <= m_port.MonotonicNanoseconds())
    {
      neighbor->Refuse(call.call);
    }
    else if (neighbor == m_store.get())
    {
      TakeStoreCall(std::move(call));
    }
    else
    {
      TakeRuntimeCall(std::move(call));
    }
  }
}

void Broker::TakeLauncherCall(const Ipc::CallArrived& _call) noexcept
{
  const auto call = Encoding::ReadServiceCall(_call.record);
  if (!call || !std::holds_alternative<Encoding::StopService>(*call))
  {
    m_launcher->Refuse(_call.call);
    return;
  }
  // Nothing has to be finished: what is durable is with the store, and what was not answered can't have been believed.
  static_cast<void>(m_launcher->Answer(_call.call, {}));
  m_exitStatus = m_exitStatus.value_or(EXIT_STOPPED);
}

void Broker::TakeGateCall(const Ipc::CallArrived& _call) noexcept
{
  // It is answered at once and whatever it holds, so the gate learns nothing from it but that there is room.
  const auto message = Encoding::ReadGateToBroker(_call.record);
  const auto* arrived = message ? std::get_if<Encoding::MessageArrived>(&*message) : nullptr;
  if (arrived != nullptr && m_service)
  {
    m_service->sessions.Receive(*arrived);
  }
  auto answer = Encoding::WriteGateToBrokerAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::MessageTaken{}});
  if (!answer || !m_gate->Answer(_call.call, std::move(*answer)))
  {
    m_gate->Refuse(_call.call);
  }
}

void Broker::TakeRuntimeCall(Ipc::CallArrived&& _call) noexcept
{
  auto request = Encoding::ReadRuntimeToBroker(_call.record);
  if (!request)
  {
    Answer(
      *m_runtime, _call.call,
      Encoding::RuntimeToBrokerAnswer{.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue), .results = {}});
    return;
  }
  Service& service = *m_service;
  if (auto* sending = std::get_if<Encoding::SendCall>(&*request))
  {
    service.sending.Serve(_call.call, std::move(*sending), _call.deadlineNanoseconds);
  }
  else if (auto* version = std::get_if<Encoding::CommitVersion>(&*request))
  {
    service.versions.Serve(_call.call, std::move(*version), _call.deadlineNanoseconds);
  }
  else if (const auto* hosts = std::get_if<Encoding::FindHosts>(&*request))
  {
    service.runtimeQuestions.Serve(_call.call, *hosts);
  }
  else if (const auto* held = std::get_if<Encoding::FindCapabilities>(&*request))
  {
    service.runtimeQuestions.Serve(_call.call, *held);
  }
  else if (const auto* checked = std::get_if<Encoding::CheckCapability>(&*request))
  {
    service.runtimeQuestions.Serve(_call.call, *checked);
  }
  else if (auto* changes = std::get_if<Encoding::JudgeChanges>(&*request))
  {
    service.runtimeQuestions.Serve(_call.call, std::move(*changes));
  }
  else if (const auto* awaited = std::get_if<Encoding::AwaitDevice>(&*request))
  {
    service.runtimeQuestions.Serve(_call.call, *awaited, _call.deadlineNanoseconds);
  }
  else if (const auto* epoch = std::get_if<Encoding::FindEpoch>(&*request))
  {
    service.epochs.Serve(_call.call, *epoch, _call.deadlineNanoseconds);
  }
  else if (const auto* keeping = std::get_if<Encoding::FindKeepingKey>(&*request))
  {
    service.epochs.Serve(_call.call, *keeping);
  }
  else if (const auto* asked = std::get_if<Encoding::OwnerAsks>(&*request))
  {
    service.door.Serve(_call.call, *asked, _call.deadlineNanoseconds);
  }
  else if (auto* creation = std::get_if<Encoding::CommitCreation>(&*request))
  {
    service.newObjects.Serve(_call.call, std::move(*creation), _call.deadlineNanoseconds);
  }
}

void Broker::TakeStoreCall(Ipc::CallArrived&& _call) noexcept
{
  auto request = Encoding::ReadStoreToBroker(_call.record);
  if (!request)
  {
    Answer(*m_store, _call.call,
           Encoding::StoreToBrokerAnswer{.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue), .results = {}});
    return;
  }
  StoreQuestions& questions = m_service->storeQuestions;
  if (const auto* events = std::get_if<Encoding::TakeKeyEvents>(&*request))
  {
    questions.Serve(_call.call, *events);
  }
  else if (const auto* credentials = std::get_if<Encoding::TakeCredentials>(&*request))
  {
    questions.Serve(_call.call, *credentials);
  }
  else if (const auto* chain = std::get_if<Encoding::TakeChain>(&*request))
  {
    questions.Serve(_call.call, *chain);
  }
  else if (auto* sync = std::get_if<Encoding::CarrySync>(&*request))
  {
    questions.Serve(_call.call, std::move(*sync), _call.deadlineNanoseconds);
  }
  else if (const auto* scope = std::get_if<Encoding::ReadSyncScope>(&*request))
  {
    questions.Serve(_call.call, *scope);
  }
}

void Broker::Maintain() noexcept
{
  LocalIdentity& identity = *m_service->identity;
  if (m_expiryOfView == m_service->view.Number() && m_nextExpiryNanoseconds && identity.clock.HasPassed(*m_nextExpiryNanoseconds))
  {
    m_service->view.Bump();
  }
  if (m_expiryOfView != m_service->view.Number())
  {
    m_expiryOfView = m_service->view.Number();
    // Expiries count by whole seconds, so what runs out within this one has already.
    const std::uint64_t secondsNow = identity.clock.NowNanoseconds() / NANOSECONDS_PER_SECOND;
    m_nextExpiryNanoseconds = identity.credentials.NextExpiryNanoseconds((secondsNow + 1) * NANOSECONDS_PER_SECOND - 1);
  }
  KeepFloor();

  const std::uint64_t now = m_port.MonotonicNanoseconds();
  std::uint64_t delay = MAINTENANCE_NANOSECONDS;
  if (m_nextExpiryNanoseconds)
  {
    const std::uint64_t wall = identity.clock.NowNanoseconds();
    delay = std::min(delay, *m_nextExpiryNanoseconds > wall ? *m_nextExpiryNanoseconds - wall : 0);
  }
  m_nextMaintenanceNanoseconds = now + delay;
}

void Broker::KeepFloor() noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const auto floor = m_service->identity->clock.FloorToKeep();
  if (!floor || now < m_nextFloorNanoseconds)
  {
    return;
  }
  m_nextFloorNanoseconds = now + FLOOR_STEP_NANOSECONDS; // also where the store refuses it, which is then asked no faster
  m_service->committer.Commit(
    [floor](const Encoding::ChainPlace&)
    {
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeptValue{
        .owner = Encoding::KeptValueOwner::Broker,
        .value = {.name = Encoding::KEPT_TIME_FLOOR, .bytes = Encoding::WriteTimeFloor(*floor).value_or(std::vector<std::uint8_t>{})}});
      return std::optional(std::move(plan));
    },
    [this, floor](CommitEnd&& _end)
    {
      if (PCode::EffectOf(_end.outcome) == PCode::Effect::Done)
      {
        m_service->identity->clock.OnKept(*floor);
      }
    });
}

std::uint64_t Broker::NextWakeNanoseconds() noexcept
{
  std::uint64_t next = Platform::WAIT_FOREVER;
  for (Neighbor* neighbor : {m_launcher.get(), m_gate.get(), m_store.get(), m_runtime.get()})
  {
    next = std::min(next, neighbor->IsDue() ? 0 : neighbor->NextDeadlineNanoseconds());
  }
  if (m_service)
  {
    const bool isDue = m_service->committer.IsDue() || m_service->view.IsDue();
    next = std::min({next, isDue ? 0 : next, m_service->sessions.NextWakeNanoseconds(), m_service->watch.NextWakeNanoseconds(),
                     m_service->tasks.NextWakeNanoseconds(), m_nextMaintenanceNanoseconds});
  }
  return next;
}

} // namespace Neuron::BrokerCore
