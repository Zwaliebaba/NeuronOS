// Encoding/HostingDecision.h
//
// What lets one machine act for one active object until it expires (Design/ActiveObjects.md, "Hosting"). It is signed
// by the deciding device of the task that owns the object, presented by the host, and named by
// HashOf(HashKind::HostingDecision, its bytes).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t HOSTING_DECISION_VERSION = 1;
inline constexpr std::size_t HOSTING_DECISION_BYTES_MAX = std::size_t{16} * 1024;

struct HostingDecision
{
  Crypto::Hash256 object{};
  Crypto::Hash256 host{}; // a device
  Crypto::Hash256 task{}; // the object of the task that owns `object`
  SigningDevice signer;
  LogPosition position;
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const HostingDecision&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteHostingDecision(const HostingDecision& _decision) noexcept;
[[nodiscard]] std::expected<HostingDecision, EncodingFault> ReadHostingDecision(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
