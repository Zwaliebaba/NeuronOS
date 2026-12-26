// BrokerCore/OutsideMachines.h
//
// The way to the machines that are not yours and that a person wrote down on this device (ADR-092, ADR-093): it asks one
// over a session, and says what of the answer holds. It decides nothing about what may leave. That was decided by
// whoever hands it something (BrokerCore/Outside.h).
//
// Everything a machine sends is its word. It counts only where the machine signed it, about the question that was
// asked, and where it contradicts nothing that was written down when it was added. What does not hold says nothing at
// all: of an effect nobody knows then whether it happened.
#pragma once

#include "BrokerCore/Outside.h"
#include "BrokerCore/PeerSessions.h"
#include "Crypto/Hash256.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OutsideMessages.h"
#include "Platform/Port.h"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// What an answer to a question has to fit.
struct StatementExpected
{
  Crypto::Hash256 question{};                 // its name
  std::optional<Crypto::Hash256> component;   // that was sent to be run
  std::vector<Crypto::Hash256> answeredThere; // the interfaces that the machine may answer for, in ascending order
};

/// The statement, if the machine signed it and it fits. Its bytes are read once the signature holds, and not before.
[[nodiscard]] std::optional<Encoding::OutsideStatement> CheckStatement(const Encoding::OutsideMachine& _machine,
                                                                       const StatementExpected& _expected,
                                                                       std::span<const std::uint8_t> _statement,
                                                                       std::span<const std::uint8_t> _signatures) noexcept;

class OutsideMachines final : public Outside
{
public:
  /// Both outlive this.
  OutsideMachines(Platform::Port& _port, PeerSessions& _sessions) noexcept;

  /// The machines from here on, at most OUTSIDE_MACHINES_MAX. What was asked of one that is gone ends without an answer.
  void Set(std::span<const Encoding::OutsideMachine> _machines) noexcept;

  [[nodiscard]] std::optional<Encoding::RegionName> RegionOf(const Crypto::Hash256& _destination, const Crypto::Hash256& _interfaceHash,
                                                             Encoding::EffectKind _kind) const noexcept override;
  [[nodiscard]] bool HonorsIntentKey(const Crypto::Hash256& _destination) const noexcept override;
  [[nodiscard]] Encoding::LookUpPromise LookUpOf(const Crypto::Hash256& _destination) const noexcept override;
  void Send(OutsideSend&& _send, OnAnswer&& _onAnswer) noexcept override;
  void Find(OutsideFind&& _find, OnAnswer&& _onAnswer) noexcept override;

private:
  using OnStated = std::function<void(Session::RequestOutcome, std::optional<Encoding::OutsideStatement>&&)>;

  [[nodiscard]] const Encoding::OutsideMachine* FindMachine(const Crypto::Hash256& _name) const noexcept;
  /// Asks the machine, and tells what it stated if that holds. False when nothing was sent and nothing follows.
  [[nodiscard]] bool Ask(const Encoding::OutsideQuestion& _question, StatementExpected&& _expected, std::uint64_t _deadlineNanoseconds,
                         OnStated&& _onStated) noexcept;

  Platform::Port& m_port;
  PeerSessions& m_sessions;
  std::map<Crypto::Hash256, Encoding::OutsideMachine> m_machines; // by the name of their keys
};

} // namespace Neuron::BrokerCore
