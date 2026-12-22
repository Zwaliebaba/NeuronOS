// BrokerCore/PeerSessions.h
//
// The sessions with your other devices, and the way to them through the network gate (ADR-050, ADR-052). Requests go
// out and their answers come back by continuation, and what another device asks is handed to one handler.
//
// The device that a session names has proved that it is there (ADR-074). A call still carries a signature of its own, because
// what it did has to be shown to others later (AGENTS.md R26).
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/SessionProofs.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/PeerAddress.h"
#include "Platform/Port.h"
#include "Session/Endpoint.h"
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

class PeerSessions
{
public:
  /// How a request ended. Its bytes are the answer's, and there are none unless it was answered.
  using OnEnded = std::function<void(Session::RequestOutcome, std::vector<std::uint8_t>&&)>;
  using OnReached = std::function<void(bool)>;
  using OnRequest = std::function<void(Session::RequestArrived&&)>;

  /// The first stage knows one address, the other installation's. The port, the gate and the identity outlive this.
  PeerSessions(Platform::Port& _port, Neighbor& _gate, const LocalIdentity& _identity,
               const std::optional<Encoding::PeerAddress>& _peerAddress, OnRequest&& _onRequest) noexcept;

  // The endpoint holds references to the generator and the proofs.
  PeerSessions(const PeerSessions&) = delete;
  PeerSessions& operator=(const PeerSessions&) = delete;

  /// The devices that are yours now. Every request to another ends, and nothing more is taken from it.
  void SetPeers(std::span<const Crypto::Hash256> _devices) noexcept;

  /// Whether there is any way to a device.
  [[nodiscard]] bool HasAddress() const noexcept;

  /// False when the request was not taken, and then nothing was sent and nothing follows.
  [[nodiscard]] bool Ask(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                         OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool Reach(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  void Answer(const Session::Exchange& _exchange, std::vector<std::uint8_t>&& _answer, std::uint64_t _deadlineNanoseconds) noexcept;

  /// Whether a device was there when something was last heard of it. Plans may go by it, and no outcome may.
  [[nodiscard]] bool WasThere(const Crypto::Hash256& _device) const noexcept;

  void Receive(const Encoding::MessageArrived& _message) noexcept;
  /// Lets the session do what is due, tells what ended, and hands the gate what is to be sent.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Asked
  {
    Crypto::Hash256 device{};
    OnEnded onEnded;
  };
  struct Reaching
  {
    Crypto::Hash256 device{};
    OnReached onReached;
  };

  void Tell(Session::SessionEvent&& _event) noexcept;
  void SendDatagrams() noexcept;

  Platform::Port& m_port;
  Neighbor& m_gate;
  PortRandomness m_randomness;
  SessionProofs m_proofs;
  Session::Endpoint m_endpoint;
  std::optional<Encoding::PeerAddress> m_peerAddress;
  OnRequest m_onRequest;
  std::map<Session::RequestId, Asked> m_asked;
  std::map<Session::RequestId, Reaching> m_reaching;
  std::set<Crypto::Hash256> m_there;
  bool m_isDue = false; // something was asked of the endpoint since it last advanced
};

} // namespace Neuron::BrokerCore
