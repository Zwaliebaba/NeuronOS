// BrokerCore/KeyLog.h
//
// The key-event log as this device holds it, with the certificates of the working keys (Design/Identity.md, ADR-050).
// It takes a record in only once its signature holds, and has Rules judge what it took. Whether an event counts is the
// rules' answer and may change with later events; that its signature holds never does.
//
// An event that the rules leave out is not kept (ADR-033): one that is spent on arrival is answered so and forgotten, and
// one that a later event makes spent is forgotten here and named to the store, which drops it too. So no flood of events
// that count for nothing fills the log, and each layer of events has room for the one that ends a flood in the layer
// below it.
//
// What is signed is checked before it is read. The signature names its key group, the group is one this log knows
// already, and the hash is taken over the bytes as they are. Two records can't be checked so: the inception, which its
// name authenticates, and a suspension, whose signature is over a link that only its own fields give.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLists.h"
#include "Rules/KeyEventLog.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// How many working-key certificates one device key has room for (AGENTS.md R16). A device renews its own, and no other
/// device can use up its room.
inline constexpr std::size_t CERTIFICATES_PER_DEVICE_MAX = 64;

/// How many events a removed or suspended device is told of at most. One is enough to say it.
inline constexpr std::size_t NEWS_EVENTS_MAX = 4;

class KeyLog
{
public:
  /// The identity is the name of its inception event, and is where all trust begins.
  explicit KeyLog(const Crypto::Hash256& _identity) noexcept;

  [[nodiscard]] const Crypto::Hash256& Identity() const noexcept
  {
    return m_identity;
  }

  // Rules::JudgedLog and the events point into this object.
  KeyLog(const KeyLog&) = delete;
  KeyLog& operator=(const KeyLog&) = delete;

  // ── Taking records in ──

  /// Checks an event and holds it. It has no effect until Judge is called. NotYet while what it rests on is not held, or
  /// while its layer is full.
  [[nodiscard]] Encoding::RecordVerdict TakeEvent(const Encoding::SignedRecord& _event) noexcept;
  /// Judges what is held, and forgets what the rules leave out, until nothing more is left out.
  void Judge() noexcept;

  /// Checks events and judges the log with them. One that what it rests on gives no authority is refused, since that
  /// never changes. One that is spent as the log stands is answered Spent and not kept: it may be offered again when the
  /// log has changed.
  [[nodiscard]] std::vector<Encoding::RecordVerdict> TakeEvents(std::span<const Encoding::SignedRecord> _events) noexcept;

  /// What the store is to drop, as one DropKeyEvents entry has it: the events that were held before and are now left out,
  /// and the events that were taken since, which have to be durable first. Empty when there is nothing to drop.
  struct SpentEvents
  {
    std::vector<Crypto::Hash256> after; // both in ascending order
    std::vector<Crypto::Hash256> names;
  };
  /// At most `_namesMax` names in each list. While more of `after` waits than fits, `names` is empty.
  [[nodiscard]] SpentEvents TakeSpentEvents(std::size_t _namesMax) noexcept;
  /// The store did not drop them: they are named again with the next ones.
  void ReturnSpentEvents(SpentEvents&& _events) noexcept;
  [[nodiscard]] bool HasSpentEvents() const noexcept;
  /// An event the store holds and this log could not take is named for the store to drop, like one that is spent.
  void GiveUp(const Crypto::Hash256& _name) noexcept;

  /// Rises whenever the events held are others than before.
  [[nodiscard]] std::uint64_t Revision() const noexcept;

  [[nodiscard]] Encoding::RecordVerdict TakeCertificate(std::span<const std::uint8_t> _item,
                                                        std::span<const std::uint8_t> _signatures) noexcept;

  // ── What it says ──

  [[nodiscard]] const Rules::JudgedLog& Judged() const noexcept;
  /// The position an item that `_device` signs cites (ADR-033): the events that made it an heir, which is all that
  /// whoever judges a change looks for there. Not the event that added it, which its name says, and no suspension.
  [[nodiscard]] Encoding::LogPosition PositionOf(const Crypto::Hash256& _device) const noexcept;

  /// An event that a root key is about to sign, with what a device that holds this log writes into it (ADR-033): what it
  /// rests on, and every other event held as seen, so that it voids nothing its signer knew of. A lift or an acceptance
  /// that says nothing of it reaches every suspension of its device that is held. Whoever makes key events on a device
  /// makes them with this, so that no two makers come to differ.
  ///
  /// A switch is signed from the last state of the log that you know to be yours (Design/Identity.md, "The fallback
  /// key"). So its lists are written from the log without the events in `_notYours`: it names none of them and nothing
  /// that rests on one, and the root key that signs it is one of that past, whatever it is now. For any other kind the
  /// list is empty.
  [[nodiscard]] Encoding::KeyEvent WithLists(Encoding::KeyEvent _event, const Crypto::Hash256& _rootKey,
                                             std::span<const Crypto::Hash256> _notYours = {}) const noexcept;

  /// What the rules would make of this log with one more event that a root key signed, which is not held and is not
  /// taken: judged as Judge does, without what that leaves out. `_name` is the name of the event's bytes. Nothing here
  /// changes, so that what an event would do can be shown before anybody signs it (ADR-078).
  [[nodiscard]] Rules::JudgedLog JudgedWith(const Encoding::KeyEvent& _event, const Crypto::Hash256& _name,
                                            const Crypto::Hash256& _rootKey) const noexcept;
  /// The log as it was before these events: what rested on one of them is not judged there. It is the past that a
  /// switch names which leaves them out.
  [[nodiscard]] Rules::JudgedLog JudgedWithout(std::span<const Crypto::Hash256> _notYours) const noexcept;
  /// Whether an event that counts in such a judging made the key group of that name a root key: the inception, a
  /// replacement or a switch.
  [[nodiscard]] bool IsRootKeyNamedIn(const Rules::JudgedLog& _judged, const Crypto::Hash256& _rootKey) const noexcept;

  /// The event that added a device, whether or not it counts.
  [[nodiscard]] const Encoding::AddDevice* FindDevice(const Crypto::Hash256& _device) const noexcept;
  /// The devices that are yours and not removed, in ascending order.
  [[nodiscard]] std::vector<Crypto::Hash256> Members() const noexcept;
  /// Yours, and neither removed nor suspended as far as is known here, nor withheld.
  [[nodiscard]] bool IsAccepted(const Crypto::Hash256& _device) const noexcept;
  /// What a device that is removed or suspended is told (ADR-144), by name and in ascending order: the removals of it
  /// that are in force, or for a device that is only suspended the suspensions of it that count, NEWS_EVENTS_MAX at
  /// most. Nothing for any other device, and nothing for one that is only left out until a first sync.
  [[nodiscard]] std::vector<Crypto::Hash256> NewsOf(const Crypto::Hash256& _device) const noexcept;
  /// The devices there is such news of, in ascending order.
  [[nodiscard]] std::vector<Crypto::Hash256> DevicesWithNews() const noexcept;
  /// Devices that this one was told are suspended before it held the suspensions (ADR-125): a machine that joined by a
  /// code, until its first sync. None of them is accepted, whatever the events say. An empty list ends it.
  /// `_teller` is the device that said so, and whose log holds the suspensions.
  void Withhold(std::vector<Crypto::Hash256> _devices, const Crypto::Hash256& _teller) noexcept;
  [[nodiscard]] const std::vector<Crypto::Hash256>& Withheld() const noexcept;
  [[nodiscard]] const Crypto::Hash256& WithheldBy() const noexcept;

  enum class Membership : std::uint8_t
  {
    Member,
    NotAMember,
    NotHeld // the event that added the device is not here
  };
  /// Whether a device is one of yours, and does not name its own removal at a position. A name in the position that is
  /// not held is not there (ADR-033).
  [[nodiscard]] Membership MembershipAt(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept;

  /// Whether a certificate that cites this position was made after every lift that asks for a new working key. A lift that
  /// accepts everything asks for none: the device never left your hands. An event the position names and that is not here
  /// is passed over, because a lift that this device knows of is here.
  /// What the certificate of a device's working key has to name so that it is certified after every lift: those lifts.
  [[nodiscard]] Encoding::LogPosition LiftsToCite(const Crypto::Hash256& _device) const noexcept;
  /// The removals of a device that are in force.
  [[nodiscard]] std::vector<Crypto::Hash256> RemovalsOf(const Crypto::Hash256& _device) const noexcept;
  /// Every home or cache device that was ever added.
  [[nodiscard]] std::vector<Crypto::Hash256> DevicesThatWithdraw() const noexcept;
  [[nodiscard]] bool IsCertifiedAfterLifts(const Crypto::Hash256& _device, std::span<const Crypto::Hash256> _position) const noexcept;

  /// Whether the device's key has signed as many certificates as are held of one device. Its next one finds no place,
  /// and neither does whatever it signs under that one.
  [[nodiscard]] bool IsCertificateRoomFull(const Crypto::Hash256& _device) const noexcept;
  /// Whether a certificate is held or may still be taken: false when the device's room is full and it is not in it.
  /// What names such a certificate as its signer's is left aside and not waited for (ADR-076).
  [[nodiscard]] bool CanCertificateCome(const Crypto::Hash256& _device, const Crypto::Hash256& _certificate) const noexcept;
  [[nodiscard]] const Encoding::WorkingKeyCertificate* FindCertificate(const Crypto::Hash256& _name) const noexcept;
  /// The working keys by the name of their group, as a signature names them.
  [[nodiscard]] const Encoding::KeyGroup* FindWorkingKeys(const Crypto::Hash256& _group) const noexcept;

  /// A root key that was ever named, by the name of its group. Whether it still counts is in Judged().rootKeys.
  [[nodiscard]] const Encoding::KeyGroup* FindRootKey(const Crypto::Hash256& _name) const noexcept;

  /// All of those, by their names.
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::KeyGroup>& KnownRootKeys() const noexcept;

  /// The signing keys of a device that was ever added, by the name of their group.
  [[nodiscard]] const Encoding::KeyGroup* FindDeviceKeys(const Crypto::Hash256& _group) const noexcept;

  /// The certificates that name this device and these working keys. A renewed one may keep the key.
  [[nodiscard]] std::vector<Crypto::Hash256> CertificatesOf(const Crypto::Hash256& _device,
                                                            const Encoding::KeyGroup& _workingKeys) const noexcept;

  /// The device that unwraps with a key group, by the group's name: one that an event added, whatever became of it.
  [[nodiscard]] const Crypto::Hash256* FindUnwrappingDevice(const Crypto::Hash256& _group) const noexcept;
  /// The recovery key every epoch's key is wrapped for now: the inception's, or the one of the last rotation that
  /// counts. Of rotations that did not know each other the one with the lowest name stands, on every device alike.
  /// None before the log was judged with its inception.
  [[nodiscard]] const Encoding::KeyGroup* RecoveryKey() const noexcept;
  /// Whether a signature made now may use this algorithm: every list that counts and that no later one replaced has it.
  [[nodiscard]] bool IsAlgorithmAccepted(std::uint32_t _algorithm) const noexcept;
  [[nodiscard]] bool AreAlgorithmsAccepted(const Encoding::KeyGroup& _group) const noexcept;
  /// The same by another judging of this log, as JudgedWith and JudgedWithout give it: a switch leaves events out, and a
  /// list of algorithms among them goes with them (ADR-078).
  [[nodiscard]] bool AreAlgorithmsAcceptedIn(const Rules::JudgedLog& _judged, const Encoding::KeyGroup& _group) const noexcept;
  /// Whether any list that is held here has this algorithm, whatever the list counts for. Where none has, no switch
  /// brings one back.
  [[nodiscard]] bool IsAlgorithmInAnyList(std::uint32_t _algorithm) const noexcept;
  /// The same for a way of wrapping a key, which the lists name apart from the ways of signing.
  [[nodiscard]] bool IsWrappingAccepted(std::uint32_t _algorithm) const noexcept;

private:
  struct HeldEvent
  {
    Encoding::KeyEvent event;
    std::vector<Rules::SuspensionReach> reaches;
    Rules::KeyEvent rules; // its spans point into `event` and `reaches`
  };

  [[nodiscard]] Encoding::RecordVerdict TakeInception(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                                      const Encoding::SignatureRecord& _signatures) noexcept;
  /// The verdict on a held event that is shown again. Whoever is told that it was taken may keep it as it is shown, so
  /// the signatures shown have to hold as well, and be by the key the event is held under.
  [[nodiscard]] Encoding::RecordVerdict CheckHeld(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event) const noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeRootSigned(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                                       const Encoding::SignatureRecord& _signatures) noexcept;
  [[nodiscard]] Encoding::RecordVerdict TakeSuspension(const Crypto::Hash256& _name, const Encoding::SignedRecord& _event,
                                                       const Encoding::SignatureRecord& _signatures) noexcept;
  [[nodiscard]] bool HoldsAll(std::span<const Crypto::Hash256> _events) const noexcept;
  /// Whether the layer of an event of this kind has room. It judges first if that may make room.
  [[nodiscard]] bool HasRoomFor(Rules::KeyEventKind _kind) noexcept;
  void JudgeOnce() noexcept;
  /// Fills in an event as the rules read it. `_outHeld` stays where it is afterwards: the rules' event points into it.
  static void Describe(HeldEvent& _outHeld, const Crypto::Hash256& _name, const Crypto::Hash256& _signer,
                       Encoding::KeyEvent&& _event) noexcept;
  void Hold(const Crypto::Hash256& _name, const Crypto::Hash256& _signer, Encoding::KeyEvent&& _event) noexcept;
  /// Remembers the keys that an event names, which later signatures are checked with.
  void Learn(const Encoding::KeyEvent& _event) noexcept;
  void Know(const Encoding::KeyGroup& _rootKey) noexcept;
  void FindRecoveryKey() noexcept;
  void LearnUnwrapping(const Crypto::Hash256& _name, const Encoding::KeyEvent& _event) noexcept;

  Crypto::Hash256 m_identity;
  std::map<Crypto::Hash256, HeldEvent> m_events;
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_rootKeys;   // that were ever named, by name
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_deviceKeys; // the devices' signing keys, by name
  std::map<Crypto::Hash256, Encoding::WorkingKeyCertificate> m_certificates;
  std::map<Crypto::Hash256, std::vector<Crypto::Hash256>> m_unwrappingDevices; // by the group a device unwraps with, in ascending order
  const Encoding::KeyGroup* m_recoveryKey = nullptr;                           // in an event of m_events
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_workingKeys;                 // by the name of the group
  std::map<Crypto::Hash256, std::size_t> m_certificateCounts;                  // by the name of the device key that signed them
  /// The lists of algorithms that count in a judging of this log and that no other such list had seen.
  [[nodiscard]] std::vector<const Encoding::AcceptedAlgorithms*> ListsInForce(const Rules::JudgedLog& _judged) const noexcept;

  std::vector<std::vector<std::uint32_t>> m_acceptedAlgorithms; // each list in force
  std::vector<std::vector<std::uint32_t>> m_acceptedWrapping;   // and its ways of wrapping
  Rules::JudgedLog m_judged;
  std::set<Crypto::Hash256> m_added;      // held since the last call of TakeEvents began
  std::set<Crypto::Hash256> m_refused;    // of those, the ones that never had authority
  std::set<Crypto::Hash256> m_spent;      // held before, left out since, and not yet dropped by the store
  std::set<Crypto::Hash256> m_takenSince; // taken since the store last dropped, and still held
  std::uint64_t m_revision = 0;
  std::vector<Crypto::Hash256> m_withheld;
  Crypto::Hash256 m_withheldBy{};
  bool m_isJudged = true;
  bool m_isTakingFromOutside = false;
};

} // namespace Neuron::BrokerCore
