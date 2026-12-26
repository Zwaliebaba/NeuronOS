// Encoding/TaskRequests.h
//
// What you ask of the identity broker about a task (ADR-086, ADR-087). It is the body of an owner's request, which the
// runtime carries and does not read, so nothing in it is taken for true because of who brought it: a request either only
// takes authority away, or hands out no more than a root key's signature allows, or changes nothing that leaves your own
// devices.
//
// Any of them may arrive twice, and doing it again changes nothing.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t TASK_REQUEST_VERSION = 1;
inline constexpr std::size_t TASK_REQUEST_BYTES_MAX = std::size_t{4} * 1024 * 1024;

/// What the answer to a request to stop names at most. More may have stopped.
inline constexpr std::size_t HOSTING_STOPPED_MAX = 1024;

/// So many tasks one question may name, and so many hosting decisions its answer lists.
inline constexpr std::size_t ASKED_TASKS_MAX = 1024;
inline constexpr std::size_t KNOWN_HOSTINGS_MAX = 16384;
/// What an answer names of what rests on a root key. It also says how many there are.
inline constexpr std::size_t RESTING_APPROVALS_MAX = 512;
inline constexpr std::size_t RESTING_HOSTINGS_MAX = 4096;
inline constexpr std::size_t KNOWN_AGENTS_MAX = 128;

/// The exact approval a root key is to sign, which is given back and kept nowhere.
struct DraftApproval
{
  Crypto::Hash256 task{};
  Crypto::Hash256 rootKey{}; // NameOf the key that will sign
  ApprovalBody body;

  bool operator==(const DraftApproval&) const = default;
};

/// An approval with the root key's signature. The broker adds its own.
struct GiveApproval
{
  std::vector<std::uint8_t> approval;   // an Approval record
  std::vector<std::uint8_t> signatures; // a SignatureRecord with the root key's group alone

  bool operator==(const GiveApproval&) const = default;
};

/// Lets a device host an object. The broker looks for the approval it needs among those it holds. The times are the
/// asker's, and with the object and the host they are what makes two requests the same.
struct HostObject
{
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const HostObject&) const = default;
};

/// Takes a device out of an object's hosting set. An approval it was hosted by ends as a whole, so whatever else that
/// approval let the device host ends too, and the answer names it.
struct StopHosting
{
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};

  bool operator==(const StopHosting&) const = default;
};

struct MarkSensitive
{
  Crypto::Hash256 task{};

  bool operator==(const MarkSensitive&) const = default;
};

/// How things stand with these tasks as this device knows it, for the screen to show. It changes nothing.
struct AskTasks
{
  std::vector<Crypto::Hash256> tasks; // in ascending order

  bool operator==(const AskTasks&) const = default;
};

/// Lets an agent work for its task: which objects, on which of your devices, until when (ADR-090). The deciding device
/// renews it until then. An agent has one scope for good, so asking for another one is refused with AgentHasOtherScope, and
/// asking again for the same is answered with what is in force.
struct DelegateToAgent
{
  Crypto::Hash256 agent{}; // an object of type AGENT_OBJECT_TYPE, whose owning task is the task
  AgentScope scope;

  bool operator==(const DelegateToAgent&) const = default;
};

/// Ends an agent for good, here at once. Any home or cache device takes it.
struct StopAgent
{
  Crypto::Hash256 agent{};

  bool operator==(const StopAgent&) const = default;
};

/// Has this device write down now what its agents did up to here (ADR-091), for a screen that is about to show the audit
/// trail. What other devices did comes as each writes it.
struct WriteTrail
{
  bool operator==(const WriteTrail&) const = default;
};

/// What rests on a root key alone, as far as this device has heard: what stops when the key is replaced. Without a key, it
/// is asked of every root key that counts no more, and is then what waits for another approval. It changes nothing.
struct AskWhatRestsOn
{
  std::optional<Crypto::Hash256> rootKey;

  bool operator==(const AskWhatRestsOn&) const = default;
};

using TaskRequest = std::variant<DraftApproval, GiveApproval, HostObject, StopHosting, MarkSensitive, AskTasks, DelegateToAgent, StopAgent, WriteTrail,
                                 AskWhatRestsOn>;

struct ApprovalDrafted
{
  std::vector<std::uint8_t> approval;

  bool operator==(const ApprovalDrafted&) const = default;
};

struct ApprovalGiven
{
  Crypto::Hash256 approval{};

  bool operator==(const ApprovalGiven&) const = default;
};

struct ObjectHosted
{
  Crypto::Hash256 decision{};

  bool operator==(const ObjectHosted&) const = default;
};

struct HostingStopped
{
  std::vector<Crypto::Hash256> objects; // that the device was hosting and hosts no longer, in ascending order

  bool operator==(const HostingStopped&) const = default;
};

struct TaskMarkedSensitive
{
  bool operator==(const TaskMarkedSensitive&) const = default;
};

/// A hosting decision that is in force now.
struct KnownHosting
{
  Crypto::Hash256 decision{};
  Crypto::Hash256 task{};
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};
  std::optional<Crypto::Hash256> approval; // that it rests on, for a node
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const KnownHosting&) const = default;
};
struct KnownTask
{
  Crypto::Hash256 task{};
  bool isSensitive = true;
  bool isDecidedHere = false; // only then is a request about it taken on this device

  bool operator==(const KnownTask&) const = default;
};
/// How an agent stands, as far as this device knows.
enum class AgentStanding : std::uint8_t
{
  Works = 1,   // a delegation is in force
  Paused = 2,  // the last one has run out or its device counts no more, and nobody stopped the agent
  Ended = 3,   // the end you chose has come
  Stopped = 4, // somebody stopped it
};

struct KnownAgent
{
  Crypto::Hash256 agent{};
  Crypto::Hash256 task{};
  AgentStanding standing = AgentStanding::Paused;
  std::uint64_t expiresAtNanoseconds = 0; // of the last delegation that is held
  AgentScope scope;

  bool operator==(const KnownAgent&) const = default;
};

struct TasksKnown
{
  std::vector<KnownTask> tasks;       // in ascending order, those that were asked for and are here
  std::vector<KnownHosting> hostings; // of those, in ascending order of the decisions' names
  std::vector<KnownAgent> agents;     // that were ever delegated to for one of those, in ascending order of their names

  bool operator==(const TasksKnown&) const = default;
};

struct AgentDelegated
{
  Crypto::Hash256 delegation{}; // the one in force, which a renewal takes the place of

  bool operator==(const AgentDelegated&) const = default;
};

struct AgentStopped
{
  bool operator==(const AgentStopped&) const = default;
};

struct TrailWritten
{
  bool operator==(const TrailWritten&) const = default;
};

struct RestingApproval
{
  Crypto::Hash256 approval{};
  Crypto::Hash256 task{};
  ApprovalBody body;

  bool operator==(const RestingApproval&) const = default;
};
struct WhatRestsOn
{
  std::vector<RestingApproval> approvals; // in ascending order of their names, as many as there is room for
  std::uint32_t approvalCount = 0;        // of all there are
  std::vector<KnownHosting> hostings;     // that go by one of those approvals and by nothing else, in the same way
  std::uint32_t hostingCount = 0;

  bool operator==(const WhatRestsOn&) const = default;
};

/// One for each request, in the same order.
using TaskAnswer = std::variant<ApprovalDrafted, ApprovalGiven, ObjectHosted, HostingStopped, TaskMarkedSensitive, TasksKnown,
                                AgentDelegated, AgentStopped, TrailWritten, WhatRestsOn>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTaskRequest(const TaskRequest& _request) noexcept;
[[nodiscard]] std::expected<TaskRequest, EncodingFault> ReadTaskRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTaskAnswer(const TaskAnswer& _answer) noexcept;
[[nodiscard]] std::expected<TaskAnswer, EncodingFault> ReadTaskAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
