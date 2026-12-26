// BrokerCore/Recovering.h
//
// How a machine that is no device of anyone's comes back as a device of an identity whose devices are all lost
// (ADR-083, "Coming back"). The person has a root key and what they wrote down: the number of the identity, and where
// each storage node is with its number. Nothing else is needed, and nothing here is believed because a node said it.
//
// It is a conversation at the backup desk, in which the root key signs twice, somewhere else:
//
//   1. AskBeginRecovery has the number of the identity and, for each node, its address and its number (ADR-131). It
//      names no root key. The machine dials each address and takes only a node whose keys give the number. It shows the
//      node that it knows the identity number, is told the name of the identity and the public halves of its root keys,
//      and holds that name against the number. The request answers at once, and the same request asked again says how
//      far the search is. Its last answer is one permission to read for each node (Encoding/BackupMessages.h,
//      BackupPermit), good for this machine's keys, at that node, for three days, and the root keys the nodes named,
//      which nothing has judged yet: they say which security key to ask, and a wrong one signs a permission no node takes.
//   2. AskReadBackup hands the signed permissions back. The machine reads the identity's key events at the nodes and
//      judges them by the identity's name alone: an event counts only if the root keys of that inception lead to it.
//      A node can hold events back, and can add none. Then it writes the event that adds this machine as a home device.
//   3. AskRecover hands that event back signed. The machine keeps the log, its keys as a device's and a note of where
//      the backup is (Encoding/RecoveryNote.h), in the way a machine that joins does (BrokerCore/Adopting.h), and the
//      broker starts again as a device that only reads until the backup is judged (BrokerCore/Restoring.h).
//
// AskStopRecovery ends it at any time before the third step keeps anything. The machine is then as it was before, but
// that it still knows the nodes it read by their keys until its broker starts again, which gives them nothing.
//
// All of it is in memory until the third step: a power cut before then loses a conversation and no more. The third step
// is the store's commits, in parts, and one that was cut short is begun again from the first step and skips what is held.
//
// Not built: a contested identity, where the fallback key signs beside the root key (ADR-082). The permission it
// writes names no fallback key, so a node refuses it once the identity is contested.
#pragma once

#include "BrokerCore/Adopting.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/NodeHost.h"
#include "BrokerCore/NodeReader.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/TrustedClock.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RootKeyDesk.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::BrokerCore
{

class Recovering
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;

  /// All of them outlive this. The node host is told of the nodes, so that the sessions know them by their keys.
  Recovering(Platform::Port& _port, Neighbor& _store, PeerSessions& _sessions, NodeHost& _node, const TrustedClock& _clock,
             const MachineSigner& _signer, const KeyLock& _lock) noexcept;

  Recovering(const Recovering&) = delete;
  Recovering& operator=(const Recovering&) = delete;

  /// Whether a request at the backup desk is one of these.
  [[nodiscard]] static bool IsAskedHere(const Encoding::BackupRequest& _request) noexcept;
  void Ask(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept;
  /// The root keys that the nodes named, none of them judged.
  [[nodiscard]] std::vector<Encoding::KeyGroup> RootKeys() const noexcept;
  /// Whether a root key has to sign exactly this now for the recovery to go on.
  [[nodiscard]] bool IsPrepared(Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey,
                                std::span<const std::uint8_t> _record) const noexcept;
  /// The store was asked to keep this machine as a device: the broker starts again and reads what is there.
  [[nodiscard]] bool HasEnded() const noexcept;
  /// A recovery was begun and has not failed. Nothing else that makes this machine a device may begin meanwhile.
  [[nodiscard]] bool IsUnderWay() const noexcept;

private:
  struct Attempt
  {
    Encoding::AskBeginRecovery asked;               // as it was asked, so that the same request again is known
    std::vector<Encoding::SoughtNode> sought;       // the backup node, then the checkpoint if there is one
    std::uint64_t serial = 0;                       // so that an answer to an attempt before this one finds nobody
    Crypto::Hash256 identity{};                     // as the first node named it, held against the number
    std::vector<Encoding::KeyGroup> rootKeys;       // as the nodes named them, each once, handed on unjudged
    Crypto::Hash256 rootKey{};                      // the one that signed the first permission, once it came back
    std::vector<Encoding::NamedNode> nodes;         // the backup node, then the checkpoint if there is one
    std::vector<std::vector<std::uint8_t>> permits; // what the root key signs, in that order
    std::vector<std::unique_ptr<NodeReader>> readers;
    Encoding::RecoveryStage stage = Encoding::RecoveryStage::FindingNodes;
    Encoding::BackupTrouble trouble = Encoding::BackupTrouble::None;
    std::optional<Encoding::NodeRole> troubleAt;               // which node a failed search failed at
    std::vector<Encoding::SignedRecord> events;                // what the nodes hold of the log, then what of it is kept
    std::vector<std::vector<Encoding::SignedRecord>> eventsOf; // while reading: what each node gave, in the order of `readers`
    std::unique_ptr<KeyLog> log;                               // judged from `events`
    std::vector<std::uint8_t> addDevice;                       // the event to sign
  };

  void Begin(const Encoding::AskBeginRecovery& _asked, OnAnswer&& _onAnswer) noexcept;
  /// Looks for the next node that is not found yet, or writes the permissions when all are.
  void Seek() noexcept;
  void ShowProof(std::uint64_t _serial) noexcept;
  void TakeName(const Encoding::KeyGroup& _keys, const Encoding::NodeProofAnswer& _named) noexcept;
  void WritePermits() noexcept;
  void FailSeeking(Encoding::BackupTrouble _trouble, std::string_view _why) noexcept;
  [[nodiscard]] bool IsSeeking(std::uint64_t _serial) const noexcept;
  void Read(const Encoding::AskReadBackup& _asked, OnAnswer&& _onAnswer) noexcept;
  void ReadLogOf(std::size_t _node) noexcept;
  void Prepare() noexcept;
  void Recover(const Encoding::AskRecover& _asked, OnAnswer&& _onAnswer) noexcept;
  void Fail(Encoding::BackupTrouble _trouble, std::string_view _why) noexcept;
  [[nodiscard]] Encoding::RecoveryState State() const noexcept;

  Platform::Port& m_port;
  PeerSessions& m_sessions;
  NodeHost& m_node;
  const TrustedClock& m_clock;
  const MachineSigner& m_signer;
  Adopting m_adopting;
  std::optional<Attempt> m_attempt;
  std::uint64_t m_attemptCount = 0;
  bool m_hasEnded = false;
};

/// What of a log a machine keeps when it becomes a device with a commit of its own, and that log judged: no
/// suspension, which is an item of its signer's chain and comes with that chain, nothing that does not count, and
/// nothing that rests on an event left out. In an order in which each event rests on those before it.
struct SettledLog
{
  std::unique_ptr<KeyLog> log;
  std::vector<Encoding::SignedRecord> events;
};
[[nodiscard]] SettledLog SettleLog(const Crypto::Hash256& _identity, std::span<const Encoding::SignedRecord> _events) noexcept;

} // namespace Neuron::BrokerCore
