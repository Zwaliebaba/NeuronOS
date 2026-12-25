// BrokerCore/PreparedRecords.h
//
// What this broker prepared for a root key to sign (ADR-146). A security key signs whatever hash it is shown, and its owner
// sees nothing of it there. So the broker shows it only those of records it wrote itself: a runtime that was taken over
// can have one prepared, which is then a record that this broker has judged, and never one it made up.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RootKeyDesk.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>

namespace Neuron::BrokerCore
{

/// The latest are remembered, until the broker ends. Whoever finds theirs forgotten has it prepared again.
inline constexpr std::size_t PREPARED_RECORDS_MAX = 64;

/// The name a record of this kind is signed under.
[[nodiscard]] Crypto::Hash256 NameToSign(Encoding::RootKeySigns _kind, std::span<const std::uint8_t> _record) noexcept;

class PreparedRecords
{
public:
  void Note(Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey, std::span<const std::uint8_t> _record) noexcept;
  [[nodiscard]] bool Has(Encoding::RootKeySigns _kind, const Crypto::Hash256& _rootKey,
                         std::span<const std::uint8_t> _record) const noexcept;

private:
  struct Prepared
  {
    Crypto::Hash256 rootKey{};
    Crypto::Hash256 name{}; // which its kind is part of

    bool operator==(const Prepared&) const = default;
  };

  std::deque<Prepared> m_records; // the oldest first
};

} // namespace Neuron::BrokerCore
