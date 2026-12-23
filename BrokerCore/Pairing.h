// BrokerCore/Pairing.h
//
// Pairing a headless device by a short code (Design/Identity.md, "Pairing a headless device"; ADR-076). The device that
// asks to join shows the code on its console, and you type it at the device that approves. A matching code shows that
// the keys the approving device was sent are those of the machine in front of you.
//
// Three messages go between the two before there is a code:
//
//   1. the joining device sends a commitment: the hash of its keys and of 32 random bytes that it keeps to itself;
//   2. the approving device answers with 32 random bytes of its own;
//   3. the joining device opens the commitment: its keys and its random bytes.
//
// The code is taken from all of that. Whoever stands between the two has to settle the keys it shows the approving
// device before it sees that device's random bytes, and has to send the joining device random bytes before it sees the
// joining device's. So it can't search for keys that give the code you will read: it has the one chance in a million
// that the two codes are alike, once for each time you pair.
//
// Nothing here sends anything, reads a clock or draws random bytes: whoever carries the messages hands all three in.
// What carries them between a device that is not yours yet and one that is, is not built (ADR-076).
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

/// The commitment to an opening. Nothing where a key group does not encode.
[[nodiscard]] std::optional<Crypto::Hash256> PairingCommitmentOf(const PairingOpening& _opening) noexcept;

/// The code of one pairing: of this commitment, these random bytes of the approving device, and no other.
[[nodiscard]] std::uint32_t PairingCodeOf(const Crypto::Hash256& _commitment, const PairingNonce& _approverNonce,
                                          const PairingNonce& _joinerNonce) noexcept;

/// The joining device's side. It shows a code only once it has been answered, and it opens its commitment once.
class PairingJoiner
{
public:
  /// `_opening.joinerNonce` is fresh from the platform's generator. Not valid where the keys do not encode.
  explicit PairingJoiner(PairingOpening _opening) noexcept;

  [[nodiscard]] bool IsValid() const noexcept;
  /// The first message.
  [[nodiscard]] const Crypto::Hash256& Commitment() const noexcept;
  /// Takes the approving device's random bytes, once: a second answer is not taken, so that nobody can ask this device
  /// for the code of bytes it chose after seeing the opening. Gives the third message, or nothing.
  [[nodiscard]] const PairingOpening* TakeChallenge(const PairingNonce& _approverNonce) noexcept;
  /// What to show on the console, once the challenge was taken.
  [[nodiscard]] std::optional<std::uint32_t> Code() const noexcept;

private:
  PairingOpening m_opening;
  std::optional<Crypto::Hash256> m_commitment;
  std::optional<PairingNonce> m_approverNonce;
};

enum class PairingStep : std::uint8_t
{
  Matches,  // the code is this pairing's: the keys may be put before a root key
  Mismatch, // it is not, and it may be typed again
  Ended     // too many wrong codes, too late, or nothing to compare with: the pairing is over, and a new one has to begin
};

/// The approving device's side: one pairing, which the person at its screen began.
class PairingApprover
{
public:
  /// `_approverNonce` is fresh from the platform's generator. The time is the monotonic clock's.
  PairingApprover(const Crypto::Hash256& _commitment, const PairingNonce& _approverNonce, std::uint64_t _nowNanoseconds) noexcept;

  /// The second message.
  [[nodiscard]] const PairingNonce& Challenge() const noexcept;
  /// Takes the third message, once. False, and the pairing is over, where it is not what was committed to.
  [[nodiscard]] bool TakeOpening(PairingOpening _opening) noexcept;
  /// Compares what the person typed.
  [[nodiscard]] PairingStep TypeCode(std::uint32_t _code, std::uint64_t _nowNanoseconds) noexcept;
  /// The keys that were opened, which the screen shows by name before anything is signed. None before a code matched.
  [[nodiscard]] const PairingOpening* Admitted() const noexcept;
  [[nodiscard]] bool IsOver(std::uint64_t _nowNanoseconds) const noexcept;

private:
  Crypto::Hash256 m_commitment;
  PairingNonce m_approverNonce;
  std::uint64_t m_endsAtNanoseconds;
  std::optional<PairingOpening> m_opening;
  std::uint32_t m_attemptsLeft = PAIRING_ATTEMPTS_MAX;
  bool m_isEnded = false;
  bool m_hasMatched = false;
};

} // namespace Neuron::BrokerCore
