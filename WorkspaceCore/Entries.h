// WorkspaceCore/Entries.h
//
// The keys of the workspace, of a task's body and of a folder (ADR-087). A key is a byte that says what it is, and
// then a hash or a text. A reader leaves alone a key it does not know and a value that is not what the key says: a
// newer build may have written it, and an edit of this build keeps it.
#pragma once

#include "Crypto/Hash256.h"
#include "Merge/Value.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::WorkspaceCore
{

/// The kinds of merge object this library reads, as an object's creation states them. 3 is a task and 4 an app.
inline constexpr std::uint32_t WORKSPACE_OBJECT_TYPE = 5;
inline constexpr std::uint32_t TASK_BODY_OBJECT_TYPE = 6;
inline constexpr std::uint32_t FOLDER_OBJECT_TYPE = 8;

/// The first byte of a key. The numbers are part of what is stored and never change. The workspace and a folder have
/// names, and the workspace has tasks and 9 to 12; the rest is a task body's.
enum class EntryKind : std::uint8_t
{
  Task = 1,
  Name = 2,
  Goal = 3,
  OwnedObject = 4,
  Reference = 5,
  App = 6,
  Agent = 7, // kept for P29
  Finished = 8,
  Machines = 9, // the three of the workspace's that placement goes by (WorkspaceCore/PlacementChoices.h)
  ChosenMachine = 10,
  RankingWeights = 11,
  WrittenDown = 12 // WorkspaceCore/WrittenDown.h
};

[[nodiscard]] Merge::Value KeyOf(EntryKind _kind) noexcept;
[[nodiscard]] Merge::Value KeyOf(EntryKind _kind, std::span<const std::uint8_t> _rest) noexcept;

/// The hash that `_bytes` are, or nothing where they are not 32 bytes or are all zeros.
[[nodiscard]] std::optional<Crypto::Hash256> HashIn(std::span<const std::uint8_t> _bytes) noexcept;

/// The hashes in the document's keys of this kind, in ascending order.
[[nodiscard]] std::vector<Crypto::Hash256> HashesOf(const MergeDocument& _document, EntryKind _kind) noexcept;
/// The hashes a key shows, in ascending order and each once.
[[nodiscard]] std::vector<Crypto::Hash256> HashesAt(const MergeDocument& _document, Merge::ValueView _key) noexcept;

} // namespace Neuron::WorkspaceCore
