// Views/TypedSecret.h
//
// What a person types to unlock a device (ADR-144): a PIN, which may be any text. It is held in one of these and never
// in a std::string or a field like the others (AGENTS.md R15), and it wipes itself. The picture shows a mark for each
// letter and none of them.
#pragma once

#include "Crypto/SecureWipe.h"
#include "Encoding/LockDesk.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace Neuron::Views
{

class TypedSecret
{
public:
  TypedSecret() noexcept = default;
  /// A wish is handed on by value, so there are copies. Each wipes itself.
  TypedSecret(const TypedSecret&) noexcept = default;
  TypedSecret& operator=(const TypedSecret&) noexcept = default;

  TypedSecret(TypedSecret&& _other) noexcept
    : m_bytes(_other.m_bytes),
      m_count(_other.m_count)
  {
    _other.Wipe();
  }

  TypedSecret& operator=(TypedSecret&& _other) noexcept
  {
    if (this != &_other)
    {
      m_bytes = _other.m_bytes;
      m_count = _other.m_count;
      _other.Wipe();
    }
    return *this;
  }

  ~TypedSecret()
  {
    Wipe();
  }

  /// False, and nothing is added, where it would be longer than a way in takes.
  [[nodiscard]] bool Add(std::span<const std::uint8_t> _text) noexcept
  {
    if (_text.size() > m_bytes.size() - m_count)
    {
      return false;
    }
    std::ranges::copy(_text, m_bytes.begin() + static_cast<std::ptrdiff_t>(m_count));
    m_count += _text.size();
    return true;
  }

  /// Takes the last letter away, which may be several bytes of UTF-8.
  void RemoveLast() noexcept
  {
    while (m_count != 0)
    {
      --m_count;
      const std::uint8_t byte = std::exchange(m_bytes[m_count], std::uint8_t{0});
      if ((byte & 0xC0u) != 0x80u)
      {
        break;
      }
    }
  }

  void Wipe() noexcept
  {
    Crypto::SecureWipeObject(m_bytes);
    m_count = 0;
  }

  [[nodiscard]] std::span<const std::uint8_t> View() const noexcept
  {
    return std::span<const std::uint8_t>(m_bytes).first(m_count);
  }

  [[nodiscard]] std::size_t LetterCount() const noexcept
  {
    return static_cast<std::size_t>(std::ranges::count_if(View(), [](std::uint8_t _byte) { return (_byte & 0xC0u) != 0x80u; }));
  }

  /// For a test to say what it expects. Nothing that decides goes by it.
  bool operator==(const TypedSecret&) const = default;

private:
  std::array<std::uint8_t, Encoding::LOCK_TYPED_BYTES_MAX> m_bytes{};
  std::size_t m_count = 0;
};

} // namespace Neuron::Views
