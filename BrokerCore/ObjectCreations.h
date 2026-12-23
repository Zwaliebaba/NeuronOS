// BrokerCore/ObjectCreations.h
//
// Creating an object that the person at the screen asked for, such as a workspace, a task or a note: the broker makes
// the change, numbers and signs it, and commits it with what the runtime wants durable in the same step (ADR-107,
// ADR-111). The change's hash is the object's name from then on.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>

namespace Neuron::BrokerCore
{

class ObjectCreations
{
public:
  /// The parts outlive this.
  explicit ObjectCreations(ServingParts& _parts) noexcept;

  void Serve(Ipc::IncomingCallId _call, Encoding::CommitCreation&& _asked, std::uint64_t _deadlineNanoseconds) noexcept;

private:
  struct Creating
  {
    Ipc::IncomingCallId call;
    Encoding::CommitCreation asked;
    std::uint64_t deadlineNanoseconds;
    std::vector<std::uint8_t> change;
    Encoding::ItemLink link; // its number and its name
  };

  /// Whether this device may create it now, or the detail that says why not. None while the owning task's creation is
  /// still to be read.
  [[nodiscard]] std::optional<std::expected<void, std::uint32_t>> Judge(const Encoding::CreateObject& _creation, bool _isLast) noexcept;
  [[nodiscard]] std::optional<CommitPlan> Build(Creating& _creating, const Encoding::ChainPlace& _place) noexcept;
  void Finish(const Creating& _creating, CommitEnd&& _end) noexcept;
  void Reject(const Creating& _creating, std::uint32_t _detail) noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
