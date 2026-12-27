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
// Some of what is left out is kept beside the log, on a shelf (ADR-148): an event that counted here and that a root key's
// event then took away. A switch can name it, and that brings it back. The rules are never given the shelf.
//
// What is signed is checked before it is read. The signature names its key group, the group is one this log knows
// already, and the hash is taken over the bytes as they are. Two records can't be checked so: the inception, which its
// name authenticates, and a suspension, whose signature is over a link that only its own fields give.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/KeyEventShelf.h"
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
/// How many bytes of records the shelf holds for one root key (ADR-148): what one kept value holds, less the room that
/// writing the list takes. Each root key has that much, and only whoever holds the key can use it up.
inline constexpr std::size_t SHELF_BYTES_MAX = Encoding::KEPT_BYTES_MAX - 4096;
/// How many root keys have a room that no held event names, only a kept one: the key that a replacement brought in
/// which was made void, with what that key signed (ADR-148). Whoever signs replacements gets no more rooms than these.
inline constexpr std::size_t SHELF_KEPT_KEYS_MAX = 16;
/// How often the past of a switch is judged again because leaving a device out took the hold from another. After
/// that every device that is still asked about is left out.
inline constexpr std::size_t PAST_ROUNDS_MAX = 4;
/// How far taking a switch follows what it rests on into the shelf.
inline constexpr std::size_t SHELF_PULL_DEPTH_MAX = 4;
/// What one mark is counted as in its room: more than it is written with. All the marks a room can hold leave most
/// of the room to its events.
inline constexpr std::size_t SHELF_MARK_BYTES = 200;
static_assert(Encoding::KEY_EVENT_SHELF_MARKS_MAX * SHELF_MARK_BYTES < SHELF_BYTES_MAX);
/// How many events the person is shown to choose from when a switch is prepared (Encoding::SWITCH_NAMES_MAX). Where
/// the log's and the kept ones of the keys that are not named as not yours together are more, no kept one is shown,
/// and so none is offered to a switch: what can't be pointed at is not brought back.
inline constexpr std::size_t SHELF_SHOWN_EVENTS_MAX = 2048;
/// What one record on the shelf is counted as beside its own bytes: the two lengths it is written with.
inline constexpr std::size_t SHELF_RECORD_OVERHEAD_BYTES = 8;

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

  // ── What a root key's event took away (ADR-148) ──

  /// The records that are kept for one root key, in the order in which they were kept.
  struct Shelf
  {
    Crypto::Hash256 rootKey{};
    std::vector<Encoding::SignedRecord> records;
    std::vector<Encoding::ShelfMark> marks{}; // in ascending order of their devices
  };
  /// From here on this log keeps a shelf. Only the log of a device's own identity does: a store writes it down there,
  /// and nowhere else. Without it nothing is kept, and what TakeShelf is given is not taken.
  void KeepShelf() noexcept;
  /// Between the two calls the events that are taken are the store's own, read at a start.
  void ReadStore(bool _isReading) noexcept;
  /// Every key that an event held here names as a root key, whether it still is one or not, and the keys that a kept
  /// event names in the room of such a key: the keys that may have a shelf. Taking a shelf can add to them.
  [[nodiscard]] std::vector<Crypto::Hash256> RootKeyNames() const noexcept;
  /// Puts back what the store kept of one root key's shelf, at a start. Nothing is checked here: a record is checked as
  /// every key event is when it is offered to the log.
  void TakeShelf(const Crypto::Hash256& _rootKey, Encoding::KeyEventShelf&& _shelf) noexcept;
  /// Offers every record of the shelf to the log again and judges. What the rules then keep is in the log and no longer on
  /// the shelf, and is handed out by TakeReturnedEvents for the store to hold. TakeEvents does this by itself when it
  /// took a switch or a replacement of a root key, which are the events that can make void what voided another.
  void OfferShelf() noexcept;
  /// The shelves that are not as the store keeps them, each whole. One without records is to be forgotten.
  [[nodiscard]] std::vector<Shelf> TakeChangedShelves() noexcept;
  /// The store did not keep them: they are handed out again with the next ones.
  void ReturnChangedShelves(std::span<const Shelf> _shelves) noexcept;
  /// The events that came back from the shelf, which the store does not hold yet.
  [[nodiscard]] std::vector<Encoding::SignedRecord> TakeReturnedEvents() noexcept;
  void ReturnReturnedEvents(std::vector<Encoding::SignedRecord>&& _events) noexcept;
  [[nodiscard]] bool HasShelfWork() const noexcept;
  [[nodiscard]] bool HasReturnedEvents() const noexcept;
  /// How many records the shelf holds.
  [[nodiscard]] std::size_t ShelvedCount() const noexcept;
  /// The addition of a device that the shelf holds, for a broker that starts on a device whose addition was taken away:
  /// it shows which keys the device has, and gives it no standing. The pointer holds until the log next takes or judges.
  [[nodiscard]] const Encoding::AddDevice* FindShelvedDevice(const Crypto::Hash256& _device) const noexcept;
  /// The device among them that has these signing keys, by the name of the key group. With two, the one of the lower name.
  [[nodiscard]] const Crypto::Hash256* FindShelvedDeviceOf(const Crypto::Hash256& _signingKeys) const noexcept;
  /// The devices whose additions the shelf holds, in the order of their names and at most `_countMax`.
  [[nodiscard]] std::vector<Crypto::Hash256> ShelvedDeviceNames(std::size_t _countMax) const noexcept;
  /// What the shelf holds, as the person is shown it beside the log's events: a switch brings these back unless the
  /// person says that they are not theirs. In ascending order of their names.
  struct KeptEvent
  {
    Crypto::Hash256 id{};
    Rules::KeyEventKind kind{};
    Crypto::Hash256 signer{};
    Crypto::Hash256 subject{};
    Crypto::Hash256 added{}; // the root key that a replacement brings in
  };
  /// The kept events that a switch may name, where `_notYourKeys` are the root keys that the person says were not
  /// theirs: none that one of those keys signed, or a key that one of them brought in by a replacement, and so on
  /// down. All of them or none: none where they do not all fit the list beside the log's.
  [[nodiscard]] std::vector<KeptEvent> KeptEvents(std::span<const Crypto::Hash256> _notYourKeys = {}) const noexcept;
  struct ShownRootKey
  {
    Crypto::Hash256 name{};
    const Encoding::KeyGroup* group = nullptr; // into this log, until it takes another event
    /// The replacement that named it, held or kept, and of several the one with the lowest name, and the root key that
    /// signed it. All zeros where there is none.
    Crypto::Hash256 namedBy{};
    Crypto::Hash256 broughtInBy{};
    /// The inception names it, or a switch that counts: no root key alone makes such a key.
    bool isByTheFallbackKey = false;
  };
  /// Every root key this log has heard of, in ascending order of their names: those that an event it holds names,
  /// whether they count or not, and those that only a kept event names. For a person to say which were not theirs.
  [[nodiscard]] std::vector<ShownRootKey> ShownRootKeys() const noexcept;
  /// What the inception and every switch that is held here committed to for a fallback key, in ascending order, and at
  /// most `_countMax` of them, of which the one that the log as it counts commits to is always one. A switch is held
  /// only with the signature of the fallback key before it, so nobody without one adds to these.
  [[nodiscard]] std::vector<Crypto::Hash256> FallbackCommitments(std::size_t _countMax) const noexcept;
  /// The devices whose addition is among those kept events and that were removed or suspended when the log lost the
  /// event that said so, whoever signed that: a switch brings none of them back unless the person names it. In
  /// ascending order.
  ///
  /// Whether a device is held is asked of the past that a switch with this wish names, and not of the log as it is: a
  /// device that is removed there, or suspended there where its mark says only suspended, is not listed, and comes
  /// back as held as it is there. Nor is one of `_broughtBack`.
  [[nodiscard]] std::vector<Crypto::Hash256> HeldDevices(std::span<const Crypto::Hash256> _notYours,
                                                         std::span<const Crypto::Hash256> _notYourKeys,
                                                         std::span<const Crypto::Hash256> _broughtBack) const noexcept;
  /// Whether the shelf holds an event of this name.
  [[nodiscard]] bool IsShelved(const Crypto::Hash256& _name) const noexcept;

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
  ///
  /// `_notYourKeys` and `_broughtBack` say what of the kept events that past holds (ADR-148): nothing of a key that
  /// was not yours, and a device that was held when the log lost the hold only if it is to be brought back.
  [[nodiscard]] Encoding::KeyEvent WithLists(Encoding::KeyEvent _event, const Crypto::Hash256& _rootKey,
                                             std::span<const Crypto::Hash256> _notYours = {},
                                             std::span<const Crypto::Hash256> _notYourKeys = {},
                                             std::span<const Crypto::Hash256> _broughtBack = {}) const noexcept;

  /// What the rules would make of this log with one more event that a root key signed, which is not held and is not
  /// taken: judged as Judge does, without what that leaves out. `_name` is the name of the event's bytes. Nothing here
  /// changes, so that what an event would do can be shown before anybody signs it (ADR-078).
  [[nodiscard]] Rules::JudgedLog JudgedWith(const Encoding::KeyEvent& _event, const Crypto::Hash256& _name,
                                            const Crypto::Hash256& _rootKey) const noexcept;
  /// The log as it was before these events: what rested on one of them is not judged there. It is the past that a
  /// switch names which leaves them out.
  [[nodiscard]] Rules::JudgedLog JudgedWithout(std::span<const Crypto::Hash256> _notYours) const noexcept;
  /// The root keys of the past that a switch names, with what the shelf gives back to it (ADR-148): those that stand at
  /// its end, and every one that an event which counts there made a root key. Both in ascending order.
  struct PastRootKeys
  {
    std::vector<Crypto::Hash256> stood;
    std::vector<Crypto::Hash256> named;
  };
  [[nodiscard]] PastRootKeys RootKeysOfPast(std::span<const Crypto::Hash256> _notYours, std::span<const Crypto::Hash256> _notYourKeys,
                                            std::span<const Crypto::Hash256> _broughtBack) const noexcept;

  /// Whether this is a switch that the fallback key signed which it shows, and an inception or a switch that is held
  /// here, or `_alsoCommitted`, committed to that key. Only who holds the fallback key makes one. Nothing is taken,
  /// and what the root key's signature beside it is worth is not looked at.
  [[nodiscard]] bool IsByTheFallbackKey(const Encoding::SignedRecord& _event,
                                        std::span<const Crypto::Hash256> _alsoCommitted = {}) const noexcept;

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

  /// Whether a removal in force ended the suspension of that name, which `_signer` signed: the rules void every one that
  /// the removal does not keep. The suspension itself need not be held, and no longer is once this is so.
  [[nodiscard]] bool IsSuspensionEndedByRemoval(const Crypto::Hash256& _suspension, const Crypto::Hash256& _signer) const noexcept;

  /// Whether the rules would leave an event out of this log as void, were it offered now: an event that is not held,
  /// judged with what is held and with those of `_offered` that it rests on, all the way down, and that are not held
  /// either. `_offered` has events by their names, as another device held them; no signature of theirs is checked
  /// here, and the key that a signature names is taken as the signer. So the answer is worth what the word of whoever
  /// offers them is worth, and it is asked only of what a backup's own manifest names (ADR-083). False for an event
  /// that is held, that is not among those offered, or that rests on one that is neither: nothing is known of it
  /// then. False as well for one that is left out for another reason than being void: no room, or more suspensions
  /// than one device has in force. Nothing here changes.
  [[nodiscard]] bool IsVoidWith(const Crypto::Hash256& _name,
                                const std::map<Crypto::Hash256, Encoding::SignedRecord>& _offered) const noexcept;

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
    /// The record as it was taken, of an event that a root key signed and that is not the inception: what the shelf keeps.
    Encoding::SignedRecord record;
    /// It counted or was kept after some judging since this log began to hold it.
    bool hasCounted = false;
  };
  struct ShelvedEvent
  {
    Crypto::Hash256 signer{}; // the root key in whose room it is kept
    Crypto::Hash256 author{}; // who signed it: that root key
    Rules::KeyEventKind kind{};
    Crypto::Hash256 subject{}; // the device that a removal or a suspension is about
    Encoding::SignedRecord record;
    std::uint64_t order = 0; // rises with each record that is kept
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
  void Hold(const Crypto::Hash256& _name, const Crypto::Hash256& _signer, Encoding::KeyEvent&& _event,
            const Encoding::SignedRecord* _record = nullptr) noexcept;
  /// Keeps an event that is about to be forgotten, if it counted here and a root key signed it. Of a removal or a
  /// suspension that was made void, and not used up, a mark is left with the device.
  void PutOnShelf(const Crypto::Hash256& _name, const HeldEvent& _held, Rules::EventStanding _standing) noexcept;
  void LeaveMark(const HeldEvent& _held) noexcept;
  /// Finds the keys that only kept events name (m_keptKeys).
  void FindKeptKeys() noexcept;
  /// A root key that a held or a kept event names.
  [[nodiscard]] const Encoding::KeyGroup* FindSigningKey(const Crypto::Hash256& _name) const noexcept;
  /// Takes from the shelf the events of these names that are not held, each after what it rests on, so that an event
  /// which rests on them can be taken. OfferShelf, which follows, settles where they belong.
  void PullFromShelf(std::span<const Crypto::Hash256> _names, std::size_t _depth) noexcept;
  /// The root keys that are not yours when `_named` are not: those, and every key that a replacement brought in which
  /// one of them signed, held or kept.
  [[nodiscard]] std::set<Crypto::Hash256> KeysNotYours(std::span<const Crypto::Hash256> _named,
                                                       std::span<const HeldEvent> _shelved) const noexcept;
  /// Whether a mark keeps a device of this room from coming back.
  [[nodiscard]] bool IsHeldByAMark(const Crypto::Hash256& _device, const Crypto::Hash256& _room) const noexcept;
  /// The shelf's events that a switch may name (KeptEvents), as the rules read them, with the devices among them that
  /// a mark holds, which it may name only if the person says so.
  void DescribeOffered(std::vector<HeldEvent>& _outHeld, std::vector<Crypto::Hash256>& _outHeldDevices,
                       std::span<const Crypto::Hash256> _notYourKeys) const noexcept;
  /// The log as it was before the events that are not yours, with what the shelf gives back to it, judged: the past
  /// that a switch names. `_outHeldDevices` are the devices with a mark that are left out of it, in ascending order.
  [[nodiscard]] Rules::JudgedLog PastWith(std::span<const Crypto::Hash256> _notYours, std::span<const Crypto::Hash256> _notYourKeys,
                                          std::span<const Crypto::Hash256> _broughtBack, std::vector<HeldEvent>& _outShelved,
                                          std::vector<Crypto::Hash256>& _outHeldDevices) const noexcept;
  /// Takes from the shelf what belongs to a key that no held event names as a root key any more.
  void DropShelvesWithoutKey() noexcept;
  /// The shelf's events as the rules read them, for a judging that changes nothing. A record that can't be read is passed
  /// over. The rules' events point into `_outHeld`, which must not be changed afterwards.
  void DescribeShelf(std::vector<HeldEvent>& _outHeld) const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::AddDevice>& ShelvedDevices() const noexcept;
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
  std::set<Crypto::Hash256> m_added;               // held since the last call of TakeEvents began
  std::set<Crypto::Hash256> m_refused;             // of those, the ones that never had authority
  std::set<Crypto::Hash256> m_spent;               // held before, left out since, and not yet dropped by the store
  std::set<Crypto::Hash256> m_takenSince;          // taken since the store last dropped, and still held
  std::map<Crypto::Hash256, ShelvedEvent> m_shelf; // by the event's name
  std::set<Crypto::Hash256> m_changedShelves;      // the root keys whose shelf the store keeps otherwise
  std::vector<Encoding::SignedRecord> m_returned;  // back in the log from the shelf, and not yet in the store
  std::uint64_t m_shelfOrder = 0;
  /// Root keys that no held event names and a kept one does, which lies in the room of a key that a held event names.
  std::map<Crypto::Hash256, Encoding::KeyGroup> m_keptKeys;
  /// Taken from the shelf for an event that rests on them, and still on it.
  std::set<Crypto::Hash256> m_pulled;

  struct Mark
  {
    Crypto::Hash256 room{}; // the root key that added the device
    Encoding::ShelfMark mark;
  };
  /// By device: that it was removed or suspended when the log lost the event that said so.
  std::map<Crypto::Hash256, Mark> m_marks;
  std::set<Crypto::Hash256> m_offeredFromStore;                            // offered from the shelf while the store still held them
  mutable std::map<Crypto::Hash256, Encoding::AddDevice> m_shelvedDevices; // read from the shelf when first asked for
  mutable bool m_areShelvedDevicesRead = false;
  bool m_isOffering = false;
  bool m_isReadingStore = false;
  bool m_hasShelf = false;
  std::uint64_t m_revision = 0;
  std::vector<Crypto::Hash256> m_withheld;
  Crypto::Hash256 m_withheldBy{};
  bool m_isJudged = true;
  bool m_isTakingFromOutside = false;
};

} // namespace Neuron::BrokerCore
