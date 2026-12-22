// Session/NullCipher.h
//
// The first stage's cipher: it encrypts nothing and proves nothing (Design/ActiveObjects.md, "What the first stage is
// made of"). It has the functions, the sizes and the counting of Crypto/SessionCipher.h, with a tag of zeros, so the
// real cipher takes its place and no datagram changes its shape (ADR-052).
#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Session
{

class NullSender
{
public:
  /// The number the next datagram gets, which its header has to state.
  [[nodiscard]] std::optional<std::uint64_t> NextNumber() const noexcept;

  /// `_outSealed` is AEAD_TAG_BYTES larger than `_plaintext`. False when it is not, and then the number is not used.
  [[nodiscard]] bool Seal(std::span<const std::uint8_t> _header, std::span<const std::uint8_t> _plaintext,
                          std::span<std::uint8_t> _outSealed) noexcept;

private:
  std::uint64_t m_nextNumber = 0;
};

class NullReceiver
{
public:
  /// `_outPlaintext` is AEAD_TAG_BYTES smaller than `_sealed`. False when a size or the tag is wrong. Unlike the real
  /// cipher it keeps no window: the session refuses a number it has seen (Session/ArrivalLog.h).
  [[nodiscard]] bool Open(std::uint64_t _number, std::span<const std::uint8_t> _header, std::span<const std::uint8_t> _sealed,
                          std::span<std::uint8_t> _outPlaintext) noexcept;
};

} // namespace Neuron::Session
