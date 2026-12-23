// BrokerCore/PeerSessions.h
//
// The sessions with your other devices, and the way to them through the network gate (ADR-050, ADR-052). Requests go
// out and their answers come back by continuation, and what another device asks is handed to one handler.
//
// The device that a session names has proved that it is there (ADR-074). A call still carries a signature of its own, because
// what it did has to be shown to others later (AGENTS.md R26).
//
// A session is also made with a machine that is no device of yours and that you know by its key (ADR-124). Such a
// machine is named by its keys and never by a device, it is found at the address that was kept with its key, and what
// it may ask is another list than a device's (BrokerCore/TakenMessages.h).
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/SessionProofs.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/PeerAddress.h"
#include "Platform/Port.h"
#include "Session/Endpoint.h"
#include "Session/PeerName.h"
#include "Session/Randomness.h"
#include "Session/SessionEvent.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The port's generator, as the session asks for it.
class PortRandomness final : public Session::Randomness
{
public:
  explicit PortRandomness(Platform::Port& _port) noexcept;
  [[nodiscard]] bool Fill(std::span<std::uint8_t> _outBytes) noexcept override;

private:
  Platform::Port& m_port;
};

/// How a machine that asks to join names the device it asks: it can't know who that is (Session/PeerName.h).
inline constexpr Session::PeerName APPROVER{.kind = Session::PeerKind::Pairing, .name = {}};

class PeerSessions
{
public:
  /// How a request ended. Its bytes are the answer's, and there are none unless it was answered.
  using OnEnded = std::function<void(Session::RequestOutcome, std::vector<std::uint8_t>&&)>;
  using OnReached = std::function<void(bool)>;
  using OnRequest = std::function<void(Session::RequestArrived&&)>;

  /// The first stage knows one address for your devices, the other installation's. The port, the gate and what `_self`
  /// points to outlive this.
  PeerSessions(Platform::Port& _port, Neighbor& _gate, const SessionSelf& _self, const std::optional<Encoding::PeerAddress>& _peerAddress,
               OnRequest&& _onRequest) noexcept;

  // The endpoint holds references to the generator and the proofs.
  PeerSessions(const PeerSessions&) = delete;
  PeerSessions& operator=(const PeerSessions&) = delete;

  /// The devices that are yours now. Every request to another ends, and nothing more is taken from it.
  void SetPeers(std::span<const Crypto::Hash256> _devices) noexcept;
  /// The machines that are known by their keys now, each with its address. One that is no longer among them is cut off
  /// like a device that is no longer yours. Call SetPeers again when the log comes to name a device: keys the log names
  /// are a device's from then on, and no machine's.
  void SetMachines(std::span<const Encoding::KnownMachine> _machines) noexcept;
  /// While quiet, no device of the identity is asked or reached: a device that came back from a backup and only reads
  /// (ADR-083). Machines known by their keys, which the storage nodes are, are asked as ever.
  void SetQuiet(bool _isQuiet) noexcept;

  /// Whether there is any way to a device.
  [[nodiscard]] bool HasAddress() const noexcept;

  /// False when the request was not taken, and then nothing was sent and nothing follows.
  [[nodiscard]] bool Ask(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                         OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool Reach(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  /// The same with a machine that is known by its key, named by its keys. False also when it is not known.
  [[nodiscard]] bool AskMachine(const Crypto::Hash256& _machine, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool ReachMachine(const Crypto::Hash256& _machine, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  /// At a device: lets whoever dials be a peer of the pairing kind, or ends that and every such session (ADR-076).
  void OpenPairing(bool _isOpen) noexcept;
  /// The machine of this name showed that it is the one the pairing was opened for: no stranger takes its place.
  void KeepPairingPeer(const Crypto::Hash256& _machine) noexcept;
  /// At a storage node: lets whoever dials be a peer of the reader kind, or ends that and every such session (ADR-082).
  void OpenReading(bool _isOpen) noexcept;
  /// The machine of this name showed a permission that was taken: no stranger takes its place.
  void KeepReader(const Crypto::Hash256& _machine) noexcept;
  /// That reader is none any more: its connections end and its place is free. It may come again as any stranger may.
  void DismissReader(const Crypto::Hash256& _machine) noexcept;
  [[nodiscard]] bool IsReaderConnected(const Crypto::Hash256& _machine) const noexcept;
  /// The devices that this one hands their lift (ADR-124). Each may be dialled as a lifted device, and as nothing more.
  void SetLifted(std::span<const Crypto::Hash256> _devices) noexcept;
  /// Asks one of them. False when it is none of them or there is no address, and then nothing follows.
  [[nodiscard]] bool AskLifted(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                               OnEnded&& _onEnded) noexcept;
  /// At a machine without an identity: the address of the device it asks to add it, or none when it asks nobody.
  void SetApprover(const std::optional<Encoding::PeerAddress>& _address) noexcept;
  /// The name of the keys of whoever answered this machine since it began to ask, or none before the first answer.
  [[nodiscard]] const std::optional<Crypto::Hash256>& ApproverKeys() const noexcept;
  /// Asks that device. False when there is none, and then nothing follows.
  [[nodiscard]] bool AskApprover(std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept;
  void Answer(const Session::Exchange& _exchange, std::vector<std::uint8_t>&& _answer, std::uint64_t _deadlineNanoseconds) noexcept;
  /// Ends the connection something came over that its kind of peer may not ask. It is told nothing.
  void End(const Session::Exchange& _exchange) noexcept;

  /// Whether a device was there when something was last heard of it. Plans may go by it, and no outcome may.
  [[nodiscard]] bool WasThere(const Crypto::Hash256& _device) const noexcept;
  [[nodiscard]] bool WasMachineThere(const Crypto::Hash256& _machine) const noexcept;

  void Receive(const Encoding::MessageArrived& _message) noexcept;
  /// Lets the session do what is due, tells what ended, and hands the gate what is to be sent.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Asked
  {
    Session::PeerName peer{};
    OnEnded onEnded;
  };
  struct Reaching
  {
    Session::PeerName peer{};
    OnReached onReached;
  };

  void Tell(Session::SessionEvent&& _event) noexcept;
  void TellEndpoint() noexcept;
  [[nodiscard]] bool Ask(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::vector<std::uint8_t>&& _request,
                         std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool Reach(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::uint64_t _deadlineNanoseconds,
                           OnReached&& _onReached) noexcept;
  void SendDatagrams() noexcept;

  Platform::Port& m_port;
  Neighbor& m_gate;
  PortRandomness m_randomness;
  SessionProofs m_proofs;
  Session::Endpoint m_endpoint;
  std::optional<Encoding::PeerAddress> m_peerAddress;
  bool m_isQuiet = false;
  std::optional<Encoding::PeerAddress> m_approver;
  std::vector<Crypto::Hash256> m_lifted;
  OnRequest m_onRequest;
  std::map<Session::RequestId, Asked> m_asked;
  std::map<Session::RequestId, Reaching> m_reaching;
  std::vector<Crypto::Hash256> m_devices;                              // yours, as they were last set
  std::map<Crypto::Hash256, Encoding::PeerAddress> m_machineAddresses; // at most KNOWN_MACHINES_MAX
  std::set<Session::PeerName> m_there;
  bool m_isDue = false; // something was asked of the endpoint since it last advanced
};

} // namespace Neuron::BrokerCore
