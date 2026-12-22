// Crypto/SecretBytes.h
//
// A secret of a fixed size that wipes itself (AGENTS.md R15). A key is held in one of these and never in a
// std::string or a std::vector, whose storage is freed as it stands.
#pragma once

#include "Crypto/SecureWipe.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// `Count` secret bytes, zero until they are written. They are wiped when the object is destroyed. A copy of a
/// secret is one more place to forget it, so there is none: a secret is moved, which wipes where it was.
template <std::size_t Count> class SecretBytes
{
public:
  SecretBytes() noexcept = default;

  SecretBytes(const SecretBytes&) = delete;
  SecretBytes& operator=(const SecretBytes&) = delete;

  SecretBytes(SecretBytes&& _other) noexcept
    : m_bytes(_other.m_bytes)
  {
    SecureWipeObject(_other.m_bytes);
  }

  SecretBytes& operator=(SecretBytes&& _other) noexcept
  {
    if (this != &_other)
    {
      m_bytes = _other.m_bytes;
      SecureWipeObject(_other.m_bytes);
    }
    return *this;
  }

  ~SecretBytes()
  {
    SecureWipeObject(m_bytes);
  }

  [[nodiscard]] std::span<const std::uint8_t, Count> View() const noexcept
  {
    return m_bytes;
  }

  /// The bytes to write the secret into.
  [[nodiscard]] std::span<std::uint8_t, Count> Fill() noexcept
  {
    return m_bytes;
  }

private:
  std::array<std::uint8_t, Count> m_bytes{};
};

} // namespace Neuron::Crypto
