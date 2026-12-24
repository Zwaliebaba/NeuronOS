// BrokerCore/NodeServing.h
//
// What a storage node's broker does with what a machine asks of it (ADR-082). It decides who may ask what: the machines
// on the node's list, each in its own holding, and a machine on no list that shows a root key's permission to read. The
// holding's bytes are the object store's (ObjectStoreCore/NodeKeeper), which is asked with calls that this makes and is
// told the answers of. The key events of a holding are taken here, one by one, as a device takes them, since a permission
// is judged against them.
//
// Nothing here touches a port or a session: whoever owns this carries the requests in, the calls to the store out and
// the answers back.
#pragma once

#include "BrokerCore/BackupPermits.h"
#include "BrokerCore/KeyLog.h"
#include "Crypto/Hash256.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/ServedMachines.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How many machines read with a permission at one time, and how many requests wait while a holding's log is read
/// (AGENTS.md R16). One more is not served.
inline constexpr std::size_t NODE_READERS_MAX = 8;
inline constexpr std::size_t NODE_WAITING_MAX = 64;

class NodeServing
{
public:
  /// `_node` is the name of this machine's own keys, which a permission names.
  explicit NodeServing(const Crypto::Hash256& _node) noexcept;

  NodeServing(const NodeServing&) = delete;
  NodeServing& operator=(const NodeServing&) = delete;

  /// The list as whoever runs the node keeps it now. A holding that is new is read from the store before it is served.
  void SetList(std::span<const Encoding::ServedMachine> _list) noexcept;

  /// What a machine asks, by the name of the keys it showed for its session. `_token` comes back with the answer.
  void Ask(std::uint64_t _token, const Crypto::Hash256& _machine, Encoding::NodeRequest&& _request, std::uint64_t _nowNanoseconds) noexcept;
  /// The machine's session is over.
  void Forget(const Crypto::Hash256& _machine) noexcept;

  /// Whether the machine reads with a permission that is still good. One that is on no list and does not is a stranger.
  [[nodiscard]] bool IsReader(const Crypto::Hash256& _machine, std::uint64_t _nowNanoseconds) noexcept;
  /// Whether the list names the machine.
  [[nodiscard]] bool IsListed(const Crypto::Hash256& _machine) const noexcept;

  struct StoreCall
  {
    std::uint64_t call = 0;
    Encoding::NodeStoreCall request;
  };
  [[nodiscard]] std::vector<StoreCall> TakeStoreCalls() noexcept;
  /// What the store answered a call, or nothing if it could not be asked or did not answer as agreed.
  void OnStoreAnswer(std::uint64_t _call, std::optional<Encoding::NodeStoreAnswer>&& _answer) noexcept;

  struct Answer
  {
    std::uint64_t token = 0;
    /// Without one the machine is told nothing and its connection ends.
    std::optional<Encoding::NodeAnswer> answer;
  };
  [[nodiscard]] std::vector<Answer> TakeAnswers() noexcept;

  /// The log of a holding, if the list has it and it was read.
  [[nodiscard]] const KeyLog* LogOf(const Crypto::Hash256& _holding) const noexcept;

private:
  struct Waiting
  {
    std::uint64_t token = 0;
    Crypto::Hash256 machine{};
    Encoding::NodeRequest request;
    std::uint64_t nowNanoseconds = 0;
  };
  struct Holding
  {
    Holding(const Crypto::Hash256& _identity, std::uint64_t _life) noexcept
      : log(_identity),
        life(_life)
    {
    }
    KeyLog log;
    /// Which of the logs this node has had for the holding. A log that is read again is another one: its revisions begin
    /// anew, and what was judged against the one before was not judged against it.
    std::uint64_t life = 0;
    std::set<Crypto::Hash256> kept;          // the events the store holds, by name
    std::optional<Crypto::Hash256> lastRead; // the last of the store's events that was read at the start
    bool isRead = false;
    bool isReading = false; // the store is being asked for the next of them
    bool isKeeping = false; // events are on their way to the store
    std::deque<Waiting> waiting;
  };
  struct Reader
  {
    Crypto::Hash256 holding{};
    std::vector<std::uint8_t> permit;
    std::vector<std::uint8_t> signatures;
    std::uint64_t expiresAtNanoseconds = 0;
    std::uint64_t life = 0;     // of the log it was last judged against,
    std::uint64_t revision = 0; // and that log's revision then
  };
  /// What a call to the store was made for.
  struct Open
  {
    Crypto::Hash256 holding{};
    std::uint64_t life = 0;             // of the holding's log when the call was made
    std::optional<std::uint64_t> token; // the request that waits for it, if any
    std::vector<Encoding::RecordVerdict> verdicts;
    std::vector<Crypto::Hash256> keptNames;
    KeyLog::SpentEvents spent;
    bool isStartRead = false;
    bool isKeepLog = false;
  };

  void Serve(Waiting&& _asked) noexcept;
  void ServeWriter(const Encoding::ServedMachine& _entry, Holding& _holding, Waiting&& _asked) noexcept;
  void ServeReading(const Crypto::Hash256& _holdingName, Waiting&& _asked) noexcept;
  void ShowPermit(Waiting&& _asked) noexcept;
  /// Answers the name of the identity whose number the machine shows it knows, or ends the connection (ADR-131).
  void ShowProof(Waiting&& _asked) noexcept;
  void PutLog(const Crypto::Hash256& _holdingName, Holding& _holding, std::uint64_t _token, const Encoding::NodeLogPut& _put) noexcept;
  void ReadOn(const Crypto::Hash256& _holdingName, Holding& _holding) noexcept;
  /// Forgets the holding's log and reads it from the store again. Until it is read, what is asked waits.
  void ReadAgain(const Crypto::Hash256& _holdingName) noexcept;
  void OnStartRead(const Crypto::Hash256& _holdingName, Holding& _holding, const Encoding::NodeLogReadAnswer* _read) noexcept;
  void OnLogKept(Holding& _holding, Open&& _open, bool _isKept, Encoding::NodeStatus _status) noexcept;
  /// Whether the request may be served now. If the holding's log is still being read it waits, or is ended for lack of room.
  [[nodiscard]] bool IsReadOrWaits(const Crypto::Hash256& _holdingName, Holding& _holding, Waiting& _asked) noexcept;
  void CallStore(Open&& _open, Encoding::NodeStoreCall&& _call) noexcept;
  void End(std::uint64_t _token) noexcept;
  void Give(std::uint64_t _token, Encoding::NodeAnswer&& _answer) noexcept;
  [[nodiscard]] const Encoding::ServedMachine* FindEntry(const Crypto::Hash256& _machine) const noexcept;
  [[nodiscard]] Holding* FindHolding(const Crypto::Hash256& _holding) noexcept;
  [[nodiscard]] bool IsStillGood(const Crypto::Hash256& _machine, Reader& _reader, std::uint64_t _nowNanoseconds) noexcept;

  Crypto::Hash256 m_node;
  std::map<Crypto::Hash256, Encoding::ServedMachine> m_list; // by the name of each entry's keys
  std::map<Crypto::Hash256, std::unique_ptr<Holding>> m_holdings;
  std::map<Crypto::Hash256, Reader> m_readers; // by machine
  std::map<std::uint64_t, Open> m_open;        // by call
  std::uint64_t m_callCount = 0;
  std::uint64_t m_lifeCount = 0;
  std::vector<StoreCall> m_calls;
  std::vector<Answer> m_answers;
};

} // namespace Neuron::BrokerCore
