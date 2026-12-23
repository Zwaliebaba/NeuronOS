// ObjectStoreCore/NodeKeeper.h
//
// A storage node's store (ADR-082): a byte store of its own, the index over it, and what it does for each call of the
// node's broker (Encoding/NodeCalls.h). It is opened by the first such call, so an installation that is no node has no
// such store.
//
// It keeps an item only if its bytes give its name, counts room for the machine that sent it, and tells a machine only
// of what that machine sent. Nothing else is checked here: who may ask is the broker's to say.
//
// Calls are carried out one after another, and one is answered only once everything it rests on is durable. If the byte
// store fails, the process ends as it does for the object store's own. One that is damaged is left as it is, and every
// call is then answered Busy.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/NodeCalls.h"
#include "ObjectStoreCore/NodeIndex.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How many calls wait at once. What comes on top is told Busy.
inline constexpr std::size_t NODE_CALLS_WAITING_MAX = 64;
/// How much of items that are not whole yet is held (AGENTS.md R16).
inline constexpr std::uint64_t NODE_ASSEMBLY_BYTES_MAX = std::uint64_t{64} << 20u;
inline constexpr std::size_t NODE_ASSEMBLIES_MAX = 32;
/// How long nothing has come for an item before it makes way for another machine's.
inline constexpr std::uint64_t NODE_ASSEMBLY_SILENT_NANOSECONDS = std::uint64_t{30} * 1'000'000'000;
/// How much of a list of key events goes in one answer, except that there is always at least one.
inline constexpr std::size_t NODE_LOG_ANSWER_BYTES_MAX = std::size_t{1} << 20u;

class NodeKeeper
{
public:
  /// A call that was carried out, by the number it was given with.
  struct Served
  {
    std::uint64_t token = 0;
    Encoding::NodeStoreAnswer answer;
  };

  /// The port outlives this.
  explicit NodeKeeper(Platform::Port& _port) noexcept;

  /// Takes an event of the port. False when it is not about this store, and then somebody else's.
  [[nodiscard]] bool Handle(const Platform::Event& _event) noexcept;

  /// Takes a call. Its answer comes from TakeServed, under the same number.
  void Serve(std::uint64_t _token, Encoding::NodeStoreCall&& _call) noexcept;

  /// Carries out what waits, as far as it goes, and hands the port what is to be written.
  void Turn() noexcept;

  /// The answers that may be given now, in the order their calls came.
  [[nodiscard]] std::vector<Served> TakeServed() noexcept;

  /// Why the process has to end, if it has to.
  [[nodiscard]] const std::optional<Platform::PortFault>& Failure() const noexcept;

  [[nodiscard]] const NodeIndex& Index() const noexcept;

private:
  struct Assembly
  {
    Encoding::NodeItemName item;
    std::uint32_t itemBytes = 0;
    std::vector<std::uint8_t> bytes;
    std::uint64_t heardNanoseconds = 0; // when its last piece came, by the monotonic clock
  };
  struct HeldAnswer
  {
    std::uint64_t token = 0;
    std::uint64_t receipt = 0; // the records that have to be durable first
    Encoding::NodeStoreAnswer answer;
  };
  struct AskedPiece
  {
    std::uint64_t token = 0;
    std::uint32_t itemBytes = 0;
  };
  using AssemblyKey = std::pair<Crypto::Hash256, Crypto::Hash256>; // the holding and the sender

  void Open() noexcept;
  void Fail(Platform::PortFault _fault) noexcept;
  /// False when the call has to wait and stays first.
  [[nodiscard]] bool CarryOut(std::uint64_t _token, Encoding::NodeStoreCall& _call) noexcept;
  [[nodiscard]] Encoding::NodeHaveAnswer Have(const Encoding::NodeStoreHave& _have) const noexcept;
  [[nodiscard]] Encoding::NodePutAnswer Put(Encoding::NodeStorePut& _put) noexcept;
  [[nodiscard]] Encoding::NodePutAnswer Keep(const AssemblyKey& _key, const Encoding::NodeStorePut& _put, Assembly&& _assembly) noexcept;
  [[nodiscard]] Encoding::NodeListAnswer List(const Encoding::NodeStoreList& _list) const noexcept;
  [[nodiscard]] Encoding::NodeLogKept KeepLog(const Encoding::NodeStoreKeepLog& _keep) noexcept;
  [[nodiscard]] Encoding::NodeLogReadAnswer ReadLog(const Encoding::NodeStoreReadLog& _read) const noexcept;
  /// What an item would cost this machine, or nothing where it has no room for it.
  [[nodiscard]] bool HasRoom(const Encoding::NodeStorePut& _put, const NodeHeldItem* _held) const noexcept;
  void Queue(const Encoding::NodeRecord& _record) noexcept;
  void Answer(std::uint64_t _token, Encoding::NodeStoreAnswer&& _answer) noexcept;
  void WriteWaiting() noexcept;
  void DropAssembly(const AssemblyKey& _key) noexcept;
  /// Whether there is room for this many more bytes of the machine's item, or for one more item where it is zero, after
  /// items that were left made way.
  [[nodiscard]] bool MakeRoom(const AssemblyKey& _key, std::size_t _bytes) noexcept;

  Platform::Port& m_port;
  std::optional<Platform::StoreId> m_store;
  std::optional<Platform::PortFault> m_failure;
  NodeIndex m_index;
  bool m_isOpen = false;
  bool m_isDamaged = false;
  bool m_isFull = false;
  bool m_isFlushing = false;
  std::deque<std::pair<std::uint64_t, Encoding::NodeStoreCall>> m_calls;
  std::deque<std::vector<std::uint8_t>> m_waiting; // records the port was not handed yet
  std::uint64_t m_writtenCount = 0;
  std::uint64_t m_durableCount = 0;
  std::map<AssemblyKey, Assembly> m_assemblies;
  std::uint64_t m_assemblyBytes = 0;
  std::deque<AskedPiece> m_askedPieces; // of the port, which gives them in this order
  std::deque<HeldAnswer> m_answers;     // their receipts never go down
};

} // namespace Neuron::ObjectStoreCore
