// Encoding/Keys.h
//
// Public keys and signatures as every record carries them: an algorithm, a length and the bytes (AGENTS.md R28). A
// reader accepts any algorithm but zero, because it is not the one who uses the key: whoever verifies or wraps with
// it answers *unsupported version* for an algorithm it does not know, and the key-event log says which count.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// What a length is held against before anything is allocated for it (AGENTS.md R16, R28), sized for the schemes that may
/// come and not for today's: some that hold against a quantum computer have signatures of tens of kibibytes.
inline constexpr std::size_t PUBLIC_KEY_BYTES_MAX = 4096;
inline constexpr std::size_t SIGNATURE_BYTES_MAX = 65536;

/// What is used side by side for one purpose: a scheme of today's, one believed to hold against a quantum computer,
/// and room for two more.
inline constexpr std::size_t KEY_GROUP_KEYS_MAX = 4;

/// A switch takes two, the fallback key's and a root key's. The rest is room.
inline constexpr std::size_t SIGNING_GROUPS_MAX = 4;

inline constexpr std::uint16_t SIGNATURE_RECORD_VERSION = 1;
inline constexpr std::size_t SIGNATURE_RECORD_BYTES_MAX = std::size_t{2} * 1024 * 1024;

struct PublicKey
{
  std::uint32_t algorithm = 0;
  std::vector<std::uint8_t> bytes;

  bool operator==(const PublicKey&) const = default;
};

/// Keys that are used together: a signature by the group is one signature by each of them, and a wrap to it takes
/// all of them to open. In ascending order of algorithm, and never two of one. Where any one of several keys is
/// enough, as with the root keys, each is a group of its own.
struct KeyGroup
{
  std::vector<PublicKey> keys;

  bool operator==(const KeyGroup&) const = default;
};

struct Signature
{
  std::uint32_t algorithm = 0;
  std::vector<std::uint8_t> bytes;

  bool operator==(const Signature&) const = default;
};

/// One signature by each key of a group, in the group's order.
struct GroupSignature
{
  Crypto::Hash256 keyGroup{}; // NameOf the group
  std::vector<Signature> signatures;

  bool operator==(const GroupSignature&) const = default;
};

/// The signatures over one thing. They lie beside it and never inside it, so its name depends on none of them. What
/// has a place on a signing chain is signed over its link (LinkOf, Encoding/SigningChain.h), and the signature then
/// covers the links behind it that were made under the same working key. Anything else is signed over its name.
struct SignatureRecord
{
  Crypto::Hash256 subject{};          // the hash that is signed, taken with its kind (Crypto/HashKind.h)
  std::vector<GroupSignature> groups; // in ascending order of the groups' names

  bool operator==(const SignatureRecord&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSignatureRecord(const SignatureRecord& _record) noexcept;
[[nodiscard]] std::expected<SignatureRecord, EncodingFault> ReadSignatureRecord(std::span<const std::uint8_t> _bytes) noexcept;

/// The hash that names a key group, which is also what the inception event commits to for the fallback key. A group
/// that could not be written in a record has no name.
[[nodiscard]] std::expected<Crypto::Hash256, EncodingFault> NameOf(const KeyGroup& _group) noexcept;

} // namespace Neuron::Encoding
