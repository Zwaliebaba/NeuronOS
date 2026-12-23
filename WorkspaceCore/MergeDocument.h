// WorkspaceCore/MergeDocument.h
//
// A merge object as an app reads and edits it (ADR-087): one map, built from the object's versions in whatever order
// they came. The workspace, the body of a task and a folder of names are each one of these.
//
// Everything in the map lies directly under its root, under a key that begins with a byte for what the key is. There
// are no nested maps: two devices that each made one while apart would have made two, and one would hide the other.
//
// The caller has admitted the versions it hands over: that a device you own signed them is judged elsewhere, from the
// key log. What is held for review is told with `Hold`.
#pragma once

#include "Crypto/Hash256.h"
#include "Merge/HeldChanges.h"
#include "Merge/Map.h"
#include "Merge/OperationId.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::WorkspaceCore
{

/// The most versions one document keeps while they wait for another, and the most bytes of content in them.
inline constexpr std::size_t WAITING_VERSIONS_MAX = 4096;
inline constexpr std::size_t WAITING_BYTES_MAX = std::size_t{64} * 1024 * 1024;

/// One version of the object, as its change and the chunks of its manifest give it.
struct Version
{
  Crypto::Hash256 change{};
  std::span<const Crypto::Hash256> follows;
  std::span<const std::uint8_t> content; // of every chunk, one after the other
};

enum class TakeResult : std::uint32_t
{
  /// It is in the document, and so is every version that waited for it alone.
  Taken,
  AlreadyTaken,
  /// Something it follows or names is not here yet. It is kept, and is taken when that comes.
  Waiting,
  /// It is in the document's history and changes nothing, on this device and on every other: its content does not read.
  /// What follows it is taken as usual.
  Unreadable,
  /// It follows nothing, and only the change that created the object does. Not kept.
  Refused,
  /// Too much waits already. Not kept: offer it again when something else has been taken.
  Full
};

enum class EditFault : std::uint32_t
{
  /// The edit changes nothing.
  Empty,
  /// A key or a value is longer than a merge object takes, or the content as a whole is.
  TooLarge
};

/// What a new version is made of: `content` in its chunks, and the changes it follows, in ascending order.
struct WrittenEdit
{
  std::vector<Crypto::Hash256> follows;
  std::vector<std::uint8_t> content;
};

/// Changes to one document that become one version. A later change to a key replaces an earlier one.
class Edit
{
public:
  void Put(Merge::Value _key, Merge::Value _value) noexcept;
  void Remove(Merge::Value _key) noexcept;
  [[nodiscard]] bool IsEmpty() const noexcept;

private:
  friend class MergeDocument;
  std::map<Merge::Value, std::optional<Merge::Value>> m_changes;
};

class MergeDocument
{
public:
  /// `_object` is the change that created the object, which every version follows in the end.
  explicit MergeDocument(const Crypto::Hash256& _object) noexcept;

  [[nodiscard]] TakeResult Take(const Version& _version) noexcept;

  /// The bytes of a version that makes `_edit`, over everything taken so far. The document itself changes only when the
  /// version is handed to `Take`, after it was signed and committed.
  [[nodiscard]] std::expected<WrittenEdit, EditFault> Write(const Edit& _edit) const noexcept;

  void Hold(const Crypto::Hash256& _change) noexcept;
  void Accept(const Crypto::Hash256& _change) noexcept;

  /// What the key shows, in an order that is the same on every device: nothing, one value, or several where devices
  /// wrote it while apart.
  [[nodiscard]] std::vector<Merge::ValueView> ValuesAt(Merge::ValueView _key) const noexcept;
  /// The keys that show something and begin with `_first`, in the order of their bytes.
  [[nodiscard]] std::vector<Merge::ValueView> KeysFrom(std::uint8_t _first) const noexcept;

  [[nodiscard]] const Crypto::Hash256& Object() const noexcept
  {
    return m_object;
  }
  /// The changes nothing taken follows yet, in ascending order: the creation at first.
  [[nodiscard]] std::vector<Crypto::Hash256> Heads() const noexcept;
  [[nodiscard]] std::size_t WaitingCount() const noexcept
  {
    return m_waiting.size();
  }

private:
  struct WaitingVersion
  {
    std::vector<Crypto::Hash256> follows;
    std::vector<std::uint8_t> content;
  };

  /// The first change it needs that is not here, or nothing once it has been taken.
  [[nodiscard]] std::optional<Crypto::Hash256> TryToTake(const Version& _version) noexcept;
  /// Takes everything that can be taken now that `_change` is here.
  void TakeWhatWaitedFor(const Crypto::Hash256& _change) noexcept;

  Crypto::Hash256 m_object;
  Merge::Map m_map;
  Merge::HeldChanges m_held;
  std::map<Crypto::Hash256, std::uint64_t> m_heights; // of every change that is here
  std::set<Crypto::Hash256> m_heads;
  std::set<Crypto::Hash256> m_unreadable;
  std::map<Crypto::Hash256, WaitingVersion> m_waiting;
  std::multimap<Crypto::Hash256, Crypto::Hash256> m_waitsFor; // from the missing change to one that waits for it
  std::size_t m_waitingBytes = 0;
};

} // namespace Neuron::WorkspaceCore
