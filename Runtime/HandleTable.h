// Runtime/HandleTable.h
//
// The handles one component holds (Design/Components.md, "Handles and protocol state" and "What a call carries";
// ADR-046; AGENTS.md R19, R27). A handle is a number, and means something only in the table of the component it was
// handed to. What it leads to is an Endpoint, and the state of the handle's protocol is the endpoint's: a handle that
// is lent is a second number, in another component's table, for the same endpoint, so what is done through one is
// seen through the other.
//
// Numbers are never used twice. A number below the next one that is not in the table named a handle once: it was
// closed, lent for a call that is over, or given away.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace Neuron::Runtime
{

/// What a handle is bound to.
enum class ImportTarget : std::uint32_t
{
  Component, // an interface another component of the instance exports: a fused link
  Provided   // an interface the program that embeds the runtime provides
};

/// The far side of one handle. A component names what it needs, and whoever starts the instance, or passes it a
/// handle, says here what it gets: the runtime looks nothing up by name (AGENTS.md R19).
struct ImportBinding
{
  ImportTarget target = ImportTarget::Provided;
  std::uint32_t index = 0;          // which component of the instance, or which of the provided interfaces
  std::uint32_t interfaceIndex = 0; // Component: the exported interface's place in that component's list. Provided: zero
  std::uint64_t tag = 0;            // Provided: whatever the embedding program tells two handles of one interface apart by
};

/// A write whose outcome is unknown, as `retryi` and `lookupi` are held against it (Design/Failure.md, "Intents and safe retries").
/// The message is kept whole, so that two calls are the same when their bytes are and nothing rests on a hash.
struct UnresolvedWrite
{
  std::uint32_t operation = 0;
  std::vector<std::uint8_t> message;
  std::vector<std::uint64_t> endpointIds; // of the handles the call passed, in order
  std::uint64_t entryNumber = 0;          // which call into the instance it was made while serving
  std::uint64_t callNumber = 0;           // and its place among the calls made meanwhile
  bool isRetryAllowed = true;             // false after *needs checking*, which leaves the lookup
  std::uint32_t detail = 0;               // of the last outcome
};

/// What a handle leads to.
struct Endpoint
{
  std::uint64_t id = 0; // unlike every other of the instance's, from 1
  ImportBinding binding;
  std::uint8_t state = 0;                      // of the protocol; STATE_CLOSED once it is closed
  std::unique_ptr<UnresolvedWrite> unresolved; // null when there is none; otherwise the handle allows only a retry or a lookup
  std::uint64_t heldBy = 0;                    // the endpoint with an unresolved write that passed this handle, or zero
};

enum class HandleHolding : std::uint32_t
{
  Own,    // the component's for good
  Lent,   // until the call it came with is over
  Pending // given with the call being served, and the component's own once that call is done
};

struct Handle
{
  std::shared_ptr<Endpoint> endpoint;
  std::uint32_t interfaceIndex = 0; // of an interface of the component's own list that is the handle's
  HandleHolding holding = HandleHolding::Own;
  bool isImport = false; // handed over at the start. It keeps its place when it is closed, and counts against no ceiling
};

class HandleTable
{
public:
  /// `_receivedCountMax` is the most handles the component may hold beside those of its imports (AGENTS.md R16).
  explicit HandleTable(std::uint32_t _receivedCountMax) noexcept;

  /// The handle of this number, or null. Good until the handle is removed.
  [[nodiscard]] Handle* Find(std::uint64_t _number) noexcept;

  /// True when the number has named a handle of this table, whether or not it still does.
  [[nodiscard]] bool WasHanded(std::uint64_t _number) const noexcept;

  [[nodiscard]] bool HasRoomFor(std::uint64_t _count) const noexcept;

  /// The number the next handle gets. Those after it follow on.
  [[nodiscard]] std::uint64_t NextNumber() const noexcept;

  /// The caller has asked HasRoomFor, unless the handle is an import's.
  void Add(Handle _handle) noexcept;

  void Remove(std::uint64_t _number) noexcept;

private:
  std::map<std::uint64_t, Handle> m_handles;
  std::uint64_t m_nextNumber = 1;
  std::uint32_t m_receivedCount = 0;
  std::uint32_t m_receivedCountMax = 0;
};

} // namespace Neuron::Runtime
