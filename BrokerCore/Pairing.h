// BrokerCore/Pairing.h
//
// Pairing a headless device by a short code (Design/Identity.md, "Pairing a headless device"; ADR-076). The device that
// asks to join shows the code on its console, and you type it at the device that approves. A matching code shows that
// the keys the approving device was sent are those of the machine in front of you.
//
// Three messages go between the two before there is a code:
//
//   1. the joining device sends a commitment: the hash of its keys and of 32 random bytes that it keeps to itself;
//   2. the approving device answers with the identity it is of, and with 32 random bytes of its own;
//   3. the joining device opens the commitment: its keys and its random bytes.
//
// The code is taken from all of that. Whoever stands between the two has to settle the keys it shows the approving
// device before it sees that device's random bytes, and has to send the joining device random bytes before it sees the
// joining device's. So it can't search for keys that give the code you will read: it has the one chance in a million
// that the two codes are alike, once for each time you pair.
//
// The code is also of the identity that the approving device says it is of. So the joining device knows whose key-event
// log it may take once it was added, and takes no other: whoever passed the three messages on unchanged can't then hand
// it the log of an identity of its own.
//
// Nothing here sends anything, reads a clock or draws random bytes: whoever carries the messages hands all three in
// (BrokerCore/PairingDesk.h for the approving device, BrokerCore/Joining.h for the joining one).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Keys.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Neuron::BrokerCore
{

inline constexpr std::size_t PAIRING_NONCE_BYTES = 32;
/// The code is a number below this, shown with six digits.
inline constexpr std::uint32_t PAIRING_CODE_END = 1'000'000;
/// A pairing ends this long after the approving device answered the commitment.
inline constexpr std::uint64_t PAIRING_NANOSECONDS = std::uint64_t{5} * 60 * 1'000'000'000;
/// How often a code may be typed wrongly before the pairing ends.
inline constexpr std::uint32_t PAIRING_ATTEMPTS_MAX = 3;

using PairingNonce = std::array<std::uint8_t, PAIRING_NONCE_BYTES>;

/// What the joining device opens its commitment with: the keys it asks to be added with, and its random bytes.
struct PairingOpening
{
  Encoding::KeyGroup signingKeys;
  Encoding::KeyGroup unwrappingKeys;
  PairingNonce joinerNonce{};

  bool operator==(const PairingOpening&) const = default;
};

/// The key events of an identity as one device hands them to a machine that joins: what the one reads of its store
/// and what the other takes, which are the same so that no log is handed over that can't be taken. Each end holds
/// that much for one pairing. A log that is larger can't be joined by a code yet.
inline constexpr std::size_t PAIRING_LOG_EVENTS_MAX = 4096;
inline constexpr std::size_t PAIRING_LOG_BYTES_MAX = std::size_t{64} * 1024 * 1024;

/// The commitment to an opening. Nothing where a key group does not encode.
[[nodiscard]] std::optional<Crypto::Hash256> PairingCommitmentOf(const PairingOpening& _opening) noexcept;

/// The code of one pairing: of this commitment, this identity, these random bytes of the approving device, and no other.
/// `_approverKeys` is the name of the keys that the approving device showed for its session: its own to that device,
/// and to the joining machine those of whoever answered it. So somebody who passes both ends' messages on between two
/// sessions of its own gives the two ends different codes.
[[nodiscard]] std::uint32_t PairingCodeOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity,
                                          const Crypto::Hash256& _approverKeys, const PairingNonce& _approverNonce,
                                          const PairingNonce& _joinerNonce) noexcept;

/// The joining device's side. It shows a code only once it has been answered, and it opens its commitment once.
enum class PairingStep : std::uint8_t
{
  Matches,  // the code is this pairing's: the keys may be put before a root key
  Mismatch, // it is not, and it may be typed again
  Waiting,  // the commitment was not opened yet, so there is no code to compare with: nothing was counted
  Ended     // too many wrong codes or too late: the pairing is over, and a new one has to begin
};

/// A second number from the same four parts, which the approving device shows once the code matched there, and which
/// the person types at the joining device. Whoever answered the joining device in the approving device's place gave
/// it other parts, so the number that the person brings is not the one it expects; and where no code matched, the person
/// has no number to bring. So the joining device takes key events only of the identity whose device the person sat at.
[[nodiscard]] std::uint32_t PairingConfirmationOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity,
                                                  const Crypto::Hash256& _approverKeys, const PairingNonce& _approverNonce,
                                                  const PairingNonce& _joinerNonce) noexcept;

class PairingJoiner
{
public:
  /// `_opening.joinerNonce` is fresh from the platform's generator. Not valid where the keys do not encode.
  explicit PairingJoiner(PairingOpening _opening) noexcept;

  [[nodiscard]] bool IsValid() const noexcept;
  /// The first message.
  [[nodiscard]] const Crypto::Hash256& Commitment() const noexcept;
  /// Takes the approving device's identity and random bytes, once: a second answer is not taken, so that nobody can ask
  /// this device for the code of bytes it chose after seeing the opening. Gives the third message, or nothing.
  [[nodiscard]] const PairingOpening* TakeChallenge(const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                                                    const PairingNonce& _approverNonce) noexcept;
  /// What opens the commitment, once the other device has answered it, and null before. It may be sent again.
  [[nodiscard]] const PairingOpening* Opening() const noexcept;
  /// What to show on the console, once the challenge was taken.
  [[nodiscard]] std::optional<std::uint32_t> Code() const noexcept;
  /// The identity the code is of, once the challenge was taken: the only one whose log this device may take.
  [[nodiscard]] std::optional<Crypto::Hash256> Identity() const noexcept;
  /// Whether the number is the one the approving device shows after a match. Three wrong ones end it, as there.
  [[nodiscard]] PairingStep TypeConfirmation(std::uint32_t _confirmation) noexcept;
  [[nodiscard]] bool IsConfirmed() const noexcept;

private:
  PairingOpening m_opening;
  std::uint32_t m_attemptsLeft = PAIRING_ATTEMPTS_MAX;
  bool m_isConfirmed = false;
  std::optional<Crypto::Hash256> m_commitment;
  std::optional<Crypto::Hash256> m_identity;
  Crypto::Hash256 m_approverKeys{};
  std::optional<PairingNonce> m_approverNonce;
};

/// The approving device's side: one pairing, which the person at its screen began.
class PairingApprover
{
public:
  /// `_identity` is the one this device is of, and `_approverNonce` is fresh from the platform's generator. The pairing
  /// ends at `_endsAtNanoseconds` by the monotonic clock, which is no later than PAIRING_NANOSECONDS after it began.
  PairingApprover(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity, const Crypto::Hash256& _approverKeys,
                  const PairingNonce& _approverNonce, std::uint64_t _endsAtNanoseconds) noexcept;

  /// The second message, with the identity.
  [[nodiscard]] const PairingNonce& Challenge() const noexcept;
  [[nodiscard]] const Crypto::Hash256& Commitment() const noexcept;
  /// Takes the third message, once. False, and the pairing is over, where it is not what was committed to.
  [[nodiscard]] bool TakeOpening(PairingOpening _opening) noexcept;
  /// Compares what the person typed.
  [[nodiscard]] PairingStep TypeCode(std::uint32_t _code, std::uint64_t _nowNanoseconds) noexcept;
  /// The keys that were opened, which the screen shows by name before anything is signed. None before a code matched,
  /// and none once the pairing is over: what it admitted is then asked of nobody.
  [[nodiscard]] const PairingOpening* Admitted(std::uint64_t _nowNanoseconds) const noexcept;
  /// The opening, once it was taken, whether or not a code matched yet.
  [[nodiscard]] const PairingOpening* Opening() const noexcept;
  [[nodiscard]] bool IsOver(std::uint64_t _nowNanoseconds) const noexcept;
  /// What the person types at the joining device, once the code matched; none before, and none when it is over.
  [[nodiscard]] std::optional<std::uint32_t> Confirmation(std::uint64_t _nowNanoseconds) const noexcept;

private:
  Crypto::Hash256 m_commitment;
  Crypto::Hash256 m_identity;
  Crypto::Hash256 m_approverKeys{};
  PairingNonce m_approverNonce;
  std::uint64_t m_endsAtNanoseconds;
  std::optional<PairingOpening> m_opening;
  std::uint32_t m_attemptsLeft = PAIRING_ATTEMPTS_MAX;
  bool m_isEnded = false;
  bool m_hasMatched = false;
};

} // namespace Neuron::BrokerCore
