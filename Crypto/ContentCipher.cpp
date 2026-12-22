// Crypto/ContentCipher.cpp
//
// SIV as Rogaway and Shrimpton define it ("Deterministic Authenticated-Encryption", 2006, section 4): a pseudorandom
// function over the header and the message gives the IV, and the IV is the tag.
#include "pch.h"
#include "Crypto/ContentCipher.h"
#include "Crypto/ChaCha20.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/Hkdf.h"
#include "Crypto/SecureWipe.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace Neuron::Crypto
{

namespace
{

// What the derivation is for, and the version of this construction. It never changes: another construction gets
// another label.
constexpr std::string_view WRITER_KEY_LABEL = "NeuronCore writer key 1";

constexpr std::string_view COMMITMENT_LABEL = "NeuronCore epoch key commitment 1";

// The tag. The size of the associated data goes first, so that no byte can move between it and the content.
void ComputeTag(std::span<const std::uint8_t> _macKey, std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _content,
                std::array<std::uint8_t, CONTENT_TAG_BYTES>& _outTag) noexcept
{
  std::array<std::uint8_t, 8> associatedBytes{};
  CoreLibrary::StoreLe64(associatedBytes.data(), _associated.size());
  const std::array<std::span<const std::uint8_t>, 3> message{associatedBytes, _associated, _content};
  std::array<std::uint8_t, HMAC_BYTES> mac{};
  HmacBlake2b(_macKey, message, mac);
  std::copy_n(mac.begin(), _outTag.size(), _outTag.begin());
  SecureWipeObject(mac);
}

} // namespace

Hash256 CommitToEpochKey(const SecretBytes<CONTENT_KEY_BYTES>& _epochKey) noexcept
{
  std::array<std::uint8_t, COMMITMENT_LABEL.size()> info{};
  std::ranges::copy(COMMITMENT_LABEL, info.begin());
  Hash256 commitment{};
  static_cast<void>(HkdfExpand(_epochKey.View(), info, commitment)); // one block, which HKDF always gives
  return commitment;
}

WriterKey::WriterKey(const SecretBytes<CONTENT_KEY_BYTES>& _epochKey, const Hash256& _epoch, const Hash256& _writer) noexcept
{
  // Every part has a fixed size, so no two epochs and writers give the same bytes.
  std::array<std::uint8_t, WRITER_KEY_LABEL.size() + 2 * HASH256_BYTES> info{};
  auto next = std::ranges::copy(WRITER_KEY_LABEL, info.begin()).out;
  next = std::ranges::copy(_epoch, next).out;
  std::ranges::copy(_writer, next);

  SecretBytes<64> keys;
  // The size is far below the most HKDF gives, so it can't refuse.
  static_cast<void>(HkdfExpand(_epochKey.View(), info, keys.Fill()));
  std::ranges::copy(keys.View().first<32>(), m_macKey.Fill().begin());
  std::ranges::copy(keys.View().last<32>(), m_cipherKey.Fill().begin());
}

bool WriterKey::Seal(std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _content,
                     std::span<std::uint8_t> _outSealed) const noexcept
{
  if (_content.size() > CONTENT_MAX_BYTES || _outSealed.size() != _content.size() + CONTENT_TAG_BYTES)
  {
    return false;
  }
  std::array<std::uint8_t, CONTENT_TAG_BYTES> tag{};
  ComputeTag(m_macKey.View(), _associated, _content, tag);
  std::ranges::copy(tag, _outSealed.begin());
  return XChaCha20Xor(m_cipherKey.View(), std::span(tag).first<XCHACHA20_NONCE_BYTES>(), 0, _content,
                      _outSealed.subspan(CONTENT_TAG_BYTES));
}

bool WriterKey::Open(std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _sealed,
                     std::span<std::uint8_t> _outContent) const noexcept
{
  SecureWipe(_outContent.data(), _outContent.size());
  if (_sealed.size() < CONTENT_TAG_BYTES || _outContent.size() != _sealed.size() - CONTENT_TAG_BYTES)
  {
    return false;
  }
  const std::span<const std::uint8_t, CONTENT_TAG_BYTES> storedTag = _sealed.first<CONTENT_TAG_BYTES>();
  if (!XChaCha20Xor(m_cipherKey.View(), storedTag.first<XCHACHA20_NONCE_BYTES>(), 0, _sealed.subspan(CONTENT_TAG_BYTES), _outContent))
  {
    return false;
  }
  // The content has to be there before its tag can be worked out. Nobody sees it unless the tag is right.
  std::array<std::uint8_t, CONTENT_TAG_BYTES> tag{};
  ComputeTag(m_macKey.View(), _associated, _outContent, tag);
  const bool isAuthentic = ConstantTimeEqual(tag, storedTag);
  // On failure this is the right tag for what was decrypted, which would let that content be forged.
  SecureWipeObject(tag);
  if (!isAuthentic)
  {
    SecureWipe(_outContent.data(), _outContent.size());
  }
  return isAuthentic;
}

} // namespace Neuron::Crypto
