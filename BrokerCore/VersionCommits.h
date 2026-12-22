// BrokerCore/VersionCommits.h
//
// Writing a version of an object: the broker makes the manifest and the change, numbers and signs them, and commits them
// with what the runtime wants durable in the same step (ADR-050, ADR-111; AGENTS.md R22).
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Encoding/Change.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>

namespace Neuron::BrokerCore
{

class VersionCommits
{
public:
  /// The parts outlive this.
  explicit VersionCommits(ServingParts& _parts) noexcept;

  void Serve(Ipc::IncomingCallId _call, Encoding::CommitVersion&& _version, std::uint64_t _deadlineNanoseconds) noexcept;

private:
  struct Version
  {
    Ipc::IncomingCallId call;
    Encoding::CommitVersion asked;
    std::uint64_t deadlineNanoseconds;
    Encoding::ItemLink change; // its number and its name
  };

  /// Whether this device may make the version now, or the detail that says why not. None when a creation is missing.
  [[nodiscard]] std::optional<std::expected<void, std::uint32_t>> Judge(const Encoding::CommitVersion& _version, bool _isLast) noexcept;
  [[nodiscard]] std::optional<CommitPlan> Build(Version& _version, const Encoding::ChainPlace& _place) noexcept;
  void Say(const Version& _version, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept;
  void Reject(const Version& _version, std::uint32_t _detail) noexcept;

  ServingParts& m_parts;
};

} // namespace Neuron::BrokerCore
