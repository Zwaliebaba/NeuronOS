// Encoding/WorkingKeyCertificate.h
//
// What a device's hardware key signs so that it need not sign anything else: the working key that does
// (Design/Identity.md, "Principals"). Its name is HashOf(HashKind::WorkingKeyCertificate, its bytes), and whatever
// the working key signs names it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t WORKING_KEY_CERTIFICATE_VERSION = 1;
inline constexpr std::size_t WORKING_KEY_CERTIFICATE_BYTES_MAX = std::size_t{32} * 1024;

struct WorkingKeyCertificate
{
  Crypto::Hash256 device{};
  LogPosition position; // a lift counts only work signed under a certificate that cites it
  KeyGroup workingKeys;
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const WorkingKeyCertificate&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteWorkingKeyCertificate(const WorkingKeyCertificate& _certificate) noexcept;
[[nodiscard]] std::expected<WorkingKeyCertificate, EncodingFault> ReadWorkingKeyCertificate(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
