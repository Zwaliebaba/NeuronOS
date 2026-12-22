// BrokerCore/RuntimeQuestions.h
//
// What the runtime asks the broker that signs nothing and sends nothing: who hosts, what a principal holds, which changes
// count (ADR-050, ADR-111).
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"

#include <cstdint>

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
  void Serve(Ipc::IncomingCallId _call, const Encoding::FindEpoch& _question) noexcept;

private:
  void Say(Ipc::IncomingCallId _call, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept;
  void Reject(Ipc::IncomingCallId _call, std::uint32_t _detail) noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
