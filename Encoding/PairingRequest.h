// Encoding/PairingRequest.h
//
// What the person asks about pairing a device by a code, and what the broker answers (ADR-076, "Pairing by code"). It is
// the body of an owner's request for the pairing desk (Encoding/OwnerRequest.h), and like every such request it gives no
// authority: a pairing that ends well leaves keys for the screen to show, and a root key still has to sign the event
// that adds them.
//
// Two of the requests are for the device that approves, and three are for the machine that asks to join, whose broker
// has no identity and takes no other request of this desk (ADR-125).
#pragma once

#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t PAIRING_REQUEST_VERSION = 1;
inline constexpr std::uint16_t PAIRING_RESULT_VERSION = 1;
inline constexpr std::size_t PAIRING_REQUEST_BYTES_MAX = 64;
inline constexpr std::size_t PAIRING_RESULT_BYTES_MAX = std::size_t{64} * 1024;

/// Open a pairing at this device, for five minutes. One that was open ends.
struct AskOpenPairing
{
  bool operator==(const AskOpenPairing&) const = default;
};

/// The code that the joining machine shows, as the person typed it here.
struct AskTypeCode
{
  std::uint32_t code = 0; // six digits

  bool operator==(const AskTypeCode&) const = default;
};

/// On a machine that is no device yet: ask the device at this address to add it. The number is the one that device
/// showed when its pairing was opened.
struct AskJoin
{
  PeerAddress address;
  std::uint32_t number = 0; // eight digits

  bool operator==(const AskJoin&) const = default;
};

/// On the joining machine: the number that the other device showed when the code matched there. It tells this machine
/// that the person compared the code, and that the device they typed it at is the one this machine asked.
struct AskConfirmJoin
{
  std::uint32_t confirmation = 0; // six digits

  bool operator==(const AskConfirmJoin&) const = default;
};

/// On the joining machine: how its asking stands. It may be asked at any time and changes nothing, so a screen asks it
/// again until there is a code to show.
struct AskJoinState
{
  bool operator==(const AskJoinState&) const = default;
};

/// On a machine that is no device and serves nobody: make new keys for this machine and keep them in place of the old
/// ones. It is the way on for a machine whose keys are a suspended or a removed device's, which no device adds again.
/// Its broker starts again once they are kept, and to whoever was told the old keys this is another machine. An asking
/// to join whose second number was not right yet ends with it.
struct AskNewKeys
{
  bool operator==(const AskNewKeys&) const = default;
};

/// As AskJoin, with no address: the device that showed the number is looked for on the local network (ADR-153, "By
/// numbers, with no address"). It is the last of the requests because it came last, and a request's number is its
/// position.
struct AskJoinNear
{
  std::uint32_t number = 0; // eight digits

  bool operator==(const AskJoinNear&) const = default;
};

using PairingRequest = std::variant<AskOpenPairing, AskTypeCode, AskJoin, AskConfirmJoin, AskJoinState, AskNewKeys, AskJoinNear>;

/// What the person types at the joining machine, with this device's address.
struct PairingIsOpen
{
  std::uint32_t number = 0;

  bool operator==(const PairingIsOpen&) const = default;
};

enum class CodeVerdict : std::uint8_t
{
  Matches = 1,  // the keys are those of the machine that shows this code
  Mismatch = 2, // it is not this pairing's code, and may be typed again
  Waiting = 3,  // the joining machine has not opened its commitment yet: nothing was compared, and nothing counted
  Ended = 4     // too many wrong codes, too late, or no pairing is open: a new one has to be opened
};

/// What the log of the device that was asked says of the keys of the machine that asks.
enum class KeysStanding : std::uint8_t
{
  New = 1,       // no device it knows has them
  Yours = 2,     // an accepted device has these signing keys: a root key signed for them already
  Suspended = 3, // a device that is suspended, or that this device was told is, has its signing or its unwrapping keys
  Removed = 4    // a device that was removed has them
};

/// The keys that a matching code admits, for the screen to show by name and to put into the event that adds the device.
struct AdmittedKeys
{
  KeyGroup signingKeys;
  KeyGroup unwrappingKeys;
  /// Six digits, for the person to type at the joining machine: it takes no key events before.
  std::uint32_t confirmation = 0;
  /// The device of this identity that has these keys already, where there is one, and below how it stands. Accepted: a
  /// root key signed for them in an earlier pairing that ended before the machine took the log. Then nothing is to be
  /// signed again, and the second number is all the machine waits for. Suspended or removed: this is no new machine,
  /// and the person is told which device it is. In no case is an event prepared that adds the keys a second time
  /// (BrokerCore/IdentityDesk.cpp): a suspension ends by a lift, and a removed device's machine comes back with new
  /// keys (AskNewKeys).
  std::optional<Crypto::Hash256> device;
  KeysStanding standing = KeysStanding::New;

  bool operator==(const AdmittedKeys&) const = default;
};

struct CodeTyped
{
  CodeVerdict verdict = CodeVerdict::Ended;
  std::optional<AdmittedKeys> admitted; // there when it matches, and only then

  bool operator==(const CodeTyped&) const = default;
};

/// The joining machine has begun. Its code comes on its console once the other device has answered, and AskJoinState
/// gives it to a screen.
struct JoinBegun
{
  bool operator==(const JoinBegun&) const = default;
};

/// Whether the number was this pairing's. A wrong one may be typed again, three times at most.
struct JoinConfirmed
{
  bool isRight = false;

  bool operator==(const JoinConfirmed&) const = default;
};

enum class JoinStage : std::uint8_t
{
  NotAsked = 1,  // nobody asked this machine to join, since it started or since the last asking was begun anew
  Asking = 2,    // the other device has not answered yet
  CodeShown = 3, // there is a code to type at the other device, and this machine waits for that device's number
  Confirmed = 4, // the number was right: it waits for a root key to sign, takes the key events and starts again as a device
  Ended = 5,     // the last asking is over and added nothing: begin again at both devices
  // The last asking is over because two machines on the local network said that they showed the number. One of them
  // is not the device the person sat at, and this machine can't tell which, so it asked neither.
  EndedTwoAnswered = 6
};

/// How the asking stands at the joining machine.
struct JoinState
{
  JoinStage stage = JoinStage::NotAsked;
  std::uint32_t code = 0; // six digits, while one is shown; else zero

  bool operator==(const JoinState&) const = default;
};

/// The new keys are kept, and the machine's broker starts again with them.
struct NewKeysMade
{
  bool operator==(const NewKeysMade&) const = default;
};

using PairingResult = std::variant<PairingIsOpen, CodeTyped, JoinBegun, JoinConfirmed, JoinState, NewKeysMade>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WritePairingRequest(const PairingRequest& _request) noexcept;
[[nodiscard]] std::expected<PairingRequest, EncodingFault> ReadPairingRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WritePairingResult(const PairingResult& _result) noexcept;
[[nodiscard]] std::expected<PairingResult, EncodingFault> ReadPairingResult(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
