// Encoding/Change.h
//
// One step in the history of a head (Design/Objects.md, "What an object is"), named by
// HashOf(HashKind::Change, its bytes).
//
// The change that creates an object holds what is declared once and never changes, and no content. Its hash is the
// object's name from then on, so an object can be named by the epoch its content is encrypted under before there is
// any content. Every other change is a write: it names the changes it follows and the manifest of the version it
// makes.
//
// A change carries no time: whether it is admitted is judged from the key-event log alone (AGENTS.md R25).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t CHANGE_VERSION = 1;
inline constexpr std::size_t CHANGE_BYTES_MAX = std::size_t{32} * 1024;

/// A writer that knows of more unmerged changes than this follows the lowest, and the rest in its next change.
inline constexpr std::size_t FOLLOWED_CHANGES_MAX = 256;

struct MergeMode
{
  bool operator==(const MergeMode&) const = default;
};
struct DecidedByOneDevice
{
  Crypto::Hash256 device{};

  bool operator==(const DecidedByOneDevice&) const = default;
};
struct SingleWriter
{
  Crypto::Hash256 device{};

  bool operator==(const SingleWriter&) const = default;
};

/// How the object reconciles.
using ConsistencyMode = std::variant<MergeMode, DecidedByOneDevice, SingleWriter>;

/// What makes an object an active one: the app it runs, the component of it, and the interface it is called by. The app is
/// an object whose publications say what the component is linked with (Encoding/AppManifest.h).
struct ActiveBinding
{
  Crypto::Hash256 app{};
  Crypto::Hash256 component{};
  Crypto::Hash256 exportedInterface{};

  bool operator==(const ActiveBinding&) const = default;
};

/// The types of active objects that the runtime makes (ADR-128): one that counts and merges, and one whose value a device
/// decides.
inline constexpr std::uint32_t COUNTER_OBJECT_TYPE = 1;
inline constexpr std::uint32_t VALUE_OBJECT_TYPE = 2;

/// The type of a task's object (ADR-087). Its order of writes on the device that decides it is the task's effects
/// journal, and calls to it are served by that device's broker (ADR-088).
inline constexpr std::uint32_t TASK_OBJECT_TYPE = 3;
/// The type of a device's audit log. Its broker creates it and writes it, and nobody else can (ADR-091).
inline constexpr std::uint32_t AUDIT_LOG_OBJECT_TYPE = 16;

struct CreateObject
{
  ConsistencyMode mode;
  std::uint32_t objectType = 0; // what the content is; never zero, and otherwise not judged here
  std::optional<Crypto::Hash256> owningTask;
  std::optional<ActiveBinding> binding;
  /// Each version is the object's whole value, so the content of a version that was replaced may be dropped after a time
  /// (ADR-130). Only where one device decides the object, an app is bound to it and its type is that of a value: anything
  /// else that says so is no creation (MayEachVersionBeWhole). It is written as a mode number of its own, so a creation
  /// that does not say so reads as it always did, and a build that does not know the number refuses the creation.
  bool isEachVersionWhole = false;

  bool operator==(const CreateObject&) const = default;
};

/// Whether a creation like this one may say that each version is its whole value: nothing but the runtime's value and
/// large content is ever written to such an object (RuntimeServiceCore/RuntimeCore.cpp, BindImport), and each of their
/// writes is the whole of it. A task's object, whose order of writes is a journal, has no binding, and an audit log is
/// written by one device and decided by none.
[[nodiscard]] constexpr bool MayEachVersionBeWhole(const CreateObject& _creation) noexcept
{
  return std::holds_alternative<DecidedByOneDevice>(_creation.mode) && _creation.binding.has_value() &&
         _creation.objectType == VALUE_OBJECT_TYPE;
}

/// Whether an object is the object of a task: of that type, in no task itself and bound to no app. Its calls are served
/// by the effects journal of the device that decides it, and by no runtime. Its order of writes is that journal, so it
/// is never an object whose old versions may go: no reader takes such a creation, and this is the second lock (ADR-130).
[[nodiscard]] constexpr bool IsTaskObject(const CreateObject& _creation) noexcept
{
  return _creation.objectType == TASK_OBJECT_TYPE && !_creation.owningTask.has_value() && !_creation.binding.has_value() &&
         !_creation.isEachVersionWhole;
}

struct WriteObject
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> follows; // in ascending order; the first write follows the change that created the object
  Crypto::Hash256 manifest{};

  bool operator==(const WriteObject&) const = default;
};

struct Change
{
  SigningDevice signer;
  ChainPlace place;
  LogPosition position;
  std::optional<Delegation> delegation;  // where the device writes for an agent or an active object
  std::optional<Crypto::Hash256> intent; // where the write belongs to one
  std::variant<CreateObject, WriteObject> body;

  bool operator==(const Change&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteChange(const Change& _change) noexcept;
[[nodiscard]] std::expected<Change, EncodingFault> ReadChange(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
