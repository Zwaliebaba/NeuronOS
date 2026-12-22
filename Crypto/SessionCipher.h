// Crypto/SessionCipher.h
//
// What a session sends once its keys are agreed (ADR-040): datagrams that are encrypted and authenticated one by one,
// and that may be lost, arrive out of order or arrive twice. Each has a number, which is the cipher's nonce. The number
// never has to survive a restart, because the key does not: a process that starts again starts a new handshake.
//
// Neither class knows a header. The caller writes the number into the datagram's header as it likes, and passes the
// whole header as the associated data.
#pragma once

#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/SecretBytes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Crypto
{

/// One key encrypts no more datagrams than this. A session takes new keys long before.
inline constexpr std::uint64_t SESSION_MAX_DATAGRAMS = std::uint64_t{1} << 60u;
/// One key refuses to go on after this many datagrams that were not authentic: the limit RFC 9001 section 6.6 gives for
/// this cipher, beyond which guessing a tag is no longer out of reach.
inline constexpr std::uint64_t SESSION_MAX_FORGERIES = std::uint64_t{1} << 36u;
/// A datagram that is this much older than the newest one is refused, because nobody remembers any more whether it was
/// seen.
inline constexpr std::uint64_t REPLAY_WINDOW_DATAGRAMS = 2048;

/// The sending end of one key.
class SessionSender
{
public:
  explicit SessionSender(SecretBytes<AEAD_KEY_BYTES>&& _key) noexcept;

  /// The number the next datagram gets, which its header has to state. Nothing when the key is used up.
  [[nodiscard]] std::optional<std::uint64_t> NextNumber() const noexcept;

  /// Encrypts one datagram under the next number, into `_outSealed`, which is AEAD_TAG_BYTES larger and overlaps
  /// nothing. False when a size is wrong or the key is used up, and then the number is not used.
  [[nodiscard]] bool Seal(std::span<const std::uint8_t> _header, std::span<const std::uint8_t> _plaintext,
                          std::span<std::uint8_t> _outSealed) noexcept;

private:
  SecretBytes<AEAD_KEY_BYTES> m_key;
  std::uint64_t m_nextNumber = 0;
};

/// The receiving end of one key.
class SessionReceiver
{
public:
  explicit SessionReceiver(SecretBytes<AEAD_KEY_BYTES>&& _key) noexcept;

  /// Decrypts the datagram with the number its header states, into `_outPlaintext`, which is AEAD_TAG_BYTES smaller and
  /// overlaps nothing. False when it is not authentic, was received before or is too old, and then `_outPlaintext` is
  /// all zeros. A datagram that is not authentic changes nothing that a later one meets.
  [[nodiscard]] bool Open(std::uint64_t _number, std::span<const std::uint8_t> _header, std::span<const std::uint8_t> _sealed,
                          std::span<std::uint8_t> _outPlaintext) noexcept;

private:
  static constexpr std::uint64_t WORD_BITS = 64;
  // One word more than the window, so that a word can be cleared as a whole when the newest number enters it.
  static constexpr std::size_t WORD_COUNT = REPLAY_WINDOW_DATAGRAMS / WORD_BITS + 1;

  [[nodiscard]] bool IsNew(std::uint64_t _number) const noexcept;
  void Remember(std::uint64_t _number) noexcept;

  SecretBytes<AEAD_KEY_BYTES> m_key;
  // One above the highest number received, so that zero says that none was.
  std::uint64_t m_newestEnd = 0;
  std::uint64_t m_forgeryCount = 0;
  std::array<std::uint64_t, WORD_COUNT> m_seen{};
};

} // namespace Neuron::Crypto
