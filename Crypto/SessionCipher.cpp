// Crypto/SessionCipher.cpp
//
// The window is the one of RFC 6479: a ring of words of bits, in which moving on clears whole words and never shifts.
#include "pch.h"
#include "Crypto/SessionCipher.h"
#include "Crypto/SecureWipe.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <utility>

namespace Neuron::Crypto
{

namespace
{

// The Noise framework's nonce for this cipher: four zero bytes, then the number, little-endian.
std::array<std::uint8_t, AEAD_NONCE_BYTES> NonceOf(std::uint64_t _number) noexcept
{
  std::array<std::uint8_t, AEAD_NONCE_BYTES> nonce{};
  CoreLibrary::StoreLe64(nonce.data() + 4, _number);
  return nonce;
}

} // namespace

SessionSender::SessionSender(SecretBytes<AEAD_KEY_BYTES>&& _key) noexcept
  : m_key(std::move(_key))
{
}

std::optional<std::uint64_t> SessionSender::NextNumber() const noexcept
{
  return m_nextNumber < SESSION_MAX_DATAGRAMS ? std::optional(m_nextNumber) : std::nullopt;
}

bool SessionSender::Seal(std::span<const std::uint8_t> _header, std::span<const std::uint8_t> _plaintext,
                         std::span<std::uint8_t> _outSealed) noexcept
{
  if (m_nextNumber >= SESSION_MAX_DATAGRAMS || !AeadSeal(m_key.View(), NonceOf(m_nextNumber), _header, _plaintext, _outSealed))
  {
    return false;
  }
  ++m_nextNumber;
  return true;
}

SessionReceiver::SessionReceiver(SecretBytes<AEAD_KEY_BYTES>&& _key) noexcept
  : m_key(std::move(_key))
{
}

bool SessionReceiver::IsNew(std::uint64_t _number) const noexcept
{
  if (_number >= m_newestEnd)
  {
    return true;
  }
  if (m_newestEnd - _number > REPLAY_WINDOW_DATAGRAMS)
  {
    return false;
  }
  return ((m_seen[(_number / WORD_BITS) % WORD_COUNT] >> (_number % WORD_BITS)) & 1u) == 0;
}

void SessionReceiver::Remember(std::uint64_t _number) noexcept
{
  const std::uint64_t word = _number / WORD_BITS;
  if (_number >= m_newestEnd)
  {
    // The words between the newest number and this one hold what is now out of the window.
    const std::uint64_t firstWord = (m_newestEnd + WORD_BITS - 1) / WORD_BITS;
    const std::uint64_t wordsToClear = word >= firstWord ? std::min<std::uint64_t>(word - firstWord + 1, WORD_COUNT) : 0;
    for (std::uint64_t step = 0; step < wordsToClear; ++step)
    {
      m_seen[(word - step) % WORD_COUNT] = 0;
    }
    m_newestEnd = _number + 1;
  }
  m_seen[word % WORD_COUNT] |= std::uint64_t{1} << (_number % WORD_BITS);
}

bool SessionReceiver::Open(std::uint64_t _number, std::span<const std::uint8_t> _header, std::span<const std::uint8_t> _sealed,
                           std::span<std::uint8_t> _outPlaintext) noexcept
{
  SecureWipe(_outPlaintext.data(), _outPlaintext.size());
  if (_number >= SESSION_MAX_DATAGRAMS || m_forgeryCount >= SESSION_MAX_FORGERIES || !IsNew(_number))
  {
    return false;
  }
  if (!AeadOpen(m_key.View(), NonceOf(_number), _header, _sealed, _outPlaintext))
  {
    ++m_forgeryCount;
    return false;
  }
  Remember(_number);
  return true;
}

} // namespace Neuron::Crypto
