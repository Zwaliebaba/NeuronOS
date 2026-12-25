// RuntimeServiceCore/TaskPinning.h
//
// Which tasks are to stay on this device for when no other can be reached (Design/Objects.md, "Where data lives";
// ADR-117). It tells the object store, follows whether each could be gone on with here, and asks the broker for the keys
// that a task still lacks.
//
// The store keeps no record of what it was told, and lets nothing go until it was told in its present life. So nothing is
// stated before the workspace was read, however long that takes: an empty list would let everything go.
//
// It touches no port and reads no clock, like the core and the host of the workspace beside it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "RuntimeServiceCore/CallBook.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// How much of a cache device's disk is for chunks: those of pinned tasks, and what was used last. Both are guesses, and
/// the person is to choose them later. A home device's store keeps everything whatever they are.
inline constexpr std::uint64_t PINNED_CONTENT_BYTES_MAX = std::uint64_t{8} << 30u;
inline constexpr std::uint64_t RECENT_CONTENT_BYTES_MAX = std::uint64_t{2} << 30u;

/// How long after the first refusal a missing key is asked for again. Each time after that it is twice as long, up to the
/// second of these. Hearing from another device brings the next time forward, but not to before the first.
inline constexpr std::uint64_t KEY_ASK_NANOSECONDS_MIN = 10'000'000'000;
inline constexpr std::uint64_t KEY_ASK_NANOSECONDS_MAX = 600'000'000'000;

/// Keys that are asked for at once.
inline constexpr std::size_t KEY_ASKS_MAX = 4;

/// A task that is not finished, and every object it needs here: itself, its body, what it owns, the apps it uses, and what
/// of the workspace leads to it.
/// R8: a public aggregate, so plain fields.
struct TaskToPin
{
  Crypto::Hash256 task{};
  std::set<Crypto::Hash256> objects;

  bool operator==(const TaskToPin&) const = default;
};

class TaskPinning
{
public:
  /// The calls outlive this. `_onChange` hears of each task that is known to stand another way.
  TaskPinning(CallBook& _calls, std::function<void(const Crypto::Hash256&)> _onChange) noexcept;

  /// The workspace itself, as if it were a task, and then every task that is not finished, the one that matters most first,
  /// each once. Said only once the workspace was read, and again whenever it may have changed. An empty list changes
  /// nothing: it says that there is no workspace here.
  void OnTasks(const std::vector<TaskToPin>& _tasks) noexcept;

  /// The store said that a task became ready, or is ready no longer.
  void OnOfflineStateChanged(const Crypto::Hash256& _task) noexcept;
  /// Another device was heard from, so a key may be had now.
  void OnDeviceHeard() noexcept;

  /// How a task stands, as the store said last. Nothing where it has not said yet, and for a task that was left out because
  /// there are too many or it has too many objects: neither is ready.
  [[nodiscard]] const Encoding::OfflineStateRead* StateOf(const Crypto::Hash256& _task) const noexcept;

  void OnTime() noexcept;
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

private:
  struct Followed
  {
    std::optional<Encoding::OfflineStateRead> read;
    bool isAsked = false;
    bool isStale = false; // asked for again once the answer that is out has come
  };
  struct KeyAsk
  {
    Crypto::Hash256 object{};
    std::uint64_t waitNanoseconds = 0; // before the next time; zero before the first
    std::uint64_t endedNanoseconds = 0;
    std::uint64_t dueNanoseconds = 0;
    bool isAsked = false;
  };

  void State() noexcept;
  void Read(const Crypto::Hash256& _task) noexcept;
  void TakeRead(const Crypto::Hash256& _task, std::optional<Encoding::OfflineStateRead> _read) noexcept;
  /// Forgets the keys that no task lacks any more, and takes up those that one does.
  void FindMissingKeys() noexcept;
  void AskForKeys() noexcept;

  CallBook& m_calls;
  std::function<void(const Crypto::Hash256&)> m_onChange;
  std::optional<Encoding::StatePinned> m_wanted; // nothing before the workspace was read
  std::optional<Encoding::StatePinned> m_stated; // as the store took it last
  bool m_isStating = false;
  std::uint64_t m_stateAtNanoseconds = 0; // when what failed is tried again
  std::uint64_t m_readAtNanoseconds = 0;  // when what is on its way is looked at again
  std::map<Crypto::Hash256, Followed> m_tasks;
  std::map<Crypto::Hash256, KeyAsk> m_keys; // by epoch
};

} // namespace Neuron::RuntimeServiceCore
