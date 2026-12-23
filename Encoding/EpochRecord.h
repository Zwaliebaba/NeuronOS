// Encoding/EpochRecord.h
//
// How the key of an object reaches those who may read it (ADR-049, Design/Objects.md, "Encryption and keys"). An epoch
// is one record, named by HashOf(HashKind::EpochRecord, its bytes): what its readers were worked out from, and a fresh
// key wrapped for each of them and for the recovery key. A grant hands the same key to one more reader later, as when a
// cache device fetches the object, and is named by HashOf(HashKind::KeyGrant, its bytes). Both are judged like a change.
//
// Whether the right readers are there is judged from the key-event log, and not here.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t EPOCH_RECORD_VERSION = 1;
inline constexpr std::size_t EPOCH_RECORD_BYTES_MAX = std::size_t{2} * 1024 * 1024;
inline constexpr std::size_t EPOCH_READERS_MAX = 256;
inline constexpr std::size_t EPOCH_HOSTING_DECISIONS_MAX = 256;
/// What the position of an epoch's record may name. It is more than any other position may (LOG_POSITION_EVENTS_MAX),
/// because the rule that reads it wants every withdrawal its signer had seen, and the key-event log allows 1,024 of those
/// in force at once (ADR-033, ADR-072).
inline constexpr std::size_t EPOCH_POSITION_EVENTS_MAX = 1024;

inline constexpr std::uint16_t KEY_GRANT_VERSION = 1;
inline constexpr std::size_t KEY_GRANT_BYTES_MAX = std::size_t{32} * 1024;

/// What a wrap's length is held against. Today's has 1,168 bytes.
inline constexpr std::size_t WRAPPED_KEY_BYTES_MAX = 4096;

/// A key that one reader can get out (Crypto/KeyWrap.h).
struct WrappedKey
{
  Crypto::Hash256 keyGroup{};  // NameOf the reader's unwrapping group, or the recovery key's
  std::uint32_t algorithm = 0; // of the wrap; any but zero is read, and whoever unwraps says which it knows
  std::vector<std::uint8_t> bytes;

  bool operator==(const WrappedKey&) const = default;
};

/// All of an epoch's record but its wraps. Every wrap is made for exactly this, so none can be moved to another epoch.
struct EpochHead
{
  Crypto::Hash256 object{};
  SigningDevice signer;
  ChainPlace place;
  LogPosition position;
  std::vector<Crypto::Hash256> hostingDecisions; // in ascending order; empty for an object that nobody hosts
  Crypto::Hash256 keyCommitment{};               // CommitToEpochKey of the epoch's key

  bool operator==(const EpochHead&) const = default;
};

struct EpochRecord
{
  EpochHead head;
  WrappedKey recovery;
  std::vector<WrappedKey> readers; // in ascending order of their key groups, without the recovery key's

  bool operator==(const EpochRecord&) const = default;
};

/// All of a grant but its wrap.
struct KeyGrantHead
{
  Crypto::Hash256 epoch{}; // whose record names the object, and holds the key's commitment
  SigningDevice signer;
  ChainPlace place;
  LogPosition position;
  std::optional<Crypto::Hash256> hostingDecision; // where the reader is one because it hosts the object

  bool operator==(const KeyGrantHead&) const = default;
};

struct KeyGrant
{
  KeyGrantHead head;
  WrappedKey reader;

  bool operator==(const KeyGrant&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteEpochRecord(const EpochRecord& _record) noexcept;
[[nodiscard]] std::expected<EpochRecord, EncodingFault> ReadEpochRecord(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyGrant(const KeyGrant& _grant) noexcept;
[[nodiscard]] std::expected<KeyGrant, EncodingFault> ReadKeyGrant(std::span<const std::uint8_t> _bytes) noexcept;

/// What the wraps of a record are bound to: the hash of its kind and its head. A head that could not be written has
/// none.
[[nodiscard]] std::expected<Crypto::Hash256, EncodingFault> WrapContextOf(const EpochHead& _head) noexcept;
[[nodiscard]] std::expected<Crypto::Hash256, EncodingFault> WrapContextOf(const KeyGrantHead& _head) noexcept;

} // namespace Neuron::Encoding
