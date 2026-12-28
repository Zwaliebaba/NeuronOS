// BrokerCore/Broker.cpp
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/KeyRenewal.h"
#include "BrokerCore/TakenMessages.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/Signature.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/DeviceAddresses.h"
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
/// How often at most the store is given where the devices are (ADR-140).
constexpr std::uint64_t ADDRESSES_STEP_NANOSECONDS = 60 * NANOSECONDS_PER_SECOND;

} // namespace

Broker::Service::Service(Platform::Port& _port, Neighbor& _store, Neighbor& _runtime, Neighbor& _gate,
                         std::unique_ptr<LocalIdentity>&& _identity, const std::optional<Encoding::PeerAddress>& _peerAddress,
                         const Encoding::DeviceAddresses& _addresses, Outside* _outside) noexcept
  : identity(std::move(_identity)),
    committer(_store, *identity->signer, identity->chains),
    checks(_store, identity->creations, identity->orders),
    sessions(_port, _gate, SessionSelf{.identity = identity.get(), .machine = nullptr, .clock = &identity->clock}, _peerAddress,
             [this](Session::RequestArrived&& _request) { OnRequest(std::move(_request)); }),
    outsideMachines(_port, sessions),
    watch(_port, sessions),
    view(_runtime),
    parts{.port = _port,
          .store = _store,
          .runtime = _runtime,
          .gate = &_gate,
          .identity = *identity,
          .committer = committer,
          .checks = checks,
          .sessions = sessions,
          .watch = watch,
          .view = view,
          .epochs = nullptr,
          .outside = _outside != nullptr ? _outside : &outsideMachines},
    epochs(parts),
    audit(parts),
    runtimeQuestions(parts),
    versions(parts),
    newObjects(parts),
    receiving(parts),
    sending(parts, receiving),
    storeQuestions(parts),
    versionJudging(parts),
    door(parts),
    pairing(parts),
    backup(parts),
    restoring(parts),
    recoveryKey(parts),
    introduction(parts, backup),
    lifts(parts,
          [this](Encoding::SignedRecord&& _event, LiftCarrier::OnDone&& _onDone)
          {
            // Through the door, which gives no authority: the event counts only if a root key signed it. A switch has a
            // request of its own there, for the person who made it. One that is handed over was made elsewhere. So was a
            // replacement: the rules decide between it and what is held here, as for one that sync brings (ADR-151).
            const auto read = Encoding::ReadKeyEvent(_event.record);
            if (read && (std::holds_alternative<Encoding::SwitchRootKeys>(read->body) ||
                         std::holds_alternative<Encoding::ReplaceRootKey>(read->body)))
            {
              door.TakeCarried(std::move(_event), std::move(_onDone));
              return;
            }
            auto body = Encoding::WriteIdentityRequest(Encoding::IdentityRequest{Encoding::AskSubmit{std::move(_event)}});
            auto request = body ? Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = std::move(*body)})
                                : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(body.error()));
            if (!request)
            {
              _onDone();
              return;
            }
            door.Ask(*request, Ipc::NO_DEADLINE, [onDone = std::move(_onDone)](Encoding::OwnerAnswer&&) { onDone(); });
          }),
    tasks(parts),
    outsideDesk(parts, outsideMachines)
{
  parts.epochs = &epochs;
  parts.audit = &audit;
  parts.restoring = &restoring;
  parts.recoveryKey = &recoveryKey;
  // First of all: a store that was started knows of no heir, and would show a removed device's last write as a head.
  // It does not know either which device it is on (ADR-117).
  StateHeirs(parts);
  door.SetPairingDesk(
    [this](std::span<const std::uint8_t> _body, std::uint64_t, OwnerDoor::OnAnswer&& _onAnswer)
    {
      // A device opens a pairing for a join or asks a storage node to store for it, never both at once (ADR-131).
      introduction.Turn();
      const auto request = Encoding::ReadPairingRequest(_body);
      if (request && std::holds_alternative<Encoding::AskOpenPairing>(*request) && introduction.IsUnderWay())
      {
        _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
        return;
      }
      pairing.Serve(_body, std::move(_onAnswer));
    });
  door.SetBackupDesk(
    [this](std::span<const std::uint8_t> _body, std::uint64_t, OwnerDoor::OnAnswer&& _onAnswer)
    {
      // How a recovery stands is asked of what carries it out, everything else of the backup.
      const auto request = Encoding::ReadBackupRequest(_body);
      if (request && Restoring::IsAskedHere(*request))
      {
        restoring.Serve(*request, std::move(_onAnswer));
        return;
      }
      if (request && RecoveryKey::IsAskedHere(*request))
      {
        recoveryKey.Serve(*request, std::move(_onAnswer));
        return;
      }
      if (request && DeviceIntroduction::IsAskedHere(*request))
      {
        pairing.Turn();
        if (std::holds_alternative<Encoding::AskIntroduceNode>(*request) && pairing.IsOpen())
        {
          _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
          return;
        }
        introduction.Serve(*request, std::move(_onAnswer));
        return;
      }
      backup.Serve(_body, std::move(_onAnswer));
    });
  // What the log was judged to leave out when it was read: a drop that a crash kept from the store.
  DropSpentKeyEvents(parts);
  const std::vector<Crypto::Hash256> peers = identity->PeerDevices();
  sessions.LoadAddresses(_addresses);
  sessions.KeepAddressesOf(identity->log.Members());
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
  door.SetOutsideDesk([this](std::span<const std::uint8_t> _body, std::uint64_t _deadlineNanoseconds, OwnerDoor::OnAnswer&& _onAnswer)
                      { outsideDesk.Serve(_body, _deadlineNanoseconds, std::move(_onAnswer)); });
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
  // A device that came back from a backup and only reads takes nothing from anybody (ADR-083).
  if (!request || parts.identity.isReadOnly || !IsTaken(Standing::Device, _request.peer.kind, *request))
  {
    // Not on the list of this kind of session, or from another version: the connection ends, and nothing is said.
    sessions.End(_request.exchange);
    return;
  }
  if (_request.peer.kind == Session::PeerKind::Pairing)
  {
    pairing.Receive(_request.peer.name, std::move(*request),
                    [this, answer, exchange = _request.exchange](std::optional<Encoding::PeerAnswer>&& _answer)
                    {
                      if (_answer)
                      {
                        answer(*_answer);
                      }
                      else
                      {
                        sessions.End(exchange);
                      }
                    });
    return;
  }
  if (auto* sent = std::get_if<Encoding::PeerKeyEvents>(&*request))
  {
    // It says nothing of what was taken: whoever holds a device that was suspended learns nothing from the answer.
    lifts.Receive(std::move(*sent), _request.peer.kind == Session::PeerKind::Switched,
                  [answer] { answer(Encoding::PeerKeyEventsTaken{}); });
    return;
  }
  // Only a device asks what follows, and the session has named it by the event that added it.
  const Crypto::Hash256& device = _request.peer.name;
  if (const auto* told = std::get_if<Encoding::PeerAddresses>(&*request))
  {
    // Hints, from a device that is accepted now. What they are worth is the book's to say (BrokerCore/AddressBook.h).
    sessions.HearAddresses(device, told->addresses);
    answer(Encoding::PeerAddressesTaken{});
    return;
  }
  if (auto* call = std::get_if<Encoding::PeerCall>(&*request))
  {
    receiving.Receive(device, std::move(*call), [answer](Encoding::PeerCallAnswer&& _answer) { answer(std::move(_answer)); });
  }
  else if (auto* sync = std::get_if<Encoding::PeerSync>(&*request))
  {
    storeQuestions.Receive(device, std::move(*sync), [answer](Encoding::PeerSyncAnswer&& _answer) { answer(std::move(_answer)); });
  }
  else if (const auto* key = std::get_if<Encoding::PeerKeyAsk>(&*request))
  {
    epochs.Receive(device, *key, [answer](Encoding::PeerKeyAnswer&& _answer) { answer(std::move(_answer)); });
  }
  else if (auto* locks = std::get_if<Encoding::PeerLocks>(&*request))
  {
    // The answer says only whether to tell them again, which the teller must know (finding 42).
    recoveryKey.Receive(device, std::move(*locks),
                        [answer](bool _isTaken)
                        {
                          if (_isTaken)
                          {
                            answer(Encoding::PeerLocksTaken{});
                          }
                          else
                          {
                            answer(Encoding::PeerLocksNotTaken{});
                          }
                        });
  }
}

Broker::Broker(Platform::Port& _port, Outside* _outside) noexcept
  : m_port(_port),
    m_outside(_outside)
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
  m_securityKeys = std::make_unique<SecurityKeyAsker>(m_port, *m_launcher);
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
  m_securityKeys->Handle(_event);
  return EndTurn();
}

void Broker::TakeChannel(const Platform::ChannelHandedIn& _handed) noexcept
{
  if (m_securityKeys->TakeChannel(_handed))
  {
    return;
  }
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
    if (m_reader->HasNoDeviceKeys())
    {
      StartWithoutIdentity();
    }
    else
    {
      FailToStart(_reason);
    }
    return;
  }
  m_service =
    std::make_unique<Service>(m_port, *m_store, *m_runtime, *m_gate, std::move(_identity), m_peerAddress, m_reader->Addresses(), m_outside);
  // Before anything is served: whether this device came back from a backup, and so only reads.
  m_service->restoring.Start(m_reader->TakeRecoveryNote());
  m_service->recoveryKey.Start();
  // What a device that came back still has no key of is counted at each start, so that the list outlives one (ADR-137).
  if (m_service->restoring.HasComeBack())
  {
    m_service->epochs.LookForEpochsLeft();
  }
  m_service->audit.Start(m_reader->Trail());
  std::vector<Encoding::KnownMachine> machines = m_reader->Machines().machines;
  for (Encoding::KnownMachine& node : m_service->restoring.Nodes())
  {
    if (std::ranges::none_of(machines, [&node](const Encoding::KnownMachine& _known) { return _known.keys == node.keys; }))
    {
      machines.push_back(std::move(node));
    }
  }
  m_service->sessions.SetQuiet(m_service->restoring.IsReading());
  m_service->sessions.SetMachines(machines);
  m_service->backup.Start(machines);
  // After the storage nodes: no machine is both.
  m_service->outsideDesk.Start(m_reader->Machines());
  OpenRootKeysDesk();
  Say("The identity broker is ready. This is a first-stage build: its keys are fixture keys that lie open in the store,");
  Say("and no independent expert has reviewed how objects and sessions are encrypted. Don't use it for real data.");
}

void Broker::OpenRootKeysDesk() noexcept
{
  SecurityKeyDesk::Host host;
  if (m_joining)
  {
    // The machine keeps nothing before it is a device, and knows the root keys as the storage nodes named them.
    host.rootKeys = [this]
    {
      std::vector<SecurityKeyDesk::RootKey> rootKeys;
      for (Encoding::KeyGroup& keys : m_joining->recovering.RootKeys())
      {
        rootKeys.push_back({.keys = std::move(keys), .isStanding = true});
      }
      return rootKeys;
    };
    host.isPrepared = [this](Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey, std::span<const std::uint8_t> _record)
    { return m_joining->recovering.IsPrepared(_kind, _rootKey, _record); };
  }
  else
  {
    host.rootKeys = [this]
    {
      const KeyLog& log = m_service->identity->log;
      std::vector<SecurityKeyDesk::RootKey> rootKeys;
      for (const auto& [name, keys] : log.KnownRootKeys())
      {
        rootKeys.push_back({.keys = keys, .isStanding = std::ranges::contains(log.Judged().rootKeys, name)});
      }
      return rootKeys;
    };
    host.isPrepared = [this](Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey, std::span<const std::uint8_t> _record)
    { return m_service->parts.prepared.Has(_kind, _rootKey, _record); };
    host.couldSecurityKeysBeAccepted = [this]
    { return m_service->identity->log.IsAlgorithmInAnyList(static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256)); };
    host.read = [this](std::function<void(bool, std::optional<std::vector<std::uint8_t>>&&)>&& _onRead)
    { ReadKeptOrSilence(*m_store, Encoding::KEPT_ROOT_KEY_BOOK, std::move(_onRead)); };
    host.keep = [this](std::vector<std::uint8_t>&& _book, std::function<void(bool)>&& _onKept)
    {
      m_service->committer.Commit(
        [book = std::move(_book)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
        {
          CommitPlan plan{.entries = {}, .item = std::nullopt};
          plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                              .value = {.name = Encoding::KEPT_ROOT_KEY_BOOK, .bytes = std::move(book)}});
          return plan;
        },
        [onKept = std::move(_onKept)](CommitEnd&& _end) { onKept(PCode::EffectOf(_end.outcome) == PCode::Effect::Done); });
    };
  }
  m_rootKeys = std::make_unique<SecurityKeyDesk>(m_port, *m_securityKeys, std::move(host));
  if (m_service)
  {
    m_service->parts.securityKeys = m_rootKeys.get();
    m_service->door.SetRootKeysDesk([this](std::span<const std::uint8_t> _body, std::uint64_t, OwnerDoor::OnAnswer&& _onAnswer)
                                    { m_rootKeys->Serve(_body, _onAnswer); });
  }
  m_rootKeys->Start();
}

void Broker::FailToStart(std::string_view _reason) noexcept
{
  // A store that is gone ends the installation by itself, and says so itself.
  if (!m_store->IsClosed())
  {
    Say("The identity broker can't start: " + std::string(_reason) + ".");
    m_exitStatus = EXIT_NOT_STARTED;
  }
}

void Broker::StartWithoutIdentity() noexcept
{
  if (const auto kept = m_reader->TakeMachineKeys())
  {
    BeginJoining(*kept);
    return;
  }
  // The first start of this machine. Its keys are made durable before anyone is shown them: a machine that came back
  // with other keys would be another machine to whoever was told these.
  auto keys = DrawMachineKeys(m_port);
  if (!keys)
  {
    FailToStart("it has no keys and can make none");
    return;
  }
  auto bytes = Encoding::WriteMachineKeys(*keys);
  if (!bytes)
  {
    FailToStart("its keys could not be written");
    return;
  }
  Encoding::BrokerToStore request{Encoding::CommitEntries{}};
  auto* commit = std::get_if<Encoding::CommitEntries>(&request);
  commit->entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                         .value = {.name = Encoding::KEPT_MACHINE_KEYS, .bytes = std::move(*bytes)}});
  auto record = Encoding::WriteBrokerToStore(request);
  if (auto* kept = std::get_if<Encoding::CommitKeptValue>(&commit->entries.front()))
  {
    Crypto::SecureWipe(kept->value.bytes.data(), kept->value.bytes.size()); // AGENTS.md R15
  }
  if (!record)
  {
    FailToStart("its keys could not be written");
    return;
  }
  m_store->Call(std::move(*record), 256, Ipc::NO_DEADLINE,
                [this, keys = std::move(*keys)](CallResult&& _result)
                {
                  const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
                  const auto answer = answered != nullptr ? Encoding::ReadBrokerToStoreAnswer(*answered)
                                                          : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                              std::unexpected(Encoding::EncodingFault::Truncated));
                  if (!answer || answer->outcome != PCode::Outcome::Done)
                  {
                    // Kept or not: the next start reads what the store holds, and draws again only if there is nothing.
                    FailToStart("the object store did not keep this machine's keys");
                    return;
                  }
                  BeginJoining(keys);
                });
}

void Broker::BeginJoining(const Encoding::MachineKeys& _keys) noexcept
{
  std::unique_ptr<MachineSigner> signer = MachineSigner::Open(_keys);
  if (signer == nullptr)
  {
    FailToStart("this build does not sign with the machine's keys");
    return;
  }
  m_joining = std::make_unique<Joining>(m_port, *m_gate, *m_store, std::move(signer), m_reader->Machines().machines);
  OpenRootKeysDesk();
  Say("The identity broker is ready, and this machine is no device of anyone's yet. It signs nothing and serves nothing");
  Say("until it is added to an identity. This is a first-stage build: its keys lie open in the store.");
}

void Broker::RefuseWithoutIdentity(Neighbor& _neighbor, const Ipc::CallArrived& _call) noexcept
{
  // What the person asks at this machine is the one thing that is read: it may ask the machine to join (ADR-125).
  if (&_neighbor == m_runtime.get())
  {
    const auto request = Encoding::ReadRuntimeToBroker(_call.record);
    if (const auto* asked = request ? std::get_if<Encoding::OwnerAsks>(&*request) : nullptr)
    {
      auto onAnswer = [this, call = _call.call](Encoding::OwnerAnswer&& _answer)
      {
        Encoding::RuntimeToBrokerAnswer answer{
          .outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::ResultTooLarge), .results = {}};
        if (auto bytes = Encoding::WriteOwnerAnswer(_answer))
        {
          answer = {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::OwnerAnswered{std::move(*bytes)}};
        }
        Answer(*m_runtime, call, answer);
      };
      // The backup desk is the node's, and everything else is asked of what makes the machine a device.
      const auto owner = Encoding::ReadOwnerRequest(asked->request);
      if (owner && owner->desk == Encoding::OwnerDesk::Backup)
      {
        m_joining->AskBackupDesk(owner->body, std::move(onAnswer));
      }
      else if (owner && owner->desk == Encoding::OwnerDesk::RootKeys)
      {
        m_rootKeys->Serve(owner->body, onAnswer);
      }
      else
      {
        m_joining->AskToJoin(asked->request, std::move(onAnswer));
      }
      return;
    }
  }
  // The same answer whatever else was asked: there is nothing to check it against.
  RefuseWithoutIdentity(_neighbor, _call.call);
}

void Broker::RefuseWithoutIdentity(Neighbor& _neighbor, Ipc::IncomingCallId _call) noexcept
{
  if (&_neighbor == m_store.get())
  {
    Answer(_neighbor, _call,
           Encoding::StoreToBrokerAnswer{
             .outcome = PCode::Outcome::Rejected, .detail = DetailOf(Encoding::ServiceDetail::NoIdentity), .results = {}});
  }
  else
  {
    Answer(_neighbor, _call,
           Encoding::RuntimeToBrokerAnswer{
             .outcome = PCode::Outcome::Rejected, .detail = DetailOf(Encoding::ServiceDetail::NoIdentity), .results = {}});
  }
}

Platform::NextTurn Broker::EndTurn() noexcept
{
  TakeCalls();
  m_securityKeys->Turn();
  if (m_joining)
  {
    if (m_joining->sessions.NextWakeNanoseconds() <= m_port.MonotonicNanoseconds())
    {
      m_joining->sessions.Turn();
    }
    m_joining->joiner.Turn();
    m_joining->node.Turn();
    m_joining->Turn();
    if (m_joining->HasEnded() && !m_store->IsClosed())
    {
      m_exitStatus = EXIT_RENEWED;
    }
  }
  if (m_service)
  {
    if (m_service->sessions.NextWakeNanoseconds() <= m_port.MonotonicNanoseconds())
    {
      m_service->sessions.Turn();
    }
    m_service->watch.Turn();
    m_service->pairing.Turn();
    m_service->backup.Turn();
    m_service->restoring.Turn();
    m_service->recoveryKey.Turn();
    m_service->introduction.Turn();
    m_service->epochs.Turn();
    m_service->lifts.Turn();
    Maintain();
    KeepAddresses();
    m_service->tasks.Turn();
    m_service->audit.Turn();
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
  while ((m_service || m_joining) && !m_held.empty())
  {
    auto [neighbor, call] = std::move(m_held.front());
    m_held.pop_front();
    if (call.deadlineNanoseconds <= m_port.MonotonicNanoseconds())
    {
      neighbor->Refuse(call.call);
    }
    else if (m_joining)
    {
      RefuseWithoutIdentity(*neighbor, call);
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
  else if (arrived != nullptr && m_joining)
  {
    m_joining->sessions.Receive(*arrived);
  }
  else if (const auto* answered = message ? std::get_if<Encoding::PlaceAnswered>(&*message) : nullptr; answered != nullptr && m_joining)
  {
    // Only a machine without an identity asks for a place. A device waits at one, and is told nothing by its gate.
    m_joining->joiner.OnPlaceAnswered(*answered);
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
  if (service.parts.identity.isReadOnly &&
      (std::holds_alternative<Encoding::SendCall>(*request) || std::holds_alternative<Encoding::CommitVersion>(*request)))
  {
    // It came back from a backup that is not judged, or not verified, and only reads (ADR-083).
    Answer(*m_runtime, _call.call,
           Encoding::RuntimeToBrokerAnswer{
             .outcome = PCode::Outcome::Rejected, .detail = DetailOf(Encoding::ServiceDetail::ViewNotFresh), .results = {}});
    return;
  }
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
  else if (const auto* read = std::get_if<Encoding::ReadAsAgent>(&*request))
  {
    service.runtimeQuestions.Serve(_call.call, *read);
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
  else if (const auto* versions = std::get_if<Encoding::JudgeVersions>(&*request))
  {
    m_service->versionJudging.Serve(_call.call, *versions);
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
  if (identity.clock.FloorToKeep() && m_nextFloorNanoseconds > now)
  {
    // A floor that waits for its turn is kept when that comes, and not at the next look at the clock: a root key may
    // have lowered it, and until that is durable a start would bring the old one back.
    delay = std::min(delay, m_nextFloorNanoseconds - now);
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

void Broker::KeepAddresses() noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  Service& service = *m_service;
  // A device that only reads writes nothing, and what it learns it learns again.
  if (m_isKeepingAddresses || now < m_nextAddressesNanoseconds || service.identity->isReadOnly || !service.sessions.HasAddressesToKeep())
  {
    return;
  }
  auto bytes = service.sessions.TakeAddressesToKeep().and_then(
    [](const Encoding::DeviceAddresses& _kept) -> std::optional<std::vector<std::uint8_t>>
    {
      auto written = Encoding::WriteDeviceAddresses(_kept);
      return written ? std::optional(std::move(*written)) : std::nullopt;
    });
  if (!bytes)
  {
    return;
  }
  // No oftener than this, whatever the others say and wherever they go: each is a write to the store.
  m_nextAddressesNanoseconds = now + ADDRESSES_STEP_NANOSECONDS;
  m_isKeepingAddresses = true;
  service.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace&) mutable
    {
      CommitPlan plan;
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_DEVICE_ADDRESSES, .bytes = std::move(bytes)}});
      return std::optional(std::move(plan));
    },
    [this](CommitEnd&& _end)
    {
      m_isKeepingAddresses = false;
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        m_service->sessions.KeepAddressesAgain();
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
  next = std::min(next, m_securityKeys->NextWakeNanoseconds());
  if (m_service)
  {
    const bool isDue = m_service->committer.IsDue() || m_service->view.IsDue();
    next = std::min(
      {next, isDue ? 0 : next, m_service->sessions.NextWakeNanoseconds(), m_service->watch.NextWakeNanoseconds(),
       m_service->pairing.NextWakeNanoseconds(), m_service->lifts.NextWakeNanoseconds(), m_service->backup.NextWakeNanoseconds(),
       m_service->restoring.NextWakeNanoseconds(), m_service->recoveryKey.NextWakeNanoseconds(), m_service->epochs.NextWakeNanoseconds(),
       m_service->introduction.NextWakeNanoseconds(), m_service->tasks.NextWakeNanoseconds(), m_service->audit.NextWakeNanoseconds(),
       m_nextMaintenanceNanoseconds,
       m_service->sessions.HasAddressesToKeep() && !m_isKeepingAddresses && !m_service->identity->isReadOnly ? m_nextAddressesNanoseconds
                                                                                                             : UINT64_MAX});
  }
  if (m_joining)
  {
    next = std::min({next, m_joining->sessions.NextWakeNanoseconds(), m_joining->joiner.NextWakeNanoseconds(),
                     m_joining->node.NextWakeNanoseconds(), m_joining->NextWakeNanoseconds()});
  }
  return next;
}

} // namespace Neuron::BrokerCore
