// Encoding/RuntimeInstanceCalls.h
//
// The calls between the runtime and an instance's process, which holds one memory, this one channel and nothing else
// (Design/Platform.md, "Confinement"; ADR-111). They carry what Runtime/Instance.h takes and gives, member for member.
//
// The runtime takes an instance for taken over. So the instance names a handle by its number alone, and the runtime
// looks up in its own table what the number leads to and which state its protocol is in. In the other direction a
// handle comes with both, because the instance checks its app's calls first.
//
// An instance knows no intent, no token and no clock but its process's own. A call out carries the two numbers that
// the runtime derives a write's intent from (ADR-046), and its deadline is the one the IPC carries.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceAnswer.h"
#include "PCode/CallAttempt.h"
#include "PCode/ComponentShape.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::size_t INSTANCE_MEMBERS_MAX = 16;

// ── The runtime asks an instance ──

/// An import that leads to an interface another member of the instance exports: a fused link.
struct MemberImport
{
  std::uint32_t memberIndex = 0;
  std::uint32_t interfaceIndex = 0; // in that member's list

  bool operator==(const MemberImport&) const = default;
};

/// An import that leads to the runtime.
struct ProvidedImport
{
  std::uint32_t providedIndex = 0; // in StartInstance::provided
  std::uint64_t handle = 0;        // the number in the runtime's table, never zero

  bool operator==(const ProvidedImport&) const = default;
};

using InstanceImport = std::variant<MemberImport, ProvidedImport>;

struct InstanceMember
{
  std::vector<std::uint8_t> component;
  PCode::ComponentShape shape;         // what the app's manifest says of it
  std::vector<InstanceImport> imports; // one for each import, in the order the component lists them

  bool operator==(const InstanceMember&) const = default;
};

/// An interface the runtime stands behind.
struct InstanceProvision
{
  Crypto::Hash256 interfaceHash{};
  std::uint64_t messageBytesMax = 0;

  bool operator==(const InstanceProvision&) const = default;
};

/// The first call to an instance, and never made twice. The instance verifies each component, which nobody has done
/// since it was published (AGENTS.md R27, ADR-142), holds it against the shape that the runtime went by, and takes its
/// memory from its own port. *Rejected* where one does not verify or does not start, and with ShapeDiffers where it is
/// not of its shape.
struct StartInstance
{
  std::vector<InstanceMember> members;
  std::vector<InstanceProvision> provided;
  std::uint64_t memoryBytesMax = 0; // of all members together
  std::uint64_t frameSlotCountMax = 0;
  std::uint32_t receivedHandleCountMax = 0;

  bool operator==(const StartInstance&) const = default;
};

/// A handle on its way into an instance.
struct InstanceHandle
{
  std::uint32_t providedIndex = 0; // which interface it is of
  std::uint64_t handle = 0;
  std::uint8_t state = 0; // of its protocol

  bool operator==(const InstanceHandle&) const = default;
};

/// Calls an operation a member exports. One at a time: a second is *busy*.
struct EnterInstance
{
  std::uint32_t memberIndex = 0;
  std::uint32_t interfaceIndex = 0; // in that member's list
  std::uint32_t operation = 0;
  std::vector<InstanceHandle> handles; // those the values pass, in order
  std::vector<std::uint8_t> values;

  bool operator==(const EnterInstance&) const = default;
};

using RuntimeToInstance = std::variant<StartInstance, EnterInstance>;

struct InstanceStarted
{
  bool operator==(const InstanceStarted&) const = default;
};

/// The operation returned. Its outcome is the app's own, and stands apart from the answer's, which is about entering.
struct OperationReturned
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::vector<std::uint64_t> handles; // handles and values only where the effect is done
  std::vector<std::uint8_t> values;

  bool operator==(const OperationReturned&) const = default;
};

/// The app ended the instance, with this number.
struct InstanceEnded
{
  std::uint64_t number = 0;

  bool operator==(const InstanceEnded&) const = default;
};

/// The instance stopped as a fault (Runtime/Instance.h, FaultReport).
struct InstanceFaulted
{
  std::uint32_t kind = 0; // a PCode::FaultKind, never zero
  std::uint32_t memberIndex = 0;
  std::uint32_t functionNumber = 0;
  std::uint32_t instructionIndex = 0;
  std::uint32_t stopNumber = 0;

  bool operator==(const InstanceFaulted&) const = default;
};

/// The answer to EnterInstance is *done* whenever the operation was entered, however it ended. What the caller of an
/// instance that ended or faulted is told, the runtime works out: every write the instance made went through it.
struct InstanceEntered
{
  std::variant<OperationReturned, InstanceEnded, InstanceFaulted> end;

  bool operator==(const InstanceEntered&) const = default;
};

using RuntimeToInstanceAnswer = ServiceAnswer<std::variant<InstanceStarted, InstanceEntered>>;

// ── An instance asks the runtime ──

/// A component called an interface the runtime provides: the console, or an active object across a splittable link.
struct CallOut
{
  std::uint64_t handle = 0;
  std::uint32_t operation = 0;
  PCode::CallAttempt attempt = PCode::CallAttempt::First;
  std::uint64_t entryNumber = 0; // which call into the instance is being served, from 1; zero across a fused link
  std::uint64_t callNumber = 0;  // how many writes across splittable links came before it meanwhile
  std::vector<std::uint64_t> passedHandles;
  std::vector<std::uint8_t> values;

  bool operator==(const CallOut&) const = default;
};

using InstanceToRuntime = std::variant<CallOut>;

struct CallOutResults
{
  std::vector<InstanceHandle> handles;
  std::vector<std::uint8_t> values;

  bool operator==(const CallOutResults&) const = default;
};

/// Here the outcome and the detail are what the app is given.
using InstanceToRuntimeAnswer = ServiceAnswer<std::variant<CallOutResults>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToInstance(const RuntimeToInstance& _request) noexcept;
[[nodiscard]] std::expected<RuntimeToInstance, EncodingFault> ReadRuntimeToInstance(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteRuntimeToInstanceAnswer(const RuntimeToInstanceAnswer& _answer) noexcept;
[[nodiscard]] std::expected<RuntimeToInstanceAnswer, EncodingFault>
ReadRuntimeToInstanceAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteInstanceToRuntime(const InstanceToRuntime& _request) noexcept;
[[nodiscard]] std::expected<InstanceToRuntime, EncodingFault> ReadInstanceToRuntime(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteInstanceToRuntimeAnswer(const InstanceToRuntimeAnswer& _answer) noexcept;
[[nodiscard]] std::expected<InstanceToRuntimeAnswer, EncodingFault>
ReadInstanceToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
