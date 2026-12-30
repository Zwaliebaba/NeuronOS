// Encoding/PeerMessages.h
//
// What the identity brokers of two machines say to each other inside a session (ADR-110): a call with what it takes to
// check it, or a message of one object store to the other, and the answer to each. The session carries one of these as
// a request's bytes or an answer's, and reads none of it.
//
// None of this is signed as a whole. What a call claims is signed in the call, and what comes with it is checked item
// by item. So these records say what is to be looked at, and prove nothing.
#pragma once

#include "Encoding/AnswerRecord.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Credentials.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "PCode/Outcome.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t PEER_MESSAGE_VERSION = 1;
/// The largest call that is sent to another machine, and its answer: the values, and room for what is named beside them.
inline constexpr std::size_t PEER_CALL_BYTES_MAX = REMOTE_VALUES_BYTES_MAX + std::size_t{256} * 1024;
/// The largest of them all, which is a message of the object stores.
inline constexpr std::size_t PEER_MESSAGE_BYTES_MAX = SYNC_BYTES_MAX + 1024;

/// A call, as CallRecord.h has it with a MachineRoute. The signature is over the call's name, or for the first send of an
/// intent over its link, so the place stands here too: whoever checks the signature can do that before it reads the call.
struct PeerCall
{
  std::optional<ChainPlace> place;       // the call's own
  std::vector<std::uint8_t> call;        // a CallRecord
  std::vector<std::uint8_t> signatures;  // the SignatureRecord over it
  std::vector<std::uint8_t> credentials; // a Credentials record: what the call names

  bool operator==(const PeerCall&) const = default;
};

/// From one object store to the other, and opaque here.
struct PeerSync
{
  std::uint64_t timeLeftNanoseconds = 0; // of the asker's deadline; never zero
  std::vector<std::uint8_t> message;

  bool operator==(const PeerSync&) const = default;
};

/// Asks a home device for the key of an epoch, wrapped for the asker (ADR-072; Design/Objects.md, "What the algorithms
/// must give"). It says nothing of who asks: the session does, and the wrap opens for that device's key alone.
struct PeerKeyAsk
{
  Crypto::Hash256 object{};
  Crypto::Hash256 epoch{};

  bool operator==(const PeerKeyAsk&) const = default;
};

// ── Pairing by code (ADR-076, "Pairing by code") ──
//
// What a machine that asks to join says to the device that approves, in the order it says it. They go over a session
// that proves no more than which keys the joining machine holds, and the approving device takes them only while the
// person at its screen has a pairing open (BrokerCore/TakenMessages.h).

inline constexpr std::size_t PAIRING_RANDOM_BYTES = 32;
/// The pairing number is below this: eight digits, which the approving device shows and the person types at the other.
inline constexpr std::uint32_t PAIRING_NUMBER_END = 100'000'000;
/// How many key events one answer hands over, and how many bytes of them.
inline constexpr std::size_t PAIRING_EVENTS_MAX = 64;
inline constexpr std::size_t PAIRING_EVENT_BYTES_MAX = std::size_t{1} << 20u;

using PairingRandom = std::array<std::uint8_t, PAIRING_RANDOM_BYTES>;

/// The first message: the number the person typed, which shows that this is the machine they sit at and no stranger, and
/// the commitment to the keys the machine asks to be added with.
struct PairingCommit
{
  std::uint32_t number = 0; // below PAIRING_NUMBER_END
  Crypto::Hash256 commitment{};

  bool operator==(const PairingCommit&) const = default;
};

/// The third message: the commitment opened.
struct PairingOpen
{
  KeyGroup signingKeys;
  KeyGroup unwrappingKeys;
  PairingRandom joinerRandom{};

  bool operator==(const PairingOpen&) const = default;
};

/// Asks for the key events of the identity, from the one at `start` in the order they were handed over before. It is
/// answered with them once one of them adds the keys that were opened.
struct PairingFetch
{
  std::uint64_t start = 0;

  bool operator==(const PairingFetch&) const = default;
};

/// Key events for a device whose suspension was lifted and that has not been heard under a working key made since: the
/// lift, and what it rests on (ADR-124). Nothing else is in it, and nothing is asked in return.
struct PeerKeyEvents
{
  std::vector<SignedRecord> events; // each after those it rests on; at most PAIRING_EVENTS_MAX, and no suspension

  bool operator==(const PeerKeyEvents&) const = default;
};

/// The largest thing that is asked of a storage node, and that it answers (Encoding/BackupMessages.h).
inline constexpr std::size_t PEER_BACKUP_BYTES_MAX = std::size_t{4} * 1024 * 1024;

/// What a machine asks a storage node (ADR-082): a NodeRequest, which only the node's part of the broker reads. Who may
/// ask what is decided there, from the keys the session was made with.
struct PeerBackup
{
  std::vector<std::uint8_t> request;

  bool operator==(const PeerBackup&) const = default;
};

/// How many addresses one message passes on.
inline constexpr std::size_t PEER_ADDRESSES_MAX = 64;

struct AddressOfDevice
{
  Crypto::Hash256 device{};
  PeerAddress address;

  bool operator==(const AddressOfDevice&) const = default;
};

/// Where a device found your other devices, and where it is itself (ADR-140): for each, the address at which a session
/// of its own proved that device to be. Each is a hint for the device that is told, and gives nobody anything. Only a
/// device of yours that is accepted is told, and only such a device is heard.
struct PeerAddresses
{
  std::vector<AddressOfDevice> addresses; // in ascending order of the devices, each once, at most PEER_ADDRESSES_MAX

  bool operator==(const PeerAddresses&) const = default;
};

/// The largest record of the recovery key's locks (Encoding/RecoveryKeyLocks.h has the same number under its own name).
inline constexpr std::size_t PEER_LOCKS_BYTES_MAX = 2048;

/// A home device tells another the recovery key's locks as it holds them itself (ADR-137): a RecoveryKeyLocks record,
/// which only the part of the broker that keeps the locks reads. Whoever has it and no root key's secret learns nothing
/// of the private half.
struct PeerLocks
{
  std::vector<std::uint8_t> record;

  bool operator==(const PeerLocks&) const = default;
};

// ── A storage node and a device are introduced by a code (ADR-131) ──
//
// What a device says to the node at the address its person typed, in the order it says it. It is the exchange of a
// pairing with messages of its own, so that a message of the one is refused by the other's closed list before anything
// is worked out. The node takes them only while its person has an introduction open (BrokerCore/TakenMessages.h).

/// The first message: the number the person typed, which shows that this is the device they sit at, and the commitment
/// to what the device asks with.
struct IntroductionCommit
{
  std::uint32_t number = 0; // below PAIRING_NUMBER_END
  Crypto::Hash256 commitment{};

  bool operator==(const IntroductionCommit&) const = default;
};

/// The third message: the commitment opened. The keys are those the session is named by, the identity is the device's
/// word and nothing more, and the use is what it asks for: the node's person decides what it gets.
struct IntroductionOpen
{
  KeyGroup signingKeys;
  Crypto::Hash256 identity{}; // the name of its inception event
  NodeRole use = NodeRole::Backup;
  PairingRandom deviceRandom{};

  bool operator==(const IntroductionOpen&) const = default;
};

// ── A device and a machine that is not yours (ADR-093) ──
//
// The device asks and the machine answers, never the other way round. Both are records of their own, because what is
// signed and named is their bytes (Encoding/OutsideMessages.h). An order and a lookup are two messages, so that a
// machine without lookups need not read one.

struct OutsideDo
{
  std::vector<std::uint8_t> question; // an OutsideQuestion with an order

  bool operator==(const OutsideDo&) const = default;
};

struct OutsideFind
{
  std::vector<std::uint8_t> question; // an OutsideQuestion with a lookup

  bool operator==(const OutsideFind&) const = default;
};

/// What a device of yours that is suspended is told by one that holds the suspension (ADR-144): the suspension, which
/// a device signed, and the certificate of the working key it was signed under. What both rest on is sent before, as
/// key events. Nothing is asked in return, and it is sent in a session in which nothing is taken from the device.
struct PeerSuspension
{
  SignedRecord certificate; // a working key's certificate and the SignatureRecord over it
  SignedRecord suspension;  // the key event and the SignatureRecord over its link

  bool operator==(const PeerSuspension&) const = default;
};

using PeerRequest = std::variant<PeerCall, PeerSync, PeerKeyAsk, PairingCommit, PairingOpen, PairingFetch, PeerKeyEvents, PeerBackup,
                                 PeerAddresses, PeerLocks, IntroductionCommit, IntroductionOpen, OutsideDo, OutsideFind, PeerSuspension>;

struct PeerCallAnswer
{
  std::vector<std::uint8_t> answer;      // an AnswerRecord with MachineResults
  std::vector<std::uint8_t> credentials; // a Credentials record: what the handles that come back name

  bool operator==(const PeerCallAnswer&) const = default;
};

struct PeerSyncAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;          // a ServiceDetail or a PCode::Detail
  std::vector<std::uint8_t> message; // empty unless the outcome is Done

  bool operator==(const PeerSyncAnswer&) const = default;
};

struct PeerKeyAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;        // a ServiceDetail or a PCode::Detail
  std::vector<std::uint8_t> grant; // a KeyGrant; empty unless the outcome is Done

  bool operator==(const PeerKeyAnswer&) const = default;
};

/// The second message: which identity the approving device is of, and its random bytes. The code covers both, so the
/// joining machine knows whose log it may take and takes no other.
struct PairingChallenge
{
  Crypto::Hash256 identity{}; // the inception event
  PairingRandom approverRandom{};

  bool operator==(const PairingChallenge&) const = default;
};

struct PairingOpened
{
  bool operator==(const PairingOpened&) const = default;
};

/// Nothing while no event adds the keys. After that the events from `start` on, each after those it rests on, and
/// whether these are the last.
struct PairingLog
{
  bool isAdded = false;
  std::vector<SignedRecord> events; // at most PAIRING_EVENTS_MAX, and PAIRING_EVENT_BYTES_MAX of records together
  bool isLast = false;

  bool operator==(const PairingLog&) const = default;
};

/// The events were looked at. It does not say which were taken: a device that was suspended tells nothing.
struct PeerKeyEventsTaken
{
  bool operator==(const PeerKeyEventsTaken&) const = default;
};

/// A NodeAnswer.
struct PeerBackupAnswer
{
  std::vector<std::uint8_t> answer;

  bool operator==(const PeerBackupAnswer&) const = default;
};

/// The addresses were looked at. It does not say which were kept.
struct PeerAddressesTaken
{
  bool operator==(const PeerAddressesTaken&) const = default;
};

/// The locks need not be told again as they are: they were kept, were held already, or never will be kept.
struct PeerLocksTaken
{
  bool operator==(const PeerLocksTaken&) const = default;
};

/// The locks were not kept this time, and are to be told again later (finding 42): the device is busy keeping others,
/// has not read its own yet, was told by this device a moment ago, or does not know the teller or the recovery key yet.
struct PeerLocksNotTaken
{
  bool operator==(const PeerLocksNotTaken&) const = default;
};

/// The second message of an introduction: the node's whole keys, which the device puts in its book at the end, and its
/// random bytes. The device goes by the keys only where their name is the one the session showed.
struct IntroductionChallenge
{
  KeyGroup nodeKeys;
  PairingRandom nodeRandom{};

  bool operator==(const IntroductionChallenge&) const = default;
};

struct IntroductionOpened
{
  bool operator==(const IntroductionOpened&) const = default;
};

struct OutsideDone
{
  std::vector<std::uint8_t> statement;  // an OutsideStatement
  std::vector<std::uint8_t> signatures; // the SignatureRecord over its name

  bool operator==(const OutsideDone&) const = default;
};

struct OutsideFound
{
  std::vector<std::uint8_t> statement;
  std::vector<std::uint8_t> signatures;

  bool operator==(const OutsideFound&) const = default;
};

/// The suspension was looked at. It does not say whether it was taken: a device that is suspended tells nothing.
struct PeerSuspensionTaken
{
  bool operator==(const PeerSuspensionTaken&) const = default;
};

/// In the order of the requests, but for one: the eleventh is the other answer to the tenth, so the answers of an
/// introduction are the twelfth and the thirteenth, and every answer after them is one further on than its request.
/// An answer of another kind is no answer.
using PeerAnswer = std::variant<PeerCallAnswer, PeerSyncAnswer, PeerKeyAnswer, PairingChallenge, PairingOpened, PairingLog,
                                PeerKeyEventsTaken, PeerBackupAnswer, PeerAddressesTaken, PeerLocksTaken, PeerLocksNotTaken,
                                IntroductionChallenge, IntroductionOpened, OutsideDone, OutsideFound, PeerSuspensionTaken>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WritePeerRequest(const PeerRequest& _request) noexcept;
[[nodiscard]] std::expected<PeerRequest, EncodingFault> ReadPeerRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WritePeerAnswer(const PeerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<PeerAnswer, EncodingFault> ReadPeerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
