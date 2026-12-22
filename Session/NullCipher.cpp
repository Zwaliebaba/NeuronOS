// Session/NullCipher.cpp
#include "pch.h"
#include "Session/NullCipher.h"
#include "Crypto/ChaCha20Poly1305.h"

#include <algorithm>
#include <cstddef>

namespace Neuron::Session
{

std::optional<std::uint64_t> NullSender::NextNumber() const noexcept
{
  return m_nextNumber;
}

bool NullSender::Seal(std::span<const std::uint8_t> /*_header*/, std::span<const std::uint8_t> _plaintext,
                      std::span<std::uint8_t> _outSealed) noexcept
{
  if (_outSealed.size() != _plaintext.size() + Crypto::AEAD_TAG_BYTES)
  {
    return false;
  }
  std::ranges::copy(_plaintext, _outSealed.begin());
  std::ranges::fill(_outSealed.last(Crypto::AEAD_TAG_BYTES), std::uint8_t{0});
  ++m_nextNumber;
  return true;
}

// Not static, and with the header it ignores: the real cipher has a key and a window, and checks both.
bool NullReceiver::Open(std::uint64_t /*_number*/, std::span<const std::uint8_t> /*_header*/, std::span<const std::uint8_t> _sealed,
                        std::span<std::uint8_t> _outPlaintext) noexcept
{
  if (_sealed.size() != _outPlaintext.size() + Crypto::AEAD_TAG_BYTES ||
      !std::ranges::all_of(_sealed.last(Crypto::AEAD_TAG_BYTES), [](std::uint8_t _byte) { return _byte == 0; }))
  {
    return false;
  }
  std::ranges::copy(_sealed.first(_outPlaintext.size()), _outPlaintext.begin());
  return true;
}

} // namespace Neuron::Session
