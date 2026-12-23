// RuntimeServiceCore/ContentSeal.h
//
// How content becomes a chunk the object store may hold, and back, and how the runtime's own records are kept
// (Design/Objects.md, "Encryption and keys"; ADR-049, ADR-072, ADR-073). The store is handed nothing else: it holds no
// byte of content and no byte of a record that this file did not seal.
//
// The cipher is this project's own (Crypto/ContentCipher.h), and no independent expert has reviewed it. It is not for
// real secrets until one has.
#pragma once

#include "Crypto/ContentCipher.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/Chunk.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

using EpochKey = Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES>;

/// What sealed content begins with, under the cipher. A chunk holds at least this byte, so that content of no bytes is a
/// chunk too.
inline constexpr std::uint8_t CONTENT_FORM = 1;
inline constexpr std::size_t CONTENT_BYTES_MAX = Encoding::CHUNK_CONTENT_BYTES_MAX - 1;

/// The chunk that holds `_content`, as `_writer` writes it in the epoch. Nothing for content that is too large.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> SealContent(const EpochKey& _key, const Crypto::Hash256& _epoch,
                                                                   const Crypto::Hash256& _writer,
                                                                   std::span<const std::uint8_t> _content) noexcept;

/// The content of a chunk, or nothing when this writer did not seal it under this key in this epoch.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenContent(const EpochKey& _key, const Crypto::Hash256& _epoch,
                                                                   const Crypto::Hash256& _writer,
                                                                   std::span<const std::uint8_t> _chunk) noexcept;

/// The keys of the epochs that were read or written of late. Each is wiped when it is dropped.
class EpochKeys
{
public:
  [[nodiscard]] const EpochKey* Find(const Crypto::Hash256& _epoch) const noexcept;
  /// Keeps the key, and drops another one when there are EPOCH_KEYS_MAX.
  void Keep(const Crypto::Hash256& _epoch, std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _key) noexcept;

  static constexpr std::size_t EPOCH_KEYS_MAX = 64;

private:
  std::map<Crypto::Hash256, EpochKey> m_keys;
};

/// What the runtime's own records are sealed under: this device's keeping key, which its broker derives and no other
/// device has (ADR-073). A record is bound to its name, and an answer to its intent, so one put in another's place
/// does not open.
class KeepingSeal
{
public:
  explicit KeepingSeal(std::span<const std::uint8_t, Crypto::CONTENT_KEY_BYTES> _keepingKey) noexcept;

  [[nodiscard]] std::vector<std::uint8_t> SealRecord(const Crypto::Hash256& _name, std::span<const std::uint8_t> _record) const noexcept;
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenRecord(const Crypto::Hash256& _name,
                                                                    std::span<const std::uint8_t> _sealed) const noexcept;
  [[nodiscard]] std::vector<std::uint8_t> SealReply(const Crypto::Hash256& _intent, std::span<const std::uint8_t> _reply) const noexcept;
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenReply(const Crypto::Hash256& _intent,
                                                                   std::span<const std::uint8_t> _sealed) const noexcept;

private:
  Crypto::WriterKey m_records;
  Crypto::WriterKey m_replies;
};

/// What a sealed record or reply begins with, and how much longer than what it holds it is.
inline constexpr std::uint8_t KEPT_FORM = 1;
inline constexpr std::size_t KEPT_SEAL_BYTES = 1 + Crypto::CONTENT_TAG_BYTES;

} // namespace Neuron::RuntimeServiceCore
