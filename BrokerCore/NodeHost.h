// BrokerCore/NodeHost.h
//
// A storage node, as the broker of a machine without an identity runs it (ADR-082). It carries what machines ask over
// their sessions to BrokerCore/NodeServing.h, which decides who is served what, carries that one's calls to the node's
// store in the object store's process, and the answers back. It keeps the list of the machines the node serves, which
// whoever runs the node sets at this machine's own screen, through the backup desk of the owner's door.
//
// A machine is a node once its list names a machine. Until then it takes nothing from anyone.
#pragma once

#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/NodeServing.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/TrustedClock.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/ServedMachines.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Session/SessionEvent.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long the node's store has for one call before the machine that asked is left without an answer.
inline constexpr std::uint64_t NODE_STORE_CALL_NANOSECONDS = std::uint64_t{60} * NANOSECONDS_PER_SECOND;
/// How often the node looks whether each machine that holds a reader's place still has a permission and a connection.
/// A permission that ended frees its place within this time, whether or not anyone asks anything.
inline constexpr std::uint64_t NODE_READER_LOOK_NANOSECONDS = std::uint64_t{5} * NANOSECONDS_PER_SECOND;

class NodeHost
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;

  /// All of them outlive this. `_known` are the machines this one was told the keys of, which stay peers beside those
  /// it serves.
  NodeHost(Platform::Port& _port, Neighbor& _store, PeerSessions& _sessions, const TrustedClock& _clock, const MachineSigner& _signer,
           std::span<const Encoding::KnownMachine> _known) noexcept;

  NodeHost(const NodeHost&) = delete;
  NodeHost& operator=(const NodeHost&) = delete;

  /// Reads the list from the store. Until it is read nobody is served.
  void Start() noexcept;
  /// Whether the list names a machine.
  [[nodiscard]] bool IsNode() const noexcept;
  /// Whether this machine can say now whom it serves: its list was read, and no other is on its way to the store. Until
  /// then it may be a node, so it becomes no device.
  [[nodiscard]] bool IsSettled() const noexcept;
  /// Whether it stores for that identity and can't say now what the identity's log holds.
  [[nodiscard]] bool IsLogUnread(const Crypto::Hash256& _holding) const noexcept;

  /// Whether strangers may come although no machine is served yet: while the person has an introduction open
  /// (BrokerCore/Introducing.h). A stranger is a reader, as at any node, and is told nothing.
  void LetStrangersIn(bool _isLet) noexcept;
  /// The list as it stands, and nothing before it was read.
  [[nodiscard]] const Encoding::ServedMachines& Served() const noexcept;
  /// The log this node holds of an identity it stores for, if it was read.
  [[nodiscard]] const KeyLog* LogOf(const Crypto::Hash256& _holding) const noexcept;
  /// Whether the machine holds a reader's place by a permission that was taken.
  [[nodiscard]] bool IsReaderKept(const Crypto::Hash256& _machine) const noexcept;

  /// What a machine asked over its session.
  void OnRequest(Session::RequestArrived&& _request, Encoding::PeerBackup&& _asked) noexcept;
  /// What the person asks at this machine's backup desk. The answer is given once.
  void Ask(std::span<const std::uint8_t> _body, OnAnswer&& _onAnswer) noexcept;
  /// Machines this one is to reach by their keys besides: the nodes a recovery reads (BrokerCore/Recovering.h).
  void KnowAlso(std::span<const Encoding::KnownMachine> _machines) noexcept;
  void Turn() noexcept;
  /// When Turn is to be called next although nothing arrived, by the monotonic clock.
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  void Use(Encoding::ServedMachines&& _served) noexcept;
  void TellSessions() noexcept;
  void Keep(Encoding::ServedMachines&& _served, OnAnswer&& _onAnswer) noexcept;
  /// Answers the list, with how much of its room each machine has used, which the store says.
  void ListServed(OnAnswer&& _onAnswer) noexcept;
  void CallStore(NodeServing::StoreCall&& _call) noexcept;
  void LookAtReaders() noexcept;

  Platform::Port& m_port;
  Neighbor& m_store;
  PeerSessions& m_sessions;
  const TrustedClock& m_clock;
  const MachineSigner& m_signer;
  std::vector<Encoding::KnownMachine> m_known;
  NodeServing m_serving;
  Encoding::ServedMachines m_served;
  bool m_isRead = false;
  bool m_isKeeping = false; // a new list is on its way to the store
  bool m_isLettingStrangersIn = false;
  struct Asked
  {
    Session::Exchange exchange;
    Session::PeerName peer;
    bool isPermit = false;
  };
  std::map<std::uint64_t, Asked> m_asked; // by the number each was handed on with; as many as the sessions let wait
  std::uint64_t m_askedCount = 0;
  /// The machines on no list whose permission was taken, and that make way for no stranger while it holds. As many as
  /// readers have connections (Session/PeerName.h).
  std::set<Crypto::Hash256> m_keptReaders;
  std::uint64_t m_nextLookNanoseconds = Platform::WAIT_FOREVER;
};

} // namespace Neuron::BrokerCore
