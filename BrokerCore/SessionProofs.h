// BrokerCore/SessionProofs.h
//
// How this machine shows in a session who it is, and how it is shown who the other one is (ADR-074, ADR-124). It draws
// the session keys, has them signed for, and checks the proof of another machine: against the key-event log where the log
// names that machine's keys, and otherwise against the keys this machine was told.
//
// A session key is in this process's memory and nowhere else. So there is none to steal from a disk or a backup, and a
// broker that starts again draws another.
//
// One machine is of one kind. The keys of a device that was ever added are judged by the log and by nothing else: a
// device that was removed or suspended is no peer, whoever was told its keys.
//
// A pairing is the one time a stranger is a peer (ADR-076): of a kind of its own, only while the person has a pairing
// open, and only as the end that dials.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/TrustedClock.h"
#include "Crypto/Hash256.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Platform/Port.h"
#include "Session/PeerName.h"
#include "Session/SessionIdentity.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long a session key is used to begin sessions with.
inline constexpr std::uint64_t SESSION_KEY_NANOSECONDS = NANOSECONDS_PER_SECOND * 3600 * 24;
/// How long the other end takes it: for as long as it is used, and as much longer as two clocks may differ.
inline constexpr std::uint64_t SESSION_CERTIFICATE_NANOSECONDS = SESSION_KEY_NANOSECONDS + FRESHNESS_NANOSECONDS;

/// The longest a standing key is taken for after the working key signed for it (ADR-144). A locked device that is not
/// unlocked for this long stops receiving, and a certificate that says more is refused whatever else it says.
inline constexpr std::uint64_t STANDING_CERTIFICATE_NANOSECONDS = NANOSECONDS_PER_SECOND * 3600 * 24 * 30;

/// Who this machine is in its sessions: a device of an identity, or a machine with keys and nothing else. Exactly one of
/// the two is there, and outlives whoever is given this.
struct SessionSelf
{
  const LocalIdentity* identity = nullptr; // it has its signer, unless the device is locked
  const MachineSigner* machine = nullptr;
  const TrustedClock* clock = nullptr; // the identity's own where there is one
  /// Where the device is locked (ADR-144): its standing key, which is all it proves a session with. The identity then
  /// has no signer, and the device is a peer of the locked kind to the others.
  const Encoding::StandingKeys* standing = nullptr;

  /// As the session names this machine to itself.
  [[nodiscard]] Session::PeerName Name() const noexcept
  {
    if (identity == nullptr)
    {
      return {.kind = Session::PeerKind::Machine, .name = machine->Name()};
    }
    return {.kind = standing != nullptr ? Session::PeerKind::Locked : Session::PeerKind::Device, .name = identity->Self()};
  }
};

class SessionProofs final : public Session::SessionIdentity
{
public:
  /// The port and what `_self` points to outlive this.
  SessionProofs(Platform::Port& _port, const SessionSelf& _self) noexcept;

  /// The machines that are known by their keys from here on. One whose keys do not encode is left out.
  void SetMachines(std::span<const Encoding::KeyGroup> _machines) noexcept;
  /// Those of them that are peers now, by name: the ones whose keys the log does not name as a device's.
  [[nodiscard]] std::vector<Crypto::Hash256> Machines() const noexcept;

  /// The machines that are not yours, which this one may dial (ADR-093). One whose keys the log names, or that is among
  /// the machines above, is none of them for as long as that is so.
  void SetOutside(std::span<const Encoding::KeyGroup> _machines) noexcept;
  /// Those of them that are peers now, by name.
  [[nodiscard]] std::vector<Crypto::Hash256> OutsideMachines() const noexcept;
  /// Whether a machine of these keys can be one: they are none of your log's, and no storage node's.
  [[nodiscard]] bool IsWrittenDownAsOutside(const Crypto::Hash256& _machineKeys) const noexcept;
  [[nodiscard]] bool MayBeOutside(const Crypto::Hash256& _machineKeys) const noexcept;

  /// Whether the person has a pairing open at this device (ADR-076). While they have, whoever dials this machine and
  /// shows keys that sign for its session key themselves is a peer of the pairing kind, named by those keys. That is all
  /// such a peer has shown, and what it may ask is the pairing's three messages.
  void SetPairingOpen(bool _isOpen) noexcept;
  /// Whether this machine, which has no identity, is asking a device to add it. While it is, whoever answers where it
  /// dials is its peer of the pairing kind, with the name of all zeros: it has no way to know who that is, and the code
  /// that the person compares is what tells.
  void SetJoining(bool _isJoining) noexcept;
  /// At a machine that asks to join: the name of the keys of whoever answered it. It is the same one from the first
  /// answer until the asking ends, and nobody else is a peer meanwhile.
  [[nodiscard]] const std::optional<Crypto::Hash256>& ApproverKeys() const noexcept;

  /// Whether this machine takes a locked device of yours as a peer at all (ADR-144): only a device does, by its log,
  /// and not while it is locked itself. Two locked devices have nothing to say to each other that either believes.
  [[nodiscard]] bool TakesLocked() const noexcept;
  /// How to find out whether a device has a session here as itself. While it has, the same device is no peer as a
  /// locked one. Unless it is set, no device is taken to be here.
  void SetDeviceThere(std::function<bool(const Crypto::Hash256&)>&& _isThere) noexcept;

  /// Whether this machine, which has no identity, is a storage node that lets a machine on no list show a permission to
  /// read (ADR-082). While it is, whoever dials it and shows keys that sign for its session key themselves is a peer of
  /// the reader kind, named by those keys. That is all such a peer has shown: what it is given is decided by what it
  /// shows next (BrokerCore/NodeServing.h).
  void SetReadingOpen(bool _isOpen) noexcept;

  /// Why what answered the dial of an introduction is not taken as a storage node.
  enum class NodeRefusal : std::uint8_t
  {
    None,
    OfTheLog,   // its keys are a device's of this identity, as the log names them
    Outside,    // it is on the list of machines that are not yours
    Algorithms, // the log does not accept the algorithms of its keys: every later session with it would fail
    Another     // somebody else answered there than the one that answered first
  };
  /// Whether this device asks a machine to store for it (ADR-131). While it does, whoever answers the one dial that asks
  /// for the introduced peer is that peer, with the name of all zeros, if its keys sign for the session themselves or by
  /// a working key. No other dial is judged differently for it. Setting it, either way, forgets who answered before.
  void SetIntroducing(bool _isIntroducing) noexcept;
  /// The name of the keys of whoever answered that dial first. It is the same one until the asking ends.
  [[nodiscard]] const std::optional<Crypto::Hash256>& IntroducedKeys() const noexcept;
  /// What an answer to that dial was refused for, if any was since the asking began.
  [[nodiscard]] NodeRefusal IntroductionRefusal() const noexcept;

  /// Whether this machine, which has no identity, looks for a storage node of which the person typed the number
  /// (ADR-131; Encoding/RecoveryNumbers.h). While it does, whoever answers the one dial that asks for the introduced
  /// peer is that peer, with the name of all zeros, if it holds the keys it shows and they give that number. Anybody
  /// else there is no peer, and is sent nothing. Setting it, either way, forgets who answered before.
  void SetSeeking(const std::optional<Encoding::NodeNumber>& _number) noexcept;
  /// The keys of whoever answered that dial and fits the number, or none before that.
  [[nodiscard]] const std::optional<Encoding::KeyGroup>& SoughtKeys() const noexcept;
  /// Somebody answered that dial whose keys do not give the number: it is not the person's node.
  [[nodiscard]] bool WasAnotherSought() const noexcept;

  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> OwnKey() noexcept override;
  /// Goes by the log or the keys this machine was told, the clock and the proof alone. It does not ask that everything the
  /// working key's certificate cites is here, and keeps nothing of what it was shown: the key events and the certificate
  /// come by sync, over this session.
  [[nodiscard]] std::optional<Session::PeerName> OwnerOf(Session::HandshakeRole _role, const Crypto::SessionPublicKey& _sessionKey,
                                                         std::span<const std::uint8_t> _proof) noexcept override;
  /// The dial that asks for the introduced peer is judged by itself. Every other dial is judged as OwnerOf judges a
  /// starter's, whatever is under way.
  [[nodiscard]] std::optional<Session::PeerName> AnswererOf(const Session::PeerName& _dialled, const Crypto::SessionPublicKey& _sessionKey,
                                                            std::span<const std::uint8_t> _proof) noexcept override;
  /// Goes by the log and the keys this machine was told. A suspension and its lift may come together, and then the device
  /// counts all the time, and the working key it had before them does not.
  [[nodiscard]] bool StillStands(const Session::PeerName& _peer, std::span<const std::uint8_t> _proof) noexcept override;

private:
  /// Whether the log names these keys as a device's, whatever became of that device.
  [[nodiscard]] bool IsOfTheLog(const Crypto::Hash256& _machineKeys) const noexcept;
  /// Whether the log lets the device speak with the working key that this certificate names.
  [[nodiscard]] bool IsKeyAccepted(const Encoding::WorkingKeyCertificate& _certificate) const noexcept;
  [[nodiscard]] bool IsOutside(const Crypto::Hash256& _machineKeys) const noexcept;
  [[nodiscard]] bool IsLifted(const Crypto::Hash256& _device) const noexcept;
  /// Whether the device a certificate names is one that is told when it comes (ADR-144): removed or suspended.
  [[nodiscard]] bool IsToBeTold(const Encoding::WorkingKeyCertificate& _certificate) const noexcept;
  /// The device whose addition this void device keeps and whose keys these are, where this device is void (ADR-148).
  [[nodiscard]] std::optional<Crypto::Hash256> FindSwitched(const Encoding::SessionProof& _proof,
                                                            const Crypto::Hash256& _machineKeys) const noexcept;
  /// Whether the keys signed for the session key, themselves or by way of a working key. Where they did it by a working
  /// key, its certificate is written to `_outCertificate`.
  [[nodiscard]] bool ShowsKey(const Encoding::SessionProof& _proof, const Crypto::Hash256& _machineKeys,
                              const Crypto::SessionPublicKey& _sessionKey,
                              std::optional<Encoding::WorkingKeyCertificate>& _outCertificate) const noexcept;
  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> MakeKey(std::uint64_t _issuedAtNanoseconds) const noexcept;
  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> MakeLockedKey(std::shared_ptr<Session::OwnSessionKey>&& _key,
                                                                            const Crypto::SessionPublicKey& _sessionKey,
                                                                            std::uint64_t _issuedAtNanoseconds) const noexcept;
  /// Whom the proof of a locked device shows (ADR-144): a device the log accepts, under a working key that counts, whose
  /// standing key signed for the session key. None for anything less, and none at a machine that has no log. A device
  /// that is suspended or removed and dialed here comes out as one that is told.
  [[nodiscard]] std::optional<Session::PeerName> LockedOwnerOf(Session::HandshakeRole _role, const Crypto::SessionPublicKey& _sessionKey,
                                                               std::span<const std::uint8_t> _proof) const noexcept;
  /// Whether something that was signed for a time counts now.
  [[nodiscard]] bool IsInForce(std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds) const noexcept;

  Platform::Port& m_port;
  SessionSelf m_self;
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_machines; // by name; bounded by whoever sets them
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_outside;  // the same, of those that are not yours
  std::function<bool(const Crypto::Hash256&)> m_isDeviceThere;
  bool m_isPairingOpen = false;
  bool m_isJoining = false;
  bool m_isReadingOpen = false;
  std::optional<Crypto::Hash256> m_approverKeys; // whoever first answered this machine while it asks to join
  bool m_isIntroducing = false;
  std::optional<Crypto::Hash256> m_introducedKeys; // whoever first answered the dial of the introduction
  NodeRefusal m_nodeRefusal = NodeRefusal::None;
  std::optional<Encoding::NodeNumber> m_seeking; // the number of the node this machine looks for
  std::optional<Encoding::KeyGroup> m_soughtKeys;
  Crypto::Hash256 m_soughtName{}; // of those keys
  bool m_wasAnotherSought = false;
  std::shared_ptr<const Session::OwnSessionKey> m_key;
  std::uint64_t m_madeNanoseconds = 0;     // by the monotonic clock
  std::uint64_t m_issuedAtNanoseconds = 0; // by the machine's time
};

} // namespace Neuron::BrokerCore
