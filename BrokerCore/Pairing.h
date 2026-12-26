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
#include "Crypto/HashKind.h"
#include "Encoding/Datagram.h"
#include "Encoding/Keys.h"
#include "Platform/Port.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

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

// ── The exchange itself: one state machine, which is handed what it is about ──
//
// A commitment, a challenge, an opening, a code of six digits, and a second number back. Two things are done by it: a
// machine joins an identity (below), and a device and a storage node are introduced (BrokerCore/Introducing.h, ADR-131).
// Each hands the machine its own kinds of hash and its own bytes, so nothing that was said in one can be used in the
// other. The machine works out nothing of what the bytes mean.

/// The kinds of hash one use of the exchange has for itself.
struct ExchangeKinds
{
  Crypto::HashKind commitment;
  Crypto::HashKind code;
  Crypto::HashKind confirmation;
};

/// What a machine joins by, and what a node and a device are introduced by.
inline constexpr ExchangeKinds JOINING_KINDS{.commitment = Crypto::HashKind::PairingCommitment,
                                             .code = Crypto::HashKind::PairingCode,
                                             .confirmation = Crypto::HashKind::PairingConfirmation};
inline constexpr ExchangeKinds INTRODUCING_KINDS{.commitment = Crypto::HashKind::IntroductionCommitment,
                                                 .code = Crypto::HashKind::IntroductionCode,
                                                 .confirmation = Crypto::HashKind::IntroductionConfirmation};

/// The commitment to what the asking side asks with. `_committed` is parts of a fixed length each for one kind, so that
/// no two things that are asked give the same bytes; whoever hands it in sees to that.
[[nodiscard]] Crypto::Hash256 ExchangeCommitmentOf(Crypto::HashKind _kind, std::span<const std::uint8_t> _committed,
                                                   const PairingNonce& _askerNonce) noexcept;
/// A number of six digits of one exchange: of this commitment, of what the approving side adds to it (`_bound`, parts
/// of a fixed length each for one kind), and of both sides' random bytes. The code and the second number are this under
/// two kinds, so the one says nothing about the other.
[[nodiscard]] std::uint32_t ExchangeNumberOf(Crypto::HashKind _kind, const Crypto::Hash256& _commitment,
                                             std::span<const std::uint8_t> _bound, const PairingNonce& _approverNonce,
                                             const PairingNonce& _askerNonce) noexcept;

enum class PairingStep : std::uint8_t
{
  Matches,  // the code is this pairing's: the keys may be put before a root key
  Mismatch, // it is not, and it may be typed again
  Waiting,  // the commitment was not opened yet, so there is no code to compare with: nothing was counted
  Ended     // too many wrong codes or too late: the pairing is over, and a new one has to begin
};

/// The side that asks: it commits, is answered, opens, shows a code, and is typed the second number.
class ExchangeAsker
{
public:
  /// `_nonce` is fresh from the platform's generator.
  ExchangeAsker(const ExchangeKinds& _kinds, std::vector<std::uint8_t> _committed, const PairingNonce& _nonce) noexcept;

  /// The first message.
  [[nodiscard]] const Crypto::Hash256& Commitment() const noexcept;
  /// Takes what the approving side answered, once: a second answer is not taken, so that nobody can ask this side for
  /// the code of bytes it chose after seeing the opening. False where one was taken before.
  [[nodiscard]] bool TakeChallenge(std::vector<std::uint8_t> _bound, const PairingNonce& _approverNonce) noexcept;
  [[nodiscard]] bool IsAnswered() const noexcept;
  /// What to show, once the challenge was taken.
  [[nodiscard]] std::optional<std::uint32_t> Code() const noexcept;
  /// Whether the number is the one the approving side shows after a match. Three wrong ones end it, as there.
  [[nodiscard]] PairingStep TypeConfirmation(std::uint32_t _confirmation) noexcept;
  [[nodiscard]] bool IsConfirmed() const noexcept;

private:
  ExchangeKinds m_kinds;
  std::vector<std::uint8_t> m_committed;
  PairingNonce m_nonce;
  Crypto::Hash256 m_commitment;
  std::vector<std::uint8_t> m_bound;
  std::optional<PairingNonce> m_approverNonce;
  std::uint32_t m_attemptsLeft = PAIRING_ATTEMPTS_MAX;
  bool m_isConfirmed = false;
};

/// The side that approves: one exchange, which the person at its screen began.
class ExchangeApprover
{
public:
  /// `_approverNonce` is fresh from the platform's generator. The exchange ends at `_endsAtNanoseconds` by the
  /// monotonic clock, which is no later than PAIRING_NANOSECONDS after it began.
  ExchangeApprover(const ExchangeKinds& _kinds, const Crypto::Hash256& _commitment, std::vector<std::uint8_t> _bound,
                   const PairingNonce& _approverNonce, std::uint64_t _endsAtNanoseconds) noexcept;

  [[nodiscard]] const PairingNonce& Challenge() const noexcept;
  [[nodiscard]] const Crypto::Hash256& Commitment() const noexcept;
  /// Takes the opening, once. False, and the exchange is over, where it is not what was committed to.
  [[nodiscard]] bool TakeOpening(std::span<const std::uint8_t> _committed, const PairingNonce& _askerNonce) noexcept;
  [[nodiscard]] bool IsOpened() const noexcept;
  /// Ends it: what was sent as an opening could not be one at all.
  void End() noexcept;
  /// Compares what the person typed.
  [[nodiscard]] PairingStep TypeCode(std::uint32_t _code, std::uint64_t _nowNanoseconds) noexcept;
  /// Whether a code matched and the exchange is not over.
  [[nodiscard]] bool HasMatched(std::uint64_t _nowNanoseconds) const noexcept;
  [[nodiscard]] bool IsOver(std::uint64_t _nowNanoseconds) const noexcept;
  /// What the person types at the asking side, once the code matched; none before, and none when it is over.
  [[nodiscard]] std::optional<std::uint32_t> Confirmation(std::uint64_t _nowNanoseconds) const noexcept;

private:
  ExchangeKinds m_kinds;
  Crypto::Hash256 m_commitment;
  std::vector<std::uint8_t> m_bound;
  PairingNonce m_approverNonce;
  std::uint64_t m_endsAtNanoseconds;
  std::optional<PairingNonce> m_askerNonce; // from the opening
  std::uint32_t m_attemptsLeft = PAIRING_ATTEMPTS_MAX;
  bool m_isEnded = false;
  bool m_hasMatched = false;
};

/// The number that the approving side shows first and the person types at the other: eight digits, each number as
/// likely as any other. None where the platform's generator gives nothing: then there is no exchange.
inline constexpr std::uint32_t EXCHANGE_NUMBER_END = 100'000'000;
[[nodiscard]] std::optional<std::uint32_t> DrawPairingNumber(Platform::Port& _port) noexcept;

// ── A machine joins an identity (ADR-076) ──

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

/// A second number from the same four parts, which the approving device shows once the code matched there, and which
/// the person types at the joining device. Whoever answered the joining device in the approving device's place gave
/// it other parts, so the number that the person brings is not the one it expects; and where no code matched, the person
/// has no number to bring. So the joining device takes key events only of the identity whose device the person sat at.
[[nodiscard]] std::uint32_t PairingConfirmationOf(const Crypto::Hash256& _commitment, const Crypto::Hash256& _identity,
                                                  const Crypto::Hash256& _approverKeys, const PairingNonce& _approverNonce,
                                                  const PairingNonce& _joinerNonce) noexcept;

/// The name of the place at which a pairing's two machines look for each other on one network: of the number that the
/// approving device shows, and of nothing else (ADR-153, "By numbers, with no address"). Whoever hears it on that
/// network can undo it in a second, so it keeps nobody there out. That is the code's and the second number's work.
[[nodiscard]] Encoding::PlaceName PairingPlaceOf(std::uint32_t _number) noexcept;

/// The joining device's side. It shows a code only once it has been answered, and it opens its commitment once.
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
  std::optional<ExchangeAsker> m_exchange; // none where the keys do not encode
  std::optional<Crypto::Hash256> m_identity;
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
  ExchangeApprover m_exchange;
  std::optional<PairingOpening> m_opening;
};

} // namespace Neuron::BrokerCore
