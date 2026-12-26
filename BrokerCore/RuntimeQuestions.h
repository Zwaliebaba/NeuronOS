// BrokerCore/RuntimeQuestions.h
//
// What the runtime asks the broker that signs nothing and sends nothing: who hosts, what a principal holds, which changes
// count (ADR-050, ADR-111).
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

class RuntimeQuestions
{
public:
  /// The parts outlive this.
  explicit RuntimeQuestions(ServingParts& _parts) noexcept;

  void Serve(Ipc::IncomingCallId _call, const Encoding::FindHosts& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::FindCapabilities& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::CheckCapability& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, Encoding::JudgeChanges&& _question) noexcept;
  void Serve(Ipc::IncomingCallId _call, const Encoding::AwaitDevice& _question, std::uint64_t _deadlineNanoseconds) noexcept;

  /// Counted in the audit trail before it is answered (ADR-091).
  void Serve(Ipc::IncomingCallId _call, const Encoding::ReadAsAgent& _question) noexcept;

private:
  /// What an agent may do on this device now, in the order of the objects. False while a creation is missing.
  [[nodiscard]] bool FindOfAgent(const Encoding::Principal& _agent, std::vector<Encoding::GrantedCapability>& _outFound) const noexcept;
  void Say(Ipc::IncomingCallId _call, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept;
  /// There and back, in microseconds, while there is a session with that device.
  [[nodiscard]] std::optional<std::uint64_t> LatencyTo(const Crypto::Hash256& _device) const noexcept;
  void Reject(Ipc::IncomingCallId _call, std::uint32_t _detail) noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
