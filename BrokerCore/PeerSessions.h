// BrokerCore/PeerSessions.h
//
// The sessions with your other devices, and the way to them through the network gate (ADR-050, ADR-052). Requests go
// out and their answers come back by continuation, and what another device asks is handed to one handler.
//
// The device that a session names has proved that it is there (ADR-074). A call still carries a signature of its own, because
// what it did has to be shown to others later (AGENTS.md R26).
//
// A session is also made with a machine that is no device of yours and that you know by its key (ADR-124). Such a
// machine is named by its keys and never by a device, it is found at the address that was kept with its key, and what
// it may ask is another list than a device's (BrokerCore/TakenMessages.h).
//
// Where a device of yours is, is kept in a book of its own (BrokerCore/AddressBook.h, ADR-140). A request to a device
// that is there joins its connection. One to a device that is not there begins a try only when the book lets it, so a
// device that is away costs next to nothing, whoever asks for it and however often.
#pragma once

#include "BrokerCore/AddressBook.h"
#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/SessionProofs.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/PeerAddress.h"
#include "Platform/Port.h"
#include "Session/Endpoint.h"
#include "Session/PeerName.h"
#include "Session/Randomness.h"
#include "Session/SessionEvent.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The port's generator, as the session asks for it.
class PortRandomness final : public Session::Randomness
{
public:
  explicit PortRandomness(Platform::Port& _port) noexcept;
  [[nodiscard]] bool Fill(std::span<std::uint8_t> _outBytes) noexcept override;

private:
  Platform::Port& m_port;
};

/// How a machine that asks to join names the device it asks: it can't know who that is (Session/PeerName.h).
inline constexpr Session::PeerName APPROVER{.kind = Session::PeerKind::Pairing, .name = {}};
/// How a device names the machine it asks to store for it, which it can't name either (ADR-131).
inline constexpr Session::PeerName INTRODUCED{.kind = Session::PeerKind::Introduced, .name = {}};

class PeerSessions
{
public:
  /// How a request ended. Its bytes are the answer's, and there are none unless it was answered.
  using OnEnded = std::function<void(Session::RequestOutcome, std::vector<std::uint8_t>&&)>;
  using OnReached = std::function<void(bool)>;
  using OnRequest = std::function<void(Session::RequestArrived&&)>;

  /// `_peerAddress` is the address the installation was started with, if any: somebody of yours may be there, and
  /// the session that is made there says who. The port, the gate and what `_self` points to outlive this.
  PeerSessions(Platform::Port& _port, Neighbor& _gate, const SessionSelf& _self, const std::optional<Encoding::PeerAddress>& _peerAddress,
               OnRequest&& _onRequest) noexcept;

  // The endpoint holds references to the generator and the proofs.
  PeerSessions(const PeerSessions&) = delete;
  PeerSessions& operator=(const PeerSessions&) = delete;

  /// The devices that are yours now. Every request to another ends, and nothing more is taken from it.
  void SetPeers(std::span<const Crypto::Hash256> _devices) noexcept;
  /// The machines that are known by their keys now, each with its address. One that is no longer among them is cut off
  /// like a device that is no longer yours. Call SetPeers again when the log comes to name a device: keys the log names
  /// are a device's from then on, and no machine's.
  void SetMachines(std::span<const Encoding::KnownMachine> _machines) noexcept;
  /// The machines that are not yours and that a person wrote down, each with its address (ADR-093).
  void SetOutside(std::span<const Encoding::OutsideMachine> _machines) noexcept;
  /// Whether a machine of these keys can be one (BrokerCore/SessionProofs.h).
  [[nodiscard]] bool MayBeOutside(const Crypto::Hash256& _machineKeys) const noexcept;
  /// Whether a person wrote it down as one, whatever else it is.
  [[nodiscard]] bool IsWrittenDownAsOutside(const Crypto::Hash256& _machineKeys) const noexcept;
  /// While quiet, no device of the identity is asked or reached: a device that came back from a backup and only reads
  /// (ADR-083). Machines known by their keys, which the storage nodes are, are asked as ever. No machine that is not yours
  /// is.
  void SetQuiet(bool _isQuiet) noexcept;

  /// Whether there is any way to any device: an address of one, or the one the installation was started with.
  [[nodiscard]] bool HasAddress() const noexcept;
  /// The addresses the store kept. Before the first request.
  void LoadAddresses(const Encoding::DeviceAddresses& _kept) noexcept;
  /// The devices that are yours and not removed. What is known of any other is forgotten.
  void KeepAddressesOf(std::span<const Crypto::Hash256> _devices) noexcept;
  /// A device of yours passed on where it saw others. Each is a hint for a device this one may dial, and nothing more:
  /// it is tried after the address this device saw itself.
  void HearAddresses(const Crypto::Hash256& _teller, std::span<const Encoding::AddressOfDevice> _addresses) noexcept;
  /// The book as it is to be kept, once after each change to it.
  [[nodiscard]] std::optional<Encoding::DeviceAddresses> TakeAddressesToKeep() noexcept;
  [[nodiscard]] bool HasAddressesToKeep() const noexcept;
  /// What was taken could not be kept, and is to be taken again.
  void KeepAddressesAgain() noexcept;

  /// False when the request was not taken, and then nothing was sent and nothing follows.
  [[nodiscard]] bool Ask(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                         OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool Reach(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  /// Why a request to a device was not taken: nothing is on its way to the device, so it is away as far as this one
  /// knows, and is not tried again yet. Otherwise there was no room for the request.
  [[nodiscard]] bool IsAway(const Crypto::Hash256& _device) const noexcept;
  /// The same with a machine that is known by its key, named by its keys. False also when it is not known.
  [[nodiscard]] bool AskMachine(const Crypto::Hash256& _machine, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool ReachMachine(const Crypto::Hash256& _machine, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  /// The same with a machine that is not yours. Whoever may ask one anything is stated in BrokerCore/Outside.h.
  [[nodiscard]] bool AskOutside(const Crypto::Hash256& _machine, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                OnEnded&& _onEnded) noexcept;
  /// At a device: lets whoever dials be a peer of the pairing kind, or ends that and every such session (ADR-076).
  void OpenPairing(bool _isOpen) noexcept;
  /// The machine of this name showed that it is the one the pairing was opened for: no stranger takes its place.
  void KeepPairingPeer(const Crypto::Hash256& _machine) noexcept;
  /// At a storage node: lets whoever dials be a peer of the reader kind, or ends that and every such session (ADR-082).
  void OpenReading(bool _isOpen) noexcept;
  /// The machine of this name showed a permission that was taken: no stranger takes its place.
  void KeepReader(const Crypto::Hash256& _machine) noexcept;
  /// That reader is none any more: its connections end and its place is free. It may come again as any stranger may.
  void DismissReader(const Crypto::Hash256& _machine) noexcept;
  [[nodiscard]] bool IsReaderConnected(const Crypto::Hash256& _machine) const noexcept;
  /// Whether a device of yours has a session here as a locked one (ADR-144), and none as a device. A locked device is
  /// never dialed: it comes, and what is asked of it goes over the session it made.
  [[nodiscard]] bool IsLockedThere(const Crypto::Hash256& _device) const noexcept;
  /// Begins a try for a device that has no session as itself, where the address book lets one begin, and asks
  /// nothing of it. A device that is found ends the session it has here as a locked one.
  void LookFor(const Crypto::Hash256& _device) noexcept;
  /// Asks it over that session. False without one, and then nothing follows. What comes back is a store's answer to a
  /// round of sync and nothing else, and nothing in it is believed for having come from that device.
  [[nodiscard]] bool AskLocked(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                               OnEnded&& _onEnded) noexcept;
  /// The devices that are told when they come (ADR-144): suspended or removed. Each may come as one that is told, and
  /// as nothing more. This end does not dial them.
  void SetAwaitingNews(std::span<const Crypto::Hash256> _devices) noexcept;
  /// Whether one of them has a session here now.
  [[nodiscard]] bool IsThereForNews(const Crypto::Hash256& _device) const noexcept;
  /// Tells it over that session. False without one, and then nothing follows.
  [[nodiscard]] bool TellNews(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                              OnEnded&& _onEnded) noexcept;
  /// Ends the session such a device has here. It may come again.
  void EndNews(const Crypto::Hash256& _device) noexcept;
  /// The devices that this one hands their lift (ADR-124). Each may be dialled as a lifted device, and as nothing more.
  void SetLifted(std::span<const Crypto::Hash256> _devices) noexcept;
  /// The devices that may dial this one to hand it a switch, while it is void (ADR-148): those whose additions it kept.
  /// None of them is dialed from here.
  void SetSwitched(std::span<const Crypto::Hash256> _devices) noexcept;
  /// Asks one of them. False when it is none of them or there is no address, and then nothing follows.
  [[nodiscard]] bool AskLifted(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                               OnEnded&& _onEnded) noexcept;
  /// At a machine without an identity: the address of the device it asks to add it, or none when it asks nobody.
  void SetApprover(const std::optional<Encoding::PeerAddress>& _address) noexcept;
  /// The name of the keys of whoever answered this machine since it began to ask, or none before the first answer.
  [[nodiscard]] const std::optional<Crypto::Hash256>& ApproverKeys() const noexcept;
  /// Asks that device. False when there is none, and then nothing follows.
  [[nodiscard]] bool AskApprover(std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept;
  /// At a device: the address of the machine it asks to store for it, or none when it asks nobody (ADR-131). Only the
  /// dial to that address takes whoever answers, and as a peer of a kind of its own. Every other dial is as it was.
  /// Setting it, either way, ends the session of an asking before and forgets who answered it.
  void SetIntroduced(const std::optional<Encoding::PeerAddress>& _address) noexcept;
  /// The name of the keys of whoever answered that dial first, or none before the first answer.
  [[nodiscard]] const std::optional<Crypto::Hash256>& IntroducedKeys() const noexcept;
  /// Why an answer to that dial was not taken, if one was not.
  [[nodiscard]] SessionProofs::NodeRefusal IntroductionRefusal() const noexcept;
  /// At a machine without an identity: the address and the number of a storage node it looks for, or none when it
  /// looks for none (ADR-131). Whoever answers that dial is taken only if its keys give the number, as a peer of the
  /// same kind, from which nothing is taken. Setting it, either way, ends the session of a search before.
  void SetSought(const std::optional<Encoding::PeerAddress>& _address, const Encoding::NodeNumber& _number) noexcept;
  /// The keys of the node that answered and fits, or none before that.
  [[nodiscard]] const std::optional<Encoding::KeyGroup>& SoughtKeys() const noexcept;
  /// Somebody answered there whose keys do not give the number.
  [[nodiscard]] bool WasAnotherSought() const noexcept;
  /// Dials the machine of a search, and says whether a session with it stands. False when there is none to dial.
  [[nodiscard]] bool ReachIntroduced(std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept;
  /// Asks the machine of an introduction or of a search. False when there is none, and then nothing follows.
  [[nodiscard]] bool AskIntroduced(std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept;
  void Answer(const Session::Exchange& _exchange, std::vector<std::uint8_t>&& _answer, std::uint64_t _deadlineNanoseconds) noexcept;
  /// Ends the connection something came over that its kind of peer may not ask. It is told nothing.
  void End(const Session::Exchange& _exchange) noexcept;

  /// Whether a device was there when something was last heard of it. Plans may go by it, and no outcome may.
  [[nodiscard]] bool WasThere(const Crypto::Hash256& _device) const noexcept;
  [[nodiscard]] bool WasMachineThere(const Crypto::Hash256& _machine) const noexcept;

  void Receive(const Encoding::MessageArrived& _message) noexcept;
  /// Lets the session do what is due, tells what ended, and hands the gate what is to be sent.
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

  /// How long a round trip to a device of yours takes, evened out, while there is a session with it. Placement goes by
  /// it, so nobody else has one: how long a stranger's answers take is theirs to choose.
  [[nodiscard]] std::optional<std::uint64_t> SmoothedRoundTripNanoseconds(const Crypto::Hash256& _device) const noexcept;

private:
  struct Asked
  {
    Session::PeerName peer{};
    OnEnded onEnded;
  };
  struct Reaching
  {
    Session::PeerName peer{};
    OnReached onReached;
  };

  void Tell(Session::SessionEvent&& _event) noexcept;
  void TellEndpoint() noexcept;
  /// Where a request to that device goes: to its connection, to the try that is under way, or to a try that begins
  /// with this. None when no try may begin now.
  [[nodiscard]] std::optional<Encoding::PeerAddress> AddressFor(const Crypto::Hash256& _device) noexcept;
  /// What a request to a device showed: that it is there, and where, or that the try for it found nobody.
  void NoteDevice(const Session::PeerName& _peer, bool _isThere) noexcept;
  /// Ends the session a device has as a locked one, if it has one.
  void EndLocked(const Crypto::Hash256& _device) noexcept;
  /// Passes on where this device saw the others, to each device that is there and was not told the newest.
  void TellAddresses() noexcept;
  [[nodiscard]] bool Ask(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::vector<std::uint8_t>&& _request,
                         std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept;
  [[nodiscard]] bool Reach(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::uint64_t _deadlineNanoseconds,
                           OnReached&& _onReached) noexcept;
  void SendDatagrams() noexcept;

  Platform::Port& m_port;
  Neighbor& m_gate;
  PortRandomness m_randomness;
  SessionProofs m_proofs;
  Session::Endpoint m_endpoint;
  AddressBook m_book;
  std::map<Crypto::Hash256, Encoding::PeerAddress> m_dialling; // the tries under way, at most one for a device
  struct Told
  {
    std::optional<std::uint64_t> seenNumber;
    std::optional<Encoding::ConnectionId> connection;
    std::uint64_t atNanoseconds = 0;
    bool isUnderWay = false;
  };
  std::map<Crypto::Hash256, Told> m_told; // what each device that is yours was passed on last
  std::uint64_t m_nextTellNanoseconds = UINT64_MAX;
  bool m_isQuiet = false;
  bool m_isLocked = false; // this device is locked (ADR-144): it syncs, and tells nobody anything else
  std::optional<Encoding::PeerAddress> m_approver;
  std::optional<Encoding::PeerAddress> m_introduced;
  std::vector<Crypto::Hash256> m_lifted;
  std::optional<Crypto::Hash256> m_endedLocked; // left out of the list for the moment it takes to end its session
  std::vector<Crypto::Hash256> m_awaitingNews;  // suspended or removed, in ascending order
  std::optional<Crypto::Hash256> m_endedNews;   // left out of the list for the moment it takes to end its session
  std::vector<Crypto::Hash256> m_switched;
  OnRequest m_onRequest;
  std::map<Session::RequestId, Asked> m_asked;
  std::map<Session::RequestId, Reaching> m_reaching;
  std::vector<Crypto::Hash256> m_devices;                              // yours, as they were last set
  std::map<Crypto::Hash256, Encoding::PeerAddress> m_machineAddresses; // at most KNOWN_MACHINES_MAX
  std::map<Crypto::Hash256, Encoding::PeerAddress> m_outsideAddresses; // at most OUTSIDE_MACHINES_MAX
  std::set<Session::PeerName> m_there;
  bool m_isDue = false; // something was asked of the endpoint since it last advanced
};

} // namespace Neuron::BrokerCore
